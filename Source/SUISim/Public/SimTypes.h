#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"
#include "SuiEnums.h"

/**
 * Control input for a ShipMotor. AI steering and the player feed the same intent.
 * Pitch +1 = nose down, Yaw +1 = turn right, Roll +1 = right wing up. Player commands use pilot conventions and are
 * converted on receipt.
 */
struct FControlIntent
{
	/** -0.3, reverse .. +1, full forward. */
	float Throttle = 0.f;
	float Pitch = 0.f;
	float Yaw = 0.f;
	float Roll = 0.f;
	bool bBoost = false;

	static FControlIntent Zero() { return FControlIntent(); }

	void Clamp()
	{
		Throttle = FMath::Clamp(Throttle, -0.3f, 1.f);
		Pitch = FMath::Clamp(Pitch, -1.f, 1.f);
		Yaw = FMath::Clamp(Yaw, -1.f, 1.f);
		Roll = FMath::Clamp(Roll, -1.f, 1.f);
	}
};

/** Hyperspace arrival state of a reinforcement. */
enum class EArrivalPhase : uint8
{
	/** On the field and fully active. */
	None,
	/** Streaking in from hyperspace: cannot be targeted, hit, or act. */
	InHyperspace,
	/** Just arrived: shields down and weapons offline for a few seconds. */
	Vulnerable
};

namespace SuiSim
{
	/** Fighters, bombers and interceptors: fly with the small-craft model, live in squadrons. */
	inline bool IsSmallCraft(EShipClass ShipClass)
	{
		return ShipClass == EShipClass::Fighter || ShipClass == EShipClass::Bomber || ShipClass == EShipClass::Interceptor;
	}
}

/** One incoming hit before resolution. */
struct FDamageHit
{
	float RawDamage = 0.f;
	EDamageType DamageType = EDamageType::Laser;
	bool bBypassesShields = false;
	FSimEntityId AttackerId;
	FVector HitPoint = FVector::ZeroVector;
	/** Hardpoint that takes the hit, or None for a hull-only hit. */
	FName HardpointSlotId;
	/** Knocks the target's engines and guns out for this long, 0 = no. */
	float IonDisableSeconds = 0.f;
};

/** How a hit splits between shields, hull and a hardpoint. */
struct FDamageResult
{
	float ShieldDamage = 0.f;
	float HullDamage = 0.f;
	float HardpointDamage = 0.f;
	bool bShieldTookHit = false;
};

struct FDamageTableDefinition;

/** Damage maths. Shields absorb first, unless the shot bypasses them, the rest goes to the hull with its armour
 *  multiplier. A hit hardpoint takes damage with its own armour and the hull then takes only HullShare of the hit. */
namespace DamageResolver
{
	SUISIM_API FDamageResult Resolve(float RawDamage, EDamageType DamageType, bool bBypassesShields, float CurrentShields,
		EArmorType HullArmor, bool bHitsHardpoint, EArmorType HardpointArmor, const FDamageTableDefinition* Table, float HullShare);
}
