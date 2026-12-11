#pragma once

#include "CoreMinimal.h"
#include "SimTypes.h"

class FSimUnit;
struct FSimHardpoint;
struct FWeaponDefinition;

/** What a turret on a player-flown capital ship is doing, capital flight HUD. */
enum class EManualTurretState : uint8
{
	/** Not flown by a player, or no aim point yet. */
	Idle,
	/** Point defence: still picks its own targets while the player flies. */
	Automatic,
	/** The crosshair is outside this turret's firing arc. */
	OutOfArc,
	/** The crosshair's point is beyond this weapon's range. */
	OutOfRange,
	/** A planet, or other body, is in the way. */
	Blocked,
	/** Turning onto the crosshair. */
	Slewing,
	/** On target and loaded: fires while the trigger is held. */
	Ready,
	/** On target, reloading. */
	Reloading
};

/** A turret on a weapon hardpoint. Tracks within the slot's arcs, leads moving targets and fires salvos. Takes the
 *  ordered target when it can bear, otherwise picks its own. Player-flown craft fire on the triggers. */
class SUISIM_API FSimTurret
{
public:
	FSimTurret(FSimUnit& InParent, FSimHardpoint& InHardpoint, int32 StaggerIndex);

	/** Sets - or clears, with null - the ordered target and optional hardpoint. */
	void SetTarget(FSimUnit* Target, FName HardpointSlotId = NAME_None);
	void SimStep(float DeltaTime);

	FSimUnit& Parent;
	FSimHardpoint& Hardpoint;
	const FWeaponDefinition* Weapon = nullptr;

	FVector MountPosition() const;
	FQuat MountRotation() const;
	/** Range in metres after sensor damage and ability modifiers. */
	float EffectiveRange() const;
	/** Mount-relative yaw and elevation - degrees, elevation positive up - of a world direction. */
	void GetMountAngles(const FVector& WorldDirection, float& OutYaw, float& OutElevation) const;
	bool IsWithinArc(const FVector& WorldPoint) const;
	/** Alive, hostile, in range, inside the arc and not behind a body. */
	bool CanEngage(const FSimUnit* Target, FName HardpointSlotId = NAME_None) const;
	/** Where to aim so a shot, which inherits the shooter's velocity, meets the target. */
	FVector ComputeLeadTargetPosition() const;
	/** Homing weapons, torpedoes, fire on the secondary trigger. */
	bool IsSecondaryWeapon() const;
	/** Anti-fighter weapons keep firing on their own while a player flies the ship. */
	bool IsPointDefence() const;
	/** A non-homing anti-fighter gun - point-defence laser, flak - that can also shoot down incoming ordnance. */
	bool CanInterceptOrdnance() const;
	/** Tries to shoot down ordnance at a point. True, and a short cooldown, when ready, in range and in sight. */
	bool TryInterceptAt(const FVector& WorldPoint);

	FSimUnit* GetCurrentTarget() const { return CurrentTarget; }
	FSimUnit* GetOrderedTarget() const { return OrderedTarget; }
	float GetCurrentYaw() const { return CurrentYaw; }
	float GetCurrentPitch() const { return CurrentPitch; }
	EManualTurretState GetManualState() const { return ManualState; }

	/** True when a shot from Mount at AimPoint reaches the target's hull within Range. */
	static bool ShotReachesHull(const FSimUnit& Target, const FVector& Mount, const FVector& AimPoint, double Range);

	/** Smallest positive t with |R + V t| = S t. False when no intercept exists. */
	static bool TrySolveIntercept(const FVector& RelativePosition, const FVector& RelativeVelocity, double ProjectileSpeed, double& OutT);
	static bool MatchesPriority(ETargetPriority Priority, EShipClass ShipClass);

private:
	void StartSalvo();
	void ManualStep();
	void CapitalManualStep(float DeltaTime);
	void UpdateTargeting();
	/** No ship to shoot: an AI fighter's guns fire at the ground point it is strafing. */
	void GroundAimStep(float DeltaTime);
	/** A shot from the mount to this point would be stopped by a planet or a planetary shield. */
	bool LineOfFireBlocked(const FVector& Point) const;
	void FireOne();
	FSimUnit* AcquireBestTarget();
	double ProjectileSpeed() const;
	static FVector GetTargetPoint(const FSimUnit& Target, FName HardpointSlotId);

	FSimUnit* OrderedTarget = nullptr;
	FName OrderedHardpoint;
	FSimUnit* CurrentTarget = nullptr;
	FName CurrentHardpoint;
	float CurrentYaw = 0.f;
	float CurrentPitch = 0.f;
	float CooldownTimer = 0.f;
	float InterceptCooldown = 0.f;
	int32 SalvoRemaining = 0;
	float SalvoTimer = 0.f;
	int32 RetargetCountdown = 0;
	EManualTurretState ManualState = EManualTurretState::Idle;
};
