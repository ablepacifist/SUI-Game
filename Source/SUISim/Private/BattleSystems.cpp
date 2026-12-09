#include "BattleSystems.h"
#include "SimSquadron.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

// --- Reinforcements ---

int32* FReinforcementSystem::FSideState::FindStock(FName Id)
{
	for (TPair<FName, int32>& S : Stock)
	{
		if (S.Key == Id) return &S.Value;
	}
	return nullptr;
}

const int32* FReinforcementSystem::FSideState::FindStock(FName Id) const
{
	return const_cast<FSideState*>(this)->FindStock(Id);
}

void FReinforcementSystem::Reset()
{
	Sides.Reset();
	Arrivals.Reset();
	Vulnerable.Reset();
}

void FReinforcementSystem::Configure(const FBattleMapDefinition& Map)
{
	Reset();
	for (const FBattleSide& Side : Map.Sides)
	{
		if (Side.FactionId.IsNone()) continue;
		FSideState& State = Sides.AddDefaulted_GetRef();
		State.Side = &Side;
		if (Side.RosterDefinition)
		{
			for (const FFleetRosterEntry& Entry : Side.RosterDefinition->Entries)
			{
				if (!Entry.GetId().IsNone()) State.Stock.Emplace(Entry.GetId(), Entry.Count);
			}
		}
	}
}

const FReinforcementSystem::FSideState* FReinforcementSystem::FindSide(FName FactionId) const
{
	return Sides.FindByPredicate([FactionId](const FSideState& S) { return S.Side->FactionId == FactionId; });
}

const FBattleSide* FReinforcementSystem::GetSide(FName FactionId) const
{
	const FSideState* S = FindSide(FactionId);
	return S ? S->Side : nullptr;
}

int32 FReinforcementSystem::PopulationCap(FName FactionId) const
{
	const FBattleSide* Side = GetSide(FactionId);
	return Side ? Side->PopulationCap : 0;
}

int32 FReinforcementSystem::PopulationUsed(FName FactionId) const
{
	int32 Used = 0;
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->IsAlive() && Unit->PopulationCost > 0 && Unit->FactionId == FactionId) Used += Unit->PopulationCost;
	}
	for (const FSimSquadron* Squadron : World.GetSquadrons())
	{
		if (!Squadron->IsWipedOut() && Squadron->PopulationCost > 0 && Squadron->FactionId == FactionId) Used += Squadron->PopulationCost;
	}
	return Used;
}

FQuat FReinforcementSystem::StartingRotation(FName FactionId, const FStartingUnit& Start) const
{
	switch (Start.Orientation)
	{
	case EStartingOrientation::Explicit:
		return SphereMath::SafeLookRotation(Start.Forward, Start.Up.SizeSquared() > 1e-6 ? Start.Up : World.SpaceFrame.LocalUp(Start.Position));
	case EStartingOrientation::FaceEnemyTangent:
		return FacingEnemy(FactionId, Start.Position);
	default:
		return SimMath::AngleAxis(Start.Yaw, FVector::ZAxisVector); // flat maps: heading around world up
	}
}

FQuat FReinforcementSystem::FacingEnemy(FName FactionId, const FVector& Position) const
{
	const FVector Toward = World.SpaceFrame.TangentToward(Position, EnemyZoneCentre(FactionId, Position));
	return SphereMath::SafeLookRotation(Toward, World.SpaceFrame.LocalUp(Position));
}

FVector FReinforcementSystem::EnemyZoneCentre(FName FactionId, const FVector& Fallback) const
{
	for (const FSideState& S : Sides)
	{
		if (S.Side->FactionId == FactionId) continue;
		if (S.Side->DropZones.Num() > 0) return S.Side->DropZones[0].Center;
	}
	return Fallback;
}

int32 FReinforcementSystem::ReinforcementsCalled(FName FactionId) const
{
	const FSideState* S = FindSide(FactionId);
	return S ? S->Called : 0;
}

