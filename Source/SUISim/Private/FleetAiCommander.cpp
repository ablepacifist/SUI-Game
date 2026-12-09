#include "FleetAiCommander.h"
#include "BattleSystems.h"
#include "InteriorWorld.h"
#include "SpaceFrame.h"
#include "SimSquadron.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

FFleetAiCommander::FFleetAiCommander(FSimWorld& InWorld, FName InFactionId, FName InEnemyFactionId, const FAiProfileDefinition& InProfile, uint32 Seed)
	: World(InWorld), FactionId(InFactionId), EnemyFactionId(InEnemyFactionId), Profile(InProfile)
{
	Random.SetSeed(Seed);
	const FBattleSide* Side = World.Reinforcements.GetSide(FactionId);
	if (Side && Side->DropZones.Num() > 0)
	{
		const FVector Zone = Side->DropZones[0].Center;
		if (World.SpaceFrame.HasFrameBody())
		{
			// Round map: 1.2 km from the drop zone along the surface toward the enemy, same altitude.
			const FVector EnemyZone = World.Reinforcements.EnemyZoneCentre(FactionId, Zone);
			RallyPoint = World.SpaceFrame.MoveAlong(Zone, World.SpaceFrame.TangentToward(Zone, EnemyZone), 1200.0);
		}
		else
		{
			const FVector ToCentre = -FVector(Zone.X, Zone.Y, 0.0);
			RallyPoint = Zone + (ToCentre.SizeSquared() > 1.0 ? ToCentre.GetSafeNormal() * 1200.0 : FVector::ZeroVector);
		}
	}
}

void FFleetAiCommander::SimStep(float DeltaTime)
{
	DecisionTimer -= DeltaTime;
	ReinforceTimer -= DeltaTime;
	BoardCooldown -= DeltaTime;
	LandingCooldown -= DeltaTime;
	if (Mode == EAiFleetMode::Gathering) GatherTimer += DeltaTime;
	if (DecisionTimer > 0.f) return;
	DecisionTimer = Profile.GetDecisionIntervalSeconds();
	++Decisions;

	CollectUnits();
	if (ReinforceTimer <= 0.f)
	{
		ReinforceTimer = TryReinforce() ? Profile.GetReinforceIntervalSeconds() : 2.f;
	}
	FSimUnit* ThreatAtRally = nullptr;
	UpdateMode(ThreatAtRally);
	const FVector Objective = ChooseObjective(ThreatAtRally);
	FocusTarget = Profile.bFocusFire ? ChooseFocusTarget() : nullptr;
	CommandShips(Objective, ThreatAtRally);
	CommandSquadrons();
	TryBoard();
	TryLandTroops();
	if (Profile.bUseAbilities) UseAbilities(Objective);
}

