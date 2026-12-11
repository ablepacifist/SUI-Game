#include "SimSquadron.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

// --- Steering ---

FControlIntent CraftSteering::Toward(const FSimUnit& Craft, FVector WorldPoint, float Throttle, bool bRouteAroundBodies)
{
	constexpr float SteeringGain = 3.f;
	// A point on the other side of a planet: head for the next point round it instead.
	const FSpaceFrame& Frame = Craft.World.SpaceFrame;
	if (bRouteAroundBodies && Frame.HasBodies())
	{
		WorldPoint = Frame.NextWaypoint(Craft.Position, WorldPoint, Craft.World.Rules().PlanetRouteClearanceMeters * 0.5);
	}
	FVector Local = Craft.InverseTransformPoint(WorldPoint); // X forward, Y right, Z up
	FControlIntent Intent;
	Intent.Throttle = FMath::Clamp(Throttle, -0.3f, 1.f);
	if (Local.SizeSquared() < 1e-4) return Intent;
	Local.Normalize();

	if (Local.X < 0.0)
	{
		// Target behind: hard turn toward whichever side it is on, no dithering straight behind.
		Intent.Yaw = Local.Y >= 0.0 ? 1.f : -1.f;
	}
	else
	{
		Intent.Yaw = FMath::Clamp(static_cast<float>(Local.Y) * SteeringGain, -1.f, 1.f);
	}
	Intent.Pitch = FMath::Clamp(static_cast<float>(-Local.Z) * SteeringGain, -1.f, 1.f); // negative pitch = nose up
	return Intent;
}

FVector CraftSteering::LeadPoint(const FVector& From, double Speed, const FVector& TargetPosition, const FVector& TargetVelocity)
{
	const double T = FVector::Distance(From, TargetPosition) / FMath::Max(1.0, Speed);
	return TargetPosition + TargetVelocity * FMath::Min(T, 5.0);
}

// --- Squadron ---

FSimSquadron::FSimSquadron(FSimWorld& InWorld, FSimEntityId InId, const FSquadronDefinition& InDefinition, FName InFactionId, FSimHangar* InHangar, const FVector& InLaunchDirection)
	: World(InWorld), Id(InId), Definition(InDefinition), FactionId(InFactionId), Hangar(InHangar)
{
	LaunchDirection = InLaunchDirection.SizeSquared() > 1e-4 ? InLaunchDirection.GetSafeNormal() : FVector::ForwardVector;
	DecisionCountdown = Id.Value % World.Rules().GetSquadronDecisionIntervalTicks(); // staggered
}

FSimUnit* FSimSquadron::Carrier() const
{
	return Hangar ? &Hangar->Carrier : nullptr;
}

void FSimSquadron::AddMember(FSimUnit& Craft)
{
	if (Members.Contains(&Craft)) return;
	Members.Add(&Craft);
	ExtendTimers.Add(0.f);
	Craft.Squadron = this;
	Craft.Navigator.Stop(); // the squadron flies its craft directly
	if (Members.Num() == 1) LastAnchor = Craft.Position;
}

void FSimSquadron::SetPossessed(FSimUnit& Craft)
{
	const int32 Index = Members.IndexOfByKey(&Craft);
	if (Index == INDEX_NONE) return;
	if (Index > 0)
	{
		Members.RemoveAt(Index);
		Members.Insert(&Craft, 0);
		const float Timer = ExtendTimers[Index];
		ExtendTimers.RemoveAt(Index);
		ExtendTimers.Insert(Timer, 0);
	}
	PossessedCraft = &Craft;
	bStandDown = false;
	bTravelling = false;
	Craft.SetOrderedTarget(nullptr); // the pilot chooses targets
	DecisionCountdown = 0;
}

void FSimSquadron::ReleasePossessed(FSimUnit& Craft)
{
	if (PossessedCraft != &Craft) return;
	PossessedCraft = nullptr;
	ResumeAi();
}

void FSimSquadron::SetWingmanStance(EWingmanStance Stance)
{
	WingmanStance = Stance;
	DecisionCountdown = 0;
}

void FSimSquadron::ResumeAi()
{
	StopStrafing();
	SetTarget(nullptr);
	Target = nullptr;
	SetState(IdleState());
	DecisionCountdown = 0;
}

namespace
{
	// Craft still on their carrier's deck or in its door: the squadron finishes launching before it goes anywhere.
	bool AnyStillAboard(const TArray<FSimUnit*>& Craft)
	{
		return Craft.ContainsByPredicate([](const FSimUnit* Unit) { return Unit->IsDockingOrDocked(); });
	}
}

void FSimSquadron::OrderAttack(FSimUnit* InTarget)
{
	OrderedTarget = InTarget;
	if (InTarget)
	{
		bStandDown = false;
		bTravelling = false;
		if (State != ESquadronState::Launching || !AnyStillAboard(Members)) EnterCombatState(InTarget); // else once it's out
	}
}

void FSimSquadron::OrderPatrol(const FVector& Point, bool bIgnoreEnemiesOnTheWay)
{
	PatrolPoint = Point;
	bHasPatrolPoint = true;
	OrderedTarget = nullptr;
	bStandDown = false;
	bTravelling = bIgnoreEnemiesOnTheWay;
	TravelTimer = 0.f;
	StopStrafing();
	SetTarget(nullptr);
	if (State != ESquadronState::Launching || !AnyStillAboard(Members)) SetState(ESquadronState::Patrol); // else once it's out
	DecisionCountdown = 0;
}

void FSimSquadron::OrderEscort()
{
	bHasPatrolPoint = false;
	OrderedTarget = nullptr;
	StopStrafing();
	SetTarget(nullptr);
	const FSimUnit* Craft = Carrier();
	const bool bHasCarrier = Craft && Craft->IsAlive();
	if (!bHasCarrier && Leader())
	{
		// No carrier: hold where we are instead of drifting back to an old patrol point.
		PatrolPoint = Leader()->Position;
		bHasPatrolPoint = true;
	}
	SetState(bHasCarrier ? ESquadronState::Escort : ESquadronState::Patrol);
	bStandDown = true;
	bTravelling = false;
	DecisionCountdown = 0;
}

void FSimSquadron::OrderReturnToHangar()
{
	StopStrafing();
	const FSimUnit* Craft = Carrier();
	if (Craft && Craft->IsAlive()) SetState(ESquadronState::ReturnToHangar);
}

