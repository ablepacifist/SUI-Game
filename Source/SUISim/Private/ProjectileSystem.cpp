#include "ProjectileSystem.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

namespace
{
	// Small craft may have moved since the grid was built this tick.
	constexpr double GridQueryMargin = 20.0;

	// Turns V toward Target by at most MaxRadians, keeping its length.
	FVector RotateTowards(const FVector& V, const FVector& Target, double MaxRadians)
	{
		const double Length = V.Size();
		const FVector A = V.GetSafeNormal(), B = Target.GetSafeNormal();
		if (A.IsZero() || B.IsZero()) return V;
		const double Angle = FMath::Acos(FMath::Clamp(FVector::DotProduct(A, B), -1.0, 1.0));
		if (Angle <= MaxRadians || Angle < 1e-9) return B * Length;
		FVector Axis = FVector::CrossProduct(A, B);
		if (Axis.SizeSquared() < 1e-12) Axis = SphereMath::AnyPerpendicular(A);
		return FQuat(Axis.GetSafeNormal(), MaxRadians).RotateVector(A) * Length;
	}
}

FSimProjectile& FProjectileSystem::Spawn(const FProjectileDefinition& Definition, const FDamageTableDefinition* DamageTable, FSimEntityId AttackerId,
	const FVector& StartPosition, const FVector& StartVelocity, FSimUnit* Target, FName TargetHardpoint, float DamageMultiplier)
{
	FSimProjectile& P = Active.AddDefaulted_GetRef();
	P.Definition = &Definition;
	P.DamageTableOverride = DamageTable;
	P.AttackerId = AttackerId;
	const FSimUnit* Attacker = World.FindUnit(AttackerId);
	P.AttackerFactionId = Attacker ? Attacker->FactionId : NAME_None;
	P.TargetUnit = Target;
	P.TargetHardpointSlotId = TargetHardpoint;
	P.Position = P.PreviousPosition = StartPosition;
	P.Velocity = StartVelocity;
	P.LifetimeRemaining = Definition.LifetimeSeconds;
	P.DamageMultiplier = DamageMultiplier;
	return P;
}

void FProjectileSystem::SimStepAll(float DeltaTime)
{
	// Backwards: a spent shot swaps the last, already stepped, one into its slot.
	for (int32 i = Active.Num() - 1; i >= 0; --i)
	{
		if (i >= Active.Num()) continue;
		Active[i].PreviousPosition = Active[i].Position;
		if (!StepOne(Active[i], DeltaTime))
		{
			Active.RemoveAtSwap(i, EAllowShrinking::No);
		}
	}
}

bool FProjectileSystem::IsInterceptedByPointDefence(const FSimProjectile& Projectile)
{
	// Point-defence batteries reach roughly this far. The per-turret range check below is exact.
	constexpr double MaxPointDefenceRangeMeters = 1600.0;
	if (World.Grid.IsFresh(World.Clock.CurrentTick))
	{
		World.Grid.Query(Projectile.Position, MaxPointDefenceRangeMeters + GridQueryMargin, PdCandidates);
	}
	else
	{
		PdCandidates = World.GetUnits();
	}
	for (FSimUnit* Unit : PdCandidates)
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->Id == Projectile.AttackerId) continue;
		if (!Projectile.AttackerFactionId.IsNone() && Unit->FactionId == Projectile.AttackerFactionId) continue; // only the defending side shoots it down
		for (const TUniquePtr<FSimTurret>& Turret : Unit->Turrets)
		{
			if (Turret && Turret->TryInterceptAt(Projectile.Position)) return true;
		}
	}
	return false;
}

bool FProjectileSystem::IsValidVictim(const FSimProjectile& Projectile, const FSimUnit* Unit) const
{
	return Unit != nullptr && Unit->IsAlive() && Unit->bHitVolumeEnabled && Unit->Definition != nullptr && Unit->Id != Projectile.AttackerId
		&& (Projectile.AttackerFactionId.IsNone() || Unit->FactionId != Projectile.AttackerFactionId);
}

