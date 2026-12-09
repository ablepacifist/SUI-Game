#pragma once

#include "CoreMinimal.h"
#include "SuiDefinitions.h"

class FSimUnit;

enum class EAbilityActivationResult : uint8
{
	Activated,
	UnknownAbility,
	OnCooldown,
	CasterDead,
	InvalidTarget,
	OutOfRange
};

/** Runtime state of one ability on one ship. */
struct FSimAbilityState
{
	const FAbilityDefinition* Definition = nullptr;
	float CooldownRemaining = 0.f;
	float ActiveRemaining = 0.f;

	bool IsReady() const { return CooldownRemaining <= 0.f; }
	bool IsActive() const { return ActiveRemaining > 0.f; }
};

/** A ship's abilities: cooldowns, timed stat modifiers and projectile modules. Everything comes from definitions. */
class SUISIM_API FUnitAbilities
{
public:
	explicit FUnitAbilities(FSimUnit& InOwner) : Owner(InOwner) {}

	void Initialize(const FShipDefinition& Definition);
	/** Adds an ability directly - tests, scripted scenarios. */
	FSimAbilityState& Grant(const FAbilityDefinition& Ability);
	FSimAbilityState* Find(FName AbilityId);
	const TArray<FSimAbilityState>& GetStates() const { return States; }

	/** Product of all active abilities' modifiers, all 1 when none are active. */
	const FAbilityStatModifiers& GetModifiers() const { return Combined; }

	/** Whether the ability could fire right now, without firing it. */
	EAbilityActivationResult CanActivate(FName AbilityId, const FSimUnit* Target);
	EAbilityActivationResult TryActivate(FName AbilityId, FSimUnit* Target);

	void SimTick(float DeltaTime);

private:
	void RecomputeModifiers();
	void FireProjectiles(const FAbilityDefinition& Definition, FSimUnit& Target);

	FSimUnit& Owner;
	TArray<FSimAbilityState> States;
	FAbilityStatModifiers Combined;
};
