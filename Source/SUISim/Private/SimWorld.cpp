#include "SimWorld.h"
#include "SUISimModule.h"
#include "HAL/PlatformTime.h"
#include "Math/RotationMatrix.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SpacePlanner.h"
#include "SphereMath.h"

namespace
{
	const FName ScaleProfileId(TEXT("scale.default"));

	// FNV-1a over the name's text, so it's the same on every machine.
	uint32 StableHash(const FString& S)
	{
		uint32 H = 2166136261u;
		for (TCHAR C : S)
		{
			H ^= static_cast<uint32>(C);
			H *= 16777619u;
		}
		return H;
	}

	template <typename T>
	void HashBytes(uint32& H, const T& Value)
	{
		const uint8* Bytes = reinterpret_cast<const uint8*>(&Value);
		for (int32 i = 0; i < static_cast<int32>(sizeof(T)); ++i)
		{
			H ^= Bytes[i];
			H *= 16777619u;
		}
	}
}

FSimWorld::FSimWorld(const FContentRegistry& InContent)
	: Content(InContent)
	, Commands(Clock)
	, Recorder(Commands)
	, BattleSpace(SpaceFrame)
	, Collision(*this)
	, Groups(*this)
	, Projectiles(*this)
	, Reinforcements(*this)
	, Match(*this)
{
	Commands.OnCommandDispatched.AddRaw(this, &FSimWorld::HandleCommand);
	Events.OnUnitDestroyed.AddRaw(this, &FSimWorld::HandleUnitDestroyed);
}

FSimWorld::~FSimWorld() = default;

const FDamageTableDefinition* FSimWorld::Damage() const
{
	return Content.Find<FDamageTableDefinition>(FDamageTableDefinition::DefaultId);
}

const FScaleProfileDefinition& FSimWorld::Scale() const
{
	static const FScaleProfileDefinition Defaults;
	const FScaleProfileDefinition* Found = Content.Find<FScaleProfileDefinition>(ScaleProfileId);
	return Found ? *Found : Defaults;
}

// --- Units ---

FSimUnit* FSimWorld::SpawnUnit(const FShipDefinition& Definition, FName FactionId, const FVector& Position, const FQuat& Rotation)
{
	FSimUnit* Unit = Storage.Add_GetRef(MakeUnique<FSimUnit>(*this)).Get();
	Unit->Initialize(Entities.Allocate(), Definition, FactionId, Position, Rotation);
	if (Unit->Hangar && ManualLaunchFactions.Contains(FactionId)) Unit->Hangar->bAutoLaunch = false;
	Active.Add(Unit);
	ById.Add(Unit->Id, Unit);

	FUnitSpawnedEvent Event;
	Event.EntityId = Unit->Id;
	Event.DefinitionId = Definition.Id;
	Event.FactionId = FactionId;
	Event.Position = Unit->Position;
	Event.Rotation = Unit->Rotation;
	Event.Tick = Clock.CurrentTick;
	Events.OnUnitSpawned.Broadcast(Event);
	return Unit;
}

FSimUnit* FSimWorld::SpawnUnit(FName DefinitionId, FName FactionId, const FVector& Position, const FQuat& Rotation)
{
	const FShipDefinition* Definition = Content.Find<FShipDefinition>(DefinitionId);
	if (Definition == nullptr)
	{
		UE_LOG(LogSUISim, Error, TEXT("Ship definition '%s' not found."), *DefinitionId.ToString());
		return nullptr;
	}
	return SpawnUnit(*Definition, FactionId, Position, Rotation);
}

void FSimWorld::DespawnUnit(FSimUnit& Unit)
{
	if (Unit.bDespawned) return;
	Groups.Remove(&Unit);
	Unit.SetOrderedTarget(nullptr);
	Unit.bIsPlayerControlled = false;
	Unit.Squadron = nullptr;
	if (Unit.Hangar) Unit.Hangar->bAutoLaunch = false;
	Unit.bAlive = false;
	Unit.bDespawned = true;
	Unit.bHitVolumeEnabled = false;
	Active.Remove(&Unit); // keeps spawn order
	ById.Remove(Unit.Id);
	Events.OnUnitDespawned.Broadcast({ Unit.Id, Clock.CurrentTick });
}

FSimUnit* FSimWorld::FindUnit(FSimEntityId Id) const
{
	FSimUnit* const* Found = ById.Find(Id);
	return Found ? *Found : nullptr;
}

void FSimWorld::ResetForScenario(bool bFlat)
{
	// Despawn every unit so presentation removes its actor, then drop everything that refers to units before the units.
	for (FSimUnit* Unit : TArray<FSimUnit*>(Active))
	{
		Unit->bIsPlayerControlled = false;
		DespawnUnit(*Unit);
	}
	PendingDespawns.Reset();
	ActiveSquadrons.Reset();
	SquadronStorage.Reset();
	AiCommanders.Reset();
	for (const FGroundSite& Site : GroundSites) { if (FSimUnit* Other = FindUnit(Site.AnchorId)) DespawnUnit(*Other); } // anchors aren't in Active
	Interiors.Reset();
	GroundSites.Reset();
	PlanetaryShields.Reset();
	LandingRuns.Reset();
	Projectiles.Reset();
	Active.Reset();
	ById.Reset();
	Storage.Reset();
	Grid.Reset();
	Collision.Reset();
	Groups.Reset();
	Commands.ClearPending(); // keeps the subscribers
	Reinforcements.Reset();
	Match.Reset();

	if (bFlat)
	{
		BattleSpace.Reset();
		SpaceFrame.Reset();
	}
}

