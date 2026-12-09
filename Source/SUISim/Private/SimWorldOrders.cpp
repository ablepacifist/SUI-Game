#include "SimWorld.h"
#include "HAL/PlatformTime.h"
#include "Math/RotationMatrix.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SUISimModule.h"
#include "SpacePlanner.h"
#include "SphereMath.h"

void FSimWorld::PlanAndSetDestination(FSimUnit& Unit, const FVector& Goal)
{
	// How far the route keeps from a hull: the mover's half thickness plus a margin. The full bounding radius of a big
	// ship swallows the goal and leaves no route. The planner only picks the side. Avoidance and contacts do the rest.
	const double Clearance = (Unit.Definition ? FMath::Max(Unit.Definition->WidthMeters, Unit.Definition->HeightMeters) * 0.5 : static_cast<double>(Unit.BoundingRadius())) + 30.0;
	TArray<FVector> Waypoints;
	FSpacePlanner::PlanPath(*this, Unit, Goal, Clearance, Waypoints);
	if (Waypoints.Num() == 0)
	{
		Unit.Navigator.SetDestination(Goal, false);
	}
	else
	{
		Unit.Navigator.SetDestination(Waypoints[0], false);
		for (int32 i = 1; i < Waypoints.Num(); ++i) Unit.Navigator.SetDestination(Waypoints[i], true);
	}
	Unit.Navigator.SetPlan(Goal, Clock.CurrentTick);
}

void FSimWorld::RevalidatePlan(FSimUnit& Unit)
{
	if (!Unit.Navigator.HasPlan()) return;
	if (!Unit.Navigator.HasDestination()) { Unit.Navigator.ClearPlan(); return; } // arrived

	const double Clearance = (Unit.Definition ? FMath::Max(Unit.Definition->WidthMeters, Unit.Definition->HeightMeters) * 0.5 : static_cast<double>(Unit.BoundingRadius())) + 30.0;
	FSimEntityId Blocker;
	// Only replan when the current leg is actually blocked. Re-issuing a clear destination would reset the navigator
	// every tick and make the real path drift from the predicted one.
	if (!FSpacePlanner::SegmentClear(*this, Unit.Id, Unit.Position, Unit.Navigator.GetDestination(), Clearance, Blocker))
	{
		PlanAndSetDestination(Unit, Unit.Navigator.GetPlanGoal());
	}
}

namespace
{
	// A slot that counts toward guns brought to bear. With bMainOnly point defence is left out, unless that's all the
	// ship has.
	bool IsBatteryGun(const FSimHardpoint& Hardpoint, bool bMainOnly)
	{
		if (Hardpoint.Type != EHardpointType::Weapon || Hardpoint.bIsDestroyed || Hardpoint.Weapon == nullptr) return false;
		return !bMainOnly || Hardpoint.Weapon->TargetPriority != ETargetPriority::AntiFighter;
	}

	bool HasMainBattery(const FSimUnit& Unit)
	{
		for (const FSimHardpoint& Hardpoint : Unit.Hardpoints) if (IsBatteryGun(Hardpoint, true)) return true;
		return false;
	}

	// Guns that could bear on a target in this ship-local direction, checked against each slot's arc a few degrees
	// inside the edge so the guns keep bearing as the target drifts. OutFacing adds up how squarely each gun's hull
	// surface faces the target.
	int32 CountGunsBearing(const FSimUnit& Unit, const FVector& TargetDirectionLocal, bool bMainOnly, double* OutFacing = nullptr)
	{
		int32 Count = 0;
		double Facing = 0.0;
		const FVector Direction = TargetDirectionLocal.GetSafeNormal();
		for (const FSimHardpoint& Hardpoint : Unit.Hardpoints)
		{
			if (!IsBatteryGun(Hardpoint, bMainOnly)) continue;
			const FVector Local = Hardpoint.LocalRotation.UnrotateVector(Direction); // into the mount frame
			const float Yaw = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X)));
			const float Elev = static_cast<float>(FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Local.Z, -1.0, 1.0))));
			const float YawSpan = Hardpoint.YawMaxDeg - Hardpoint.YawMinDeg;
			const float YawMargin = YawSpan >= 359.f ? 0.f : FMath::Min(5.f, YawSpan * 0.25f); // a turret that turns all the way round has no edge
			const float PitchMargin = FMath::Min(5.f, (Hardpoint.PitchMaxDeg - Hardpoint.PitchMinDeg) * 0.25f);
			if (Yaw >= Hardpoint.YawMinDeg + YawMargin && Yaw <= Hardpoint.YawMaxDeg - YawMargin
				&& Elev >= Hardpoint.PitchMinDeg + PitchMargin && Elev <= Hardpoint.PitchMaxDeg - PitchMargin)
			{
				++Count;
				Facing += Local.Z;
			}
		}
		if (OutFacing != nullptr) *OutFacing = Facing;
		return Count;
	}

	// How far the target's hull reaches from its centre in a direction, using its real boxes.
	double HullExtentToward(const FSimUnit& Target, const FVector& Direction)
	{
		const double Fallback = Target.Definition ? Target.Definition->LengthMeters * 0.5 : 0.0;
		if (Target.Definition == nullptr || Direction.IsNearlyZero()) return Fallback;
		const double Far = static_cast<double>(Target.BoundingRadius()) + 10.0;
		double Distance;
		FVector Point;
		if (!FProjectileSystem::SweepUnit(Target, Target.Position + Direction * Far, -Direction * Far, 0.0, Distance, Point)) return Fallback;
		return FMath::Clamp(Far - Distance, 0.0, Far);
	}
}

