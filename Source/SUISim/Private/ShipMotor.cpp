#include "ShipMotor.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

void FShipMotor::SetIntent(FControlIntent InIntent)
{
	InIntent.Clamp();
	Intent = InIntent;
}

void FShipMotor::SetAvoidance(float InYaw, float InPitch, float InThrottleScale)
{
	AvoidYaw = InYaw;
	AvoidPitch = InPitch;
	AvoidThrottleScale = InThrottleScale;
}

void FShipMotor::ScaleSpeed(float Factor)
{
	CurrentSpeed *= Factor;
	Velocity *= Factor;
}

void FShipMotor::Stop()
{
	Intent = FControlIntent::Zero();
	Velocity = FVector::ZeroVector;
	GravityVelocity = FVector::ZeroVector;
	SpinVelocity = FVector::ZeroVector;
	OmegaWorld = FVector::ZeroVector;
	bTouchingGround = false;
	CurrentSpeed = 0.f;
	PitchYawRollRate = FVector::ZeroVector;
}

void FShipMotor::ApplyContactImpulse(const FVector& OutwardUnit, double DeltaSpeed)
{
	if (DeltaSpeed <= 0.0) return;
	// Cancel engine motion into the surface first. What's left goes against the fall. Either way the velocity along the
	// normal grows by DeltaSpeed.
	const double EngineIn = -FVector::DotProduct(Velocity, OutwardUnit);
	const double FromEngine = EngineIn > 0.0 ? FMath::Min(DeltaSpeed, EngineIn) : 0.0;
	Velocity += OutwardUnit * FromEngine;
	GravityVelocity += OutwardUnit * (DeltaSpeed - FromEngine);
}

void FShipMotor::ApplySurfaceFriction(const FVector& OutwardUnit, double MaxDeltaSpeed)
{
	if (MaxDeltaSpeed <= 0.0) return;
	const FVector Total = Velocity + GravityVelocity;
	const double Sliding = (Total - OutwardUnit * FVector::DotProduct(Total, OutwardUnit)).Size();
	if (Sliding < 1e-6) return;
	const double Keep = 1.0 - FMath::Min(1.0, MaxDeltaSpeed / Sliding);
	const double VN = FVector::DotProduct(Velocity, OutwardUnit);
	Velocity = OutwardUnit * VN + (Velocity - OutwardUnit * VN) * Keep;
	const double GN = FVector::DotProduct(GravityVelocity, OutwardUnit);
	GravityVelocity = OutwardUnit * GN + (GravityVelocity - OutwardUnit * GN) * Keep;
}

void FShipMotor::KillInwardVelocity(const FVector& OutwardUnit)
{
	// Remove motion into the surface from both channels and keep the sliding part. Gravity adds a little inward speed each
	// tick and this takes it away again, which is what lets a craft rest on the ground.
	const double VIn = FVector::DotProduct(Velocity, OutwardUnit);
	if (VIn < 0.0) Velocity -= OutwardUnit * VIn;
	const double GIn = FVector::DotProduct(GravityVelocity, OutwardUnit);
	if (GIn < 0.0) GravityVelocity -= OutwardUnit * GIn;
}