void FSimSquadron::SimStep(float DeltaTime)
{
	PruneLost();
	if (Members.Num() == 0) return;

	StateTimer += DeltaTime;
	if (bTravelling) TravelTimer += DeltaTime;
	for (float& T : ExtendTimers)
	{
		if (T > 0.f) T -= DeltaTime;
	}

	if (PossessedCraft)
	{
		StepPossessed();
		return;
	}
	if (--DecisionCountdown <= 0)
	{
		Decide();
		CurrentDecisionInterval = World.SquadronDecisionInterval(*this);
		DecisionCountdown = CurrentDecisionInterval;
	}
	Steer();
}

void FSimSquadron::StepPossessed()
{
	// The player flies the leader. Wingmen follow the wingman stance. The state machine is paused.
	FSimUnit& Lead = *PossessedCraft;
	if (--DecisionCountdown <= 0)
	{
		DecisionCountdown = World.Rules().GetSquadronDecisionIntervalTicks();
		FSimUnit* Wanted = nullptr;
		switch (WingmanStance)
		{
		case EWingmanStance::AttackMyTarget:
			Wanted = Lead.PlayerTarget;
			break;
		case EWingmanStance::EngageAtWill:
		{
			float Nearest;
			Wanted = World.FindSquadronTarget(FactionId, Lead.Position, Lead.Position, World.Scale().ToWorldDistance(Definition.EngageRangeMeters), Definition.IsBomberRole(), Nearest);
			LastNearestEnemyDistance = Nearest;
			break;
		}
		default:
			break;
		}
		if (Wanted && !Wanted->IsAlive()) Wanted = nullptr;
		SetTarget(Wanted);
	}

	const float LeaderThrottle = Lead.Definition
		? FMath::Clamp(Lead.Motor.GetCurrentSpeed() / FMath::Max(1.f, Lead.Definition->MaxSpeed), 0.f, 1.f)
		: Definition.CruiseThrottle;
	for (int32 i = 1; i < Members.Num(); ++i) // index 0 is the player
	{
		FSimUnit& Craft = *Members[i];
		Craft.Motor.SetIntent(Target ? SteerEngage(Craft, i) : SteerSlot(Craft, Lead, i, LeaderThrottle));
	}
}

void FSimSquadron::PruneLost()
{
	for (int32 i = Members.Num() - 1; i >= 0; --i)
	{
		FSimUnit* Member = Members[i];
		if (!Member->IsAlive() || Member->Squadron != this)
		{
			if (Member->Squadron == this) Member->Squadron = nullptr;
			Members.RemoveAt(i);
			ExtendTimers.RemoveAt(i);
			if (Member == PossessedCraft)
			{
				// The player's craft died, or left: the AI takes the squadron back.
				PossessedCraft = nullptr;
				ResumeAi();
			}
		}
	}
}

void FSimSquadron::SetState(ESquadronState NewState)
{
	if (State == NewState) return;
	State = NewState;
	StateTimer = 0.f;
	if (NewState == ESquadronState::AttackExtend && Leader()) ExtendDirection = Leader()->Forward();
}

void FSimSquadron::StartStrafing(FSimEntityId SiteId, FSimEntityId TroopId)
{
	SetTarget(nullptr);
	bStrafingTroops = true;
	StrafeSiteId = SiteId;
	StrafeTroopId = TroopId;
	SetState(ESquadronState::Engage);
}

void FSimSquadron::StopStrafing()
{
	if (!bStrafingTroops) return;
	bStrafingTroops = false;
	for (FSimUnit* Member : Members) Member->bHasGroundAim = false;
}

void FSimSquadron::SetTarget(FSimUnit* NewTarget)
{
	if (NewTarget) StopStrafing();
	if (Target == NewTarget) return;
	Target = NewTarget;
	for (FSimUnit* Member : Members)
	{
		if (Member != PossessedCraft) Member->SetOrderedTarget(NewTarget);
	}
}

void FSimSquadron::EnterCombatState(FSimUnit* InTarget)
{
	SetTarget(InTarget);
	SetState(Definition.IsBomberRole() ? ESquadronState::AttackApproach : ESquadronState::Engage);
}

ESquadronState FSimSquadron::IdleState() const
{
	const FSimUnit* Craft = Carrier();
	return bHasPatrolPoint || Craft == nullptr || !Craft->IsAlive() ? ESquadronState::Patrol : ESquadronState::Escort;
}

FVector FSimSquadron::Anchor()
{
	if (State == ESquadronState::Patrol || bHasPatrolPoint) return PatrolPoint;
	const FSimUnit* Craft = Carrier();
	if (Craft && Craft->IsAlive())
	{
		const double Height = Craft->Definition ? Craft->Definition->HeightMeters : 50.0;
		LastAnchor = Craft->Position + Craft->Up() * (Height * 2.0);
	}
	return LastAnchor;
}

