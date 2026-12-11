#include "SimTurret.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

FSimTurret::FSimTurret(FSimUnit& InParent, FSimHardpoint& InHardpoint, int32 StaggerIndex)
	: Parent(InParent), Hardpoint(InHardpoint), Weapon(InHardpoint.Weapon)
{
	RetargetCountdown = StaggerIndex % Parent.World.Rules().GetTurretRetargetIntervalTicks();
}

void FSimTurret::SetTarget(FSimUnit* Target, FName HardpointSlotId)
{
	OrderedTarget = Target;
	OrderedHardpoint = Target ? HardpointSlotId : NAME_None;
	if (Target == nullptr)
	{
		CurrentTarget = nullptr;
		CurrentHardpoint = NAME_None;
	}
}

FVector FSimTurret::MountPosition() const { return Parent.GetHardpointWorldPosition(Hardpoint); }
FQuat FSimTurret::MountRotation() const { return Parent.GetHardpointWorldRotation(Hardpoint); }

float FSimTurret::EffectiveRange() const
{
	if (Weapon == nullptr) return 0.f;
	float Range = Parent.World.Scale().ToWorldDistance(Weapon->RangeMeters);
	if (!Parent.AreSensorsFunctional()) Range *= Parent.World.Rules().SensorDestroyedRangeMultiplier;
	return Range * Parent.GetModifiers().RangeMultiplier;
}

double FSimTurret::ProjectileSpeed() const
{
	return Weapon && Weapon->ProjectileDefinition ? Parent.World.Scale().ToWorldSpeed(Weapon->ProjectileDefinition->Speed) : 0.0;
}

bool FSimTurret::IsSecondaryWeapon() const { return Weapon && Weapon->ProjectileDefinition && Weapon->ProjectileDefinition->bIsHoming; }
bool FSimTurret::IsPointDefence() const { return Weapon && Weapon->TargetPriority == ETargetPriority::AntiFighter; }

bool FSimTurret::CanInterceptOrdnance() const
{
	return Weapon != nullptr && !Hardpoint.bIsDestroyed && !Parent.WeaponsOffline()
		&& IsPointDefence() && !IsSecondaryWeapon();
}

bool FSimTurret::TryInterceptAt(const FVector& WorldPoint)
{
	if (!CanInterceptOrdnance() || InterceptCooldown > 0.f) return false;
	const FVector Mount = MountPosition();
	const double Range = EffectiveRange();
	if (FVector::DistSquared(WorldPoint, Mount) > Range * Range) return false;
	// Point defence covers all round: only range and line of sight matter.
	const FSpaceFrame& Frame = Parent.World.SpaceFrame;
	if (Frame.HasBodies() && Frame.IsOccluded(Mount, WorldPoint)) return false;
	InterceptCooldown = 1.f / FMath::Max(0.01f, Weapon->FireRateRoundsPerSec); // the gun takes its shot, hit or miss
	return Parent.World.Random.NextFloat() < Parent.World.Rules().PointDefenceInterceptChance;
}

void FSimTurret::GetMountAngles(const FVector& WorldDirection, float& OutYaw, float& OutElevation) const
{
	const FVector Local = MountRotation().UnrotateVector(WorldDirection.GetSafeNormal()); // X forward, Y right, Z up
	OutYaw = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(Local.Y, Local.X)));
	OutElevation = static_cast<float>(FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Local.Z, -1.0, 1.0))));
}

bool FSimTurret::IsWithinArc(const FVector& WorldPoint) const
{
	float Yaw, Elevation;
	GetMountAngles(WorldPoint - MountPosition(), Yaw, Elevation);
	return Yaw >= Hardpoint.YawMinDeg && Yaw <= Hardpoint.YawMaxDeg && Elevation >= Hardpoint.PitchMinDeg && Elevation <= Hardpoint.PitchMaxDeg;
}