void FSimWorld::HandleUnitDestroyed(const FUnitDestroyedEvent& Event)
{
	FSimUnit* Unit = FindUnit(Event.EntityId);
	if (Unit == nullptr) return;
	Match.HandleUnitDestroyed(Event.EntityId, Event.KillerId);
	// Shots pass through the wreck while it drifts. It's removed after the death delay.
	Unit->bHitVolumeEnabled = false;
	Unit->Navigator.Stop();
	Unit->SetOrderedTarget(nullptr);
	const uint32 DelayTicks = static_cast<uint32>(FMath::CeilToInt(Rules().DeathDespawnDelaySeconds * FSimClock::TickRate));
	PendingDespawns.Add({ Unit, Unit->Id, Event.Tick + DelayTicks });

	// Craft parked or landing in this ship's hangar go down with it. A craft already launching is clear and survives.
	for (FSimUnit* Docked : Active)
	{
		if (Docked != nullptr && Docked->IsAlive() && Docked->DockShipId == Event.EntityId
			&& Docked->DockPhase != FSimUnit::EDock::None && Docked->DockPhase != FSimUnit::EDock::Launching)
		{
			Docked->Kill(Event.KillerId);
		}
	}
}

void FSimWorld::StepLifecycle()
{
	for (int32 i = PendingDespawns.Num() - 1; i >= 0; --i)
	{
		const FPendingDespawn& P = PendingDespawns[i];
		if (P.Unit->bDespawned || P.Unit->IsAlive())
		{
			PendingDespawns.RemoveAt(i);
			continue;
		}
		if (Clock.CurrentTick >= P.DueTick)
		{
			FSimUnit* Unit = P.Unit;
			PendingDespawns.RemoveAt(i);
			DespawnUnit(*Unit);
		}
	}
}

// --- Squadrons ---

FSimSquadron* FSimWorld::CreateSquadron(const FSquadronDefinition& Definition, FName FactionId, const FVector& Position, const FVector& Direction, FSimHangar* Hangar,
	const TArray<FVector>* SlotPositions, const FQuat& SlotRotation)
{
	if (Definition.Craft == nullptr) return nullptr;
	FSimSquadron* Squadron = SquadronStorage.Add_GetRef(MakeUnique<FSimSquadron>(*this, Entities.Allocate(), Definition, FactionId, Hangar, Direction)).Get();
	const bool bSlots = SlotPositions != nullptr && SlotPositions->Num() >= Definition.SquadronSize;
	const FQuat Rotation = bSlots ? SlotRotation
		: SphereMath::SafeLookRotation(Direction.SizeSquared() > 1e-4 ? Direction : FVector::ForwardVector, SpaceFrame.LocalUp(Position));
	for (int32 i = 0; i < Definition.SquadronSize; ++i)
	{
		const FVector Offset = Definition.Formation ? Definition.Formation->GetOffset(i) : FVector(-i * 15.0, i * 15.0, 0.0);
		const FVector At = bSlots ? (*SlotPositions)[i] : Position + Rotation.RotateVector(Offset);
		if (FSimUnit* Craft = SpawnUnit(*Definition.Craft, FactionId, At, Rotation)) Squadron->AddMember(*Craft);
	}
	if (!Squadron->IsWipedOut()) ActiveSquadrons.Add(Squadron);
	return Squadron;
}

FSimSquadron* FSimWorld::FormSquadron(const FSquadronDefinition& Definition, FName FactionId, const FVector& Direction, FSimHangar* Hangar, const TArray<FSimUnit*>& Craft)
{
	FSimSquadron* Squadron = SquadronStorage.Add_GetRef(MakeUnique<FSimSquadron>(*this, Entities.Allocate(), Definition, FactionId, Hangar, Direction)).Get();
	for (FSimUnit* Unit : Craft)
	{
		if (Unit != nullptr && Unit->IsAlive()) Squadron->AddMember(*Unit);
	}
	if (!Squadron->IsWipedOut()) ActiveSquadrons.Add(Squadron);
	return Squadron;
}

int32 FSimWorld::SquadronDecisionInterval(const FSimSquadron& Squadron) const
{
	const FCombatRulesDefinition& CombatRules = Rules();
	int32 Interval = CombatRules.GetSquadronDecisionIntervalTicks();
	const float Engage = Scale().ToWorldDistance(Squadron.Definition.EngageRangeMeters);
	if (Squadron.GetLastNearestEnemyDistance() > Engage * CombatRules.SquadronLodDistanceFactor) Interval *= CombatRules.GetSquadronLodIntervalMultiplier();
	return Interval;
}

