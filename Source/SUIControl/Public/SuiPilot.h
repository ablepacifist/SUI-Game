#pragma once

#include "CoreMinimal.h"
#include "SimCommands.h"
#include "SimEvents.h"

class FSimWorld;
class FSimUnit;
class FSimSquadron;

/** Pilot input for one frame. Pilot convention: +pitch nose up, +roll right. */
struct FSuiFlightInput
{
	float ThrottleDelta = 0.f; // -1..1, change per second
	float Pitch = 0.f;
	float Yaw = 0.f;
	float Roll = 0.f;
	bool bBoost = false;
	bool bPrimaryFire = false;
	bool bSecondaryFire = false;
};

/** How the flown ship is flown. */
enum class ESuiPilotScheme : uint8
{
	/** Fighters, bombers, interceptors: the mouse steers, guns point where the nose points. */
	SmallCraft,
	/** Corvettes, frigates and bigger: keys steer, the mouse looks round the ship and the turrets fire at the crosshair. */
	Capital
};

/** The player flying a ship. Everything goes through commands, so the simulation treats the player like any other
 *  pilot. When the flown craft dies the player jumps into the nearest wingman, or go back to the command view. */
class SUICONTROL_API FSuiPilot
{
public:
	explicit FSuiPilot(FSimWorld& InWorld);
	~FSuiPilot();

	bool Possess(FSimUnit* Craft);
	void Release();
	bool IsFlying() const { return Possessed != nullptr; }
	FSimUnit* GetPossessed() const { return Possessed; }
	ESuiPilotScheme GetScheme() const;

	/** One frame: throttle, lock upkeep and one flight command per tick. AimPoint: a capital ship's crosshair point. */
	void Step(float DeltaTime, const FSuiFlightInput& Input, const FVector* AimPoint);

	void SetWingmanStance(EWingmanStance InStance);
	EWingmanStance GetWingmanStance() const { return Stance; }
	/** Locks a target, null clears. Only living enemies. */
	void SetLockedTarget(FSimUnit* Target);
	FSimUnit* GetLockedTarget() const { return LockedTarget; }
	/** T: locks the enemy closest to the line of sight. Pressing again cycles. */
	FSimUnit* LockBestTargetAhead(const FVector& ViewPosition, const FVector& ViewForward);
	/** Z/C/V on a flown capital ship: abilities that need a target use the locked one. */
	bool UseAbility(int32 Slot);

	float GetThrottle() const { return Throttle; }

	/** True once after the flown craft died with no wingman to take over. */
	bool ConsumeReturnToRts(FVector& OutFocus);

	// Capital ships: free look around the ship
	void Look(float DeltaYawDegrees, float DeltaPitchDegrees);
	void RecentreLook() { LookYaw = 0.f; LookPitch = 8.f; }
	void ZoomLook(float Factor);
	float GetLookYaw() const { return LookYaw; }
	float GetLookPitch() const { return LookPitch; }

	/** Where the chase camera wants to be and how it looks. Small craft: behind and above. Capital ships: orbiting by the
	 *  free-look angles, with the ship's up as the camera's up. */
	void ChasePose(FVector& OutPosition, FQuat& OutRotation) const;
	/** ChasePose for the ship at a given, interpolated, transform. */
	void ChasePoseAt(const FVector& ShipPosition, const FQuat& ShipRotation, FVector& OutPosition, FQuat& OutRotation) const;

	/** The enemy closest to a line of sight within a cone and range, or the next best when Current is already the best.
	 *  Never dead ships, ships in hyperspace or ships behind a planet. */
	static FSimUnit* FindLockTarget(const FSimWorld& World, const FVector& Position, const FVector& Forward, FName OwnFaction, const FSimUnit* Current, float RangeMeters, float ConeDegrees);
	static FSimUnit* FindLockTarget(const FSimWorld& World, const FSimUnit& From, const FSimUnit* Current, float RangeMeters, float ConeDegrees);
	/** Which wingman to jump into when the flown craft dies: the living member closest to it. */
	static FSimUnit* ChooseHopTarget(const FSimSquadron* Squadron, const FSimUnit* Dead);
	/** The point under a crosshair ray: the nearest hull other than our own, else a planet, else max weapon range. */
	static FVector ComputeAimPoint(const FSimWorld& World, const FVector& Origin, const FVector& Direction, const FSimUnit& Own);

	float ThrottleRate = 0.6f;
	float LockRangeMeters = 3000.f;
	float LockConeDegrees = 35.f;
	float CapitalLockConeDegrees = 12.f;
	bool bHopToWingmanOnDeath = true;

private:
	void HandleDestroyed(const FUnitDestroyedEvent& E);
	uint32 NextTick() const;

	FSimWorld& World;
	FSimUnit* Possessed = nullptr;
	const FSimSquadron* Squadron = nullptr;
	FSimUnit* LockedTarget = nullptr;
	float Throttle = 0.f;
	uint32 LastSentTick = MAX_uint32;
	EWingmanStance Stance = EWingmanStance::FollowMe;
	float LookYaw = 0.f, LookPitch = 8.f, LookDistance = 0.f;
	bool bPendingDeath = false;
	bool bReturnToRts = false;
	FVector ReturnFocus = FVector::ZeroVector;
	FDelegateHandle DestroyedHandle;
};
