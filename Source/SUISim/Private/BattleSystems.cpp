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
	Map = nullptr;
	Sides.Reset();
	Arrivals.Reset();
	Vulnerable.Reset();
	JumpOuts.Reset();
	Departures.Reset();
}

void FReinforcementSystem::Configure(const FBattleMapDefinition& InMap)
{
	Reset();
	Map = &InMap;
	for (const FBattleSide& Side : InMap.Sides)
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
	const FVector Toward = World.SpaceFrame.TangentToward(Position, EnemyHomeCentre(FactionId, Position));
	return SphereMath::SafeLookRotation(Toward, World.SpaceFrame.LocalUp(Position));
}

FVector FReinforcementSystem::EnemyHomeCentre(FName FactionId, const FVector& Fallback) const
{
	for (const FSideState& S : Sides)
	{
		if (S.Side->FactionId == FactionId) continue;
		const int32 Home = HomeJumpPoint(S.Side->FactionId);
		if (Home != INDEX_NONE) return JumpPointCenter(Home);
	}
	return Fallback;
}

// --- Jump points ---

FVector FReinforcementSystem::JumpPointCenter(int32 Index) const
{
	if (Map == nullptr || !Map->JumpPoints.IsValidIndex(Index)) return FVector::ZeroVector;
	const FJumpPoint& Point = Map->JumpPoints[Index];
	if (!Point.BodyId.IsNone())
	{
		for (const FCelestialBody& Body : World.SpaceFrame.GetBodies())
		{
			if (Body.Id == Point.BodyId) return Body.Position + Point.Center;
		}
	}
	return Point.Center;
}

double FReinforcementSystem::JumpPointRadius(int32 Index) const
{
	return Map && Map->JumpPoints.IsValidIndex(Index) ? Map->JumpPoints[Index].Radius : 0.0;
}

FName FReinforcementSystem::JumpPointId(int32 Index) const
{
	return Map && Map->JumpPoints.IsValidIndex(Index) ? Map->JumpPoints[Index].Id : NAME_None;
}

int32 FReinforcementSystem::HomeJumpPoint(FName FactionId) const
{
	return Map ? Map->HomeJumpPointIndex(FactionId) : INDEX_NONE;
}

int32 FReinforcementSystem::NearestJumpPoint(const FVector& Position) const
{
	int32 Best = INDEX_NONE;
	double BestDistance = TNumericLimits<double>::Max();
	for (int32 i = 0; i < NumJumpPoints(); ++i)
	{
		const double Distance = FVector::Distance(Position, JumpPointCenter(i)) - JumpPointRadius(i);
		if (Distance < BestDistance) { BestDistance = Distance; Best = i; }
	}
	return Best;
}