FSimUnit* FSimWorld::FindSquadronTarget(FName FactionId, const FVector& SquadronPosition, const FVector& Anchor, double Range, bool bPreferCapitalShips, float& OutNearestEnemyDistance) const
{
	OutNearestEnemyDistance = TNumericLimits<float>::Max();
	FSimUnit* Best = nullptr;
	double BestScore = -TNumericLimits<double>::Max();
	const double RangeSquared = Range * Range;
	for (FSimUnit* Unit : Active)
	{
		if (!Unit->IsTargetable() || Unit->Definition == nullptr || Unit->FactionId == FactionId) continue;
		const double DistanceToSquadron = FVector::Distance(SquadronPosition, Unit->Position);
		if (DistanceToSquadron < OutNearestEnemyDistance) OutNearestEnemyDistance = static_cast<float>(DistanceToSquadron);
		if (FVector::DistSquared(Unit->Position, Anchor) > RangeSquared && DistanceToSquadron > Range) continue;
		if (SpaceFrame.HasBodies() && SpaceFrame.IsOccluded(SquadronPosition, Unit->Position)) continue; // behind a body
		if (IsUnderEnemyShield(FactionId, Unit->Position)) continue; // can't fly in or shoot in
		// Ships in space come first, then whatever stands on the ground: landed craft and buildings. Within each, the
		// role's preferred class, then the nearest.
		const bool bOnGround = Unit->IsStructure() || Unit->IsGroundDock();
		const bool bSmall = SuiSim::IsSmallCraft(Unit->Definition->ShipClass);
		const bool bPreferred = bPreferCapitalShips ? !bSmall : bSmall;
		const double Score = (bOnGround ? 0.0 : 1000000.0) + (bPreferred ? 100000.0 : 0.0) - DistanceToSquadron;
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = Unit;
		}
	}
	return Best;
}

bool FSimWorld::FindGroundTroopTarget(FName FactionId, const FVector& SquadronPosition, const FVector& Anchor, double Range, FSimEntityId& OutSiteId, FSimEntityId& OutTroopId) const
{
	double Best = TNumericLimits<double>::Max();
	for (const FGroundSite& Site : GroundSites)
	{
		const FSimUnit* AnchorUnit = FindUnit(Site.AnchorId);
		const FInteriorWorld* Ground = GetInterior(Site.AnchorId);
		if (AnchorUnit == nullptr || Ground == nullptr) continue;
		for (const TUniquePtr<FInteriorUnit>& Person : Ground->GetUnits())
		{
			if (!Person->bAlive || Person->FactionId == FactionId || Person->FactionId.IsNone()) continue;
			const FVector Where = AnchorUnit->TransformPoint(Person->Position);
			const double Distance = FVector::Distance(SquadronPosition, Where);
			if (FVector::DistSquared(Where, Anchor) > Range * Range && Distance > Range) continue;
			if (IsUnderEnemyShield(FactionId, Where)) continue;
			if (SpaceFrame.HasBodies() && SpaceFrame.IsOccluded(SquadronPosition, Where + SpaceFrame.LocalUp(Where) * 5.0)) continue; // over the horizon
			if (Distance < Best)
			{
				Best = Distance;
				OutSiteId = Site.AnchorId;
				OutTroopId = Person->Id;
			}
		}
	}
	return Best < TNumericLimits<double>::Max();
}

bool FSimWorld::GroundTroopPosition(FSimEntityId SiteId, FSimEntityId TroopId, FVector& OutWorld) const
{
	const FSimUnit* AnchorUnit = FindUnit(SiteId);
	const FInteriorWorld* Ground = IsGroundSite(SiteId) ? GetInterior(SiteId) : nullptr;
	const FInteriorUnit* Person = Ground ? Ground->FindAvatar(TroopId) : nullptr;
	if (AnchorUnit == nullptr || Person == nullptr || !Person->bAlive) return false;
	OutWorld = AnchorUnit->TransformPoint(Person->Position);
	return true;
}

void FSimWorld::DamageGroundAt(const FVector& WorldPoint, float Damage, FName ShooterFaction)
{
	const FSimEntityId SiteId = FindGroundSite(WorldPoint);
	const FSimUnit* AnchorUnit = FindUnit(SiteId);
	FInteriorWorld* Ground = SiteId.IsValid() ? GetInterior(SiteId) : nullptr;
	if (AnchorUnit == nullptr || Ground == nullptr) return;
	Ground->DamageTroopsNear(AnchorUnit->InverseTransformPoint(WorldPoint), Rules().GroundShotSplashMeters, Damage, ShooterFaction);
}

void FSimWorld::StepSquadrons(float DeltaTime)
{
	// Hangars first, since they may launch new squadrons this tick.
	for (int32 i = 0; i < Active.Num(); ++i)
	{
		if (FSimHangar* Hangar = Active[i]->Hangar.Get()) Hangar->SimStep(DeltaTime);
	}
	for (int32 i = ActiveSquadrons.Num() - 1; i >= 0; --i)
	{
		if (i >= ActiveSquadrons.Num()) continue;
		FSimSquadron* Squadron = ActiveSquadrons[i];
		Squadron->SimStep(DeltaTime);
		if (Squadron->IsWipedOut()) ActiveSquadrons.RemoveAt(i); // destroyed or all docked
	}
}