bool FReinforcementSystem::HasReinforcementsLeft(FName FactionId) const
{
	const FSideState* S = FindSide(FactionId);
	if (S == nullptr) return false;
	for (const TPair<FName, int32>& Entry : S->Stock)
	{
		if (Entry.Value != 0) return true;
	}
	return false;
}

int32 FReinforcementSystem::StockRemaining(FName FactionId, FName DefinitionId) const
{
	const FSideState* S = FindSide(FactionId);
	const int32* N = S ? S->FindStock(DefinitionId) : nullptr;
	return N ? *N : 0;
}

EReinforceResult FReinforcementSystem::CanReinforce(FName FactionId, FName DefinitionId, const FVector& Position, int32& OutPopulationCost) const
{
	OutPopulationCost = 0;
	if (!IsConfigured()) return EReinforceResult::NotConfigured;
	const FSideState* State = FindSide(FactionId);
	if (State == nullptr) return EReinforceResult::UnknownSide;

	const FFleetRosterEntry* Entry = State->Side->RosterDefinition ? State->Side->RosterDefinition->Find(DefinitionId) : nullptr;
	if (Entry == nullptr) return EReinforceResult::UnknownUnit;
	OutPopulationCost = Entry->ShipDefinition ? Entry->ShipDefinition->GetPopulationCost() : Entry->SquadronDefinition ? Entry->SquadronDefinition->GetPopulationCost() : 0;

	if (StockRemaining(FactionId, DefinitionId) == 0) return EReinforceResult::OutOfStock;
	if (PopulationUsed(FactionId) + OutPopulationCost > State->Side->PopulationCap) return EReinforceResult::PopulationCap;
	for (const FDropZone& Zone : State->Side->DropZones)
	{
		if (Zone.Contains(Position)) return EReinforceResult::Accepted;
	}
	return EReinforceResult::OutsideDropZone;
}

EReinforceResult FReinforcementSystem::Reinforce(FName FactionId, FName DefinitionId, const FVector& Position, FQuat Rotation)
{
	int32 Cost;
	const EReinforceResult Result = CanReinforce(FactionId, DefinitionId, Position, Cost);
	if (Result != EReinforceResult::Accepted) return Result;

	FSideState& State = *const_cast<FSideState*>(FindSide(FactionId));
	const FFleetRosterEntry& Entry = *State.Side->RosterDefinition->Find(DefinitionId);
	int32& Stock = *State.FindStock(DefinitionId);
	if (Stock > 0) --Stock;
	++State.Called;

	const FCombatRulesDefinition& Rules = World.Rules();
	FVector Forward = Rotation.GetForwardVector();
	FVector Offset = -Forward * Rules.HyperspaceArrivalDistance;

	// Never arrive through a planet: swing the start of the streak up in 15 degree steps until the line is clear.
	const FSpaceFrame& Frame = World.SpaceFrame;
	int32 Ignored;
	if (Frame.HasBodies() && Frame.SegmentHitsBody(Position + Offset, Position, 50.0, Ignored))
	{
		const FVector Up = Frame.LocalUp(Position);
		const FVector Back = -Forward;
		FVector Axis = FVector::CrossProduct(Back, Up);
		if (Axis.SizeSquared() < 1e-6) Axis = SphereMath::AnyPerpendicular(Up);
		Axis.Normalize();
		const double Total = SimMath::AngleDegrees(Back, Up);
		FVector Start = Back;
		for (int32 K = 1; K <= 12; ++K)
		{
			Start = SimMath::AngleAxis(FMath::Min(15.0 * K, Total), Axis).RotateVector(Back);
			if (!Frame.SegmentHitsBody(Position + Start * Rules.HyperspaceArrivalDistance, Position, 50.0, Ignored)) break;
		}
		Forward = -Start;
		Offset = Start * Rules.HyperspaceArrivalDistance;
		Rotation = SphereMath::SafeLookRotation(Forward, Rotation.GetUpVector());
	}

	if (Entry.ShipDefinition)
	{
		FSimUnit* Unit = World.SpawnUnit(*Entry.ShipDefinition, FactionId, Position + Offset, Rotation);
		if (Unit == nullptr) return EReinforceResult::UnknownUnit;
		Unit->PopulationCost = Cost;
		BeginArrival(*Unit, Position + Offset, Position);
	}
	else
	{
		FSimSquadron* Squadron = World.CreateSquadron(*Entry.SquadronDefinition, FactionId, Position + Offset, Forward, nullptr);
		if (Squadron == nullptr) return EReinforceResult::UnknownUnit;
		Squadron->PopulationCost = Cost;
		Squadron->OrderPatrol(Position);
		for (FSimUnit* Craft : Squadron->GetMembers())
		{
			const FVector From = Craft->Position;
			BeginArrival(*Craft, From, From - Offset);
		}
	}
	return EReinforceResult::Accepted;
}