FVector FSimTurret::GetTargetPoint(const FSimUnit& Target, FName HardpointSlotId)
{
	if (!HardpointSlotId.IsNone())
	{
		const FSimHardpoint* Hardpoint = Target.FindHardpoint(HardpointSlotId);
		if (Hardpoint && !Hardpoint->bIsDestroyed) return Target.GetHardpointAimPoint(*Hardpoint);
	}
	return Target.Position;
}

bool FSimTurret::ShotReachesHull(const FSimUnit& Target, const FVector& Mount, const FVector& AimPoint, double Range)
{
	// In range means a shot at the aim point reaches the target's hull within range. Measuring to the centre left big
	// ships out of range while their hull was right there.
	const FVector ToAim = AimPoint - Mount;
	if (ToAim.SizeSquared() <= Range * Range) return true; // the aim point itself is in range
	const double Reach = Range + Target.BoundingRadius();
	if (FVector::DistSquared(Target.Position, Mount) > Reach * Reach) return false; // no part of the hull can be in range
	double Distance;
	FVector HitPoint;
	return FProjectileSystem::SweepUnit(Target, Mount, ToAim.GetSafeNormal() * Range, 0.0, Distance, HitPoint);
}

bool FSimTurret::CanEngage(const FSimUnit* Target, FName HardpointSlotId) const
{
	if (Target == nullptr || !Target->IsTargetable() || Target == &Parent) return false;
	// Anti-capital homing ordnance, torpedoes, is never spent on fighters, bombers or interceptors.
	if (IsSecondaryWeapon() && Weapon->TargetPriority == ETargetPriority::AntiCapital
		&& Target->Definition && SuiSim::IsSmallCraft(Target->Definition->ShipClass)) return false;

	const FVector Point = GetTargetPoint(*Target, HardpointSlotId);
	const FVector Mount = MountPosition();
	const double Range = EffectiveRange();
	if (!ShotReachesHull(*Target, Mount, Point, Range)) return false;
	if (!IsWithinArc(Point)) return false;
	return !LineOfFireBlocked(Point);
}

bool FSimTurret::LineOfFireBlocked(const FVector& Point) const
{
	// No shot through a planet, moon or asteroid, or into our own side's planetary shield, which would stop it. Shots at
	// an enemy's shield still go, they light it up.
	const FVector Mount = MountPosition();
	const FVector ToPoint = Point - Mount;
	const FSpaceFrame& Frame = Parent.World.SpaceFrame;
	// The point may lie on a surface, so the planet test stops just short of it.
	if (Frame.HasBodies() && ToPoint.SizeSquared() > 25.0 && Frame.IsOccluded(Mount, Point - ToPoint.GetSafeNormal() * 5.0)) return true;
	double DomeDistance;
	int32 DomeIndex;
	return Parent.World.ShieldStopsShot(Mount, ToPoint, DomeDistance, DomeIndex) && Parent.World.GetPlanetaryShields()[DomeIndex].Owner == Parent.FactionId;
}

void FSimTurret::GroundAimStep(float DeltaTime)
{
	if (!Parent.bHasGroundAim || Parent.bIsPlayerControlled || IsSecondaryWeapon()) return; // torpedoes are for ships
	const FVector Point = Parent.GroundAimPoint;
	float TargetYaw, TargetElevation;
	GetMountAngles(Point - MountPosition(), TargetYaw, TargetElevation);
	const float ClampedYaw = FMath::Clamp(TargetYaw, Hardpoint.YawMinDeg, Hardpoint.YawMaxDeg);
	const float ClampedElevation = FMath::Clamp(TargetElevation, Hardpoint.PitchMinDeg, Hardpoint.PitchMaxDeg);
	const float Track = Weapon->TurretTrackingSpeedDeg * DeltaTime;
	CurrentYaw = SimMath::MoveTowards(CurrentYaw, ClampedYaw, Track);
	CurrentPitch = SimMath::MoveTowards(CurrentPitch, ClampedElevation, Track);
	const bool bInArc = FMath::IsNearlyEqual(ClampedYaw, TargetYaw, 1e-5f) && FMath::IsNearlyEqual(ClampedElevation, TargetElevation, 1e-5f);
	const float Tolerance = Parent.World.Rules().TurretAimToleranceDeg;
	const bool bAligned = FMath::Abs(CurrentYaw - TargetYaw) <= Tolerance && FMath::Abs(CurrentPitch - TargetElevation) <= Tolerance;
	const double Range = EffectiveRange();
	const bool bInRange = FVector::DistSquared(Point, MountPosition()) <= Range * Range;
	if (bInArc && bAligned && bInRange && CooldownTimer <= 0.f && SalvoRemaining == 0 && Weapon->ProjectileDefinition && !LineOfFireBlocked(Point)) StartSalvo();
}

