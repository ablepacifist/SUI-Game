#pragma once

#include "CoreMinimal.h"
#include "SimCommands.h"
#include "SimHardpoint.h"
#include "SimTypes.h"
#include "ShipMotor.h"
#include "ShipNavigator.h"
#include "UnitAbilities.h"

class FSimWorld;
class FSimSquadron;
class FSimHangar;
class FSimTurret;

/**
 * One ship or craft: health, shields, subsystems, transform, metres, and its motor, autopilot and abilities. Owned by
 * FSimWorld and never freed while the world lives, so pointers stay valid, check IsAlive / IsDespawned.
 */
class SUISIM_API FSimUnit
{
public:
	explicit FSimUnit(FSimWorld& InWorld);
	~FSimUnit();

	FSimUnit(const FSimUnit&) = delete;
	FSimUnit& operator=(const FSimUnit&) = delete;

	void Initialize(FSimEntityId InId, const FShipDefinition& InDefinition, FName InFactionId, const FVector& InPosition, const FQuat& InRotation);

	FSimWorld& World;

	// Identity
	FSimEntityId Id;
	FName FactionId;
	const FShipDefinition* Definition = nullptr;

	// Transform in metres. Previous* is the start of this tick, for interpolation.
	FVector Position = FVector::ZeroVector;
	FQuat Rotation = FQuat::Identity;
	FVector PreviousPosition = FVector::ZeroVector;
	FQuat PreviousRotation = FQuat::Identity;

	FVector Forward() const { return Rotation.GetForwardVector(); }
	FVector Right() const { return Rotation.GetRightVector(); }
	FVector Up() const { return Rotation.GetUpVector(); }
	FVector TransformPoint(const FVector& Local) const { return Position + Rotation.RotateVector(Local); }
	FVector InverseTransformPoint(const FVector& WorldPoint) const { return Rotation.UnrotateVector(WorldPoint - Position); }
	FVector TransformDirection(const FVector& Local) const { return Rotation.RotateVector(Local); }
	FVector InverseTransformDirection(const FVector& WorldDirection) const { return Rotation.UnrotateVector(WorldDirection); }

	// Components
	FShipMotor Motor;
	FShipNavigator Navigator;
	FUnitAbilities Abilities;
	TArray<FSimHardpoint> Hardpoints;
	/** One turret per weapon hardpoint. They point into Hardpoints, which never changes size. */
	TArray<TUniquePtr<FSimTurret>> Turrets;
	/** Carriers only, else null. */
	TUniquePtr<FSimHangar> Hangar;

	FVector GetVelocity() const { return Motor.GetVelocity(); }
	const FAbilityStatModifiers& GetModifiers() const { return Abilities.GetModifiers(); }

	// Status
	float CurrentHull = 0.f;
	float CurrentShields = 0.f;
	EFireStance FireStance = EFireStance::FireAtWill;
	/** Takes hits and contacts. Off in hyperspace and once dead. */
	bool bHitVolumeEnabled = true;
	/** A hull is close ahead - player-flown craft only, for the HUD warning. */
	bool bProximityWarning = false;
	EArrivalPhase ArrivalPhase = EArrivalPhase::None;
	/** Population this unit counts against its side's cap, 0 for carrier-launched craft. */
	int32 PopulationCost = 0;
	/** Squadron this craft flies in, or null. */
	FSimSquadron* Squadron = nullptr;

	// Docking with a carrier's hangar:
	//   Docked    rides the carrier with the motor stopped
	//   Launching the player flies it out of the bay
	//   Landing   settling onto a seat in the bay
	//   Catapult  flung out along a launch lane, then released just outside the door
	//   TakeOff   lifts off the deck and flies out through the door along a path inside the bay
	enum class EDock : uint8 { None, Docked, Launching, Landing, Catapult, TakeOff };
	EDock DockPhase = EDock::None;
	FSimEntityId DockShipId; // Invalid when not docked
	FVector DockSeatLocal = FVector::ZeroVector; // in the carrier's frame, or world space for a landing on the ground
	FQuat DockSeatRotation = FQuat::Identity; // carrier frame, or world space on the ground
	FVector DockStartPosition = FVector::ZeroVector; // Landing: where the descent began, world space
	FQuat DockStartRotation = FQuat::Identity;
	float DockLandProgress = 0.f; // Landing and Catapult: 0..1 along the move
	FVector DockExitLocal = FVector::ZeroVector; // Catapult: end of the launch lane, just outside the door
	float DockCatapultSeconds = 1.f; // Catapult: how long the launch takes
	FVector DockViaLocal = FVector::ZeroVector; // Landing: optional point to pass through first, in through the door
	bool bDockVia = false;
	TArray<FVector> DockPathLocal; // TakeOff: from the seat to just outside the door, in the carrier's frame
	FQuat DockExitRotation = FQuat::Identity; // TakeOff: how it sits when it leaves the door, carrier frame
	float DockWaitSeconds = 0.f; // TakeOff: waits on the deck this long first, so a flight leaves one after another
	bool IsGroundDock() const { return !DockShipId.IsValid() && DockPhase != EDock::None; }
	bool IsDocked() const { return DockPhase == EDock::Docked; }
	bool IsDockingOrDocked() const { return DockPhase != EDock::None; }
	/** Sitting in, landing in or taking off from a ship's hangar, not flown out by the player. */
	bool IsInHangar() const { return DockShipId.IsValid() && DockPhase != EDock::None && DockPhase != EDock::Launching; }
	/** Seat this craft on Carrier where it currently is, in the carrier's frame, and enter the given dock phase. */
	void DockTo(const FSimUnit& Carrier, EDock Phase)
	{
		DockShipId = Carrier.Id;
		DockSeatLocal = Carrier.InverseTransformPoint(Position);
		DockSeatRotation = (Carrier.Rotation.Inverse() * Rotation).GetNormalized();
		DockStartPosition = Position;
		DockStartRotation = Rotation;
		DockLandProgress = 0.f;
		bDockVia = false;
		DockPhase = Phase;
		if (Phase != EDock::Launching) Motor.Stop();
	}