int32 FSimWorld::BestBearingFacing(const FSimUnit& Ship, FVector& OutTargetDirectionLocal)
{
	// Try each facing - level and 20 degrees up and down. Bow, beam, quarter, stern - and keep the one that bears the most
	// guns. On a tie prefer the one that turns the guns' side of the hull toward the target, then the earlier one.
	static const double Elevations[] = { 0.0, 20.0, -20.0 };
	static const double Yaws[] = { 0.0, 90.0, -90.0, 45.0, -45.0, 135.0, -135.0, 180.0 };
	const bool bMainOnly = HasMainBattery(Ship);
	int32 Best = -1;
	double BestFacing = 0.0;
	OutTargetDirectionLocal = FVector::XAxisVector;
	for (const double ElevationDegrees : Elevations)
	{
		const double E = FMath::DegreesToRadians(ElevationDegrees);
		for (const double YawDegrees : Yaws)
		{
			const double Y = FMath::DegreesToRadians(YawDegrees);
			const FVector Direction(FMath::Cos(E) * FMath::Cos(Y), FMath::Cos(E) * FMath::Sin(Y), FMath::Sin(E));
			double Facing = 0.0;
			const int32 Count = CountGunsBearing(Ship, Direction, bMainOnly, &Facing);
			if (Count > Best || (Count == Best && Facing > BestFacing + 1e-3))
			{
				Best = Count;
				BestFacing = Facing;
				OutTargetDirectionLocal = Direction;
			}
		}
	}
	return FMath::Max(0, Best);
}

bool FSimWorld::OrbitsToBroadside(const FSimUnit& Ship)
{
	if (Ship.Definition == nullptr || !Ship.Definition->bPrefersBroadside || SuiSim::IsSmallCraft(Ship.Definition->ShipClass)) return false;
	// Circle only when a beam bears more guns than the bow. A ship whose forward tubes make it stronger nose-on would
	// leave guns silent by circling.
	const bool bMainOnly = HasMainBattery(Ship);
	// Turrets that turn all the way round bear the same from bow and beam, so those ships hold instead.
	const int32 Bow = CountGunsBearing(Ship, FVector::XAxisVector, bMainOnly);
	const int32 Beam = FMath::Max(CountGunsBearing(Ship, FVector::YAxisVector, bMainOnly), CountGunsBearing(Ship, -FVector::YAxisVector, bMainOnly));
	return Beam > Bow;
}

FVector FSimWorld::ComputeStandOffPoint(const FSimUnit& Attacker, const FSimUnit& Target) const
{
	const FVector TargetPosition = Target.Position;
	FVector FromTarget = Attacker.Position - TargetPosition;
	if (FromTarget.SizeSquared() < 1e-4) FromTarget = -Target.Forward();

	const double TargetRadius = Target.Definition ? Target.Definition->LengthMeters * 0.5 : 0.0;
	const double WeaponRange = Scale().ToWorldDistance(Attacker.GetMinWeaponRangeMeters());
	const double StandOff = WeaponRange > 0.0 ? TargetRadius + WeaponRange * Rules().AttackStandOffFraction : TargetRadius * 1.5;

	const bool bBlocked = SpaceFrame.HasBodies() && SpaceFrame.IsOccluded(Attacker.Position, TargetPosition);
	if (FromTarget.Size() <= StandOff && !bBlocked)
	{
		return Attacker.Position; // in range: hold
	}

	FVector Point = TargetPosition + FromTarget.GetSafeNormal() * StandOff;
	if (SpaceFrame.HasBodies() && (SpaceFrame.IsOccluded(Point, TargetPosition) || !BattleSpace.ClampToShell(Point).Equals(Point, 1e-6)))
	{
		// The straight spot is inside or behind a body: go round to our side of the target, at its altitude.
		Point = SpaceFrame.MoveAlong(TargetPosition, SpaceFrame.TangentToward(TargetPosition, Attacker.Position), StandOff);
	}
	return BattleSpace.ClampToShell(Point);
}