void FSimTurret::SimStep(float DeltaTime)
{
	if (!Parent.IsAlive() || Parent.WeaponsOffline() || Hardpoint.bIsDestroyed || Weapon == nullptr) return;

	if (CooldownTimer > 0.f) CooldownTimer -= DeltaTime;
	if (InterceptCooldown > 0.f) InterceptCooldown -= DeltaTime;

	// Finish a salvo already in progress, even if the target just died.
	if (SalvoRemaining > 0)
	{
		SalvoTimer -= DeltaTime;
		while (SalvoRemaining > 0 && SalvoTimer <= 0.f)
		{
			FireOne();
			--SalvoRemaining;
			SalvoTimer += FMath::Max(0.0001f, Weapon->SalvoDelaySeconds);
		}
	}

	if (Parent.bIsPlayerControlled)
	{
		if (!Parent.IsCapitalShip())
		{
			ManualStep();
			return;
		}
		if (!IsPointDefence())
		{
			CapitalManualStep(DeltaTime);
			return;
		}
		ManualState = EManualTurretState::Automatic; // point defence carries on below
	}
	else
	{
		ManualState = EManualTurretState::Idle;
	}

	if (Parent.FireStance == EFireStance::HoldFire)
	{
		CurrentTarget = nullptr;
		return;
	}

	UpdateTargeting();
	if (CurrentTarget == nullptr)
	{
		GroundAimStep(DeltaTime);
		return;
	}

	// ReturnFire: only shoot back after being attacked, unless this is the ordered target.
	const bool bIsOrdered = CurrentTarget == OrderedTarget;
	const FCombatRulesDefinition& Rules = Parent.World.Rules();
	if (Parent.FireStance == EFireStance::ReturnFire && !bIsOrdered && !Parent.WasDamagedWithin(Rules.ReturnFireWindowSeconds)) return;

	// Track the intercept point within arcs.
	float TargetYaw, TargetElevation;
	GetMountAngles(ComputeLeadTargetPosition() - MountPosition(), TargetYaw, TargetElevation);
	const float ClampedYaw = FMath::Clamp(TargetYaw, Hardpoint.YawMinDeg, Hardpoint.YawMaxDeg);
	const float ClampedElevation = FMath::Clamp(TargetElevation, Hardpoint.PitchMinDeg, Hardpoint.PitchMaxDeg);
	const float Track = Weapon->TurretTrackingSpeedDeg * DeltaTime;
	CurrentYaw = SimMath::MoveTowards(CurrentYaw, ClampedYaw, Track);
	CurrentPitch = SimMath::MoveTowards(CurrentPitch, ClampedElevation, Track);

	// Fire only when the aim point is genuinely inside the arc, not just the clamped edge, and aligned.
	const bool bInArc = FMath::IsNearlyEqual(ClampedYaw, TargetYaw, 1e-5f) && FMath::IsNearlyEqual(ClampedElevation, TargetElevation, 1e-5f);
	const float Tolerance = Rules.TurretAimToleranceDeg;
	const bool bAligned = FMath::Abs(CurrentYaw - TargetYaw) <= Tolerance && FMath::Abs(CurrentPitch - TargetElevation) <= Tolerance;
	if (bInArc && bAligned && CooldownTimer <= 0.f && SalvoRemaining == 0 && Weapon->ProjectileDefinition) StartSalvo();
}

