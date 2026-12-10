#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"

/** Simulation events, raised by the simulation for presentation, UI and match logic. Positions in sim metres. */

struct FUnitSpawnedEvent
{
	FSimEntityId EntityId;
	FName DefinitionId;
	FName FactionId;
	FVector Position = FVector::ZeroVector;
	FQuat Rotation = FQuat::Identity;
	uint32 Tick = 0;
};

struct FUnitDamagedEvent
{
	FSimEntityId TargetId;
	FSimEntityId AttackerId;
	float DamageAmount = 0.f;
	float RemainingShields = 0.f;
	float RemainingHull = 0.f;
	uint32 Tick = 0;
	/** Impact point, for hit effects. */
	FVector HitPoint = FVector::ZeroVector;
	/** Hardpoint that took the hit, or None for a hull hit. */
	FName HardpointSlotId;
	/** True when shields were up and took, part of, the hit. */
	bool bShieldHit = false;
};

struct FUnitDestroyedEvent
{
	FSimEntityId EntityId;
	FSimEntityId KillerId;
	uint32 Tick = 0;
};

/** A wreck, or docked craft, left the simulation: presentation removes its actor. */
struct FUnitDespawnedEvent
{
	FSimEntityId EntityId;
	uint32 Tick = 0;
};

struct FHardpointDestroyedEvent
{
	FSimEntityId EntityId;
	FName SlotId;
	FSimEntityId KillerId;
	uint32 Tick = 0;
};

struct FOwnershipChangedEvent
{
	FSimEntityId EntityId;
	FName PreviousFactionId;
	FName NewFactionId;
	uint32 Tick = 0;
};

/** A ship started its hyperspace streak From, To, or finished it. Arriving reinforcements streak in to their drop point,
 *  ships jumping out streak away from a jump point. */
struct FHyperspaceArrivalEvent
{
	FSimEntityId EntityId;
	FVector From = FVector::ZeroVector;
	FVector To = FVector::ZeroVector;
	/** False = streak started, true = finished. */
	bool bCompleted = false;
	uint32 Tick = 0;
	/** Jumping out rather than arriving. */
	bool bLeaving = false;
};

/** A shot struck a planet, moon or asteroid and stopped there. */
struct FProjectileBodyImpactEvent
{
	FVector Point = FVector::ZeroVector;
	FSimEntityId AttackerId;
	uint32 Tick = 0;
};

/** An enemy shot struck a planetary shield dome and stopped there. */
struct FPlanetaryShieldImpactEvent
{
	FVector Point = FVector::ZeroVector;
	FSimEntityId GeneratorId;
	FSimEntityId AttackerId;
	uint32 Tick = 0;
};

/** A weapon fired one shot, muzzle flash and sound. Presentation only. The simulation never reads it. */
struct FWeaponFiredEvent
{
	FSimEntityId ShooterId;
	FVector Muzzle = FVector::ZeroVector;
	FVector Direction = FVector::ForwardVector;
	/** The weapon definition's ID, its sound and muzzle-flash keys. */
	FName WeaponId;
};

/** A battle ended: the winning side, the losing side and why, for example "flagship destroyed". */
struct FMatchEndedEvent
{
	FName WinnerFactionId;
	FName LoserFactionId;
	FString Reason;
	uint32 Tick = 0;
};

struct FAbilityActivatedEvent
{
	FSimEntityId CasterId;
	FName AbilityId;
	FSimEntityId TargetId;
	uint32 Tick = 0;
};

/** Event bus of one simulation world. Listeners subscribe. The simulation broadcasts. */
struct FSimEventBus
{
	TMulticastDelegate<void(const FUnitSpawnedEvent&)> OnUnitSpawned;
	TMulticastDelegate<void(const FUnitDamagedEvent&)> OnUnitDamaged;
	TMulticastDelegate<void(const FUnitDestroyedEvent&)> OnUnitDestroyed;
	TMulticastDelegate<void(const FUnitDespawnedEvent&)> OnUnitDespawned;
	TMulticastDelegate<void(const FHardpointDestroyedEvent&)> OnHardpointDestroyed;
	TMulticastDelegate<void(const FOwnershipChangedEvent&)> OnOwnershipChanged;
	TMulticastDelegate<void(const FAbilityActivatedEvent&)> OnAbilityActivated;
	TMulticastDelegate<void(const FHyperspaceArrivalEvent&)> OnHyperspaceArrival;
	TMulticastDelegate<void(const FMatchEndedEvent&)> OnMatchEnded;
	TMulticastDelegate<void(const FProjectileBodyImpactEvent&)> OnProjectileBodyImpact;
	TMulticastDelegate<void(const FPlanetaryShieldImpactEvent&)> OnPlanetaryShieldImpact;
	TMulticastDelegate<void(const FWeaponFiredEvent&)> OnWeaponFired;

	void Reset()
	{
		OnUnitSpawned.Clear();
		OnUnitDamaged.Clear();
		OnUnitDestroyed.Clear();
		OnUnitDespawned.Clear();
		OnHardpointDestroyed.Clear();
		OnOwnershipChanged.Clear();
		OnAbilityActivated.Clear();
		OnHyperspaceArrival.Clear();
		OnMatchEnded.Clear();
		OnProjectileBodyImpact.Clear();
		OnPlanetaryShieldImpact.Clear();
		OnWeaponFired.Clear();
	}
};