void FSimSquadron::Decide()
{
	const FCombatRulesDefinition& Rules = World.Rules();
	const FScaleProfileDefinition& Scale = World.Scale();

	if (Target && (!Target->IsAlive() || Target->FactionId == FactionId)) SetTarget(nullptr);
	if (OrderedTarget && !OrderedTarget->IsAlive()) OrderedTarget = nullptr;

	// Nearest enemy, also for LOD, and best target by role.
	const FVector AnchorPoint = State == ESquadronState::Launching ? Leader()->Position : Anchor();
	const float EngageRange = Scale.ToWorldDistance(Definition.EngageRangeMeters);
	float NearestEnemy;
	FSimUnit* Best = World.FindSquadronTarget(FactionId, Leader()->Position, AnchorPoint, EngageRange, Definition.IsBomberRole(), NearestEnemy);
	LastNearestEnemyDistance = NearestEnemy;
	// Nothing in space or standing on the ground to fight: enemy troopers to strafe, so the squadron helps the ground
	// battle instead of hanging around. A trooper that fell is dropped.
	FVector TroopPoint;
	if (bStrafingTroops && !World.GroundTroopPosition(StrafeSiteId, StrafeTroopId, TroopPoint)) StopStrafing();
	FSimEntityId TroopSite, Troop;
	const bool bTroops = Best == nullptr && !bStandDown && World.FindGroundTroopTarget(FactionId, Leader()->Position, AnchorPoint, EngageRange, TroopSite, Troop);
	const FSimUnit* Craft = Carrier();
	const bool bCarrierAlive = Craft && Craft->IsAlive();

	switch (State)
	{
	case ESquadronState::Launching:
		// A flight leaves the deck one after another: it clears the carrier together once the last craft is out.
		if (AnyStillAboard(Members)) StateTimer = 0.f;
		if (StateTimer >= Rules.LaunchClearSeconds)
		{
			if (!bHasPatrolPoint && !bCarrierAlive)
			{
				PatrolPoint = Leader()->Position;
				bHasPatrolPoint = true;
			}
			if (OrderedTarget != nullptr && OrderedTarget->IsAlive()) EnterCombatState(OrderedTarget);
			else SetState(IdleState());
		}
		break;

	case ESquadronState::Escort:
	case ESquadronState::Patrol:
	{
		if (State == ESquadronState::Escort && !bCarrierAlive)
		{
			PatrolPoint = LastAnchor;
			bHasPatrolPoint = true;
			SetState(ESquadronState::Patrol);
		}
		if (bStandDown) break; // stood down: escort only, no chasing until a new order
		if (bTravelling)
		{
			// Move order: get there first. Fight once the leader reaches the point, or after a timeout.
			const double Arrived = OrbitRadius() * 1.25;
			const bool bThere = FVector::DistSquared(Leader()->Position, Anchor()) <= Arrived * Arrived;
			if (!bThere && TravelTimer < Rules.SquadronTravelMaxSeconds) break;
			bTravelling = false;
		}
		if (FSimUnit* Pick = OrderedTarget ? OrderedTarget : Best) EnterCombatState(Pick);
		else if (bTroops) StartStrafing(TroopSite, Troop);
		break;
	}

	case ESquadronState::Engage:
		if (OrderedTarget && Target != OrderedTarget) SetTarget(OrderedTarget);
		if (Target == nullptr)
		{
			if (Best) SetTarget(Best); // a ship or a ground target turned up: it comes before troopers
			else if (bStrafingTroops) {}
			else if (bTroops) StartStrafing(TroopSite, Troop);
			else SetState(IdleState());
		}
		break;

	case ESquadronState::AttackApproach:
		if (Target == nullptr)
		{
			SetTarget(OrderedTarget ? OrderedTarget : Best);
			if (Target == nullptr)
			{
				if (bTroops) StartStrafing(TroopSite, Troop);
				else SetState(IdleState());
				break;
			}
		}
		if (DistanceToTarget() <= Scale.ToWorldDistance(Definition.AttackRunDistance)) SetState(ESquadronState::AttackRelease);
		break;

	case ESquadronState::AttackRelease:
		if (Target == nullptr || DistanceToTarget() <= Scale.ToWorldDistance(Definition.BreakoffDistance) || StateTimer >= Rules.AttackReleaseMaxSeconds)
		{
			++RunsCompleted;
			SetState(ESquadronState::AttackExtend);
		}
		break;

	case ESquadronState::AttackExtend:
	{
		const bool bFarEnough = Target == nullptr || DistanceToTarget() >= Scale.ToWorldDistance(Definition.ExtendDistance);
		if (bFarEnough && StateTimer >= 1.5f)
		{
			const bool bSortieDone = Definition.AttackRunsPerSortie > 0 && RunsCompleted >= Definition.AttackRunsPerSortie;
			FSimUnit* Next = Target ? Target : (OrderedTarget ? OrderedTarget : Best);
			if (bSortieDone && bCarrierAlive) SetState(ESquadronState::ReturnToHangar);
			else if (Next)
			{
				SetTarget(Next);
				SetState(ESquadronState::AttackApproach);
			}
			else if (bCarrierAlive) SetState(ESquadronState::ReturnToHangar); // nothing left: go rearm
			else SetState(IdleState());
		}
		break;
	}

	case ESquadronState::ReturnToHangar:
		if (!bCarrierAlive) SetState(ESquadronState::Patrol);
		break;
	}
}

double FSimSquadron::DistanceToTarget() const
{
	return Target && Leader() ? SurfaceDistance(*Leader(), *Target) : TNumericLimits<double>::Max();
}

double FSimSquadron::SurfaceDistance(const FSimUnit& From, const FSimUnit& InTarget)
{
	double Gap = FVector::Distance(From.Position, InTarget.Position);
	if (InTarget.Definition && !SuiSim::IsSmallCraft(InTarget.Definition->ShipClass)) Gap -= InTarget.Definition->LengthMeters * 0.5;
	return FMath::Max(0.0, Gap);
}

void FSimSquadron::Steer()
{
	FSimUnit* Lead = Leader();
	if (Lead == nullptr) return;
	const float Cruise = Definition.CruiseThrottle;
	// Strafing a trooper: every gun aims at where it stands now.
	FVector StrafePoint = FVector::ZeroVector;
	const bool bStrafe = State == ESquadronState::Engage && Target == nullptr && bStrafingTroops && World.GroundTroopPosition(StrafeSiteId, StrafeTroopId, StrafePoint);
	// Each craft's aim wanders a few metres round the trooper, shot to shot, so a run hits now and then rather than every time.
	const double Scatter = bStrafe ? World.Scale().ToWorldDistance(World.Rules().GroundShotScatterMeters) : 0.0;
	const FVector GroundUp = bStrafe ? World.SpaceFrame.LocalUp(StrafePoint) : FVector::ZAxisVector;
	for (FSimUnit* Member : Members)
	{
		Member->bHasGroundAim = bStrafe;
		Member->GroundAimPoint = StrafePoint;
		if (!bStrafe || Scatter <= 0.0) continue;
		FRandomStream Shake(static_cast<int32>(World.Clock.CurrentTick * 2654435761u ^ Member->Id.Value * 40503u));
		const FVector Across = SphereMath::AnyPerpendicular(GroundUp);
		const FVector Along = FVector::CrossProduct(GroundUp, Across);
		const double Angle = Shake.FRandRange(0.f, 2.f * PI);
		const double Reach = Scatter * FMath::Sqrt(Shake.FRand());
		Member->GroundAimPoint += (Across * FMath::Cos(Angle) + Along * FMath::Sin(Angle)) * Reach;
	}

	for (int32 i = 0; i < Members.Num(); ++i)
	{
		FSimUnit& Craft = *Members[i];
		FControlIntent Intent;
		switch (State)
		{
		case ESquadronState::Launching:
			Intent = CraftSteering::Toward(Craft, Craft.Position + LaunchDirection * 200.0, 1.f);
			break;
		case ESquadronState::Engage:
			Intent = bStrafe ? SteerStrafe(Craft, i, StrafePoint) : SteerEngage(Craft, i);
			break;
		case ESquadronState::AttackRelease:
			Intent = Target ? CraftSteering::Toward(Craft, Target->Position, 0.9f) : CraftSteering::Toward(Craft, Craft.Position + Craft.Forward() * 100.0, Cruise);
			break;
		case ESquadronState::AttackApproach:
			Intent = i == 0 && Target ? CraftSteering::Toward(Craft, Target->Position, Cruise) : SteerSlot(Craft, *Lead, i, Cruise);
			break;
		case ESquadronState::AttackExtend:
			Intent = i == 0 ? CraftSteering::Toward(Craft, Craft.Position + ExtendDirection * 500.0, 1.f) : SteerSlot(Craft, *Lead, i, 1.f);
			break;
		case ESquadronState::ReturnToHangar:
			if (!SteerReturn(Craft, i, Intent))
			{
				--i; // docked: the next member moved into this slot
				continue;
			}
			break;
		default: // Escort, Patrol
			Intent = i == 0 ? SteerOrbit(Craft, Anchor(), OrbitRadius(), Cruise) : SteerSlot(Craft, *Lead, i, Cruise);
			break;
		}
		Craft.Motor.SetIntent(Intent);
	}
}