// --- AI ---

FFleetAiCommander* FSimWorld::AddAiCommander(FName FactionId, const FAiProfileDefinition& Profile, uint32 Seed)
{
	if (FactionId.IsNone()) return nullptr;
	return AiCommanders.Add_GetRef(MakeUnique<FFleetAiCommander>(*this, FactionId, Match.OpponentOf(FactionId), Profile, Seed ^ StableHash(FactionId.ToString()))).Get();
}

FFleetAiCommander* FSimWorld::GetAiCommander(FName FactionId) const
{
	for (const TUniquePtr<FFleetAiCommander>& Commander : AiCommanders)
	{
		if (Commander->FactionId == FactionId) return Commander.Get();
	}
	return nullptr;
}

// --- Tick ---

namespace
{
	// Adds the time spent in its scope to a profiling counter.
	struct FPhaseTimer
	{
		double& Out;
		uint64 C0;
		explicit FPhaseTimer(double& InOut) : Out(InOut), C0(FPlatformTime::Cycles64()) {}
		~FPhaseTimer() { Out += FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - C0); }
	};
}

const TCHAR* FSimWorld::PhaseName(int32 Phase)
{
	static const TCHAR* Names[PhaseCount] = { TEXT("ai"), TEXT("squadrons"), TEXT("grid"), TEXT("pursuit"), TEXT("nav"), TEXT("avoid"),
		TEXT("motor"), TEXT("turrets"), TEXT("docking"), TEXT("contacts"), TEXT("projectiles"), TEXT("rest") };
	return (Phase >= 0 && Phase < PhaseCount) ? Names[Phase] : TEXT("?");
}