void FFleetAiCommander::TryLandTroops()
{
	if (LandingCooldown > 0.f || !World.SpaceFrame.HasFrameBody() || !World.Match.StartedWithGround(FactionId) || World.HasLandingRunInFlight(FactionId)) return;

	// Where our ground is being taken: a building the enemy now holds, or a site where their troops fight ours.
	FVector Where = FVector::ZeroVector;
	bool bNeeded = false;
	for (const FSimUnit* Enemy : Enemies)
	{
		if (Enemy->IsStructure()) { Where = Enemy->Position; bNeeded = true; break; }
	}
	auto AnyAlive = [](const TArray<FInteriorUnit*>& Crew) { return Crew.ContainsByPredicate([](const FInteriorUnit* Person) { return Person->bAlive; }); };
	for (const auto& Pair : World.GetInteriors())
	{
		if (bNeeded) break;
		if (!World.IsGroundSite(Pair.Key) || !AnyAlive(Pair.Value->CrewOfFaction(EnemyFactionId)) || !AnyAlive(Pair.Value->CrewOfFaction(FactionId))) continue;
		if (const FSimUnit* Anchor = World.FindUnit(Pair.Key)) { Where = Anchor->Position; bNeeded = true; }
	}
	if (!bNeeded) return;

	// The transport parked on the deck of our nearest carrier flies down. With none parked there's nobody to send.
	FSimUnit* Carrier = nullptr;
	double Nearest = TNumericLimits<double>::Max();
	for (FSimUnit* Ship : Ships)
	{
		if (World.GetDeckTransport(*Ship) == nullptr) continue;
		const double Distance = FVector::DistSquared(Ship->Position, Where);
		if (Distance < Nearest) { Nearest = Distance; Carrier = Ship; }
	}
	if (Carrier == nullptr) return;

	// It sets down a couple of hundred metres away on our fleet's side, outside any shield of theirs, since ships can't go under
	// one.
	const FSpaceFrame& Frame = World.SpaceFrame;
	const FCelestialBody& Body = Frame.GetPrimary();
	auto OnSurface = [&Body](const FVector& Point) { return Body.Position + (Point - Body.Position).GetSafeNormal() * Body.Radius; };
	const FVector Ground = OnSurface(Where);
	FVector Landing = Frame.MoveAlong(Ground, Frame.TangentToward(Ground, FleetCentre), 220.0);
	for (const FSimWorld::FPlanetaryShield& Shield : World.GetPlanetaryShields())
	{
		if (Shield.Owner != EnemyFactionId || FVector::Distance(Landing, Shield.Center) > Shield.Radius) continue;
		const FVector Centre = OnSurface(Shield.Center);
		Landing = Frame.MoveAlong(Centre, Frame.TangentToward(Centre, Landing), Shield.Radius + 60.0);
	}
	if (World.SendLandingCraft(*Carrier, OnSurface(Landing)) == nullptr) return;
	LandingCooldown = 90.f;
	++TroopLandings;
}

void FFleetAiCommander::TryBoard()
{
	// One boarding run at a time, with a cooldown between runs.
	if (BoardCooldown > 0.f || World.HasBoardingRunInFlight(FactionId)) return;

	// One of our carriers with a working hangar.
	FSimUnit* Carrier = nullptr;
	for (FSimUnit* Ship : Ships)
	{
		if (Ship->Hangar != nullptr && Ship->Hangar->IsOperational()) { Carrier = Ship; break; }
	}
	if (Carrier == nullptr) return;

	// The nearest boardable enemy ship. A ship they captured from us counts too, so this is also how we retake it.
	FSimUnit* Target = nullptr;
	double BestDistanceSquared = TNumericLimits<double>::Max();
	for (FSimUnit* Enemy : Enemies)
	{
		if (!FSimWorld::IsBoardable(*Enemy)) continue;
		const double DSquared = FVector::DistSquared(Enemy->Position, Carrier->Position);
		if (DSquared < BestDistanceSquared) { BestDistanceSquared = DSquared; Target = Enemy; }
	}
	if (Target == nullptr) return;

	if (World.LaunchBoardingCraft(*Carrier, *Target) != nullptr) BoardCooldown = 20.f;
}

void FFleetAiCommander::CollectUnits()
{
	Ships.Reset();
	Enemies.Reset();
	FVector Sum = FVector::ZeroVector;
	int32 Counted = 0;
	const FSimUnit* Flagship = World.Match.FlagshipOf(FactionId);
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (!Unit->IsAlive() || Unit->Definition == nullptr) continue;
		if (Unit->FactionId == FactionId)
		{
			if (SuiSim::IsSmallCraft(Unit->Definition->ShipClass) || Unit->ArrivalPhase == EArrivalPhase::InHyperspace) continue;
			if (Unit->IsStructure()) continue; // structures stay put
			Ships.Add(Unit);
			if (Unit == Flagship) continue; // the flagship stays home
			Sum += Unit->Position;
			++Counted;
		}
		else if (Unit->FactionId == EnemyFactionId && Unit->IsTargetable())
		{
			Enemies.Add(Unit);
		}
	}
	FleetCentre = Counted > 0 ? Sum / Counted : RallyPoint;
}