double FSimSquadron::OrbitRadius() const
{
	double Radius = World.Scale().ToWorldDistance(World.Rules().SquadronOrbitRadiusMeters);
	const FSimUnit* Craft = Carrier();
	if (State == ESquadronState::Escort && Craft && Craft->Definition)
	{
		Radius = FMath::Max(Radius, Craft->Definition->LengthMeters * 0.8); // circle clear of the carrier's hull
	}
	return Radius;
}

FControlIntent FSimSquadron::SteerOrbit(const FSimUnit& InLeader, const FVector& InAnchor, double Radius, float Throttle) const
{
	// Circle in the plane level with the local up at the anchor - away from the planet; +Z on flat maps.
	const FVector Up = World.SpaceFrame.LocalUp(InAnchor);
	FVector FromAnchor = SimMath::ProjectOnPlane(InLeader.Position - InAnchor, Up);
	if (FromAnchor.SizeSquared() < 1.0) FromAnchor = SphereMath::ProjectOnPlaneSafe(InLeader.Right(), Up);
	// Aim a little ahead along the circle.
	const FVector Ahead = SimMath::AngleAxis(-25.0, Up).RotateVector(FromAnchor.GetSafeNormal());
	return CraftSteering::Toward(InLeader, InAnchor + Ahead * Radius, Throttle);
}

FControlIntent FSimSquadron::SteerSlot(const FSimUnit& Craft, const FSimUnit& InLeader, int32 Index, float BaseThrottle) const
{
	const int32 Row = (Index + 1) / 2;
	const FVector Offset = Definition.Formation
		? Definition.Formation->GetOffset(Index)
		: FVector(-20.0 * Row, (Index % 2 == 0 ? 1 : -1) * 20.0 * Row, 0.0);
	const FVector Slot = InLeader.TransformPoint(Offset);
	const double Distance = FVector::Distance(Craft.Position, Slot);
	// Aim slightly ahead of the slot so wingmen fly parallel to the leader instead of chasing a point.
	const FVector Aim = Slot + InLeader.Forward() * 40.0;
	const bool bBehind = FVector::DotProduct(Slot - Craft.Position, InLeader.Forward()) > 0.0;
	const float Throttle = bBehind
		? FMath::Clamp(BaseThrottle + static_cast<float>(Distance / 150.0), 0.3f, 1.f)
		: FMath::Clamp(BaseThrottle - static_cast<float>(Distance / 150.0), 0.2f, 1.f);
	return CraftSteering::Toward(Craft, Aim, Throttle);
}

FControlIntent FSimSquadron::SteerEngage(const FSimUnit& Craft, int32 Index)
{
	if (Target == nullptr) return CraftSteering::Toward(Craft, Craft.Position + Craft.Forward() * 100.0, 0.8f);
	// Something standing on the ground, a landed craft or a building: strafing runs, never into the ground.
	if (Target->IsGroundDock() || Target->IsStructure()) return SteerStrafe(Craft, Index, Target->Position);

	const double Breakoff = World.Scale().ToWorldDistance(Definition.BreakoffDistance);
	const double Distance = SurfaceDistance(Craft, *Target);
	// Too close: break off and extend for a couple of seconds, alternating sides per wingman.
	if (ExtendTimers[Index] <= 0.f && Distance < Breakoff) ExtendTimers[Index] = 2.f;
	if (ExtendTimers[Index] > 0.f)
	{
		const FVector Side = (Index % 2 == 0 ? 1.0 : -1.0) * Craft.Right();
		const FVector BreakAway = (Craft.Forward() + Side * 0.6 + Craft.Up() * 0.2).GetSafeNormal();
		return CraftSteering::Toward(Craft, Craft.Position + BreakAway * 300.0, 1.f);
	}
	const double Speed = FMath::Max(static_cast<double>(Craft.Motor.GetCurrentSpeed()), 50.0);
	return CraftSteering::Toward(Craft, CraftSteering::LeadPoint(Craft.Position, Speed, Target->Position, Target->GetVelocity()), 1.f);
}

FControlIntent FSimSquadron::SteerStrafe(const FSimUnit& Craft, int32 Index, const FVector& Point)
{
	// A run comes in on a shallow dive. A fighter can't stand on its nose, so one too steep over the target flies out to
	// a run-in point first. After the pass it pulls up low, climbs out the far side and turns in again.
	const FCombatRulesDefinition& Rules = World.Rules();
	const FScaleProfileDefinition& Scale = World.Scale();
	const double PullUp = Scale.ToWorldDistance(Rules.StrafePullUpAltitudeMeters);
	const double ClimbTo = Scale.ToWorldDistance(Rules.StrafeClimbAltitudeMeters);
	// A run starts about 25 degrees out and is only given up past 60, so a fighter that turns in a little late still
	// finishes its pass.
	const double MaxDive = FMath::DegreesToRadians(60.0);
	const double RunInDistance = ClimbTo / FMath::Tan(FMath::DegreesToRadians(25.0));
	const FVector Up = World.SpaceFrame.LocalUp(Point);
	const FVector FromPoint = Craft.Position - Point;
	const double Height = FVector::DotProduct(FromPoint, Up);
	FVector Out = FromPoint - Up * Height;
	const double Horizontal = Out.Size();
	Out = Horizontal > 1.0 ? Out / Horizontal : SphereMath::ProjectOnPlaneSafe(Craft.Forward(), Up);

	if (ExtendTimers[Index] <= 0.f && (Height < PullUp || FVector::Distance(Craft.Position, Point) < PullUp)) ExtendTimers[Index] = 30.f; // pull up
	if (ExtendTimers[Index] <= 0.f && FMath::Atan2(Height, Horizontal) > MaxDive) ExtendTimers[Index] = 30.f;             // too steep: set up a run
	if (ExtendTimers[Index] > 0.f)
	{
		if (Height >= ClimbTo * 0.9 && Horizontal >= RunInDistance) ExtendTimers[Index] = 0.f; // far and high enough: turn in
		else
		{
			const double Climb = Height < ClimbTo ? 0.6 : 0.0;
			const FVector Side = (Index % 2 == 0 ? 1.0 : -1.0) * FVector::CrossProduct(Up, Out);
			return CraftSteering::Toward(Craft, Craft.Position + (Out + Up * Climb + Side * 0.15).GetSafeNormal() * 300.0, 1.f, false);
		}
	}
	return CraftSteering::Toward(Craft, Point, 0.85f, false); // straight at it: the usual planet clearance would lift every run
}