	// Boarding seats. They fill when a transport launches from a bay and empty when it lands, so the squad can get out.
	// Fighters and bombers only carry their pilot.
	int32 PassengersAboard = 0;
	/** A structure's guards are already standing at its capture point. */
	bool bGarrisonDeployed = false;
	/** A planetary shield generator whose dome its side has lowered at the console, so their own fleet can fire in. */
	bool bShieldLowered = false;
	/** This craft's squad already got out on the ground. Until a new squad boards in a hangar only the pilot gets out. */
	bool bSquadDeployed = false;
	/** Boarders carried besides the pilot, 0 for a fighter. */
	int32 PassengerCapacity() const { return (Definition != nullptr && Definition->BoardingPartySize > 1) ? Definition->BoardingPartySize : 0; }
	/** Fills the seats with a full party. */
	void LoadBoardingParty() { PassengersAboard = PassengerCapacity(); bSquadDeployed = false; }
	/** Empties the seats when the craft lands. */
	void UnloadBoardingParty() { PassengersAboard = 0; }

	/** A ship with a bay and an interior keeps a troop transport parked on its deck. Cooldown until it brings up another. */
	FSimEntityId DeckTransportId;
	float DeckTransportCooldown = 0.f;

	bool IsAlive() const { return bAlive; }
	bool IsDespawned() const { return bDespawned; }
	float GetMaxHull() const { return (Definition ? Definition->BaseHull : 100.f) * HullMultiplier; }
	float GetMaxShields() const { return Definition ? Definition->BaseShields : 100.f; }
	float GetShieldRegenCooldown() const { return FMath::Max(0.f, ShieldRegenCooldown); }
	/** Can be targeted - alive, not still in hyperspace and not inside a hangar. */
	bool IsTargetable() const { return bAlive && ArrivalPhase != EArrivalPhase::InHyperspace && !IsInHangar(); }
	/** Guns are off while arriving, while docked or launching, and while ion-disabled. */
	bool WeaponsOffline() const { return ArrivalPhase != EArrivalPhase::None || IsDockingOrDocked() || IsIonDisabled(); }
	/** Knocked out by an ion blast: the engines are dead and the guns silent. */
	bool IsIonDisabled() const { return IonDisabledSeconds > 0.f; }
	/** Disables the ship unless it already is, or has just recovered and is still immune. */
	void IonDisable(float Seconds);
	float IonDisabledSeconds = 0.f; // time left disabled
	float IonImmuneSeconds = 0.f; // time left immune to another disable
	/** Frigates and bigger: flown with the capital controls. */
	bool IsCapitalShip() const { return Definition != nullptr && !SuiSim::IsSmallCraft(Definition->ShipClass); }
	/** A ground structure: it never moves, can't be pushed and can't be flown. */
	bool IsStructure() const { return Definition != nullptr && Definition->ShipClass == EShipClass::Structure; }
	/** Radius that encloses the whole hull. Cached on first use. */
	float BoundingRadius() const;
	mutable float CachedBoundingRadius = -1.f;

	void SetArrivalPhase(EArrivalPhase Phase);

	// Possession
	bool bIsPlayerControlled = false;
	bool bPlayerPrimaryFire = false;
	bool bPlayerSecondaryFire = false;
	FSimUnit* PlayerTarget = nullptr;
	/** Capital ships: the point under the crosshair that the turrets aim at. */
	FVector PlayerAimPoint = FVector::ZeroVector;
	bool bHasPlayerAimPoint = false;
	/** AI fighters strafing troops: the point on the ground their guns aim at when no ship is in their sights. */
	FVector GroundAimPoint = FVector::ZeroVector;
	bool bHasGroundAim = false;