bool FFleetAiCommander::TryReinforce()
{
	FReinforcementSystem& R = World.Reinforcements;
	const FBattleSide* Side = R.GetSide(FactionId);
	if (Side == nullptr || Side->RosterDefinition == nullptr || Side->DropZones.Num() == 0) return false;
	const int32 Room = R.PopulationCap(FactionId) - R.PopulationUsed(FactionId);
	if (Room <= 0) return false;

	int32 EnemySmall = 0, EnemyCapitals = 0;
	for (const FSimUnit* Enemy : Enemies)
	{
		if (SuiSim::IsSmallCraft(Enemy->Definition->ShipClass)) ++EnemySmall;
		else ++EnemyCapitals;
	}
	int32 MyAntiSmall = 0;
	for (const FSimUnit* Ship : Ships)
	{
		if (Ship->Definition->ShipClass == EShipClass::Corvette) ++MyAntiSmall;
	}
	for (const FSimSquadron* Squadron : World.GetSquadrons())
	{
		if (Squadron->FactionId == FactionId && !Squadron->IsWipedOut() && !Squadron->Definition.IsBomberRole()) ++MyAntiSmall;
	}
	const bool bNeedAntiSmall = Profile.bCounterPick && EnemySmall > 3 * (MyAntiSmall + 1);

	const FFleetRosterEntry* Best = nullptr;
	float BestScore = -TNumericLimits<float>::Max();
	for (const FFleetRosterEntry& Entry : Side->RosterDefinition->Entries)
	{
		const int32 Cost = Entry.ShipDefinition ? Entry.ShipDefinition->GetPopulationCost() : Entry.SquadronDefinition ? Entry.SquadronDefinition->GetPopulationCost() : 0;
		if (Cost <= 0 || Cost > Room || R.StockRemaining(FactionId, Entry.GetId()) == 0) continue;
		float Score = Cost; // bigger ships first
		const bool bAntiSmall = (Entry.ShipDefinition && Entry.ShipDefinition->ShipClass == EShipClass::Corvette) || (Entry.SquadronDefinition && !Entry.SquadronDefinition->IsBomberRole());
		if (bNeedAntiSmall && bAntiSmall) Score += 6.f;
		if (Entry.SquadronDefinition && Entry.SquadronDefinition->IsBomberRole() && EnemyCapitals >= 2) Score += 2.f;
		Score += Random.NextFloat() * 2.f;
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = &Entry;
		}
	}
	if (Best == nullptr) return false;

	const FDropZone& Zone = Side->DropZones[0];
	const FVector2D Offset = RandomInsideCircle() * Zone.Radius * 0.7;
	FVector Position;
	FQuat Rotation;
	int32 IgnoredCost;
	if (World.SpaceFrame.HasFrameBody())
	{
		// Round map: a point in the zone's tangent disc, a little above or below, facing the enemy along the surface.
		Position = World.SpaceFrame.OffsetInTangentPlane(Zone.Center, FMath::Atan2(Offset.X, Offset.Y), Offset.Size(), FVector::ForwardVector);
		Position += World.SpaceFrame.LocalUp(Position) * ((Random.NextFloat() - 0.5f) * Zone.Radius * 0.3f);
		Position = World.BattleSpace.ClampToShell(Position);
		if (R.CanReinforce(FactionId, Best->GetId(), Position, IgnoredCost) != EReinforceResult::Accepted) return false;
		Rotation = R.FacingEnemy(FactionId, Position);
	}
	else
	{
		Position = Zone.Center + FVector(Offset.Y, Offset.X, 0.0);
		if (R.CanReinforce(FactionId, Best->GetId(), Position, IgnoredCost) != EReinforceResult::Accepted) return false;
		const FVector ToCentre = -FVector(Position.X, Position.Y, 0.0);
		Rotation = ToCentre.SizeSquared() > 1.0 ? SimMath::LookRotation(ToCentre.GetSafeNormal(), FVector::ZAxisVector) : FQuat::Identity;
	}
	World.Commands.Enqueue(MakeShared<FReinforceCommand>(World.Clock.CurrentTick + 1, FSimEntityId::Invalid(), Best->GetId(), FactionId, Position, Rotation));
	++ReinforcementsCalled;
	return true;
}

FVector2D FFleetAiCommander::RandomInsideCircle()
{
	const double Angle = Random.NextFloat() * UE_DOUBLE_PI * 2.0;
	const double R = FMath::Sqrt(static_cast<double>(Random.NextFloat()));
	return FVector2D(FMath::Cos(Angle) * R, FMath::Sin(Angle) * R);
}