bool FSimSquadron::SteerReturn(FSimUnit& Craft, int32 Index, FControlIntent& OutIntent)
{
	FSimUnit* Unit = Carrier();
	if (Unit == nullptr || !Unit->IsAlive())
	{
		OutIntent = CraftSteering::Toward(Craft, Craft.Position + Craft.Forward() * 100.0, 0.5f);
		return true;
	}
	FResolvedBay Bay;
	if (Hangar->GetBay(Bay))
	{
		// With a real bay, come home through its door: go around the hull to a point in front of it, line up and fly in.
		// Once inside the door's frame it sets down on a free berth on the deck and waits there for the next launch.
		const FVector Out = Bay.Mouth.Normal;
		const FVector From = Craft.Position - Bay.Mouth.Center;
		const double Along = FVector::DotProduct(From, Out); // positive = still outside the door
		const double HalfLength = Craft.Definition ? Craft.Definition->LengthMeters * 0.5 : 6.0;
		const bool bSettling = Craft.DockPhase == FSimUnit::EDock::Landing && Craft.DockShipId == Unit->Id;
		const double LatU = FMath::Abs(FVector::DotProduct(From, Bay.Mouth.TangentU));
		const double LatV = FMath::Abs(FVector::DotProduct(From, Bay.Mouth.TangentV));
		// Aboard once landed in the bay or simply past the door inside its frame.
		const bool bInsideBay = Along < -HalfLength * 0.5 && Along > -Bay.Depth && LatU < Bay.Mouth.HalfSize.X && LatV < Bay.Mouth.HalfSize.Y;
		if (Craft.IsDocked() || bInsideBay)
		{
			// Through the door with no room left on the deck: it goes below.
			Craft.DockPhase = FSimUnit::EDock::None;
			Craft.DockShipId = FSimEntityId();
			Members.RemoveAt(Index);
			ExtendTimers.RemoveAt(Index);
			Craft.Squadron = nullptr;
			World.DespawnUnit(Craft);
			if (Members.Num() == 0) Hangar->OnSquadronDocked(*this);
			return false;
		}
		if (bSettling)
		{
			OutIntent = FControlIntent::Zero();
			return true;
		}
		// It goes in nose first and upright to the carrier. That's the shape that has to fit the door.
		FVector UpRef = Unit->Up();
		if (FMath::Abs(FVector::DotProduct(UpRef, Out)) > 0.9) UpRef = Unit->Forward();
		const FQuat SeatRotation = FRotationMatrix::MakeFromXZ(-Out, UpRef).ToQuat();
		// It is only taken in when the whole craft fits the door both as it flies now and as it will sit, and it is already
		// pointing roughly down the opening. Otherwise it keeps flying its approach.
		const double Length = Craft.Definition ? Craft.Definition->LengthMeters : 12.0;
		const double Width = Craft.Definition ? Craft.Definition->WidthMeters : 10.0, Height = Craft.Definition ? Craft.Definition->HeightMeters : 4.0;
		auto HalfAcross = [&](const FVector& Axis)
		{
			const double Seated = 0.5 * (FMath::Abs(FVector::DotProduct(Axis, SeatRotation.GetRightVector())) * Width + FMath::Abs(FVector::DotProduct(Axis, SeatRotation.GetUpVector())) * Height);
			const double Flying = 0.5 * (FMath::Abs(FVector::DotProduct(Axis, Craft.Forward())) * Length
				+ FMath::Abs(FVector::DotProduct(Axis, Craft.Rotation.GetRightVector())) * Width + FMath::Abs(FVector::DotProduct(Axis, Craft.Up())) * Height);
			return FMath::Max(Seated, Flying);
		};
		constexpr double FrameClearance = 1.5;
		const bool bPointingIn = FVector::DotProduct(Craft.Forward(), -Out) > 0.9;
		if (Along < 60.0 && Along > -HalfLength && bPointingIn
			&& LatU < Bay.Mouth.HalfSize.X - HalfAcross(Bay.Mouth.TangentU) - FrameClearance
			&& LatV < Bay.Mouth.HalfSize.Y - HalfAcross(Bay.Mouth.TangentV) - FrameClearance)
		{
			// Lined up with the door: it flies in and sets down on a free berth on the deck, levelling outside a floor door
			// before it rises through, and waits there for the next launch.
			if (Hangar->ParkReturningCraft(Craft))
			{
				Members.RemoveAt(Index);
				ExtendTimers.RemoveAt(Index);
				Craft.Squadron = nullptr;
				if (Members.Num() == 0) Hangar->OnSquadronDocked(*this);
				return false;
			}
			// The deck is full: it flies into the door and goes below.
			const FVector Seat = Bay.Mouth.Center - Out * FMath::Min(Bay.Depth * 0.5, HalfLength + 20.0);
			Craft.DockShipId = Unit->Id;
			Craft.DockSeatLocal = Unit->InverseTransformPoint(Seat);
			Craft.DockSeatRotation = (Unit->Rotation.Inverse() * SeatRotation).GetNormalized();
			Craft.DockStartPosition = Craft.Position;
			Craft.DockStartRotation = Craft.Rotation;
			Craft.DockLandProgress = 0.f;
			Craft.bDockVia = false; // straight up through the door: no wall in the way
			Craft.DockPhase = FSimUnit::EDock::Landing;
			Craft.Motor.Stop();
			OutIntent = FControlIntent::Zero();
			return true;
		}
		// Approach: aim at a point on the line straight out of the door, further out the further off the line the craft is.
		// It swings out in front, settles onto the line and flies down it, from any direction, without circling.
		const float Speed = Craft.Motor.GetCurrentSpeed();
		const double Lateral = (From - Out * Along).Size();
		FVector Aim;
		float Throttle;
		if (Along > -HalfLength)
		{
			const double OutAlongTheLine = FMath::Clamp(FMath::Max(Along - 80.0, 2.0 * Lateral), -10.0, 400.0);
			Aim = Bay.Mouth.Center + Out * OutAlongTheLine;
			const bool bFinal = Hangar->IsOnFinal(Craft.Position);
			Throttle = bFinal ? FMath::Clamp(static_cast<float>(Along / 300.0), 0.3f, 0.8f) : FMath::Clamp(static_cast<float>(From.Size() / 500.0), 0.35f, 1.f);
		}
		else
		{
			// Behind the door's plane - beside, behind or above the hull: head for a point well out in front, offset to the side
			// it is already on, so it comes around the edge of the hull.
			FVector Side = From - Out * Along; // how far off the line it is
			if (Side.SizeSquared() < 1.0) Side = Bay.Mouth.TangentU; // dead on the line: pick a side
			Side = Side.GetSafeNormal();
			const double Clear = static_cast<double>(Unit->BoundingRadius()) + 120.0;
			Aim = Bay.Mouth.Center + Out * 180.0 + Side * Clear;
			Throttle = FMath::Clamp(static_cast<float>(FVector::Distance(Craft.Position, Aim) / 400.0), 0.4f, 1.f);
		}
		// Never aim outside the battle space, a belly bay just above a planet points its line at the ground.
		Aim = World.BattleSpace.ClampInside(CraftSteering::LeadPoint(Craft.Position, Speed, Aim, Unit->GetVelocity()));
		OutIntent = CraftSteering::Toward(Craft, Aim, Throttle);
		return true;
	}

	const FVector Dock = Hangar->GetDockPoint();
	const double Distance = FVector::Distance(Craft.Position, Dock);
	const double DockRadius = FMath::Max(20.0, Unit->Definition->LengthMeters * static_cast<double>(World.Rules().DockDistanceFraction));
	if (Distance <= DockRadius)
	{
		Members.RemoveAt(Index);
		ExtendTimers.RemoveAt(Index);
		Craft.Squadron = nullptr;
		World.DespawnUnit(Craft);
		if (Members.Num() == 0) Hangar->OnSquadronDocked(*this);
		return false;
	}
	OutIntent = CraftSteering::Toward(Craft, Dock, FMath::Clamp(static_cast<float>(Distance / 400.0), 0.35f, 1.f));
	return true;
}

