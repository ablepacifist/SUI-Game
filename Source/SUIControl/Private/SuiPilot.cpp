#include "SuiPilot.h"
#include "SimSquadron.h"
#include "SimTurret.h"
#include "SimWorld.h"
#include "SphereMath.h"

namespace
{
	float ShipLength(const FSimUnit& U) { return U.Definition ? U.Definition->LengthMeters : 12.f; }

	// Ray against a unit's hull box. Gives the entry distance.
	bool RayHitsUnit(const FVector& Origin, const FVector& Direction, const FSimUnit& Unit, double MaxT, double& OutT)
	{
		if (!Unit.Definition) return false;
		const FVector O = Unit.InverseTransformPoint(Origin);
		const FVector D = Unit.Rotation.UnrotateVector(Direction);
		const FVector Half = Unit.Definition->HitVolumeSize() * 0.5;
		double TMin = 0.0, TMax = MaxT;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (FMath::Abs(D[Axis]) < 1e-9)
			{
				if (O[Axis] < -Half[Axis] || O[Axis] > Half[Axis]) return false;
				continue;
			}
			double T1 = (-Half[Axis] - O[Axis]) / D[Axis];
			double T2 = (Half[Axis] - O[Axis]) / D[Axis];
			if (T1 > T2) Swap(T1, T2);
			TMin = FMath::Max(TMin, T1);
			TMax = FMath::Min(TMax, T2);
			if (TMin > TMax) return false;
		}
		OutT = TMin;
		return true;
	}

	// Lower score = better lock. False when out of range, outside the cone or behind a planet.
	bool ScoreLockCandidate(const FSimWorld& World, const FVector& Position, const FVector& Forward, const FSimUnit& Target, float RangeMeters, float ConeDegrees, double& OutScore)
	{
		const FShipDefinition* Definition = Target.Definition;
		const double Length = Definition ? Definition->LengthMeters : 20.0;
		const double Radius = Definition ? 0.5 * FMath::Max3(Definition->LengthMeters, Definition->WidthMeters, Definition->HeightMeters) : 10.0;
		const FVector To = Target.Position - Position;
		const double CentreDistance = To.Size();
		if (CentreDistance < 1.0) return false;
		if (World.SpaceFrame.HasBodies() && World.SpaceFrame.IsOccluded(Position, Target.Position)) return false;

		// Range to the hull. Big ships are lockable from further away.
		const double SurfaceDistance = FMath::Max(0.0, CentreDistance - Radius);
		if (SurfaceDistance > World.Scale().ToWorldDistance(RangeMeters + Length * 5.0)) return false;

		// Angle from the crosshair to the nearest edge of the hull, 0 when the crosshair is on it.
		const double AngularRadius = FMath::RadiansToDegrees(FMath::Atan2(Radius, CentreDistance));
		const double ToAngle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Forward.GetSafeNormal(), To / CentreDistance), -1.0, 1.0)));
		const double Angle = FMath::Max(0.0, ToAngle - AngularRadius);
		if (Angle > ConeDegrees) return false;
		OutScore = Angle * 20.0 + SurfaceDistance * 0.01; // mostly closest to the crosshair, then nearest
		return true;
	}
}

FSuiPilot::FSuiPilot(FSimWorld& InWorld) : World(InWorld)
{
	DestroyedHandle = World.Events.OnUnitDestroyed.AddRaw(this, &FSuiPilot::HandleDestroyed);
}

FSuiPilot::~FSuiPilot()
{
	World.Events.OnUnitDestroyed.Remove(DestroyedHandle);
}

uint32 FSuiPilot::NextTick() const
{
	return World.Clock.CurrentTick + 1;
}

ESuiPilotScheme FSuiPilot::GetScheme() const
{
	return Possessed && Possessed->IsCapitalShip() ? ESuiPilotScheme::Capital : ESuiPilotScheme::SmallCraft;
}

bool FSuiPilot::Possess(FSimUnit* Craft)
{
	if (!Craft || !Craft->CanBePossessed()) return false;
	if (Possessed && Possessed != Craft) World.Commands.Enqueue(MakeShared<FReleaseCommand>(NextTick(), Possessed->Id));
	Possessed = Craft;
	Squadron = Craft->Squadron;
	LockedTarget = nullptr;
	Throttle = Craft->Definition ? FMath::Clamp(Craft->Motor.GetCurrentSpeed() / FMath::Max(1.f, Craft->Definition->MaxSpeed), 0.f, 1.f) : 0.6f;
	LastSentTick = MAX_uint32;
	LookYaw = 0.f;
	LookPitch = 8.f;
	LookDistance = ShipLength(*Craft) * 2.4f;
	bPendingDeath = false;
	World.Commands.Enqueue(MakeShared<FPossessCommand>(NextTick(), FSimEntityId::Invalid(), Craft->Id));
	if (Craft->Squadron) World.Commands.Enqueue(MakeShared<FWingmanStanceCommand>(NextTick(), Craft->Id, Stance));
	return true;
}