void FShipMotor::SimStep(float DeltaTime)
{
	if (!Unit.IsAlive() || Unit.Definition == nullptr) return;
	const FShipDefinition& Definition = *Unit.Definition;

	// Fly the base intent plus this tick's avoidance correction, then restore the base.
	const FControlIntent Base = Intent;
	Intent.Yaw = FMath::Clamp(Base.Yaw + AvoidYaw, -1.f, 1.f);
	Intent.Pitch = FMath::Clamp(Base.Pitch + AvoidPitch, -1.f, 1.f);
	Intent.Throttle = Base.Throttle * AvoidThrottleScale;

	const FQuat RotationBefore = Unit.Rotation;
	if (SuiSim::IsSmallCraft(Definition.ShipClass)) StepFighter(Definition, DeltaTime);
	else StepCapital(Definition, DeltaTime);

	Intent = Base;
	AvoidYaw = 0.f;
	AvoidPitch = 0.f;
	AvoidThrottleScale = 1.f;

	// This tick's turn as a world angular velocity, so contacts can tell how fast any point of the hull moves, plus the
	// tumble from ground contacts on top. Parked craft are held by StepDocking and never tumble.
	FQuat Turned = Unit.Rotation * RotationBefore.Inverse();
	if (Turned.W < 0.0) Turned = FQuat(-Turned.X, -Turned.Y, -Turned.Z, -Turned.W); // the short way round
	const FVector CommandedOmega = Turned.GetNormalized().ToRotationVector() / DeltaTime;
	if (Unit.IsDockingOrDocked() || SpinVelocity.SizeSquared() < 1e-10)
	{
		SpinVelocity = FVector::ZeroVector;
	}
	else
	{
		Unit.Rotation = (FQuat::MakeFromRotationVector(SpinVelocity * DeltaTime) * Unit.Rotation).GetNormalized();
		// In open space the ship steadies itself quickly. On the ground the damping is light, so a hull can still tip over.
		const FCombatRulesDefinition& Rules = Unit.World.Rules();
		SpinVelocity *= FMath::Max(0.f, 1.f - (bTouchingGround ? Rules.GroundAngularDampingPerSec : Rules.SpinDampingPerSec) * DeltaTime);
	}
	bTouchingGround = false; // this tick's contacts set it again
	OmegaWorld = CommandedOmega + SpinVelocity;

	Unit.Position += (Velocity + GravityVelocity) * DeltaTime; // engine flight plus the fall
}

void FShipMotor::IntegrateVelocity(float TargetSpeed, float Acceleration, float LateralDampPerSec, float DeltaTime)
{
	// The engines drive the forward part of the velocity toward TargetSpeed. Any sideways part, which only a collision
	// leaves, bleeds off at LateralDampPerSec.
	const FVector Forward = Unit.Forward();
	const double VelocityForward = FVector::DotProduct(Velocity, Forward);
	CurrentSpeed = SimMath::MoveTowards(static_cast<float>(VelocityForward), TargetSpeed, Acceleration * DeltaTime);
	FVector VLateral = Velocity - Forward * VelocityForward;
	VLateral *= FMath::Max(0.f, 1.f - LateralDampPerSec * DeltaTime);
	Velocity = Forward * static_cast<double>(CurrentSpeed) + VLateral;

	// Gravity builds up in its own channel so the engines' speed control doesn't cancel it. A little drag caps the fall
	// speed. Parked craft are held by StepDocking.
	if (!Unit.IsDockingOrDocked())
	{
		GravityVelocity += Unit.World.GravityAt(Unit.Position) * DeltaTime;
		GravityVelocity *= FMath::Max(0.f, 1.f - Unit.World.Rules().GravityDragPerSec * DeltaTime);
	}
}

void FShipMotor::ApplyCruise(float& MaxSpeed, float& Acceleration) const
{
	// Away from the gravity wells the engines open up. Coming back in, the ship sheds the extra speed just as quickly.
	if (Unit.IsDockingOrDocked()) return;
	const float Cruise = static_cast<float>(Unit.World.CruiseMultiplierAt(Unit.Position));
	const float OverSpeed = FMath::Abs(CurrentSpeed) / FMath::Max(1.f, MaxSpeed);
	MaxSpeed *= Cruise;
	Acceleration *= FMath::Max(Cruise, OverSpeed);
}