	/** Any ship can be flown, except while still in hyperspace. */
	bool CanBePossessed() const { return bAlive && Definition != nullptr && ArrivalPhase != EArrivalPhase::InHyperspace && !IsStructure(); }
	/** Hands this craft to the player, true, or back to the AI, false. False if it cannot be possessed. */
	bool SetPlayerControlled(bool bControlled);
	/** One tick of pilot input, fire buttons, lock and the optional aim point. */
	void ApplyPlayerInput(const FControlIntent& Intent, bool bPrimary, bool bSecondary, FSimUnit* LockedTarget, const FVector* AimPoint = nullptr);

	// Orders and targeting
	/** The target of the last attack order, or null once it's dead. */
	FSimUnit* GetOrderedTarget() const { return OrderedTarget != nullptr && OrderedTarget->IsAlive() ? OrderedTarget : nullptr; }
	FName GetOrderedHardpoint() const { return OrderedHardpoint; }
	/** Orders every turret to prefer this target, and optional hardpoint. Null clears the order. */
	void SetOrderedTarget(FSimUnit* Target, FName HardpointSlotId = NAME_None);
	void SetFireStance(EFireStance Stance) { FireStance = Stance; }
	/** True when the unit took damage within the window, ReturnFire stance. */
	bool WasDamagedWithin(float Seconds) const;
	/** Longest / shortest range among working weapons, metres, 0 when none. */
	float GetMaxWeaponRangeMeters() const;
	float GetMinWeaponRangeMeters() const;

	// Hardpoints
	FSimHardpoint* FindHardpoint(FName SlotId);
	const FSimHardpoint* FindHardpoint(FName SlotId) const;
	FVector GetHardpointWorldPosition(const FSimHardpoint& Hardpoint) const { return TransformPoint(Hardpoint.LocalPosition); }
	FQuat GetHardpointWorldRotation(const FSimHardpoint& Hardpoint) const { return Rotation * Hardpoint.LocalRotation; }
	/** Where to aim at a hardpoint: its mount pulled just inside the hull. */
	FVector GetHardpointAimPoint(const FSimHardpoint& Hardpoint) const;
	/** Nearest live hardpoint to a point within MaxDistance, or null. */
	FSimHardpoint* FindNearestHardpoint(const FVector& WorldPoint, float MaxDistance);

	bool IsShieldGeneratorFunctional() const { return IsSubsystemFunctional(EHardpointType::ShieldGenerator); }
	bool AreEnginesFunctional() const { return IsSubsystemFunctional(EHardpointType::Engine); }
	bool IsHangarFunctional() const { return IsSubsystemFunctional(EHardpointType::Hangar); }
	bool AreSensorsFunctional() const { return IsSubsystemFunctional(EHardpointType::Sensor); }

	// Damage
	/** Damage with no type or armour multipliers: shields first, then hull and the optional hardpoint. */
	void ApplyDamage(float RawDamage, FSimEntityId AttackerId, EDamageType DamageType = EDamageType::Laser, FName HardpointSlotId = NAME_None);
	/** Resolves a weapon hit through the damage table and combat rules, then applies it. */
	void ApplyHit(const FDamageHit& Hit, const FDamageTableDefinition* TableOverride = nullptr);
	/** Damages one hardpoint directly, raises HardpointDestroyed when it breaks. */
	void DamageHardpoint(FSimHardpoint& Hardpoint, float Amount, FSimEntityId AttackerId);
	void Kill(FSimEntityId KillerId);
	void SetFaction(FName NewFactionId);
	/** Scales max and current hull, for example for flagships. */
	void SetHullMultiplier(float Multiplier);

	EAbilityActivationResult TryActivateAbility(FName AbilityId, FSimUnit* Target = nullptr) { return Abilities.TryActivate(AbilityId, Target); }

	/** Fixed-tick update of shields, abilities and arrival state. */
	void SimTick(float DeltaTime);

private:
	friend class FSimWorld;

	bool IsSubsystemFunctional(EHardpointType Type) const;
	void ApplyResult(const FDamageResult& Result, FSimEntityId AttackerId, FSimHardpoint* Hardpoint, const FVector& HitPoint);

	bool bAlive = false;
	bool bDespawned = false;
	bool bHasBeenDamaged = false;
	uint32 LastDamagedTick = 0;
	float ShieldRegenCooldown = 0.f;
	float HullMultiplier = 1.f;
	FSimUnit* OrderedTarget = nullptr;
	FName OrderedHardpoint;
};