int32 FReinforcementSystem::JumpPointAt(const FVector& Position) const
{
	for (int32 i = 0; i < NumJumpPoints(); ++i)
	{
		if (FVector::DistSquared(Position, JumpPointCenter(i)) <= FMath::Square(JumpPointRadius(i))) return i;
	}
	return INDEX_NONE;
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
	return JumpPointAt(Position) != INDEX_NONE ? EReinforceResult::Accepted : EReinforceResult::OutsideJumpPoint;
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

	// Never arrive through a planet: the streak comes in along a clear lane.
	const FVector Back = ClearLane(Position, -Rotation.GetForwardVector());
	const FVector Forward = -Back;
	const FVector Offset = Back * World.Rules().HyperspaceArrivalDistance;
	if (!Forward.Equals(Rotation.GetForwardVector(), 1e-6)) Rotation = SphereMath::SafeLookRotation(Forward, Rotation.GetUpVector());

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

FVector FReinforcementSystem::ClearLane(const FVector& Position, const FVector& Direction) const
{
	const FSpaceFrame& Frame = World.SpaceFrame;
	const double Length = World.Rules().HyperspaceArrivalDistance;
	int32 Ignored;
	if (!Frame.HasBodies() || !Frame.SegmentHitsBody(Position, Position + Direction * Length, 50.0, Ignored)) return Direction;
	const FVector Up = Frame.LocalUp(Position);
	FVector Axis = FVector::CrossProduct(Direction, Up);
	if (Axis.SizeSquared() < 1e-6) Axis = SphereMath::AnyPerpendicular(Up);
	Axis.Normalize();
	const double Total = SimMath::AngleDegrees(Direction, Up);
	FVector Lane = Direction;
	for (int32 Step = 1; Step <= 12; ++Step)
	{
		Lane = SimMath::AngleAxis(FMath::Min(15.0 * Step, Total), Axis).RotateVector(Direction);
		if (!Frame.SegmentHitsBody(Position, Position + Lane * Length, 50.0, Ignored)) break;
	}
	return Lane;
}

// --- Jumping out ---

EJumpOutResult FReinforcementSystem::OrderJumpOut(FSimUnit& Ship)
{
	if (NumJumpPoints() == 0) return EJumpOutResult::NoJumpPoints;
	if (!Ship.IsAlive() || Ship.Definition == nullptr || Ship.Squadron != nullptr || SuiSim::IsSmallCraft(Ship.Definition->ShipClass) || Ship.IsStructure())
	{
		return EJumpOutResult::NotAShip;
	}
	if (World.Match.FlagshipOf(Ship.FactionId) == &Ship) return EJumpOutResult::Flagship;
	if (IsJumpingOut(Ship.Id)) return EJumpOutResult::Accepted;

	const int32 Point = NearestJumpPoint(Ship.Position);
	World.Groups.Remove(&Ship);
	Ship.SetOrderedTarget(nullptr);
	World.PlanAndSetDestination(Ship, JumpPointCenter(Point));
	JumpOuts.Add({ &Ship, Ship.Id, Point });
	return EJumpOutResult::Accepted;
}

void FReinforcementSystem::CancelJumpOut(FSimEntityId ShipId)
{
	JumpOuts.RemoveAll([ShipId](const FJumpOut& Order) { return Order.Id == ShipId; });
}

bool FReinforcementSystem::IsJumpingOut(FSimEntityId ShipId) const
{
	return JumpOuts.ContainsByPredicate([ShipId](const FJumpOut& Order) { return Order.Id == ShipId; })
		|| Departures.ContainsByPredicate([ShipId](const FDeparture& Leaving) { return Leaving.Id == ShipId; });
}

int32 FReinforcementSystem::ShipsJumpedOut(FName FactionId) const
{
	const FSideState* S = FindSide(FactionId);
	return S ? S->JumpedOut : 0;
}

void FReinforcementSystem::CarryPoints(TFunctionRef<void(FVector&)> Carry)
{
	for (FArrival& Arrival : Arrivals) { Carry(Arrival.From); Carry(Arrival.To); }
	for (FDeparture& Leaving : Departures) { Carry(Leaving.From); Carry(Leaving.To); }
}

void FReinforcementSystem::BeginDeparture(FSimUnit& Ship)
{
	// The ship goes to lightspeed along its heading, or the nearest clear lane, out of reach of every gun.
	const FVector Lane = ClearLane(Ship.Position, Ship.Forward());
	FDeparture Leaving;
	Leaving.Unit = &Ship;
	Leaving.Id = Ship.Id;
	Leaving.From = Ship.Position;
	Leaving.To = Ship.Position + Lane * World.Rules().HyperspaceArrivalDistance;
	Leaving.StartRotation = Ship.Rotation;
	Leaving.LaneRotation = SphereMath::SafeLookRotation(Lane, Ship.Up());
	Leaving.Duration = World.Rules().GetHyperspaceDepartureSeconds();
	World.Groups.Remove(&Ship);
	Ship.SetOrderedTarget(nullptr);
	Ship.Navigator.Stop();
	Ship.SetArrivalPhase(EArrivalPhase::InHyperspace);
	Departures.Add(Leaving);
	World.Events.OnHyperspaceArrival.Broadcast({ Ship.Id, Leaving.From, Leaving.To, false, World.Clock.CurrentTick, true });
}

void FReinforcementSystem::FinishDeparture(FSimUnit& Ship)
{
	// Back into the side's stock, so it can be called in again. A ship the roster doesn't list is still counted.
	if (FSideState* State = const_cast<FSideState*>(FindSide(Ship.FactionId)))
	{
		const FName Id = Ship.Definition->Id;
		if (int32* Stock = State->FindStock(Id)) { if (*Stock >= 0) ++*Stock; }
		else State->Stock.Emplace(Id, 1);
		++State->JumpedOut;
	}
	if (World.GetInterior(Ship.Id)) World.ExitInterior(Ship.Id);
	TArray<FSimUnit*> Parked;
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (Unit != &Ship && Unit->DockShipId == Ship.Id) Parked.Add(Unit);
	}
	for (FSimUnit* Unit : Parked) World.DespawnUnit(*Unit);
	World.DespawnUnit(Ship);
}

void FReinforcementSystem::StepJumpOuts(float DeltaTime)
{
	for (int32 i = JumpOuts.Num() - 1; i >= 0; --i)
	{
		const FJumpOut Order = JumpOuts[i];
		// Dead, or a pilot took the helm: the order lapses.
		if (!Order.Unit->IsAlive() || Order.Unit->Id != Order.Id || Order.Unit->bIsPlayerControlled)
		{
			JumpOuts.RemoveAt(i);
			continue;
		}
		if (JumpPointAt(Order.Unit->Position) != INDEX_NONE)
		{
			JumpOuts.RemoveAt(i);
			BeginDeparture(*Order.Unit);
			continue;
		}
		if (!Order.Unit->Navigator.HasDestination()) World.PlanAndSetDestination(*Order.Unit, JumpPointCenter(Order.Point));
	}
	for (int32 i = Departures.Num() - 1; i >= 0; --i)
	{
		FDeparture& Leaving = Departures[i];
		if (!Leaving.Unit->IsAlive() || Leaving.Unit->Id != Leaving.Id)
		{
			Departures.RemoveAt(i);
			continue;
		}
		Leaving.Elapsed += DeltaTime;
		const float T = FMath::Clamp(Leaving.Elapsed / Leaving.Duration, 0.f, 1.f);
		// Lines up on the lane first, then pulls away faster and faster.
		Leaving.Unit->Rotation = FQuat::Slerp(Leaving.StartRotation, Leaving.LaneRotation, FMath::Min(1.f, T / 0.3f)).GetNormalized();
		Leaving.Unit->Position = FMath::Lerp(Leaving.From, Leaving.To, static_cast<double>(T * T * T));
		if (T >= 1.f)
		{
			const FDeparture Done = Leaving;
			Departures.RemoveAt(i);
			World.Events.OnHyperspaceArrival.Broadcast({ Done.Id, Done.From, Done.To, true, World.Clock.CurrentTick, true });
			FinishDeparture(*Done.Unit);
		}
	}
}

void FReinforcementSystem::SimStep(float DeltaTime)
{
	StepJumpOuts(DeltaTime);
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