int32 FFleetAiCommander::PopulationOf(const FSimUnit& Unit)
{
	return FMath::Max(1, Unit.PopulationCost);
}

void FFleetAiCommander::UpdateMode(FSimUnit*& OutThreatAtRally)
{
	// Strength of the fleet that can attack, the flagship stays home.
	const FSimUnit* Flagship = World.Match.FlagshipOf(FactionId);
	int32 MyPop = 0;
	for (const FSimUnit* Ship : Ships)
	{
		if (Ship != Flagship) MyPop += PopulationOf(*Ship);
	}
	int32 EnemyCapitalPop = 0;
	for (const FSimUnit* Enemy : Enemies)
	{
		if (!SuiSim::IsSmallCraft(Enemy->Definition->ShipClass)) EnemyCapitalPop += PopulationOf(*Enemy);
	}
	OutThreatAtRally = NearestEnemy(RallyPoint, 3000.0, false);

	const bool bReinforcementsLeft = World.Reinforcements.HasReinforcementsLeft(FactionId);
	// Endgame: nothing left to fight with or call in, or a very long battle: all-in on the enemy flagship.
	bAllIn = (MyPop == 0 && !bReinforcementsLeft) || World.Match.GetElapsedSeconds() > AllInAfterSeconds;
	if (bAllIn && Mode != EAiFleetMode::Attacking)
	{
		Mode = EAiFleetMode::Attacking;
		++TimesAttacked;
		return;
	}

	if (Mode == EAiFleetMode::Gathering)
	{
		const bool bStrong = MyPop >= Profile.GetAttackPopulation();
		const bool bWaited = GatherTimer >= Profile.GetMaxGatherSeconds() && MyPop > 0;
		const bool bNothingToWaitFor = MyPop > 0 && !bReinforcementsLeft;
		if (bStrong || bWaited || bNothingToWaitFor)
		{
			Mode = EAiFleetMode::Attacking;
			++TimesAttacked;
		}
	}
	else if (!bAllIn && MyPop < Profile.GetRegroupPopulation() && MyPop < EnemyCapitalPop && bReinforcementsLeft)
	{
		// Worn down: fall back to the rally point and wait for reinforcements.
		Mode = EAiFleetMode::Gathering;
		GatherTimer = 0.f;
	}
}

FVector FFleetAiCommander::ChooseObjective(const FSimUnit* ThreatAtRally) const
{
	if (Mode == EAiFleetMode::Gathering)
	{
		return ThreatAtRally ? ThreatAtRally->Position : RallyPoint;
	}
	const FSimUnit* Target = NearestEnemy(FleetCentre, TNumericLimits<double>::Max(), true);
	if (Target == nullptr) Target = NearestEnemy(FleetCentre, TNumericLimits<double>::Max(), false);
	if (Target) return Target->Position;
	const FBattleSide* EnemySide = World.Reinforcements.GetSide(EnemyFactionId);
	return EnemySide && EnemySide->DropZones.Num() > 0 ? EnemySide->DropZones[0].Center : FVector::ZeroVector;
}

FSimUnit* FFleetAiCommander::NearestEnemy(const FVector& From, double MaxDistance, bool bCapitalOnly) const
{
	FSimUnit* Best = nullptr;
	double BestSquared = MaxDistance >= TNumericLimits<double>::Max() ? MaxDistance : MaxDistance * MaxDistance;
	for (FSimUnit* Enemy : Enemies)
	{
		if (bCapitalOnly && SuiSim::IsSmallCraft(Enemy->Definition->ShipClass)) continue;
		const double DistanceSquared = FVector::DistSquared(Enemy->Position, From);
		if (DistanceSquared < BestSquared)
		{
			BestSquared = DistanceSquared;
			Best = Enemy;
		}
	}
	return Best;
}

FSimUnit* FFleetAiCommander::ChooseFocusTarget() const
{
	// The fleet's shared target: the weakest enemy capital ship near the fleet.
	FSimUnit* Best = nullptr;
	double BestScore = TNumericLimits<double>::Max();
	for (FSimUnit* Enemy : Enemies)
	{
		if (SuiSim::IsSmallCraft(Enemy->Definition->ShipClass)) continue;
		const double Distance = FVector::Distance(Enemy->Position, FleetCentre);
		if (Distance > 4000.0) continue;
		const double Health = (Enemy->CurrentHull + Enemy->CurrentShields) / FMath::Max(1.f, Enemy->GetMaxHull() + Enemy->GetMaxShields());
		const double Score = Health * 2.0 + Distance / 2000.0;
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Enemy;
		}
	}
	return Best;
}