void FShipMotor::StepCapital(const FShipDefinition& Definition, float DeltaTime)
{
	const FAbilityStatModifiers& Mods = Unit.GetModifiers();
	const FCombatRulesDefinition& Rules = Unit.World.Rules();

	// Rotation: the angular velocity follows the commanded turn rate, and spin from a collision decays back toward it.
	const float Turn = Mods.TurnRateMultiplier;
	const float PitchRate = (Definition.PitchRateDeg > 0.f ? Definition.PitchRateDeg : Definition.TurnRateDeg * Rules.CapitalPitchRateFactor) * Turn;
	const FVector Target(Intent.Pitch * PitchRate, Intent.Yaw * Definition.TurnRateDeg * Turn, Intent.Roll * Definition.RollRateDeg * Turn);
	const float AngularAcceleration = Definition.AngularAccelerationDeg > 0.f ? Definition.AngularAccelerationDeg : Rules.DefaultAngularAccelDeg;
	PitchYawRollRate = SimMath::MoveTowards(PitchYawRollRate, Target, AngularAcceleration * DeltaTime);
	Unit.Rotation = (Unit.Rotation * SimMath::LocalEuler(PitchYawRollRate.X * DeltaTime, PitchYawRollRate.Y * DeltaTime, PitchYawRollRate.Z * DeltaTime)).GetNormalized();

	// Speed: the engines drive the forward speed.
	float MaxSpeed = Definition.MaxSpeed * Mods.SpeedMultiplier;
	float Acceleration = Definition.Acceleration * Mods.SpeedMultiplier;
	if (!Unit.AreEnginesFunctional())
	{
		MaxSpeed *= Rules.EngineDestroyedSpeedMultiplier;
		Acceleration *= Rules.EngineDestroyedAccelMultiplier;
	}
	ApplyCruise(MaxSpeed, Acceleration);
	float TargetSpeed = Intent.Throttle * MaxSpeed;
	if (Intent.bBoost) TargetSpeed *= Rules.CapitalBoostMultiplier;
	if (TargetSpeed < CurrentSpeed) Acceleration *= Rules.CapitalBrakeMultiplier; // brakes are slightly stronger

	IntegrateVelocity(TargetSpeed, Acceleration, Rules.RigidBodyLateralDampingPerSec, DeltaTime);
}

void FShipMotor::StepFighter(const FShipDefinition& Definition, float DeltaTime)
{
	// Speed-band agility: manoeuvrability sweet spot at about 60% throttle.
	const float SpeedFraction = FMath::Clamp(FMath::Abs(CurrentSpeed) / FMath::Max(1.f, Definition.MaxSpeed), 0.f, 1.f);
	const float Agility = FMath::Lerp(0.7f, 1.15f, FMath::Clamp(1.f - FMath::Abs(SpeedFraction - 0.6f) * 1.5f, 0.f, 1.f));
	const FAbilityStatModifiers& Mods = Unit.GetModifiers();
	const FCombatRulesDefinition& Rules = Unit.World.Rules();

	const float TurnRate = Definition.TurnRateDeg * Mods.TurnRateMultiplier;
	const float PitchRate = Intent.Pitch * TurnRate * Agility;
	const float YawRate = Intent.Yaw * TurnRate * 0.75f * Agility;
	float RollRate = Intent.Roll * Definition.RollRateDeg;
	if (FMath::IsNearlyZero(Intent.Roll, 1e-6f))
	{
		RollRate = -Intent.Yaw * (Definition.RollRateDeg * 0.4f); // bank into turns when the stick is centred
	}
	const FVector Target(PitchRate, YawRate, RollRate);
	const float AngularAcceleration = Definition.AngularAccelerationDeg > 0.f ? Definition.AngularAccelerationDeg : Rules.DefaultAngularAccelDeg;
	PitchYawRollRate = SimMath::MoveTowards(PitchYawRollRate, Target, AngularAcceleration * DeltaTime);
	Unit.Rotation = (Unit.Rotation * SimMath::LocalEuler(PitchYawRollRate.X * DeltaTime, PitchYawRollRate.Y * DeltaTime, PitchYawRollRate.Z * DeltaTime)).GetNormalized();

	float MaxSpeed = Definition.MaxSpeed * Mods.SpeedMultiplier;
	if (Intent.bBoost) MaxSpeed *= Rules.FighterBoostSpeedMultiplier;
	float Acceleration = Definition.Acceleration * Mods.SpeedMultiplier * (Intent.bBoost ? Rules.FighterBoostAccelMultiplier : 1.f);
	ApplyCruise(MaxSpeed, Acceleration);
	const float TargetSpeed = Intent.Throttle * MaxSpeed;

	IntegrateVelocity(TargetSpeed, Acceleration, Rules.RigidBodyFighterLateralDampingPerSec, DeltaTime);
}