void FSimWorld::Step()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Tick);
	const double StartSeconds = FPlatformTime::Seconds(); // profiling only
	const float DeltaTime = FSimClock::DeltaTime;
	for (double& P : PhaseMilliseconds) P = 0.0;

	WellShips.Reset();
	for (FSimUnit* Unit : Active)
	{
		Unit->PreviousPosition = Unit->Position;
		Unit->PreviousRotation = Unit->Rotation;
		if (Unit->IsAlive() && Unit->Definition && Unit->Definition->GravityWellRadius > 0.f && Unit->ArrivalPhase != EArrivalPhase::InHyperspace)
		{
			WellShips.Add(Unit);
		}
	}

	Clock.AdvanceTick();

	// Move orbiting bodies and everything in their gravity wells with them, then keep the battle bounds centred on the
	// first planet, which may itself be a moving moon.
	{
		const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
		TArray<FVector> BodyMoves;
		BodyMoves.SetNumUninitialized(Bodies.Num());
		for (int32 i = 0; i < Bodies.Num(); ++i) BodyMoves[i] = Bodies[i].Position;
		SpaceFrame.StepBodies(DeltaTime);
		for (int32 i = 0; i < Bodies.Num(); ++i) BodyMoves[i] = Bodies[i].Position - BodyMoves[i];
		CarryWithBodies(BodyMoves);
	}
	if (SpaceFrame.HasFrameBody()) BattleSpace.PlanetCenter = SpaceFrame.PrimaryCenter();

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_CommandsAndAi);
		FPhaseTimer PT(PhaseMilliseconds[PhaseAi]);
		// This tick's commands.
		Commands.ProcessTick(Clock.CurrentTick);
		// AI commanders decide. Their commands run next tick like a player's.
		if (Match.IsRunning())
		{
			for (const TUniquePtr<FFleetAiCommander>& Commander : AiCommanders) Commander->SimStep(DeltaTime);
		}
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Squadrons);
		FPhaseTimer PT(PhaseMilliseconds[PhaseSquadrons]);
		// Transports parked on the decks first, they take the back of a small bay, then hangars launch and squadrons decide
		// and steer before the motors run.
		StepHangarDecks(DeltaTime);
		StepSquadrons(DeltaTime);
		Groups.SimStep();
		// Reinforcements arrive from hyperspace.
		Reinforcements.SimStep(DeltaTime);
		// Boarding craft head for their target's hangar, sets their destination before navigation.
		StepBoardingRuns(DeltaTime);
		// Transports flying down to the ground.
		StepLandingRuns(DeltaTime);
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Grid);
		FPhaseTimer PT(PhaseMilliseconds[PhaseGrid]);
		Grid.Rebuild(Active, Rules().GetSpatialGridCellMeters(), Clock.CurrentTick);
	}

	// Planetary shields from the generators alive this tick.
	RefreshPlanetaryShields();

	// Every unit: status, autopilot, avoidance, motor, turrets.
	for (int32 i = 0; i < Active.Num(); ++i)
	{
		FSimUnit* Unit = Active[i];
		if (!Unit->IsAlive()) continue;
		Unit->SimTick(DeltaTime);
		if (Unit->ArrivalPhase == EArrivalPhase::InHyperspace) continue; // the reinforcement system flies it in
		// A ground structure never moves. Only its guns work.
		if (Unit->IsStructure())
		{
			for (const TUniquePtr<FSimTurret>& Turret : Unit->Turrets) Turret->SimStep(DeltaTime);
			continue;
		}
		// Ion-disabled: no autopilot or steering, it coasts to a stop with its guns off, then picks its orders back up.
		if (Unit->IsIonDisabled())
		{
			Unit->Motor.SetIntent(FControlIntent::Zero());
			Unit->Motor.SimStep(DeltaTime);
			continue;
		}
		// A ship with an attack order follows its target and closes again whenever it drifts out of range or behind a body.
		// In range with a clear shot it holds and fires. Player-flown ships and squadron craft are left out.
		if (!Unit->bIsPlayerControlled && Unit->Squadron == nullptr)
		{
			FPhaseTimer PT(PhaseMilliseconds[PhasePursuit]);
			if (const FSimUnit* Target = Unit->GetOrderedTarget())
			{
				// Closing to fight isn't a planned route: the ship heads for its stand-off point and avoidance takes it around
				// hulls. Routing attack pursuit every tick sent capitals on detours that jammed big battles.
				Unit->Navigator.ClearPlan();
				Unit->Navigator.SetDestination(ComputeAttackPosition(*Unit, *Target), false);
				// On arrival turn to bring the most guns to bear. Broadside ships are turned by their orbit instead.
				if (!OrbitsToBroadside(*Unit)) Unit->Navigator.SetArrival(ComputeBearingRotation(*Unit, *Target));
			}
			else
			{
				// A move order: keep its route valid as hulls drift across it.
				RevalidatePlan(*Unit);
			}
		}
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Navigation);
			FPhaseTimer PT(PhaseMilliseconds[PhaseNav]);
			Unit->Navigator.SimStep(DeltaTime);
		}
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Avoidance);
			FPhaseTimer PT(PhaseMilliseconds[PhaseAvoid]);
			Collision.ApplyAvoidance(*Unit);
		}
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Motors);
			FPhaseTimer PT(PhaseMilliseconds[PhaseMotor]);
			Unit->Motor.SimStep(DeltaTime);
		}
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Turrets);
			FPhaseTimer PT(PhaseMilliseconds[PhaseTurret]);
			for (const TUniquePtr<FSimTurret>& Turret : Unit->Turrets) Turret->SimStep(DeltaTime);
		}
	}

	// Docked and landing craft follow their carrier after it has moved.
	{
		FPhaseTimer PT(PhaseMilliseconds[PhaseDocking]);
		StepDocking(DeltaTime);
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Contacts);
		FPhaseTimer PT(PhaseMilliseconds[PhaseContacts]);
		// Push apart hulls that still overlap.
		Collision.ResolveContacts(Active);
		// Keep enemy ships out from under planetary shields.
		KeepHostilesOutOfShields();
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SUI_Sim_Projectiles);
		FPhaseTimer PT(PhaseMilliseconds[PhaseProjectiles]);
		// Shots fly and hit.
		Projectiles.SimStepAll(DeltaTime);
	}

	// Remove wrecks whose death delay is over.
	FPhaseTimer RestTimer(PhaseMilliseconds[PhaseRest]);
	StepLifecycle();
	// Interiors and ground sites.
	StepInteriors(DeltaTime);
	// Has a side won?
	Match.SimStep(DeltaTime);

	Clock.LastStepMilliseconds = static_cast<float>((FPlatformTime::Seconds() - StartSeconds) * 1000.0);
	Clock.AverageStepMilliseconds = FMath::Lerp(Clock.AverageStepMilliseconds, Clock.LastStepMilliseconds, 0.05f);
}

void FSimWorld::CarryWithBodies(const TArray<FVector>& BodyMoves)
{
	bool bAnyMoved = false;
	for (const FVector& Move : BodyMoves) bAnyMoved |= !Move.IsZero();
	if (!bAnyMoved) return;

	// A point inside a body's gravity well moves with the body, so fleets keep station round a planet as it orbits.
	auto Carry = [this, &BodyMoves](FVector& Point)
	{
		const int32 Body = GravityWellBodyAt(Point);
		if (Body != INDEX_NONE) Point += BodyMoves[Body];
	};
	for (FSimUnit* Unit : Active)
	{
		if (Unit->DockShipId.IsValid() && Unit->DockPhase != FSimUnit::EDock::None) continue; // rides its carrier
		if (Unit->IsGroundDock())
		{
			Carry(Unit->DockSeatLocal); // a seat on the ground is in world space
			Carry(Unit->DockStartPosition);
		}
		Carry(Unit->Position);
		Unit->Navigator.CarryPoints(Carry);
	}
	for (const FGroundSite& Site : GroundSites)
	{
		if (FSimUnit* Anchor = FindUnit(Site.AnchorId)) Carry(Anchor->Position);
	}
	for (FLandingRun& Run : LandingRuns) Carry(Run.GroundPoint);
	for (const TUniquePtr<FFleetGroupSystem::FGroup>& Group : Groups.GetGroups()) Carry(Group->Destination);
	for (FSimSquadron* Squadron : ActiveSquadrons) Squadron->CarryPoints(Carry);
	Projectiles.CarryPoints(Carry);
	Reinforcements.CarryPoints(Carry);
}