// --- Hangar ---

FSimHangar::FSimHangar(FSimUnit& InCarrier, const FShipDefinition& Definition)
	: Carrier(InCarrier), MaxActive(Definition.HangarCapacity), LaunchInterval(Definition.LaunchIntervalSeconds), Reserves(Definition.HangarReserves)
{
	for (const FName& SquadronId : Definition.HangarSquadronIds)
	{
		const FSquadronDefinition* Squadron = Carrier.World.Content.Find<FSquadronDefinition>(SquadronId);
		if (Squadron && Squadron->Craft) Types.Add(Squadron);
		else UE_LOG(LogTemp, Warning, TEXT("'%s' lists unknown or empty squadron '%s'."), *Definition.Id.ToString(), *SquadronId.ToString());
	}
}

bool FSimHangar::IsOperational() const
{
	return Carrier.IsAlive() && Carrier.ArrivalPhase == EArrivalPhase::None && Carrier.IsHangarFunctional();
}

bool FSimHangar::CanLaunch() const
{
	return IsOperational() && Types.Num() > 0 && ActiveSquadrons.Num() < MaxActive && Reserves != 0 && LaunchCooldown <= 0.f;
}

void FSimHangar::SimStep(float DeltaTime)
{
	if (LaunchCooldown > 0.f) LaunchCooldown -= DeltaTime;
	if (ParkCooldown > 0.f) ParkCooldown -= DeltaTime;
	PruneGone();
	ParkNextFlight();
	if (bAutoLaunch && CanLaunch()) Launch(nullptr);
}

bool FSimHangar::IsDeckBusy() const
{
	for (const FSimUnit* Unit : Carrier.World.GetUnits())
	{
		if (Unit->IsAlive() && Unit->DockShipId == Carrier.Id
			&& (Unit->DockPhase == FSimUnit::EDock::TakeOff || Unit->DockPhase == FSimUnit::EDock::Landing || Unit->DockPhase == FSimUnit::EDock::Catapult))
		{
			return true;
		}
	}
	return false;
}

TArray<FSimUnit*> FSimHangar::GetParkedCraft(const FSquadronDefinition* Type) const
{
	TArray<FSimUnit*> Out;
	for (const FSimEntityId& Id : Parked)
	{
		FSimUnit* Craft = Carrier.World.FindUnit(Id);
		if (Craft == nullptr || !Craft->IsAlive() || !Craft->IsDocked() || Craft->DockShipId != Carrier.Id || Craft->bIsPlayerControlled || Craft->Squadron) continue;
		if (Type != nullptr && Craft->Definition != Type->Craft) continue;
		Out.Add(Craft);
	}
	return Out;
}

const FSquadronDefinition* FSimHangar::GetNextFlightType() const
{
	return Types.Num() > 0 ? Types[NextTypeIndex % Types.Num()] : nullptr;
}

void FSimHangar::ParkNextFlight()
{
	// Forget craft that are gone: shot, or flown off by the player.
	Parked.RemoveAll([this](const FSimEntityId& Id)
	{
		const FSimUnit* Craft = Carrier.World.FindUnit(Id);
		return Craft == nullptr || !Craft->IsAlive() || Craft->DockShipId != Carrier.Id;
	});
	const FSquadronDefinition* Type = GetNextFlightType();
	if (Type == nullptr || Type->Craft == nullptr || Reserves == 0 || ParkCooldown > 0.f || !IsOperational() || Carrier.Definition == nullptr
		|| !Carrier.Definition->HangarBay.HasMouth() || !FSimWorld::FitsThroughDoor(*Type->Craft, Carrier.Definition->HangarBay))
	{
		return;
	}
	int32 OnDeck = GetParkedCraft(Type).Num();
	if (OnDeck >= Type->SquadronSize || IsDeckBusy()) return;
	// Brought up to the deck one a tick until the flight is complete or there's no more room.
	FSimUnit* Craft = Carrier.World.ParkCraft(Carrier, *Type->Craft);
	if (Craft == nullptr) ParkCooldown = 10.f;
	else Parked.Add(Craft->Id);
}