void FSimTurret::StartSalvo()
{
	CooldownTimer = 1.f / FMath::Max(0.01f, Weapon->FireRateRoundsPerSec);
	SalvoRemaining = FMath::Max(1, Weapon->SalvoCount);
	FireOne();
	--SalvoRemaining;
	SalvoTimer = FMath::Max(0.0001f, Weapon->SalvoDelaySeconds);
}

void FSimTurret::ManualStep()
{
	// Player-flown small craft: guns fire along the nose, bending toward the locked target's lead point inside the aim
	// assist cone. Homing weapons fired with a lock home on it.
	FSimUnit* Lock = Parent.PlayerTarget;
	CurrentTarget = Lock && Lock->IsAlive() ? Lock : nullptr;
	CurrentHardpoint = NAME_None;

	float Yaw = 0.f, Elevation = 0.f;
	if (CurrentTarget && !IsSecondaryWeapon())
	{
		const FVector Aim = ComputeLeadTargetPosition();
		float Y, E;
		GetMountAngles(Aim - MountPosition(), Y, E);
		const float Assist = Parent.World.Rules().PlayerAimAssistDeg;
		const double Range = EffectiveRange();
		if (FMath::Abs(Y) <= Assist && FMath::Abs(E) <= Assist && FVector::DistSquared(Aim, MountPosition()) <= Range * Range)
		{
			Yaw = Y;
			Elevation = E;
		}
	}
	CurrentYaw = FMath::Clamp(Yaw, Hardpoint.YawMinDeg, Hardpoint.YawMaxDeg);
	CurrentPitch = FMath::Clamp(Elevation, Hardpoint.PitchMinDeg, Hardpoint.PitchMaxDeg);

	const bool bTrigger = IsSecondaryWeapon() ? Parent.bPlayerSecondaryFire : Parent.bPlayerPrimaryFire;
	if (bTrigger && CooldownTimer <= 0.f && SalvoRemaining == 0 && Weapon->ProjectileDefinition) StartSalvo();
}

