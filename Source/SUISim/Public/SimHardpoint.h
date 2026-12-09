#pragma once

#include "CoreMinimal.h"
#include "HardpointMath.h"
#include "SimEntityId.h"

/** Runtime state of one hardpoint - turret, shield generator, engine, hangar, sensor. Ship-local metres. */
struct FSimHardpoint
{
	FName SlotId;
	EHardpointType Type = EHardpointType::Weapon;
	float CurrentHealth = 0.f;
	float MaxHealth = 0.f;
	bool bIsDestroyed = false;
	EArmorType ArmorType = EArmorType::Medium;
	const FWeaponDefinition* Weapon = nullptr;

	FVector LocalPosition = FVector::ZeroVector;
	FQuat LocalRotation = FQuat::Identity;

	/** Firing arcs relative to the mount, degrees. */
	float YawMinDeg = 0.f;
	float YawMaxDeg = 0.f;
	float PitchMinDeg = 0.f;
	float PitchMaxDeg = 0.f;

	FSimHardpoint() = default;
	FSimHardpoint(const FHardpointSlot& Slot, float ShipLengthMeters)
		: SlotId(Slot.SlotId), Type(Slot.Type), CurrentHealth(Slot.BaseHealth), MaxHealth(Slot.BaseHealth)
		, ArmorType(Slot.ArmorType), Weapon(Slot.Weapon)
		, LocalPosition(HardpointMath::LocalPosition(Slot, ShipLengthMeters)), LocalRotation(HardpointMath::LocalRotation(Slot))
		, YawMinDeg(Slot.YawMin), YawMaxDeg(Slot.YawMax), PitchMinDeg(Slot.PitchMin), PitchMaxDeg(Slot.PitchMax)
	{
	}
};