bool FSimHangar::ParkReturningCraft(FSimUnit& Craft)
{
	if (Carrier.Definition == nullptr || Craft.Definition == nullptr || !Carrier.Definition->HangarBay.HasMouth()
		|| !FSimWorld::FitsThroughDoor(*Craft.Definition, Carrier.Definition->HangarBay))
	{
		return false;
	}
	FVector Seat;
	FQuat SeatRotation;
	if (!Carrier.World.FindBerth(Craft, Carrier, Seat, SeatRotation)) return false;
	Carrier.World.BeginBayLanding(Craft, Carrier, Seat, SeatRotation);
	Parked.Add(Craft.Id);
	return true;
}

void FSimHangar::PruneGone()
{
	ActiveSquadrons.RemoveAll([](const FSimSquadron* Squadron) { return Squadron->IsWipedOut(); });
}

FSimSquadron* FSimHangar::Launch(const FSquadronDefinition* Type)
{
	PruneGone();
	if (!CanLaunch()) return nullptr;
	const bool bNext = Type == nullptr;
	if (bNext) Type = Types[NextTypeIndex % Types.Num()];
	// The flight being brought up to the deck waits until it's all there, or all the deck holds.
	if (Type == GetNextFlightType() && Type->Craft != nullptr && Carrier.Definition != nullptr && Carrier.Definition->HangarBay.HasMouth()
		&& FSimWorld::FitsThroughDoor(*Type->Craft, Carrier.Definition->HangarBay) && GetParkedCraft(Type).Num() < Type->SquadronSize && ParkCooldown <= 0.f)
	{
		return nullptr;
	}
	if (Type == GetNextFlightType()) ++NextTypeIndex; // the deck brings up the next type in the rotation
	FVector Position, Direction;
	GetLaunchPose(Position, Direction);
	FSimSquadron* Squadron = nullptr;
	// The flight parked on the deck takes off, one after another, so what is parked on the deck is what launches.
	TArray<FSimUnit*> FromDeck = GetParkedCraft(Type);
	if (FromDeck.Num() > Type->SquadronSize) FromDeck.SetNum(Type->SquadronSize);
	if (FromDeck.Num() > 0)
	{
		// Out of a floor door the flight heads off forward and down, not straight at whatever is below.
		const FVector Heading = FMath::Abs(FVector::DotProduct(Direction, Carrier.Up())) > 0.7 ? (Carrier.Forward() + Direction * 0.5).GetSafeNormal() : Direction;
		Squadron = Carrier.World.FormSquadron(*Type, Carrier.FactionId, Heading, this, FromDeck);
		for (int32 Lane = 0; Lane < FromDeck.Num(); ++Lane)
		{
			Parked.Remove(FromDeck[Lane]->Id);
			Carrier.World.BeginTakeOff(*FromDeck[Lane], Carrier, Lane, 2.5f * Lane);
		}
	}
	else
	{
		// Nothing parked: with a real bay the craft start inside it, one per launch lane, and are flung out through the door.
		TArray<FVector> Starts, Exits;
		FQuat LaneRotation = FQuat::Identity;
		const bool bFromBay = Type->Craft != nullptr && GetLaunchLanes(*Type->Craft, Type->SquadronSize, Starts, Exits, LaneRotation);
		Squadron = Carrier.World.CreateSquadron(*Type, Carrier.FactionId, Position, Direction, this, bFromBay ? &Starts : nullptr, LaneRotation);
		if (Squadron != nullptr && bFromBay)
		{
			const TArray<FSimUnit*>& Craft = Squadron->GetMembers();
			for (int32 i = 0; i < Craft.Num() && i < Starts.Num(); ++i) BeginCatapult(*Craft[i], Starts[i], Exits[i], LaneRotation);
		}
	}
	if (Squadron == nullptr || Squadron->IsWipedOut()) return nullptr;
	ActiveSquadrons.Add(Squadron);
	if (Reserves > 0) --Reserves;
	LaunchCooldown = LaunchInterval;
	return Squadron;
}

void FSimHangar::ResolveBayOnce() const
{
	if (bBayResolved) return;
	bBayResolved = true;
	FResolvedBay Bay;
	bHasBay = Carrier.World.ResolveBay(Carrier, Bay);
	if (!bHasBay) return;
	BayMouthLocal = Carrier.InverseTransformPoint(Bay.Mouth.Center);
	BayNormalLocal = Carrier.InverseTransformDirection(Bay.Mouth.Normal);
	BayULocal = Carrier.InverseTransformDirection(Bay.Mouth.TangentU);
	BayVLocal = Carrier.InverseTransformDirection(Bay.Mouth.TangentV);
	BayHalfSize = Bay.Mouth.HalfSize;
	BayDepth = Bay.Depth;
}

bool FSimHangar::HasBay() const
{
	ResolveBayOnce();
	return bHasBay;
}

bool FSimHangar::GetBay(FResolvedBay& Out) const
{
	ResolveBayOnce();
	if (!bHasBay) return false;
	Out.Mouth.Center = Carrier.TransformPoint(BayMouthLocal);
	Out.Mouth.Normal = Carrier.TransformDirection(BayNormalLocal);
	Out.Mouth.TangentU = Carrier.TransformDirection(BayULocal);
	Out.Mouth.TangentV = Carrier.TransformDirection(BayVLocal);
	Out.Mouth.HalfSize = BayHalfSize;
	Out.Depth = BayDepth;
	return true;
}