// --- Commands ---

bool FSimWorld::RouteToSquadron(const FSimCommand& Command, FSimUnit& Issuer)
{
	// Orders aimed at a squadron craft go to its whole squadron.
	FSimSquadron* Squadron = Issuer.Squadron;
	if (Squadron == nullptr) return false;
	if (const FMoveCommand* Mc = Command.As<FMoveCommand>())
	{
		Squadron->OrderPatrol(Mc->TargetPosition, true);
		return true;
	}
	if (const FAttackCommand* Ac = Command.As<FAttackCommand>())
	{
		if (FSimUnit* Target = FindUnit(Ac->TargetEntityId)) Squadron->OrderAttack(Target);
		return true;
	}
	if (Command.As<FStopCommand>())
	{
		// X: the squadron flies home and docks. Without a carrier or a working hangar it holds where it is.
		const FSimUnit* Craft = Squadron->Carrier();
		if (Craft && Craft->IsAlive() && Craft->IsHangarFunctional()) Squadron->OrderReturnToHangar();
		else Squadron->OrderEscort();
		return true;
	}
	return false; // stance, abilities and so on apply to the craft itself
}

void FSimWorld::HandleCommand(const FSimCommandRef& Command)
{
	FSimUnit* Issuer = FindUnit(Command->IssuerId);

	// Interior and boarding commands go to a ship's interior, not a fleet unit.
	if (const FInteriorEnterCommand* Ie = Command->As<FInteriorEnterCommand>()) { EnterInterior(Ie->ShipId, Ie->BesideCraftId); return; }
	if (const FInteriorExitCommand* Ix = Command->As<FInteriorExitCommand>()) { ExitInterior(Ix->ShipId); return; }
	if (const FInteriorMoveCommand* Im = Command->As<FInteriorMoveCommand>())
	{
		if (FInteriorWorld* World = GetInterior(Im->ShipId)) World->SetPlayerIntent(Im->Forward, Im->Right, Im->bRun, Im->YawDegrees, Im->bFire, Im->bSabotage);
		return;
	}
	if (const FInteriorPossessCommand* Ip = Command->As<FInteriorPossessCommand>())
	{
		if (FInteriorWorld* World = GetInterior(Ip->ShipId))
		{
			if (FInteriorUnit* Current = World->GetPlayerAvatar()) World->SetUnitPlayerControlled(Current->Id, false);
			World->SetUnitPlayerControlled(Ip->TroopId, true);
		}
		return;
	}
	if (const FGroundDisembarkCommand* Gd = Command->As<FGroundDisembarkCommand>())
	{
		if (Issuer) DisembarkOnSurface(*Issuer, Gd->Faction, Gd->PartySize, Gd->bPossessFirst);
		return;
	}
	if (const FGroundEmbarkCommand* Ge = Command->As<FGroundEmbarkCommand>())
	{
		if (Issuer) EmbarkFromSurface(Ge->SiteId, Ge->TroopId, *Issuer);
		return;
	}
	if (const FGroundSquadOrderCommand* So = Command->As<FGroundSquadOrderCommand>())
	{
		if (FInteriorWorld* Ground = GetInterior(So->IssuerId); Ground && IsGroundSite(So->IssuerId))
		{
			const EInteriorBehaviour Order = So->Order == 1 ? EInteriorBehaviour::Assault : So->Order == 2 ? EInteriorBehaviour::Follow : EInteriorBehaviour::Guard;
			Ground->OrderFaction(So->Faction, Order);
		}
		return;
	}
	if (const FBoardCommand* Bc = Command->As<FBoardCommand>())
	{
		if (BoardShip(Bc->TargetShipId, Bc->AttackerFaction, Bc->PartySize, Bc->bPossessFirstBoarder) && !Bc->bKeepCraft)
		{
			if (FSimUnit* Craft = FindUnit(Bc->IssuerId)) DespawnUnit(*Craft); // the boarding craft docked and is spent
		}
		return;
	}

	// Possession and flight input are never passed on to a squadron.
	if (const FPossessCommand* Pc = Command->As<FPossessCommand>())
	{
		if (FSimUnit* Target = FindUnit(Pc->TargetId); Target && !Target->SetPlayerControlled(true))
		{
			UE_LOG(LogSUISim, Log, TEXT("%s cannot be possessed."), *Target->Definition->GetDisplayName());
		}
		return;
	}
	if (Command->As<FReleaseCommand>())
	{
		if (Issuer) Issuer->SetPlayerControlled(false);
		return;
	}
	if (const FFlightInputCommand* Fi = Command->As<FFlightInputCommand>())
	{
		if (Issuer && Issuer->bIsPlayerControlled)
		{
			// Pilot convention, +pitch nose up, to motor convention.
			FControlIntent Intent;
			Intent.Throttle = Fi->Throttle;
			Intent.Pitch = -Fi->Pitch;
			Intent.Yaw = Fi->Yaw;
			Intent.Roll = -Fi->Roll;
			Intent.bBoost = Fi->bBoost;
			Issuer->ApplyPlayerInput(Intent, Fi->bPrimaryFire, Fi->bSecondaryFire, FindUnit(Fi->LockedTargetId), Fi->bHasAimPoint ? &Fi->AimPoint : nullptr);
		}
		return;
	}
	if (const FWingmanStanceCommand* Ws = Command->As<FWingmanStanceCommand>())
	{
		if (Issuer && Issuer->Squadron) Issuer->Squadron->SetWingmanStance(Ws->Stance);
		return;
	}
	if (const FFormationMoveCommand* Fm = Command->As<FFormationMoveCommand>())
	{
		// Ships ordered together move as one group in formation.
		TArray<FSimUnit*> Units;
		for (const FSimEntityId& MemberId : Fm->Members)
		{
			if (FSimUnit* Member = FindUnit(MemberId))
			{
				Member->SetOrderedTarget(nullptr); // a move order cancels an attack
				Reinforcements.CancelJumpOut(MemberId);
				Units.Add(Member);
			}
		}
		Groups.Issue(Units, Fm->Destination, Fm->bQueued, Content.Find<FFormationDefinition>(Fm->FormationId));
		return;
	}
	if (const FReinforceCommand* Rc = Command->As<FReinforceCommand>())
	{
		if (Reinforcements.IsConfigured())
		{
			// In a battle the roster, population cap and jump points apply, and ships arrive from hyperspace.
			const EReinforceResult Result = Reinforcements.Reinforce(Rc->FactionId, Rc->ShipDefinitionId, Rc->SpawnPosition, Rc->SpawnRotation);
			if (Result != EReinforceResult::Accepted)
			{
				UE_LOG(LogSUISim, Verbose, TEXT("Reinforcement '%s' for %s refused (%d)."), *Rc->ShipDefinitionId.ToString(), *Rc->FactionId.ToString(), static_cast<int32>(Result));
			}
		}
		else
		{
			SpawnUnit(Rc->ShipDefinitionId, Rc->FactionId, Rc->SpawnPosition, Rc->SpawnRotation);
		}
		return;
	}

	if (Issuer == nullptr) return;
	if (RouteToSquadron(*Command, *Issuer)) return;

	// A new order replaces leaving through a jump point.
	if (!Issuer->bIsPlayerControlled && (Command->As<FMoveCommand>() || Command->As<FAttackCommand>() || Command->As<FStopCommand>()))
	{
		Reinforcements.CancelJumpOut(Issuer->Id);
	}

	if (const FAutoLaunchCommand* Al = Command->As<FAutoLaunchCommand>())
	{
		if (Issuer->Hangar) Issuer->Hangar->bAutoLaunch = Al->bEnabled;
	}
	else if (const FLaunchCommand* Lc = Command->As<FLaunchCommand>())
	{
		if (Issuer->Hangar && Issuer->Hangar->Launch(Content.Find<FSquadronDefinition>(Lc->SquadronDefinitionId)) == nullptr)
		{
			UE_LOG(LogSUISim, Verbose, TEXT("%s cannot launch now."), *Issuer->Definition->GetDisplayName());
		}
	}
	else if (const FMoveCommand* Mc = Command->As<FMoveCommand>())
	{
		// A ship the player is flying takes no orders until it is released.
		if (!Issuer->bIsPlayerControlled)
		{
			Groups.Remove(Issuer); // its own order takes it out of a group
			Issuer->SetOrderedTarget(nullptr); // a move order cancels an attack
			// A single move is routed around hulls and planets and kept valid as they move. A queued multi-point order is the
			// player's own path and is flown as given.
			if (Mc->bQueued) Issuer->Navigator.SetDestination(Mc->TargetPosition, true);
			else PlanAndSetDestination(*Issuer, Mc->TargetPosition);
		}
	}
	else if (const FAttackCommand* Ac = Command->As<FAttackCommand>())
	{
		FSimUnit* Target = FindUnit(Ac->TargetEntityId);
		if (Target && !Issuer->bIsPlayerControlled)
		{
			Groups.Remove(Issuer);
			Issuer->SetOrderedTarget(Target, Ac->TargetHardpointSlotId);
			Issuer->Navigator.SetDestination(ComputeStandOffPoint(*Issuer, *Target), Ac->bQueued);
		}
	}
	else if (Command->As<FStopCommand>())
	{
		if (!Issuer->bIsPlayerControlled)
		{
			Groups.Remove(Issuer);
			Issuer->Navigator.Stop();
			Issuer->SetOrderedTarget(nullptr);
		}
	}
	else if (Command->As<FJumpOutCommand>())
	{
		if (!Issuer->bIsPlayerControlled) Reinforcements.OrderJumpOut(*Issuer);
	}
	else if (const FFireStanceCommand* Fc = Command->As<FFireStanceCommand>())
	{
		Issuer->SetFireStance(Fc->Stance);
	}
	else if (const FAbilityCommand* Abc = Command->As<FAbilityCommand>())
	{
		const EAbilityActivationResult Result = Issuer->TryActivateAbility(Abc->AbilityId, FindUnit(Abc->TargetEntityId));
		if (Result != EAbilityActivationResult::Activated)
		{
			UE_LOG(LogSUISim, Verbose, TEXT("%s could not use '%s' (%d)."), *Issuer->Definition->GetDisplayName(), *Abc->AbilityId.ToString(), static_cast<int32>(Result));
		}
	}
}

