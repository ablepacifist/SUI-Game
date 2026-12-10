#include "ShipNavigator.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

void FShipNavigator::SetDestination(const FVector& InDestination, bool bQueue)
{
	if (bQueue && bHasDestination)
	{
		WaypointQueue.Add(InDestination);
		return;
	}
	WaypointQueue.Reset();
	Destination = InDestination;
	bHasDestination = true;
	bAligningOnArrival = false;
	BehindTurnSign = 0;
	ClearGroupSettings();
	if (Unit.Definition != nullptr)
	{
		ArrivalDistance = FMath::Max(10.f, Unit.Definition->LengthMeters * 0.25f);
	}
}

void FShipNavigator::ClearDestination()
{
	bHasDestination = false;
	WaypointQueue.Reset();
	bAligningOnArrival = false;
	BehindTurnSign = 0;
	bHasPlan = false; // dropping the order drops the planned route
	ClearGroupSettings();
}

void FShipNavigator::CopyOrderFrom(const FShipNavigator& Other)
{
	Destination = Other.Destination;
	bHasDestination = Other.bHasDestination;
	ArrivalDistance = Other.ArrivalDistance;
	WaypointQueue = Other.WaypointQueue;
	UpSource = Other.UpSource;
	FixedUp = Other.FixedUp;
	UpLeader = nullptr;
	if (Other.UpSource == EUpSource::FollowUnit)
	{
		if (Other.UpLeader) { UpSource = EUpSource::Fixed; FixedUp = Other.UpLeader->Up(); }
		else UpSource = EUpSource::None;
	}
	bHasArrivalRotation = Other.bHasArrivalRotation;
	ArrivalRotation = Other.ArrivalRotation;
	bAligningOnArrival = Other.bAligningOnArrival;
	SpeedCap = Other.SpeedCap;
	BehindTurnSign = Other.BehindTurnSign;
}

void FShipNavigator::CarryPoints(TFunctionRef<void(FVector&)> Carry)
{
	if (bHasDestination) Carry(Destination);
	for (FVector& Waypoint : WaypointQueue) Carry(Waypoint);
	if (bHasPlan) Carry(PlanGoal);
}

void FShipNavigator::Stop()
{
	ClearDestination();
	Unit.Motor.Stop();
}

void FShipNavigator::SetDesiredUp(const FVector& Up)
{
	UpSource = Up.SizeSquared() > 1e-6 ? EUpSource::Fixed : EUpSource::None;
	FixedUp = Up.GetSafeNormal();
	UpLeader = nullptr;
}

void FShipNavigator::FollowUpOf(FSimUnit* Leader)
{
	UpSource = Leader != nullptr ? EUpSource::FollowUnit : EUpSource::None;
	UpLeader = Leader;
}

void FShipNavigator::SetArrival(const FQuat& Rotation)
{
	bHasArrivalRotation = true;
	ArrivalRotation = Rotation;
}

void FShipNavigator::SetSpeedCap(float MetresPerSecond)
{
	SpeedCap = FMath::Max(0.f, MetresPerSecond);
}

void FShipNavigator::ClearGroupSettings()
{
	UpSource = EUpSource::None;
	UpLeader = nullptr;
	bHasArrivalRotation = false;
	SpeedCap = 0.f;
}

double FShipNavigator::DistanceToDestination() const
{
	return bHasDestination ? FVector::Distance(Unit.Position, Destination) : 0.0;
}

void FShipNavigator::SimStep(float DeltaTime)
{
	if (!Unit.IsAlive() || Unit.Definition == nullptr) return;
	if (Unit.bIsPlayerControlled) return; // the pilot flies it

	if (bAligningOnArrival)
	{
		StepAlign();
		return;
	}
	if (!bHasDestination) return;

	const FVector Position = Unit.Position;
	double Distance = FVector::Distance(Destination, Position);

	if (Distance <= ArrivalDistance)
	{
		if (WaypointQueue.Num() > 0)
		{
			Destination = WaypointQueue[0];
			WaypointQueue.RemoveAt(0);
			Distance = FVector::Distance(Destination, Position);
		}
		else
		{
			bHasDestination = false;
			if (bHasArrivalRotation)
			{
				bAligningOnArrival = true; // turn to the final rotation, engines idle
				StepAlign();
			}
			else
			{
				Unit.Motor.SetIntent(FControlIntent::Zero());
			}
			return;
		}
	}

	// Where to head: straight at the destination, or the next point around a planet in the way.
	FVector Goal = Destination;
	const FSpaceFrame& Frame = Unit.World.SpaceFrame;
	if (Frame.HasBodies())
	{
		const double Clearance = Unit.World.Rules().PlanetRouteClearanceMeters + Unit.Definition->LengthMeters * 0.5;
		Goal = Frame.NextWaypoint(Position, Destination, Clearance);
	}
	FVector DesiredDirection = (Goal - Position).GetSafeNormal();

	// Feel ahead for bodies.
	const FVector Avoid = ComputeObstacleAvoidance();
	if (!Avoid.IsZero())
	{
		DesiredDirection = (DesiredDirection + Avoid * 1.5).GetSafeNormal();
	}

	// Steer by angle in the ship's frame and roll toward the desired up, if any.
	FControlIntent Intent = Steer(DesiredDirection, DesiredUp());

	// Throttle and braking.
	const float Alignment = FMath::Max(0.f, static_cast<float>(FVector::DotProduct(Unit.Forward(), DesiredDirection)));
	// Out of the gravity wells the ship is faster and brakes harder, see FShipMotor::ApplyCruise.
	const float Cruise = static_cast<float>(Unit.World.CruiseMultiplierAt(Position));
	const float Acceleration = FMath::Max(1.f, Unit.Definition->Acceleration * Cruise);
	const float Speed = Unit.Motor.GetCurrentSpeed();
	const float DecelDistance = FMath::Max(ArrivalDistance * 2.f, (Speed * Speed) / (2.f * Acceleration));
	if (Distance < DecelDistance)
	{
		const float Brake = FMath::Clamp(static_cast<float>(Distance) / DecelDistance, 0.f, 1.f);
		Intent.Throttle = FMath::Lerp(0.15f, 1.f, Brake) * Alignment;
	}
	else
	{
		Intent.Throttle = FMath::Lerp(0.35f, 1.f, Alignment);
	}
	if (SpeedCap > 0.f && Unit.Definition->MaxSpeed > 0.f)
	{
		Intent.Throttle = FMath::Min(Intent.Throttle, SpeedCap / Unit.Definition->MaxSpeed);
	}
	Unit.Motor.SetIntent(Intent);
}