bool FSimHangar::GetLaunchLanes(const FShipDefinition& Craft, int32 Count, TArray<FVector>& OutStarts, TArray<FVector>& OutExits, FQuat& OutRotation) const
{
	OutStarts.Reset();
	OutExits.Reset();
	FResolvedBay Bay;
	if (Count <= 0 || !GetBay(Bay)) return false;

	// Craft sit nose out, upright to the carrier - for a belly or top bay, nose toward the bow.
	const FVector Out = Bay.Mouth.Normal;
	FVector UpRef = Carrier.Up();
	if (FMath::Abs(FVector::DotProduct(UpRef, Out)) > 0.9) UpRef = Carrier.Forward();
	OutRotation = FRotationMatrix::MakeFromXZ(Out, UpRef).ToQuat();
	const FVector Right = OutRotation.GetRightVector();
	const FVector Up = OutRotation.GetUpVector();

	// Lanes are spaced across the door so every craft clears the frame and its neighbours, with more rows further back.
	// No lanes if the craft can't pass the door or the bay can't hold them all.
	constexpr double WallClearance = 2.0, LaneGap = 3.0, RowGap = 6.0, EndClearance = 4.0;
	const double Length = Craft.LengthMeters, Width = Craft.WidthMeters, Height = Craft.HeightMeters;
	auto HalfAcross = [&](const FVector& Axis)
	{
		return 0.5 * (FMath::Abs(FVector::DotProduct(Axis, Right)) * Width + FMath::Abs(FVector::DotProduct(Axis, Up)) * Height);
	};
	const double HalfU = HalfAcross(Bay.Mouth.TangentU), HalfV = HalfAcross(Bay.Mouth.TangentV);
	// Small tolerance so an exact fit isn't lost to rounding.
	constexpr double Fit = 1e-6;
	const double SpanU = FMath::Max(0.0, Bay.Mouth.HalfSize.X - HalfU - WallClearance + Fit);
	const double SpanV = FMath::Max(0.0, Bay.Mouth.HalfSize.Y - HalfV - WallClearance + Fit);
	if (Bay.Mouth.HalfSize.X - HalfU - WallClearance < -Fit || Bay.Mouth.HalfSize.Y - HalfV - WallClearance < -Fit) return false;
	const double PitchU = 2.0 * HalfU + LaneGap, PitchV = 2.0 * HalfV + LaneGap;
	const int32 NumU = 1 + FMath::FloorToInt32(2.0 * SpanU / PitchU + Fit);
	const int32 NumV = 1 + FMath::FloorToInt32(2.0 * SpanV / PitchV + Fit);
	const double FirstRow = Length * 0.5 + EndClearance; // depth of the first row behind the door
	const double RowPitch = Length + RowGap;
	const double Room = Bay.Depth - EndClearance - Length * 0.5 - FirstRow;
	if (Room < -Fit) return false;
	const int32 Rows = 1 + FMath::FloorToInt32(FMath::Max(0.0, Room) / RowPitch + Fit);
	if (NumU * NumV * Rows < Count) return false;

	// Lanes in order from the middle of the door outward.
	struct FLane { double U; double V; };
	TArray<FLane> Lanes;
	for (int32 iv = 0; iv < NumV; ++iv)
	{
		for (int32 iu = 0; iu < NumU; ++iu)
		{
			Lanes.Add({ (iu - (NumU - 1) * 0.5) * PitchU, (iv - (NumV - 1) * 0.5) * PitchV });
		}
	}
	Lanes.StableSort([](const FLane& A, const FLane& B) { return A.U * A.U + A.V * A.V < B.U * B.U + B.V * B.V - 1e-9; });

	const double ExitAlong = Length * 0.5 + RowGap; // clear of the door
	for (int32 i = 0; i < Count; ++i)
	{
		const FLane& Lane = Lanes[i % Lanes.Num()];
		const int32 Row = i / Lanes.Num();
		const FVector Lateral = Bay.Mouth.TangentU * Lane.U + Bay.Mouth.TangentV * Lane.V;
		OutStarts.Add(Bay.Mouth.Center - Out * (FirstRow + Row * RowPitch) + Lateral);
		OutExits.Add(Bay.Mouth.Center + Out * ExitAlong + Lateral);
	}
	return true;
}

void FSimHangar::BeginCatapult(FSimUnit& Craft, const FVector& Start, const FVector& Exit, const FQuat& Rotation) const
{
	Craft.DockShipId = Carrier.Id;
	Craft.DockSeatLocal = Carrier.InverseTransformPoint(Start);
	Craft.DockExitLocal = Carrier.InverseTransformPoint(Exit);
	Craft.DockSeatRotation = (Carrier.Rotation.Inverse() * Rotation).GetNormalized();
	Craft.DockStartPosition = Start;
	Craft.DockStartRotation = Rotation;
	Craft.DockLandProgress = 0.f;
	// A steady push so the craft leaves at a good part of its top speed. Longer lanes get a gentler push, so a back row
	// never catches the one ahead.
	const double ExitSpeed = FMath::Max(20.0, 0.6 * static_cast<double>(Craft.Definition ? Craft.Definition->MaxSpeed : 100.f));
	Craft.DockCatapultSeconds = static_cast<float>(FMath::Clamp(2.0 * FVector::Distance(Start, Exit) / ExitSpeed, 0.4, 3.0));
	Craft.DockPhase = FSimUnit::EDock::Catapult;
	Craft.Motor.Stop();
}

bool FSimHangar::IsOnFinal(const FVector& WorldPoint) const
{
	FResolvedBay Bay;
	if (!GetBay(Bay)) return false;
	const FVector From = WorldPoint - Bay.Mouth.Center;
	const double Along = FVector::DotProduct(From, Bay.Mouth.Normal);
	if (Along <= 0.0) return false;
	const double Lateral = (From - Bay.Mouth.Normal * Along).Size();
	// A cone out from the middle of the door, narrow close in so a craft inside it is nearly square to the opening.
	return Lateral <= 0.6 * FMath::Min(Bay.Mouth.HalfSize.X, Bay.Mouth.HalfSize.Y) + 0.35 * Along;
}

void FSimHangar::GetLaunchPose(FVector& OutPosition, FVector& OutDirection) const
{
	FResolvedBay Bay;
	if (GetBay(Bay))
	{
		OutPosition = Bay.Mouth.Center;
		OutDirection = Bay.Mouth.Normal;
		return;
	}
	for (const FSimHardpoint& Hardpoint : Carrier.Hardpoints)
	{
		if (Hardpoint.Type == EHardpointType::Hangar && !Hardpoint.bIsDestroyed)
		{
			OutDirection = Carrier.GetHardpointWorldRotation(Hardpoint).GetForwardVector();
			OutPosition = Carrier.GetHardpointWorldPosition(Hardpoint) + OutDirection * 20.0; // clear of the hull
			return;
		}
	}
	OutDirection = -Carrier.Up();
	const double H = Carrier.Definition ? Carrier.Definition->HeightMeters : 30.0;
	OutPosition = Carrier.Position + OutDirection * (H * 0.5 + 20.0);
}

FVector FSimHangar::GetDockPoint() const
{
	FVector Position, Direction;
	GetLaunchPose(Position, Direction);
	return Position;
}

void FSimHangar::OnSquadronDocked(FSimSquadron& Squadron)
{
	ActiveSquadrons.Remove(&Squadron);
	if (Reserves >= 0) ++Reserves;
}