void FSimTurret::CapitalManualStep(float DeltaTime)
{
	// Player-flown capital ship: turrets that can bear on the crosshair point turn onto it and fire while the trigger is
	// held. On or near the locked ship they lead it, and homing weapons home on it.
	CurrentHardpoint = NAME_None;
	CurrentTarget = nullptr;
	if (!Parent.bHasPlayerAimPoint)
	{
		ManualState = EManualTurretState::Idle;
		return;
	}

	const FVector Mount = MountPosition();
	FVector Aim = Parent.PlayerAimPoint;
	FSimUnit* Locked = Parent.PlayerTarget;
	if (Locked && Locked->IsAlive() && Locked->Definition)
	{
		const FVector ToLocked = Locked->Position - Mount;
		const FShipDefinition& ShipDefinition = *Locked->Definition;
		const double Radius = 0.5 * FMath::Max(ShipDefinition.LengthMeters, FMath::Max(ShipDefinition.WidthMeters, ShipDefinition.HeightMeters));
		const double Near = FMath::RadiansToDegrees(FMath::Atan2(Radius, FMath::Max(1.0, ToLocked.Size()))) + 2.0;
		if (SimMath::AngleDegrees(Aim - Mount, ToLocked) <= Near)
		{
			CurrentTarget = Locked;
			if (!IsSecondaryWeapon()) Aim = ComputeLeadTargetPosition();
		}
		else if (IsSecondaryWeapon())
		{
			CurrentTarget = Locked; // torpedoes launched with a lock still home on it
		}
	}

	const FVector ToAim = Aim - Mount;
	float Yaw, Elevation;
	GetMountAngles(ToAim, Yaw, Elevation);
	const bool bInArc = Yaw >= Hardpoint.YawMinDeg && Yaw <= Hardpoint.YawMaxDeg && Elevation >= Hardpoint.PitchMinDeg && Elevation <= Hardpoint.PitchMaxDeg;
	const double Range = EffectiveRange();
	const bool bInRange = ToAim.SizeSquared() <= Range * Range;
	// The aim point may be on a planet's surface, so test the line to just short of it.
	const FSpaceFrame& Frame = Parent.World.SpaceFrame;
	const bool bBlocked = Frame.HasBodies() && ToAim.SizeSquared() > 1.0 && Frame.IsOccluded(Mount, Aim - ToAim.GetSafeNormal() * 5.0);

	const float Step = Weapon->TurretTrackingSpeedDeg * DeltaTime;
	CurrentYaw = SimMath::MoveTowards(CurrentYaw, FMath::Clamp(Yaw, Hardpoint.YawMinDeg, Hardpoint.YawMaxDeg), Step);
	CurrentPitch = SimMath::MoveTowards(CurrentPitch, FMath::Clamp(Elevation, Hardpoint.PitchMinDeg, Hardpoint.PitchMaxDeg), Step);

	const float Tolerance = Parent.World.Rules().TurretAimToleranceDeg;
	const bool bAligned = FMath::Abs(CurrentYaw - Yaw) <= Tolerance && FMath::Abs(CurrentPitch - Elevation) <= Tolerance;
	const bool bLoaded = CooldownTimer <= 0.f && SalvoRemaining == 0;

	if (!bInArc) ManualState = EManualTurretState::OutOfArc;
	else if (bBlocked) ManualState = EManualTurretState::Blocked;
	else if (!bInRange) ManualState = EManualTurretState::OutOfRange;
	else if (!bAligned) ManualState = EManualTurretState::Slewing;
	else ManualState = bLoaded ? EManualTurretState::Ready : EManualTurretState::Reloading;

	const bool bTrigger = IsSecondaryWeapon() ? Parent.bPlayerSecondaryFire : Parent.bPlayerPrimaryFire;
	if (bTrigger && ManualState == EManualTurretState::Ready && Weapon->ProjectileDefinition) StartSalvo();
}

void FSimTurret::UpdateTargeting()
{
	if (OrderedTarget && !OrderedTarget->IsAlive())
	{
		OrderedTarget = nullptr;
		OrderedHardpoint = NAME_None;
	}
	// Prefer the ordered target whenever this turret can bear on it.
	if (OrderedTarget && CanEngage(OrderedTarget, OrderedHardpoint))
	{
		CurrentTarget = OrderedTarget;
		CurrentHardpoint = OrderedHardpoint;
		return;
	}
	// Keep the current target while it stays engageable.
	if (CurrentTarget && !CanEngage(CurrentTarget, CurrentHardpoint))
	{
		CurrentTarget = nullptr;
		CurrentHardpoint = NAME_None;
	}
	if (CurrentTarget == nullptr || CurrentTarget == OrderedTarget)
	{
		if (--RetargetCountdown <= 0)
		{
			RetargetCountdown = Parent.World.Rules().GetTurretRetargetIntervalTicks();
			CurrentTarget = AcquireBestTarget();
			CurrentHardpoint = NAME_None;
		}
	}
}

FVector FSimTurret::ComputeLeadTargetPosition() const
{
	const FSimUnit* Target = CurrentTarget ? CurrentTarget : OrderedTarget;
	const FName Slot = CurrentTarget ? CurrentHardpoint : OrderedHardpoint;
	const FVector Mount = MountPosition();
	if (Target == nullptr) return Mount + MountRotation().GetForwardVector() * 100.0;

	const FVector TargetPoint = GetTargetPoint(*Target, Slot);
	const FVector RelativeVelocity = Target->GetVelocity() - Parent.GetVelocity();
	double T;
	return TrySolveIntercept(TargetPoint - Mount, RelativeVelocity, ProjectileSpeed(), T) ? TargetPoint + RelativeVelocity * T : TargetPoint;
}