// --- Hooks ---

void FSimWorld::OnUnitPossessionChanged(FSimUnit& Unit, bool bPossessed)
{
	if (bPossessed)
	{
		Groups.Remove(&Unit);
		if (Unit.Squadron) Unit.Squadron->SetPossessed(Unit);
	}
	else if (Unit.Squadron)
	{
		Unit.Squadron->ReleasePossessed(Unit);
	}
}

void FSimWorld::OnUnitOrderedTargetChanged(FSimUnit& Unit)
{
	for (const TUniquePtr<FSimTurret>& Turret : Unit.Turrets)
	{
		Turret->SetTarget(Unit.GetOrderedTarget(), Unit.GetOrderedHardpoint());
	}
}

void FSimWorld::FireAbilitySalvo(FSimUnit& Caster, const FAbilityDefinition& Ability, FSimUnit& Target, float DamageMultiplier)
{
	const FProjectileDefinition& Proj = *Ability.ProjectileDefinition;
	const double Speed = Scale().ToWorldSpeed(Proj.Speed);
	const FVector Origin = Caster.Position;
	const FVector ShooterVelocity = Caster.GetVelocity();

	// Lead the target like a turret would.
	FVector Aim = Target.Position;
	const FVector RelativeVelocity = Target.GetVelocity() - ShooterVelocity;
	double T;
	if (FSimTurret::TrySolveIntercept(Aim - Origin, RelativeVelocity, Speed, T)) Aim += RelativeVelocity * T;

	const FVector BaseDirection = (Aim - Origin).GetSafeNormal();
	const double HullOffset = Caster.Definition ? Caster.Definition->LengthMeters * 0.5 : 0.0;
	const int32 Count = Ability.GetProjectileCount();
	for (int32 i = 0; i < Count; ++i)
	{
		FVector Direction = BaseDirection;
		if (Count > 1 && Ability.ProjectileSpreadDeg > 0.f)
		{
			// Spread the shots evenly around the aim direction.
			const double YawOffset = FMath::Lerp(-Ability.ProjectileSpreadDeg, Ability.ProjectileSpreadDeg, i / static_cast<float>(Count - 1)) * 0.5;
			Direction = SimMath::AngleAxis(YawOffset, Caster.Up()).RotateVector(BaseDirection);
		}
		const FVector Muzzle = Origin + Direction * (HullOffset + Rules().MuzzleOffsetMeters);
		Projectiles.Spawn(Proj, nullptr, Caster.Id, Muzzle, Direction * Speed + ShooterVelocity, &Target, NAME_None, DamageMultiplier);
	}
}