void FFleetAiCommander::CommandShips(const FVector& Objective, const FSimUnit* ThreatAtRally)
{
	const FScaleProfileDefinition& Scale = World.Scale();
	const FSimUnit* Flagship = World.Match.FlagshipOf(FactionId);
	const FSpaceFrame& Frame = World.SpaceFrame;

	for (int32 i = 0; i < Ships.Num(); ++i)
	{
		FSimUnit& Ship = *Ships[i];
		if (Ship.bIsPlayerControlled) continue;
		const double Range = Scale.ToWorldDistance(FMath::Max(Ship.GetMaxWeaponRangeMeters(), 500.f));

		if (&Ship == Flagship && bAllIn && Ships.Num() == 1)
		{
			// Last ship standing in the endgame: the flagship itself goes after the enemy.
			FSimUnit* Prey = World.Match.FlagshipOf(EnemyFactionId);
			if (Prey == nullptr) Prey = NearestEnemy(Ship.Position, TNumericLimits<double>::Max(), false);
			if (Prey) IssueAttack(Ship, *Prey, ChooseSubsystem(*Prey));
			continue;
		}
		if (&Ship == Flagship)
		{
			// The flagship decides the battle: it stays home and fights only what comes into range there.
			const FVector Home = HomePoint();
			const FSimUnit* Threat = ChooseTarget(Ship, Range);
			if (Threat && FVector::DistSquared(Ship.Position, Home) < 1500.0 * 1500.0) IssueAttack(Ship, *Threat, ChooseSubsystem(*Threat));
			else IssueMove(Ship, Home);
			continue;
		}

		if (const FSimUnit* Target = ChooseTarget(Ship, Range * 1.2))
		{
			IssueAttack(Ship, *Target, ChooseSubsystem(*Target));
			continue;
		}

		// Spread ships around the objective so they don't stack up.
		const double Angle = i * 2.39996; // golden angle
		const double SpreadRadius = 150.0 + 60.0 * i;
		const bool bAdvance = Mode == EAiFleetMode::Attacking || ThreatAtRally != nullptr;
		FVector Destination;
		if (Frame.HasFrameBody())
		{
			// Round map: everything measured along the surface. Spread in the tangent plane.
			FVector BasePoint = RallyPoint;
			double SpreadScale = 1.0;
			if (bAdvance)
			{
				const FVector ToObjective = Objective - Ship.Position;
				const double StopShort = FMath::Min(Range * 0.7, ToObjective.Size());
				BasePoint = Frame.IsOccluded(Ship.Position, Objective)
					? Frame.MoveAlong(Objective, Frame.TangentToward(Objective, Ship.Position), StopShort)
					: Objective - ToObjective.GetSafeNormal() * StopShort;
				SpreadScale = 0.5;
			}
			Destination = World.BattleSpace.ClampToShell(Frame.OffsetInTangentPlane(BasePoint, Angle, SpreadRadius * SpreadScale, FVector::ForwardVector));
		}
		else
		{
			const FVector Spread = FVector(FMath::Sin(Angle), FMath::Cos(Angle), 0.0) * SpreadRadius;
			if (bAdvance)
			{
				// Attack-move: head for the enemy, stopping a little short so weapons come to bear.
				const FVector ToObjective = Objective - Ship.Position;
				const double StopShort = FMath::Min(Range * 0.7, ToObjective.Size());
				Destination = Objective - ToObjective.GetSafeNormal() * StopShort + Spread * 0.5;
			}
			else
			{
				Destination = RallyPoint + Spread;
			}
		}
		IssueMove(Ship, Destination);
	}
}

FVector FFleetAiCommander::HomePoint() const
{
	const FBattleSide* Side = World.Reinforcements.GetSide(FactionId);
	return Side && Side->DropZones.Num() > 0 ? Side->DropZones[0].Center : RallyPoint;
}