bool FProjectileSystem::SweepUnit(const FSimUnit& Unit, const FVector& Start, const FVector& Step, double Radius, double& OutDistance, FVector& OutPoint)
{
	// Sweep against each hull box and keep the nearest hit, so shots pass through gaps and land on the real hull.
	const FShipDefinition& Definition = *Unit.Definition;
	const FVector L0 = Unit.InverseTransformPoint(Start);
	const FVector D = Unit.InverseTransformDirection(Step);
	const double Length = Step.Size();

	double BestT = TNumericLimits<double>::Max();
	FVector BestPoint = Start;
	bool bHit = false;

	// Does the segment, grown by Radius, pass through a box in the ship's frame? Culls whole groups of boxes at once.
	auto SegmentTouches = [&](const FVector& Min, const FVector& Max)
	{
		double T0 = 0.0, T1 = 1.0;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double Lo = Min[Axis] - Radius, Hi = Max[Axis] + Radius, O = L0[Axis], Direction = D[Axis];
			if (FMath::Abs(Direction) < 1e-12) { if (O < Lo || O > Hi) return false; continue; }
			double A = (Lo - O) / Direction, B = (Hi - O) / Direction;
			if (A > B) Swap(A, B);
			T0 = FMath::Max(T0, A);
			T1 = FMath::Min(T1, B);
			if (T0 > T1) return false;
		}
		return T0 <= BestT; // a group no nearer than the best hit can't improve it
	};

	Definition.ForEachPart(SegmentTouches, [&](const FVector& C, const FVector& Half)
	{
		const FVector Grown = Half + FVector(Radius);
		const FVector P0 = L0 - C; // segment start relative to the box centre

		auto SurfacePoint = [&](const FVector& LocalRelative)
		{
			const FVector Cl(FMath::Clamp(LocalRelative.X, -Half.X, Half.X), FMath::Clamp(LocalRelative.Y, -Half.Y, Half.Y), FMath::Clamp(LocalRelative.Z, -Half.Z, Half.Z));
			return Unit.TransformPoint(Cl + C);
		};

		if (FMath::Abs(P0.X) <= Grown.X && FMath::Abs(P0.Y) <= Grown.Y && FMath::Abs(P0.Z) <= Grown.Z)
		{
			if (0.0 < BestT) { BestT = 0.0; BestPoint = Start; bHit = true; } // already touching, fired point blank
			return true;
		}
		if (Length < 1e-6) return true;

		// Slab test of the segment against the grown box.
		double TEnter = 0.0, TExit = 1.0;
		bool bSeparated = false;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double O = P0[Axis], Direction = D[Axis], H = Grown[Axis];
			if (FMath::Abs(Direction) < 1e-12)
			{
				if (O < -H || O > H) { bSeparated = true; break; }
				continue;
			}
			double T1 = (-H - O) / Direction, T2 = (H - O) / Direction;
			if (T1 > T2) Swap(T1, T2);
			TEnter = FMath::Max(TEnter, T1);
			TExit = FMath::Min(TExit, T2);
			if (TEnter > TExit) { bSeparated = true; break; }
		}
		if (bSeparated) return true;
		if (TEnter < BestT)
		{
			BestT = TEnter;
			BestPoint = SurfacePoint(P0 + D * TEnter);
			bHit = true;
		}
		return true;
	});

	if (!bHit) return false;
	OutDistance = BestT * Length;
	OutPoint = BestPoint;
	return true;
}