uint32 FSimWorld::StateHash() const
{
	uint32 H = 2166136261u;
	HashBytes(H, Clock.CurrentTick);
	for (const FSimUnit* Unit : Active)
	{
		HashBytes(H, Unit->Id.Value);
		HashBytes(H, Unit->Position);
		HashBytes(H, Unit->Rotation);
		HashBytes(H, Unit->CurrentHull);
		HashBytes(H, Unit->CurrentShields);
		HashBytes(H, Unit->IonDisabledSeconds);
		HashBytes(H, Unit->IonImmuneSeconds);
		// Velocity, spin and docking state change trajectories, so they're part of the hash.
		HashBytes(H, Unit->Motor.GetVelocity());
		HashBytes(H, Unit->Motor.GetAngularVelocity());
		HashBytes(H, Unit->Motor.GetSpin());
		HashBytes(H, Unit->Motor.IsTouchingGround());
		HashBytes(H, static_cast<uint8>(Unit->DockPhase));
		HashBytes(H, Unit->DockShipId.Value);
		HashBytes(H, Unit->DockLandProgress);
		// The planned route steers the ship too.
		const bool bHasPlan = Unit->Navigator.HasPlan();
		HashBytes(H, bHasPlan);
		if (bHasPlan) { HashBytes(H, Unit->Navigator.GetPlanGoal()); HashBytes(H, Unit->Navigator.GetPlanTick()); }
	}
	for (const FSimProjectile& Projectile : Projectiles.GetActive())
	{
		HashBytes(H, Projectile.Position);
	}
	// Interiors, sorted by ship id so map order doesn't matter.
	TArray<FSimEntityId> InteriorIds;
	Interiors.GetKeys(InteriorIds);
	InteriorIds.Sort([](const FSimEntityId& A, const FSimEntityId& B) { return A.Value < B.Value; });
	for (const FSimEntityId& Id : InteriorIds)
	{
		HashBytes(H, Interiors[Id]->StateHash());
	}
	return H;
}