FSimUnit* FReinforcementSystem::SpawnStarting(FName FactionId, const FStartingUnit& Start)
{
	const FQuat Rotation = StartingRotation(FactionId, Start);
	if (const FShipDefinition* Ship = World.Content.Find<FShipDefinition>(Start.DefinitionId))
	{
		FSimUnit* Unit = World.SpawnUnit(*Ship, FactionId, Start.Position, Rotation);
		if (Unit) Unit->PopulationCost = Ship->GetPopulationCost();
		return Unit;
	}
	if (const FSquadronDefinition* SquadronDefinition = World.Content.Find<FSquadronDefinition>(Start.DefinitionId))
	{
		if (FSimSquadron* Squadron = World.CreateSquadron(*SquadronDefinition, FactionId, Start.Position, Rotation.GetForwardVector(), nullptr))
		{
			Squadron->PopulationCost = SquadronDefinition->GetPopulationCost();
			Squadron->OrderPatrol(Start.Position);
			return Squadron->Leader();
		}
		return nullptr;
	}
	UE_LOG(LogTemp, Warning, TEXT("Unknown starting unit '%s'."), *Start.DefinitionId.ToString());
	return nullptr;
}

void FReinforcementSystem::BeginArrival(FSimUnit& Unit, const FVector& From, const FVector& To)
{
	Unit.Position = Unit.PreviousPosition = From;
	Unit.SetArrivalPhase(EArrivalPhase::InHyperspace);
	Arrivals.Add({ &Unit, Unit.Id, From, To, 0.f, World.Rules().GetHyperspaceArrivalSeconds() });
	World.Events.OnHyperspaceArrival.Broadcast({ Unit.Id, From, To, false, World.Clock.CurrentTick });
}

void FReinforcementSystem::SimStep(float DeltaTime)
{
	for (int32 i = Arrivals.Num() - 1; i >= 0; --i)
	{
		FArrival& A = Arrivals[i];
		if (!A.Unit->IsAlive() || A.Unit->Id != A.Id)
		{
			Arrivals.RemoveAt(i);
			continue;
		}
		A.Elapsed += DeltaTime;
		const float T = FMath::Clamp(A.Elapsed / A.Duration, 0.f, 1.f);
		const float Eased = 1.f - (1.f - T) * (1.f - T) * (1.f - T); // fast in, settling at the drop point
		A.Unit->Position = FMath::Lerp(A.From, A.To, static_cast<double>(Eased));
		if (T >= 1.f)
		{
			const FArrival Done = A;
			Arrivals.RemoveAt(i);
			Done.Unit->Position = Done.To;
			Done.Unit->SetArrivalPhase(EArrivalPhase::Vulnerable);
			Vulnerable.Add({ Done.Unit, Done.Id, World.Rules().ArrivalVulnerableSeconds });
			World.Events.OnHyperspaceArrival.Broadcast({ Done.Id, Done.From, Done.To, true, World.Clock.CurrentTick });
		}
	}
	for (int32 i = Vulnerable.Num() - 1; i >= 0; --i)
	{
		FVulnerable& V = Vulnerable[i];
		if (!V.Unit->IsAlive() || V.Unit->Id != V.Id)
		{
			Vulnerable.RemoveAt(i);
			continue;
		}
		V.Remaining -= DeltaTime;
		if (V.Remaining <= 0.f)
		{
			V.Unit->SetArrivalPhase(EArrivalPhase::None);
			Vulnerable.RemoveAt(i);
		}
	}
}