FSimUnit* FFleetAiCommander::ChooseTarget(const FSimUnit& Ship, double Range) const
{
	FSimUnit* Best = nullptr;
	double BestScore = TNumericLimits<double>::Max();
	const FSpaceFrame& Frame = World.SpaceFrame;
	for (FSimUnit* Enemy : Enemies)
	{
		const double Distance = FVector::Distance(Enemy->Position, Ship.Position);
		if (Distance > Range) continue;
		if (Frame.HasBodies() && Frame.IsOccluded(Ship.Position, Enemy->Position)) continue; // no shot through a planet
		const double Health = (Enemy->CurrentHull + Enemy->CurrentShields) / FMath::Max(1.f, Enemy->GetMaxHull() + Enemy->GetMaxShields());
		double Score = Distance / Range + Matchup(Ship.Definition->ShipClass, Enemy->Definition->ShipClass) + Health * 0.5;
		if (Enemy == FocusTarget) Score -= 0.6;
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Enemy;
		}
	}
	return Best;
}

float FFleetAiCommander::Matchup(EShipClass Shooter, EShipClass Target)
{
	const bool bSmall = SuiSim::IsSmallCraft(Target);
	switch (Shooter)
	{
	case EShipClass::Corvette: return bSmall ? 0.f : 0.6f;
	case EShipClass::Frigate: return bSmall ? 1.f : (Target == EShipClass::Corvette || Target == EShipClass::Frigate) ? 0.f : 0.2f;
	case EShipClass::Battleship:
	case EShipClass::Cruiser:
	case EShipClass::Titan: return bSmall ? 1.5f : 0.f;
	default: return bSmall ? 0.8f : 0.3f;
	}
}

FName FFleetAiCommander::ChooseSubsystem(const FSimUnit& Target) const
{
	if (!Profile.bTargetShieldGenerators || Target.CurrentShields < Target.GetMaxShields() * 0.3f) return NAME_None;
	for (const FSimHardpoint& Hardpoint : Target.Hardpoints)
	{
		if (Hardpoint.Type == EHardpointType::ShieldGenerator && !Hardpoint.bIsDestroyed) return Hardpoint.SlotId;
	}
	return NAME_None;
}

void FFleetAiCommander::IssueAttack(const FSimUnit& Ship, const FSimUnit& Target, FName Slot)
{
	// Same target and subsystem, and it has not moved far since the order: nothing to change.
	if (const FIssuedOrder* Last = Orders.Find(Ship.Id); Last && Last->bIsAttack && Last->Target == Target.Id && Last->Slot == Slot
		&& FVector::DistSquared(Last->Point, Target.Position) < 600.0 * 600.0) return;
	World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Ship.Id, Target.Id, Slot));
	Orders.Add(Ship.Id, { true, Target.Id, Slot, Target.Position });
	++AttackOrdersIssued;
}

void FFleetAiCommander::IssueMove(const FSimUnit& Ship, const FVector& Destination)
{
	const FIssuedOrder* Last = Orders.Find(Ship.Id);
	if (Last && !Last->bIsAttack && FVector::DistSquared(Last->Point, Destination) < 400.0 * 400.0) return;
	if (FVector::DistSquared(Ship.Position, Destination) < 250.0 * 250.0 && !(Last && Last->bIsAttack)) return;
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Ship.Id, Destination));
	Orders.Add(Ship.Id, { false, FSimEntityId(), NAME_None, Destination });
	++MoveOrdersIssued;
}

