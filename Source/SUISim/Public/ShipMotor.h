#pragma once

#include "CoreMinimal.h"
#include "SimTypes.h"

class FSimUnit;
struct FShipDefinition;

/** Engines and turning, shared by the AI and the player through FControlIntent. */
class SUISIM_API FShipMotor
{
public:
	explicit FShipMotor(FSimUnit& InUnit) : Unit(InUnit) {}

	void SetIntent(FControlIntent Intent);
	const FControlIntent& GetIntent() const { return Intent; }

	/** A one-tick avoidance correction applied on top of the intent. */
	void SetAvoidance(float InYaw, float InPitch, float InThrottleScale);

	/** Keeps only part of the current speed, for example after hitting a hull. */
	void ScaleSpeed(float Factor);
	void Stop();

	/** Adds a change in velocity from a collision. The ship drifts and the engines bring it back on course. */
	void AddImpulse(const FVector& WorldDeltaVelocity) { Velocity += WorldDeltaVelocity; }
	/** Adds spin in the ship's local axes, degrees per second - pitch X, yaw Y, roll Z. */
	void AddAngularImpulse(const FVector& LocalDeltaOmegaDegrees) { PitchYawRollRate += LocalDeltaOmegaDegrees; }

	void SimStep(float DeltaTime);

	/** Copies another motor's state, used to predict a ship's path. */
	void CopyStateFrom(const FShipMotor& Other)
	{
		Intent = Other.Intent;
		Velocity = Other.Velocity;
		GravityVelocity = Other.GravityVelocity;
		SpinVelocity = Other.SpinVelocity;
		OmegaWorld = Other.OmegaWorld;
		bTouchingGround = Other.bTouchingGround;
		PitchYawRollRate = Other.PitchYawRollRate;
		CurrentSpeed = Other.CurrentSpeed;
		AvoidYaw = AvoidPitch = 0.f;
		AvoidThrottleScale = 1.f;
	}

	/** Total velocity: engine flight plus the gravity fall. */
	FVector GetVelocity() const { return Velocity + GravityVelocity; }
	/** Free angular velocity in the ship's local axes, degrees/sec - pitch X, yaw Y, roll Z. */
	FVector GetAngularVelocity() const { return PitchYawRollRate; }
	float GetCurrentSpeed() const { return CurrentSpeed; }
	/** Sets the velocity, for example a little lift on take-off. */
	void SetVelocity(const FVector& V) { Velocity = V; CurrentSpeed = static_cast<float>(V.Size()); }
	/** Removes any motion into a surface along its outward normal, so the craft rests instead of being driven into the
	 *  ground. Sliding along the surface is kept. */
	void KillInwardVelocity(const FVector& OutwardUnit);

	// Ground contact

	/** This tick's angular velocity in world space, radians per second, including any tumble. */
	FVector GetOmegaWorld() const { return OmegaWorld; }
	/** Tumble from ground contact, world space, radians per second. Kept separate so the controls don't cancel it. */
	FVector GetSpin() const { return SpinVelocity; }
	/** Pushes the ship along a contact normal. Motion into the surface is cancelled first, the rest goes to the fall. */
	void ApplyContactImpulse(const FVector& OutwardUnit, double DeltaSpeed);
	/** Add tumble - world-space, radians/sec - from a contact. */
	void AddSpin(const FVector& WorldDeltaOmegaRadians) { SpinVelocity += WorldDeltaOmegaRadians; OmegaWorld += WorldDeltaOmegaRadians; }
	/** The hull touched the ground this tick, so next tick the tumble is damped at the ground rate. */
	void NoteGroundContact() { bTouchingGround = true; }
	bool IsTouchingGround() const { return bTouchingGround; }
	/** Takes up to MaxDeltaSpeed off the motion along the surface. */
	void ApplySurfaceFriction(const FVector& OutwardUnit, double MaxDeltaSpeed);

private:
	/** Raises top speed and acceleration out of the gravity wells, see FSimWorld::CruiseMultiplierAt. */
	void ApplyCruise(float& MaxSpeed, float& Acceleration) const;
	void StepCapital(const FShipDefinition& Definition, float DeltaTime);
	void StepFighter(const FShipDefinition& Definition, float DeltaTime);
	/** Engines push the forward speed toward TargetSpeed. Sideways drift from collisions bleeds off at
	 *  LateralDampPerSec. */
	void IntegrateVelocity(float TargetSpeed, float Acceleration, float LateralDampPerSec, float DeltaTime);

	FSimUnit& Unit;
	FControlIntent Intent;
	FVector Velocity = FVector::ZeroVector;
	/** Velocity from gravity, kept apart from the engine velocity so the speed control doesn't cancel it. */
	FVector GravityVelocity = FVector::ZeroVector;
	/** Tumble from ground contact in world space, radians per second. */
	FVector SpinVelocity = FVector::ZeroVector;
	/** This tick's total angular velocity in world space, radians per second. */
	FVector OmegaWorld = FVector::ZeroVector;
	/** Set by ground contact and cleared by the next step. */
	bool bTouchingGround = false;
	/** Angular velocity in degrees/second: X = pitch, Y = yaw, Z = roll, motor convention. */
	FVector PitchYawRollRate = FVector::ZeroVector;
	float CurrentSpeed = 0.f;
	float AvoidYaw = 0.f;
	float AvoidPitch = 0.f;
	float AvoidThrottleScale = 1.f;
};