// --- Match ---

void FMatchSystem::Reset()
{
	State = EMatchState::NotStarted;
	Map = nullptr;
	Conditions = 0;
	Factions.Reset();
	Stats.Reset();
	Flagships.Reset();
	GroundHolders.Reset();
	Winner = Loser = NAME_None;
	Reason.Reset();
	ElapsedSeconds = 0.f;
	bCanEnd = true;
}

void FMatchSystem::Stage(const FBattleMapDefinition& InMap)
{
	Reset();
	Map = &InMap;
	Conditions = InMap.VictoryConditions;

	// A round map fights all around its planet. A flat map keeps its cylinder bounds and the planet is just an obstacle.
	const TArray<FCelestialBody>& Bodies = InMap.GetBodies();
	if (InMap.BoundsMode == EBattleBoundsMode::PlanetShell && Bodies.Num() > 0)
	{
		World.BattleSpace.ConfigureShell(Bodies[0].Position, Bodies[0].Radius, InMap.OrbitMinAltitude, InMap.OrbitMaxAltitude);
		World.SpaceFrame.Configure(Bodies);
		// Put moons on their orbits. Body 0 can itself be a moon orbiting a bigger planet.
		World.SpaceFrame.SetupOrbits([this](const FCelestialBody& Body) { return World.SurfaceGravityOf(Body); }, 1.0);
	}
	else
	{
		World.BattleSpace.Configure(InMap.PlanetPosition, InMap.PlanetRadius, InMap.MapRadius, InMap.MaxAltitude);
		for (int32 i = 1; i < Bodies.Num(); ++i) World.SpaceFrame.AddBody(Bodies[i]); // body 0 is the backdrop planet
	}
	World.Reinforcements.Configure(InMap);
	if (InMap.BoundsMode == EBattleBoundsMode::PlanetShell) World.SpawnSurfaceStructures();
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->Definition && Unit->Definition->ShipClass == EShipClass::Structure) GroundHolders.AddUnique(Unit->FactionId);
	}
}

void FMatchSystem::Begin(const FBattleMapDefinition& InMap, bool bStartingFleets)
{
	Stage(InMap);
	for (const FBattleSide& Side : InMap.Sides)
	{
		if (Side.FactionId.IsNone()) continue;
		Factions.Add(Side.FactionId);
		Stats.AddDefaulted();
		if (!bStartingFleets) continue;
		for (const FStartingUnit& Start : Side.StartingFleet)
		{
			FSimUnit* Unit = World.Reinforcements.SpawnStarting(Side.FactionId, Start);
			if (Start.bIsFlagship && Unit)
			{
				Unit->SetHullMultiplier(InMap.GetFlagshipHullMultiplier());
				Flagships.Add({ Side.FactionId, Unit, Unit->Id });
			}
		}
	}
	State = EMatchState::Running;
}

const FMatchSideStats* FMatchSystem::StatsFor(FName FactionId) const
{
	const int32 Index = Factions.IndexOfByKey(FactionId);
	return Index != INDEX_NONE ? &Stats[Index] : nullptr;
}

FMatchSideStats* FMatchSystem::MutableStats(FName FactionId)
{
	const int32 Index = Factions.IndexOfByKey(FactionId);
	return Index != INDEX_NONE ? &Stats[Index] : nullptr;
}

FSimUnit* FMatchSystem::FlagshipOf(FName FactionId) const
{
	const FFlagship* F = Flagships.FindByPredicate([FactionId](const FFlagship& X) { return X.Faction == FactionId; });
	// A captured flagship now belongs to someone else, so it no longer counts as this side's.
	return F && F->Unit->IsAlive() && F->Unit->Id == F->Id && F->Unit->FactionId == FactionId ? F->Unit : nullptr;
}