void FFleetAiCommander::CommandSquadrons()
{
	// Fighters guard the flagship while it is under fire, otherwise the fleet.
	const FSimUnit* Flagship = World.Match.FlagshipOf(FactionId);
	const FVector Guard = Flagship && Flagship->WasDamagedWithin(5.f) ? Flagship->Position : FleetCentre;

	for (FSimSquadron* Squadron : World.GetSquadrons())
	{
		if (Squadron->FactionId != FactionId || Squadron->IsWipedOut() || Squadron->GetPossessedCraft() || Squadron->Leader() == nullptr) continue;
		if (Squadron->GetState() == ESquadronState::Launching || Squadron->GetState() == ESquadronState::ReturnToHangar) continue;
		const FSimUnit& Lead = *Squadron->Leader();
		if (Lead.ArrivalPhase == EArrivalPhase::InHyperspace) continue;

		// Stick with a live target instead of switching every decision, switching wastes whole attack runs.
		const FSimUnit* Current = Squadron->GetOrderedTarget();
		const bool bKeep = Current && Current->IsAlive() && Current->IsTargetable();

		FSimUnit* Target;
		if (Squadron->Definition.IsBomberRole())
		{
			if (bKeep && !SuiSim::IsSmallCraft(Current->Definition->ShipClass)) continue;
			Target = ChooseBomberTarget();
		}
		else
		{
			if (bKeep && (bAllIn || FVector::DistSquared(Current->Position, Guard) < 5000.0 * 5000.0)) continue;
			// Intercept small craft threatening the fleet or flagship, bombers first. In the endgame hunt anything.
			if (bAllIn)
			{
				Target = NearestSmallCraft(Lead.Position, Lead.Position, TNumericLimits<double>::Max());
				if (Target == nullptr) Target = ChooseBomberTarget();
			}
			else
			{
				Target = NearestSmallCraft(Lead.Position, Guard, 3500.0);
			}
		}

		if (Target)
		{
			if (Target == Current) continue;
			World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Lead.Id, Target->Id));
			SquadronMoves.Remove(Squadron->Id);
			++SquadronOrdersIssued;
		}
		else if (Squadron->Carrier() == nullptr && !bKeep && Ships.Num() > 0 && FVector::DistSquared(Lead.Position, Guard) > 2000.0 * 2000.0)
		{
			const FVector* LastPoint = SquadronMoves.Find(Squadron->Id);
			if (LastPoint && FVector::DistSquared(*LastPoint, Guard) < 1000.0 * 1000.0) continue;
			// Reinforced squadrons without a carrier escort the fleet.
			World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Lead.Id, Guard + World.SpaceFrame.LocalUp(Guard) * 200.0));
			SquadronMoves.Add(Squadron->Id, Guard);
			++SquadronOrdersIssued;
		}
	}
}

FSimUnit* FFleetAiCommander::ChooseBomberTarget() const
{
	constexpr double Unlimited = TNumericLimits<double>::Max();
	if (bAllIn)
	{
		FSimUnit* FlagshipTarget = World.Match.FlagshipOf(EnemyFactionId);
		if (FlagshipTarget && FlagshipTarget->IsTargetable()) return FlagshipTarget;
		return NearestEnemyCapital(FleetCentre, Unlimited, nullptr);
	}
	if (Profile.bHuntFlagship)
	{
		FSimUnit* EnemyFlagship = World.Match.FlagshipOf(EnemyFactionId);
		if (EnemyFlagship && EnemyFlagship->IsTargetable() && FVector::DistSquared(EnemyFlagship->Position, FleetCentre) < 6000.0 * 6000.0) return EnemyFlagship;
	}
	// Otherwise fight the fleet first: the enemy flagship only once it is their last capital ship.
	const FSimUnit* Avoid = World.Match.FlagshipOf(EnemyFactionId);
	const double MaxDistance = Mode == EAiFleetMode::Attacking ? Unlimited : 4000.0;
	FSimUnit* Found = NearestEnemyCapital(FleetCentre, MaxDistance, Avoid);
	return Found ? Found : NearestEnemyCapital(FleetCentre, MaxDistance, nullptr);
}

FSimUnit* FFleetAiCommander::NearestEnemyCapital(const FVector& From, double MaxDistance, const FSimUnit* Except) const
{
	FSimUnit* Best = nullptr;
	double BestSquared = MaxDistance >= TNumericLimits<double>::Max() ? MaxDistance : MaxDistance * MaxDistance;
	for (FSimUnit* Enemy : Enemies)
	{
		if (Enemy == Except || SuiSim::IsSmallCraft(Enemy->Definition->ShipClass)) continue;
		const double DistanceSquared = FVector::DistSquared(Enemy->Position, From);
		if (DistanceSquared < BestSquared)
		{
			BestSquared = DistanceSquared;
			Best = Enemy;
		}
	}
	return Best;
}