bool FProjectileSystem::StepOne(FSimProjectile& Projectile, float DeltaTime)
{
	Projectile.LifetimeRemaining -= DeltaTime;
	if (Projectile.LifetimeRemaining <= 0.f) return false;

	// Point-defence and flak shoot down incoming homing ordnance - torpedoes, concussion missiles - before it strikes.
	if (Projectile.Definition->bIsHoming && IsInterceptedByPointDefence(Projectile)) return false;

	// Homing guidance. A torpedo whose target died keeps flying straight, "goes dumb".
	if (Projectile.Definition->bIsHoming && Projectile.TargetUnit && Projectile.TargetUnit->IsAlive())
	{
		FVector Aim = Projectile.TargetUnit->Position;
		if (!Projectile.TargetHardpointSlotId.IsNone())
		{
			const FSimHardpoint* Hardpoint = Projectile.TargetUnit->FindHardpoint(Projectile.TargetHardpointSlotId);
			if (Hardpoint && !Hardpoint->bIsDestroyed) Aim = Projectile.TargetUnit->GetHardpointAimPoint(*Hardpoint);
		}
		const double Speed = Projectile.Velocity.Size();
		Projectile.Velocity = RotateTowards(Projectile.Velocity, (Aim - Projectile.Position).GetSafeNormal() * Speed, FMath::DegreesToRadians(Projectile.Definition->TurnRateDeg) * DeltaTime);
	}

	const double Radius = World.Rules().ProjectileHitRadiusMeters;
	const FVector Step = Projectile.Velocity * DeltaTime;
	const double StepDistance = Step.Size();

	// Nearest hostile hull along this tick's path.
	if (World.Grid.IsFresh(World.Clock.CurrentTick))
	{
		World.Grid.Query(Projectile.Position + Step * 0.5, StepDistance * 0.5 + Radius + GridQueryMargin, Candidates);
	}
	else
	{
		Candidates = World.GetUnits();
	}
	FSimUnit* BestUnit = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	FVector BestPoint = Projectile.Position;
	for (FSimUnit* Unit : Candidates)
	{
		if (!IsValidVictim(Projectile, Unit)) continue;
		double Distance;
		FVector Point;
		if (SweepUnit(*Unit, Projectile.Position, Step, Radius, Distance, Point) && Distance < BestDistance)
		{
			BestUnit = Unit;
			BestDistance = Distance;
			BestPoint = Point;
		}
	}

	// Planets, moons and asteroids stop shots, nothing fires through a planet.
	double BodyDistance = TNumericLimits<double>::Max();
	const FSpaceFrame& Frame = World.SpaceFrame;
	int32 BodyIndex;
	if (Frame.HasBodies() && StepDistance > 1e-4 && Frame.SegmentHitsBody(Projectile.Position, Projectile.Position + Step, 0.0, BodyIndex))
	{
		const FCelestialBody& Body = Frame.GetBodies()[BodyIndex];
		double TNear, TFar;
		BodyDistance = SphereMath::RayHitSphere(Projectile.Position, Step, Body.Position, Body.Radius, TNear, TFar) ? FMath::Max(0.0, TNear) : 0.0;
	}

	// A planetary shield stops a shot coming in from outside, before anything under it.
	double DomeDistance = TNumericLimits<double>::Max();
	int32 DomeIndex = INDEX_NONE;
	if (World.ShieldStopsShot(Projectile.Position, Step, DomeDistance, DomeIndex)
		&& DomeDistance < BodyDistance && (BestUnit == nullptr || DomeDistance < BestDistance))
	{
		const FSimWorld::FPlanetaryShield& Dome = World.GetPlanetaryShields()[DomeIndex];
		World.Events.OnPlanetaryShieldImpact.Broadcast({ Projectile.Position + Step / StepDistance * DomeDistance, Dome.GeneratorId, Projectile.AttackerId, World.Clock.CurrentTick });
		return false;
	}
	if (BestUnit && BestDistance <= BodyDistance)
	{
		HitUnit(Projectile, *BestUnit, BestPoint);
		return false;
	}
	if (BodyDistance < TNumericLimits<double>::Max())
	{
		const FVector Impact = Projectile.Position + Step / StepDistance * BodyDistance;
		World.Events.OnProjectileBodyImpact.Broadcast({ Impact, Projectile.AttackerId, World.Clock.CurrentTick });
		// Only fighters strafe troops. A capital ship's miss that lands among them does no harm.
		const FSimUnit* Shooter = World.FindUnit(Projectile.AttackerId);
		if (Shooter && Shooter->Definition && SuiSim::IsSmallCraft(Shooter->Definition->ShipClass))
		{
			World.DamageGroundAt(Impact, Projectile.Definition->BaseDamage * Projectile.DamageMultiplier, Projectile.AttackerFactionId);
		}
		return false;
	}
	Projectile.Position += Step;
	return true;
}

void FProjectileSystem::HitUnit(FSimProjectile& Projectile, FSimUnit& Unit, const FVector& HitPoint)
{
	// Which hardpoint takes the hit: the ordered one if it's alive, otherwise the nearest live one, or none.
	FName Slot = NAME_None;
	if (&Unit == Projectile.TargetUnit && !Projectile.TargetHardpointSlotId.IsNone())
	{
		const FSimHardpoint* Ordered = Unit.FindHardpoint(Projectile.TargetHardpointSlotId);
		if (Ordered && !Ordered->bIsDestroyed) Slot = Ordered->SlotId;
	}
	if (Slot.IsNone())
	{
		const float HitRadius = Unit.Definition->LengthMeters * World.Rules().HardpointHitRadiusFraction;
		if (const FSimHardpoint* Nearest = Unit.FindNearestHardpoint(HitPoint, HitRadius)) Slot = Nearest->SlotId;
	}

	FDamageHit Hit;
	Hit.RawDamage = Projectile.Definition->BaseDamage * Projectile.DamageMultiplier;
	Hit.DamageType = Projectile.Definition->DamageType;
	Hit.bBypassesShields = Projectile.Definition->bBypassesShields;
	Hit.AttackerId = Projectile.AttackerId;
	Hit.HitPoint = HitPoint;
	Hit.HardpointSlotId = Slot;
	Hit.IonDisableSeconds = Projectile.Definition->IonDisableSeconds;
	Unit.ApplyHit(Hit, Projectile.DamageTableOverride);
}