void FSuiPilot::Release()
{
	if (!Possessed) return;
	World.Commands.Enqueue(MakeShared<FReleaseCommand>(NextTick(), Possessed->Id));
	Possessed = nullptr;
	Squadron = nullptr;
	LockedTarget = nullptr;
}

void FSuiPilot::SetWingmanStance(EWingmanStance InStance)
{
	Stance = InStance;
	if (Possessed && Possessed->Squadron) World.Commands.Enqueue(MakeShared<FWingmanStanceCommand>(NextTick(), Possessed->Id, Stance));
}

void FSuiPilot::SetLockedTarget(FSimUnit* Target)
{
	LockedTarget = Target && Target->IsAlive() && Possessed && Target->FactionId != Possessed->FactionId ? Target : nullptr;
}

FSimUnit* FSuiPilot::LockBestTargetAhead(const FVector& ViewPosition, const FVector& ViewForward)
{
	if (!Possessed) return nullptr;
	FSimUnit* Pick = GetScheme() == ESuiPilotScheme::Capital
		? FindLockTarget(World, ViewPosition, ViewForward, Possessed->FactionId, LockedTarget, LockRangeMeters + FVector::Distance(ViewPosition, Possessed->Position), CapitalLockConeDegrees)
		: FindLockTarget(World, *Possessed, LockedTarget, LockRangeMeters, LockConeDegrees);
	SetLockedTarget(Pick);
	return Pick;
}

bool FSuiPilot::UseAbility(int32 Slot)
{
	if (!Possessed) return false;
	const TArray<FSimAbilityState>& States = Possessed->Abilities.GetStates();
	if (!States.IsValidIndex(Slot) || !States[Slot].Definition) return false;
	const FAbilityDefinition& Definition = *States[Slot].Definition;
	const FSimUnit* Target = nullptr;
	if (Definition.NeedsTargetUnit())
	{
		if (!LockedTarget || !LockedTarget->IsAlive()) return false; // lock a target first, key T
		Target = LockedTarget;
	}
	World.Commands.Enqueue(MakeShared<FAbilityCommand>(NextTick(), Possessed->Id, Definition.Id, Target ? Target->Id : FSimEntityId::Invalid(), Target ? Target->Position : Possessed->Position));
	return true;
}

void FSuiPilot::HandleDestroyed(const FUnitDestroyedEvent& E)
{
	if (Possessed && E.EntityId == Possessed->Id) bPendingDeath = true;
	if (LockedTarget && E.EntityId == LockedTarget->Id) LockedTarget = nullptr;
}

bool FSuiPilot::ConsumeReturnToRts(FVector& OutFocus)
{
	if (!bReturnToRts) return false;
	bReturnToRts = false;
	OutFocus = ReturnFocus;
	return true;
}

void FSuiPilot::Step(float DeltaTime, const FSuiFlightInput& Input, const FVector* AimPoint)
{
	if (bPendingDeath)
	{
		// The dead craft is already back with the AI: jump into a wingman or go back to the command view.
		bPendingDeath = false;
		FSimUnit* Dead = Possessed;
		FSimUnit* Next = bHopToWingmanOnDeath ? ChooseHopTarget(Squadron, Dead) : nullptr;
		Possessed = nullptr;
		if (!Next || !Possess(Next))
		{
			bReturnToRts = true;
			ReturnFocus = Dead ? Dead->Position : FVector::ZeroVector;
		}
		return;
	}
	if (!Possessed || !Possessed->IsAlive()) return;

	Throttle = FMath::Clamp(Throttle + Input.ThrottleDelta * ThrottleRate * DeltaTime, 0.f, 1.f);
	if (LockedTarget && !LockedTarget->IsAlive()) LockedTarget = nullptr;

	// One flight command per sim tick, the latest input wins.
	const uint32 Tick = World.Clock.CurrentTick;
	if (Tick == LastSentTick) return;
	LastSentTick = Tick;
	const bool bCapital = GetScheme() == ESuiPilotScheme::Capital;
	World.Commands.Enqueue(MakeShared<FFlightInputCommand>(Tick + 1, Possessed->Id, Throttle, Input.Pitch, Input.Yaw, Input.Roll,
		Input.bBoost, Input.bPrimaryFire, Input.bSecondaryFire, LockedTarget ? LockedTarget->Id : FSimEntityId::Invalid(),
		bCapital ? AimPoint : nullptr));
}

void FSuiPilot::Look(float DeltaYawDegrees, float DeltaPitchDegrees)
{
	LookYaw = FMath::Fmod(LookYaw + DeltaYawDegrees + 540.f, 360.f) - 180.f;
	LookPitch = FMath::Clamp(LookPitch + DeltaPitchDegrees, -80.f, 80.f);
}