FSimUnit* FFleetAiCommander::NearestSmallCraft(const FVector& From, const FVector& GuardPoint, double GuardRadius) const
{
	FSimUnit* Best = nullptr;
	double BestScore = TNumericLimits<double>::Max();
	const double GuardSquared = GuardRadius >= TNumericLimits<double>::Max() ? GuardRadius : GuardRadius * GuardRadius;
	for (FSimUnit* Enemy : Enemies)
	{
		if (!SuiSim::IsSmallCraft(Enemy->Definition->ShipClass)) continue;
		if (FVector::DistSquared(Enemy->Position, GuardPoint) > GuardSquared) continue;
		const double Score = FVector::Distance(Enemy->Position, From) * (Enemy->Definition->ShipClass == EShipClass::Bomber ? 0.5 : 1.0);
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Enemy;
		}
	}
	return Best;
}

void FFleetAiCommander::UseAbilities(const FVector& Objective)
{
	const FScaleProfileDefinition& Scale = World.Scale();
	for (FSimUnit* Ship : Ships)
	{
		if (Ship->bIsPlayerControlled || Ship->ArrivalPhase != EArrivalPhase::None) continue;
		for (const FSimAbilityState& State : Ship->Abilities.GetStates())
		{
			if (!State.IsReady() || State.IsActive()) continue;
			if (Random.NextFloat() > Profile.AbilityChance) continue;

			const FAbilityDefinition& Definition = *State.Definition;
			const FAbilityStatModifiers& Mods = Definition.StatModifiers;
			FSimUnit* Target = nullptr;
			bool bUse = false;
			if (Definition.TargetType == EAbilityTargetType::Enemy)
			{
				// Targeted shot: a capital ship in range with its shields up.
				Target = BestAbilityTarget(*Ship, Scale.ToWorldDistance(Definition.RangeMeters));
				bUse = Target != nullptr;
			}
			else if (Mods.ShieldRechargeMultiplier > 1.01f)
			{
				bUse = Ship->CurrentShields < Ship->GetMaxShields() * 0.4f && Ship->WasDamagedWithin(3.f) && Ship->IsShieldGeneratorFunctional();
			}
			else if (Mods.SpeedMultiplier > 1.01f)
			{
				const bool bFarFromFight = Mode == EAiFleetMode::Attacking && FVector::DistSquared(Objective, Ship->Position) > 3000.0 * 3000.0;
				bUse = bFarFromFight || Ship->CurrentHull < Ship->GetMaxHull() * 0.3f;
			}
			else if (Mods.DamageMultiplier > 1.01f || Mods.RangeMultiplier > 1.01f)
			{
				bUse = NearestEnemy(Ship->Position, Scale.ToWorldDistance(Ship->GetMaxWeaponRangeMeters()), false) != nullptr;
			}
			if (!bUse || Ship->Abilities.CanActivate(Definition.Id, Target) != EAbilityActivationResult::Activated) continue;
			World.Commands.Enqueue(MakeShared<FAbilityCommand>(World.Clock.CurrentTick + 1, Ship->Id, Definition.Id,
				Target ? Target->Id : FSimEntityId::Invalid(), Target ? Target->Position : Ship->Position));
			++AbilitiesUsed;
			break; // one ability per ship per decision
		}
	}
}

FSimUnit* FFleetAiCommander::BestAbilityTarget(const FSimUnit& Ship, double Range) const
{
	FSimUnit* Best = nullptr;
	float BestShields = 0.f;
	const FSpaceFrame& Frame = World.SpaceFrame;
	for (FSimUnit* Enemy : Enemies)
	{
		if (SuiSim::IsSmallCraft(Enemy->Definition->ShipClass)) continue;
		if (FVector::DistSquared(Enemy->Position, Ship.Position) > Range * Range) continue;
		if (Enemy->CurrentShields < Enemy->GetMaxShields() * 0.5f) continue;
		if (Frame.HasBodies() && Frame.IsOccluded(Ship.Position, Enemy->Position)) continue;
		if (Enemy->CurrentShields > BestShields)
		{
			BestShields = Enemy->CurrentShields;
			Best = Enemy;
		}
	}
	return Best;
}