bool FSimTurret::TrySolveIntercept(const FVector& R, const FVector& V, double S, double& OutT)
{
	OutT = 0.0;
	if (S <= 0.0) return false;
	const double A = FVector::DotProduct(V, V) - S * S;
	const double B = 2.0 * FVector::DotProduct(R, V);
	const double C = FVector::DotProduct(R, R);
	if (FMath::Abs(A) < 1e-6)
	{
		if (FMath::Abs(B) < 1e-6) return false;
		OutT = -C / B;
		return OutT > 0.0;
	}
	const double Disc = B * B - 4.0 * A * C;
	if (Disc < 0.0) return false;
	const double Squadron = FMath::Sqrt(Disc);
	const double T1 = (-B - Squadron) / (2.0 * A), T2 = (-B + Squadron) / (2.0 * A);
	const double TMin = FMath::Min(T1, T2), TMax = FMath::Max(T1, T2);
	OutT = TMin > 0.0 ? TMin : TMax;
	return OutT > 0.0;
}

void FSimTurret::FireOne()
{
	if (Weapon == nullptr || Weapon->ProjectileDefinition == nullptr) return;
	FSimUnit* Target = CurrentTarget ? CurrentTarget : OrderedTarget;
	const FName Slot = CurrentTarget ? CurrentHardpoint : OrderedHardpoint;

	// Elevation is positive up but motor pitch is positive nose down, hence the minus.
	const FQuat FireRotation = MountRotation() * SimMath::LocalEuler(-CurrentPitch, CurrentYaw, 0.0);
	const FVector Direction = FireRotation.GetForwardVector();
	const FVector Muzzle = MountPosition() + Direction * Parent.World.Rules().MuzzleOffsetMeters;
	const FVector Velocity = Direction * ProjectileSpeed() + Parent.GetVelocity();

	Parent.World.Events.OnWeaponFired.Broadcast({ Parent.Id, Muzzle, Direction, Weapon->Id });
	Parent.World.Projectiles.Spawn(*Weapon->ProjectileDefinition, nullptr, Parent.Id, Muzzle, Velocity, Target, Slot, Parent.GetModifiers().DamageMultiplier);
}

FSimUnit* FSimTurret::AcquireBestTarget()
{
	const double Range = EffectiveRange();
	if (Range <= 0.0) return nullptr;

	FSimWorld& World = Parent.World;
	static thread_local TArray<FSimUnit*> Candidates;
	if (World.Grid.IsFresh(World.Clock.CurrentTick)) World.Grid.Query(MountPosition(), Range, Candidates);
	else Candidates = World.GetUnits();

	const float Bonus = World.Rules().TargetPriorityBonus;
	const FVector Mount = MountPosition();
	FSimUnit* Best = nullptr;
	double BestScore = -TNumericLimits<double>::Max();
	for (FSimUnit* Other : Candidates)
	{
		if (Other == nullptr || !Other->IsTargetable() || Other->Definition == nullptr || Other->FactionId == Parent.FactionId) continue;
		if (!CanEngage(Other)) continue;
		double Score = (1.0 - FVector::Distance(Mount, Other->Position) / Range) * 100.0;
		if (MatchesPriority(Weapon->TargetPriority, Other->Definition->ShipClass)) Score += Bonus;
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = Other;
		}
	}
	return Best;
}

bool FSimTurret::MatchesPriority(ETargetPriority Priority, EShipClass ShipClass)
{
	switch (Priority)
	{
	case ETargetPriority::AntiFighter: return SuiSim::IsSmallCraft(ShipClass);
	case ETargetPriority::AntiCapital: return !SuiSim::IsSmallCraft(ShipClass);
	default: return false;
	}
}