void FSuiPilot::ZoomLook(float Factor)
{
	if (!Possessed) return;
	const float Length = ShipLength(*Possessed);
	LookDistance = FMath::Clamp(LookDistance * Factor, Length * 1.2f, Length * 8.f);
}

void FSuiPilot::ChasePose(FVector& OutPosition, FQuat& OutRotation) const
{
	if (Possessed) ChasePoseAt(Possessed->Position, Possessed->Rotation, OutPosition, OutRotation);
}

void FSuiPilot::ChasePoseAt(const FVector& ShipPosition, const FQuat& ShipRotation, FVector& OutPosition, FQuat& OutRotation) const
{
	if (!Possessed) return;
	const float Length = ShipLength(*Possessed);
	if (GetScheme() == ESuiPilotScheme::Capital)
	{
		const FQuat Look = ShipRotation * SimMath::LocalEuler(LookPitch, LookYaw, 0.0);
		const double Distance = LookDistance > 0.f ? LookDistance : Length * 2.4;
		OutPosition = ShipPosition - Look.GetForwardVector() * Distance + Look.GetUpVector() * (Length * 0.3);
		OutRotation = Look;
		return;
	}
	const FVector Forward = ShipRotation.GetForwardVector();
	const FVector Up = ShipRotation.GetUpVector();
	const double Back = FMath::Max(20.0, Length * 2.6);
	const double Above = FMath::Max(5.0, Length * 0.6);
	OutPosition = ShipPosition - Forward * Back + Up * Above;
	OutRotation = SphereMath::SafeLookRotation(ShipPosition + Forward * Back * 2.0 - OutPosition, Up);
}

FSimUnit* FSuiPilot::FindLockTarget(const FSimWorld& World, const FSimUnit& From, const FSimUnit* Current, float RangeMeters, float ConeDegrees)
{
	return FindLockTarget(World, From.Position, From.Forward(), From.FactionId, Current, RangeMeters, ConeDegrees);
}

FSimUnit* FSuiPilot::FindLockTarget(const FSimWorld& World, const FVector& Position, const FVector& Forward, FName OwnFaction, const FSimUnit* Current, float RangeMeters, float ConeDegrees)
{
	FSimUnit* Best = nullptr;
	FSimUnit* Second = nullptr;
	double BestScore = TNumericLimits<double>::Max(), SecondScore = TNumericLimits<double>::Max();
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (!Unit->IsAlive() || !Unit->IsTargetable() || Unit->FactionId == OwnFaction) continue;
		double Score;
		if (!ScoreLockCandidate(World, Position, Forward, *Unit, RangeMeters, ConeDegrees, Score)) continue;
		if (Score < BestScore)
		{
			Second = Best; SecondScore = BestScore;
			Best = Unit; BestScore = Score;
		}
		else if (Score < SecondScore)
		{
			Second = Unit; SecondScore = Score;
		}
	}
	return Best && Best == Current && Second ? Second : Best;
}

FSimUnit* FSuiPilot::ChooseHopTarget(const FSimSquadron* Squadron, const FSimUnit* Dead)
{
	if (!Squadron) return nullptr;
	FSimUnit* Best = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	for (FSimUnit* Member : Squadron->GetMembers())
	{
		if (!Member || Member == Dead || !Member->CanBePossessed()) continue;
		const double DistanceSquared = Dead ? FVector::DistSquared(Member->Position, Dead->Position) : 0.0;
		if (DistanceSquared < BestDistance) { BestDistance = DistanceSquared; Best = Member; }
	}
	return Best;
}

FVector FSuiPilot::ComputeAimPoint(const FSimWorld& World, const FVector& Origin, const FVector& Direction, const FSimUnit& Own)
{
	const FVector AimDirection = Direction.GetSafeNormal();
	float MaxRange = 0.f;
	for (const TUniquePtr<FSimTurret>& Turret : Own.Turrets)
	{
		if (Turret && !Turret->IsPointDefence()) MaxRange = FMath::Max(MaxRange, Turret->EffectiveRange());
	}
	if (MaxRange <= 0.f) MaxRange = 2000.f;
	const double Far = FVector::Distance(Origin, Own.Position) + MaxRange;
	double Best = Far;
	bool bHit = false;
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit == &Own || !Unit->IsAlive()) continue;
		double Turret;
		if (RayHitsUnit(Origin, AimDirection, *Unit, Best, Turret) && Turret < Best) { Best = Turret; bHit = true; }
	}
	for (const FCelestialBody& Body : World.SpaceFrame.GetBodies())
	{
		double TNear, TFar;
		if (SphereMath::RayHitSphere(Origin, AimDirection, Body.Position, Body.Radius, TNear, TFar) && TNear > 0.0 && TNear < Best) { Best = TNear; bHit = true; }
	}
	return Origin + AimDirection * (bHit ? Best : Far);
}