void FShipNavigator::StepAlign()
{
	const FVector WantForward = ArrivalRotation.GetForwardVector();
	const FVector WantUp = ArrivalRotation.GetUpVector();
	if (SimMath::AngleDegrees(Unit.Forward(), WantForward) < AlignedDegrees && SimMath::AngleDegrees(Unit.Up(), WantUp) < AlignedDegrees)
	{
		bAligningOnArrival = false;
		bHasArrivalRotation = false;
		Unit.Motor.SetIntent(FControlIntent::Zero());
		return;
	}
	FControlIntent Intent = Steer(WantForward, WantUp);
	Intent.Throttle = 0.f;
	Unit.Motor.SetIntent(Intent);
}

TOptional<FVector> FShipNavigator::DesiredUp() const
{
	switch (UpSource)
	{
	case EUpSource::Fixed: return FixedUp;
	case EUpSource::FollowUnit:
		if (UpLeader != nullptr && UpLeader->IsAlive()) return UpLeader->Up();
		return {};
	default: return {};
	}
}

FControlIntent FShipNavigator::Steer(const FVector& WorldDirection, const TOptional<FVector>& InDesiredUp)
{
	const FCombatRulesDefinition& Rules = Unit.World.Rules();
	const float Gain = Rules.NavigatorSteeringGain;
	// Local axes: X forward, Y right, Z up.
	const FVector Local = Unit.InverseTransformDirection(WorldDirection);
	FControlIntent Intent;

	if (Local.X > 0.0) BehindTurnSign = 0;
	const bool bDeadBehind = Local.X < -0.9 && FMath::Abs(Local.Y) < 0.25 && FMath::Abs(Local.Z) < 0.25;
	if (bDeadBehind || BehindTurnSign != 0)
	{
		// Pick a side once - the one the target leans to, else right - and keep turning until it's in front.
		if (BehindTurnSign == 0) BehindTurnSign = Local.Y < 0.0 ? -1 : 1;
		if (Local.X < 0.0)
		{
			Intent.Yaw = BehindTurnSign;
			Intent.Pitch = FMath::Clamp(static_cast<float>(-FMath::Atan2(Local.Z, FMath::Max(0.2, FMath::Abs(Local.X)))) * Gain, -1.f, 1.f);
		}
	}
	if (BehindTurnSign == 0 || Local.X >= 0.0)
	{
		Intent.Yaw = FMath::Clamp(static_cast<float>(FMath::Atan2(Local.Y, Local.X)) * Gain, -1.f, 1.f);
		const double Horizontal = FMath::Sqrt(Local.Y * Local.Y + Local.X * Local.X);
		Intent.Pitch = FMath::Clamp(static_cast<float>(-FMath::Atan2(Local.Z, Horizontal)) * Gain, -1.f, 1.f);
	}

	if (InDesiredUp.IsSet())
	{
		const FVector Forward = Unit.Forward();
		const FVector Target = SimMath::ProjectOnPlane(InDesiredUp.GetValue(), Forward);
		if (Target.SizeSquared() > 1e-6)
		{
			const double RollError = SphereMath::SignedAngleAround(Unit.Up(), Target, Forward);
			Intent.Roll = FMath::Clamp(static_cast<float>(FMath::DegreesToRadians(RollError)) * Rules.NavigatorUpAlignGain, -1.f, 1.f);
		}
	}
	return Intent;
}

FVector FShipNavigator::ComputeObstacleAvoidance() const
{
	const float Feeler = FMath::Max(50.f, Unit.Definition->LengthMeters * 1.5f);
	const float Radius = FMath::Max(5.f, Unit.Definition->WidthMeters * 0.4f);

	const FSpaceFrame& Frame = Unit.World.SpaceFrame;
	int32 Index;
	if (Frame.SegmentHitsBody(Unit.Position, Unit.Position + Unit.Forward() * Feeler, Radius, Index))
	{
		const FVector Away = Unit.Position - Frame.GetBodies()[Index].Position;
		return Away.SizeSquared() > 1e-6 ? Away.GetSafeNormal() : -Unit.Forward();
	}
	return FVector::ZeroVector;
}