FVector FSimWorld::ComputeAttackPosition(const FSimUnit& Attacker, const FSimUnit& Target) const
{
	const FVector TargetPosition = Target.Position;
	const double TargetRadius = Target.Definition ? Target.Definition->LengthMeters * 0.5 : 0.0;
	const double WeaponRange = Scale().ToWorldDistance(Attacker.GetMinWeaponRangeMeters());

	// The firing position is at the target's altitude on our side, so a ship above or below flies level with it.
	const FVector Up = SpaceFrame.LocalUp(TargetPosition);
	FVector Horizontal = Attacker.Position - TargetPosition;
	Horizontal -= Up * FVector::DotProduct(Horizontal, Up);
	if (Horizontal.SizeSquared() < 1.0)
	{
		Horizontal = Attacker.Forward();
		Horizontal -= Up * FVector::DotProduct(Horizontal, Up);
	}
	Horizontal = Horizontal.GetSafeNormal();
	if (Horizontal.IsNearlyZero()) Horizontal = SphereMath::AnyPerpendicular(Up); // straight overhead: any side

	// Go round a body if it blocks the line to the target.
	if (SpaceFrame.HasBodies() && SpaceFrame.IsOccluded(Attacker.Position, TargetPosition)) return ComputeStandOffPoint(Attacker, Target);

	// Measure the stand-off from the target's hull on our side, like weapon range, never so close that the hulls could
	// touch while turning.
	const double OwnRadius = Attacker.Definition ? Attacker.Definition->LengthMeters * 0.5 : 0.0;
	double StandOff = TargetRadius * 1.5;
	if (WeaponRange > 0.0)
	{
		StandOff = FMath::Max(HullExtentToward(Target, Horizontal) + WeaponRange * Rules().AttackStandOffFraction, TargetRadius + OwnRadius + 50.0);
	}

	// Broadside ships circle slowly with a beam on the target. Everyone else holds at the firing point.
	if (OrbitsToBroadside(Attacker))
	{
		const FVector Tangent = FVector::CrossProduct(Up, Horizontal).GetSafeNormal();
		const FVector Ahead = (Horizontal + Tangent * 0.35).GetSafeNormal();
		return BattleSpace.ClampToShell(TargetPosition + Ahead * StandOff);
	}

	// Hold once near the firing point, but never so far that the shortest gun is out of range.
	const FVector FiringPoint = BattleSpace.ClampToShell(TargetPosition + Horizontal * StandOff);
	const double RangeSlack = WeaponRange > 0.0 ? FMath::Max(50.0, WeaponRange * (1.0 - Rules().AttackStandOffFraction) * 0.75) : TargetRadius + 50.0;
	const double HoldRadius = FMath::Min(TargetRadius + 50.0, RangeSlack);
	return FVector::DistSquared(Attacker.Position, FiringPoint) < HoldRadius * HoldRadius ? Attacker.Position : FiringPoint;
}

FQuat FSimWorld::ComputeBearingRotation(const FSimUnit& Attacker, const FSimUnit& Target) const
{
	// Use the real line to the target, not one flattened to our horizon: on a round world a distant target is well below
	// the horizon and a level ship can't depress its guns enough. Turn so the target lies where the most guns bear.
	const FVector ToTarget = Target.Position - Attacker.Position;
	if (ToTarget.SizeSquared() < 1e-4) return Attacker.Rotation;
	const FVector Direction = ToTarget.GetSafeNormal();

	FVector TargetDirectionLocal;
	BestBearingFacing(Attacker, TargetDirectionLocal);

	// World side: X along the line to the target, Z the local up made square to it.
	FVector Up = SpaceFrame.LocalUp(Attacker.Position);
	FVector WorldZ = Up - Direction * FVector::DotProduct(Up, Direction);
	if (WorldZ.SizeSquared() < 1e-4)
	{
		Up = Attacker.Up();
		WorldZ = Up - Direction * FVector::DotProduct(Up, Direction);
		if (WorldZ.SizeSquared() < 1e-4) return Attacker.Rotation;
	}
	// Ship side: X along the chosen facing, Z the ship's up made square to it.
	FVector LocalZ = FVector::ZAxisVector - TargetDirectionLocal * TargetDirectionLocal.Z;
	if (LocalZ.SizeSquared() < 1e-4) LocalZ = FVector::XAxisVector;

	const FQuat WorldFrame = FRotationMatrix::MakeFromXZ(Direction, WorldZ).ToQuat();
	const FQuat ShipFrame = FRotationMatrix::MakeFromXZ(TargetDirectionLocal, LocalZ).ToQuat();
	return (WorldFrame * ShipFrame.Inverse()).GetNormalized();
}