bool FMatchSystem::HasFlagship(FName FactionId) const
{
	return Flagships.ContainsByPredicate([FactionId](const FFlagship& X) { return X.Faction == FactionId; });
}

FName FMatchSystem::OpponentOf(FName FactionId) const
{
	for (const FName& F : Factions)
	{
		if (F != FactionId) return F;
	}
	return NAME_None;
}

void FMatchSystem::SimStep(float DeltaTime)
{
	if (State != EMatchState::Running) return;
	ElapsedSeconds += DeltaTime;
	for (int32 i = 0; i < Factions.Num(); ++i)
	{
		Stats[i].PeakPopulation = FMath::Max(Stats[i].PeakPopulation, World.Reinforcements.PopulationUsed(Factions[i]));
	}

	if (!bCanEnd) return;
	FName LosingSide;
	FString LossWhy;
	int32 Losers = 0;
	for (const FName& F : Factions)
	{
		const FString Why = LossReason(F);
		if (Why.IsEmpty()) continue;
		++Losers;
		LosingSide = F;
		LossWhy = Why;
	}
	if (Losers == 0) return;
	if (Losers > 1) End(NAME_None, NAME_None, TEXT("both fleets were destroyed"));
	else End(OpponentOf(LosingSide), LosingSide, LossWhy);
}

FString FMatchSystem::LossReason(FName FactionId) const
{
	if ((Conditions & EVictoryConditions::FlagshipDestroyed) != 0 && HasFlagship(FactionId) && FlagshipOf(FactionId) == nullptr)
	{
		const FFlagship* F = Flagships.FindByPredicate([FactionId](const FFlagship& X) { return X.Faction == FactionId; });
		return FString::Printf(TEXT("flagship lost (%s)"), F->Unit->Definition ? *F->Unit->Definition->GetDisplayName() : TEXT("flagship"));
	}
	if ((Conditions & EVictoryConditions::FleetDestroyed) != 0 && !AnyAlive(FactionId) && !World.Reinforcements.HasReinforcementsLeft(FactionId))
	{
		return TEXT("fleet destroyed, no reinforcements left");
	}
	return FString();
}

void FMatchSystem::End(FName InWinner, FName InLoser, const FString& InReason)
{
	if (State != EMatchState::Running || !bCanEnd) return;
	State = EMatchState::Ended;
	Winner = InWinner;
	Loser = InLoser;
	Reason = InReason;
	World.Events.OnMatchEnded.Broadcast({ InWinner, InLoser, InReason, World.Clock.CurrentTick });
}

void FMatchSystem::KeepPlaying()
{
	bCanEnd = false;
	if (State == EMatchState::Ended) State = EMatchState::Running;
}

bool FMatchSystem::AnyAlive(FName FactionId) const
{
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->IsAlive() && Unit->FactionId == FactionId) return true;
	}
	return false;
}

void FMatchSystem::HandleUnitDestroyed(FSimEntityId VictimId, FSimEntityId KillerId)
{
	if (State != EMatchState::Running) return;
	const FSimUnit* Victim = World.FindUnit(VictimId);
	if (Victim == nullptr) return;
	const bool bCapital = Victim->Definition && !SuiSim::IsSmallCraft(Victim->Definition->ShipClass);
	if (FMatchSideStats* Lost = MutableStats(Victim->FactionId))
	{
		++Lost->UnitsLost;
		if (bCapital) ++Lost->CapitalShipsLost;
	}
	// Credit the killer's side. Kills by wrecks, rams or scripted damage go to the victim's opponent.
	const FSimUnit* Killer = World.FindUnit(KillerId);
	const FName KillerFaction = Killer ? Killer->FactionId : OpponentOf(Victim->FactionId);
	if (!KillerFaction.IsNone() && KillerFaction != Victim->FactionId)
	{
		if (FMatchSideStats* Won = MutableStats(KillerFaction))
		{
			++Won->UnitsDestroyed;
			if (bCapital) ++Won->CapitalShipsDestroyed;
		}
	}
}
