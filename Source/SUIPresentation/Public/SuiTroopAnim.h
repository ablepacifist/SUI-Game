#pragma once

#include "CoreMinimal.h"

/** Turns a trooper's motion into animation parameters, with no engine objects so it can be tested. Ship-local
 *  metres, yaw in degrees, 0 = toward the bow. */

/** The locomotion/action state a figure shows. Single-node figures play one clip per state. */
enum class ESuiTroopAnimState : uint8
{
	Idle,
	Walk,
	Run,
	Fire,
	Death,
};

/** Motion + combat parameters derived for one trooper this step. */
struct FSuiTroopAnimParams
{
	float Speed = 0.f;        // planar m/s
	float ForwardSpeed = 0.f; // m/s along the facing, negative = backpedal
	float StrafeSpeed = 0.f;  // m/s to the right of the facing
	float TurnRateDeg = 0.f;  // deg/s, positive = turning right
	bool bFiring = false;
	bool bAiming = false;     // has a target, weapon up, even if not firing this instant
	bool bAlive = true;
	bool bJustHit = false;    // took damage since the previous sample
};

namespace SuiTroopAnim
{
	/** Ship-local forward for a yaw, the same as FInteriorWorld. */
	inline FVector ForwardFor(double YawDegrees)
	{
		const double R = FMath::DegreesToRadians(YawDegrees);
		return FVector(FMath::Cos(R), FMath::Sin(R), 0.0);
	}
	inline FVector RightFor(double YawDegrees)
	{
		const double R = FMath::DegreesToRadians(YawDegrees);
		return FVector(-FMath::Sin(R), FMath::Cos(R), 0.0);
	}

	/** Animation parameters from two samples a tick apart. */
	inline FSuiTroopAnimParams Compute(const FVector& PreviousPosition, const FVector& Position, double PreviousYawDegrees, double YawDegrees,
		float PreviousHealth, float Health, bool bFiring, bool bHasTarget, bool bAlive, float DtSeconds)
	{
		FSuiTroopAnimParams P;
		P.bFiring = bFiring;
		P.bAiming = bHasTarget;
		P.bAlive = bAlive;
		P.bJustHit = bAlive && Health < PreviousHealth - 0.01f;
		if (DtSeconds > 1e-5f)
		{
			FVector Velocity = (Position - PreviousPosition) / DtSeconds;
			Velocity.Z = 0.0; // movement on the deck. Vertical is the bob, not travel
			P.Speed = static_cast<float>(Velocity.Size());
			P.ForwardSpeed = static_cast<float>(FVector::DotProduct(Velocity, ForwardFor(YawDegrees)));
			P.StrafeSpeed = static_cast<float>(FVector::DotProduct(Velocity, RightFor(YawDegrees)));
			P.TurnRateDeg = static_cast<float>(FMath::FindDeltaAngleDegrees(PreviousYawDegrees, YawDegrees) / DtSeconds);
		}
		return P;
	}

	/** The state to show. Moving wins over firing, so a trooper advancing under fire runs. */
	inline ESuiTroopAnimState SelectState(const FSuiTroopAnimParams& P, float WalkSpeed, float RunSpeed)
	{
		if (!P.bAlive) return ESuiTroopAnimState::Death;
		const float RunCut = 0.5f * (FMath::Max(WalkSpeed, 0.1f) + FMath::Max(RunSpeed, WalkSpeed));
		if (P.Speed >= RunCut) return ESuiTroopAnimState::Run;
		if (P.Speed > 0.3f) return ESuiTroopAnimState::Walk;
		if (P.bFiring) return ESuiTroopAnimState::Fire;
		return ESuiTroopAnimState::Idle;
	}
}
