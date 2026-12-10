#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"

class FSimUnit;
class FSimWorld;
struct FProjectileDefinition;
struct FDamageTableDefinition;

/** One shot in flight - lasers, ion bolts, homing torpedoes. Simulation metres. */
struct FSimProjectile
{
	const FProjectileDefinition* Definition = nullptr;
	const FDamageTableDefinition* DamageTableOverride = nullptr;
	FSimEntityId AttackerId;
	/** No friendly fire: shots pass through the shooter's own side. */
	FName AttackerFactionId;
	FSimUnit* TargetUnit = nullptr;
	FName TargetHardpointSlotId;
	FVector Position = FVector::ZeroVector;
	FVector PreviousPosition = FVector::ZeroVector;
	FVector Velocity = FVector::ZeroVector;
	float LifetimeRemaining = 0.f;
	float DamageMultiplier = 1.f;
};

/** Every shot in flight, in a flat array. Each tick's step is swept against nearby hulls and planets, with no physics
 *  scene, so it is deterministic. */
class SUISIM_API FProjectileSystem
{
public:
	explicit FProjectileSystem(FSimWorld& InWorld) : World(InWorld) {}

	void Reset() { Active.Reset(); }

	FSimProjectile& Spawn(const FProjectileDefinition& Definition, const FDamageTableDefinition* DamageTable, FSimEntityId AttackerId,
		const FVector& StartPosition, const FVector& StartVelocity, FSimUnit* Target = nullptr, FName TargetHardpoint = NAME_None, float DamageMultiplier = 1.f);

	void SimStepAll(float DeltaTime);

	const TArray<FSimProjectile>& GetActive() const { return Active; }
	/** Passes every shot's position to Carry, which may move it. */
	void CarryPoints(TFunctionRef<void(FVector&)> Carry) { for (FSimProjectile& Shot : Active) Carry(Shot.Position); }
	int32 Num() const { return Active.Num(); }

	/** Sweeps a sphere from Start along Step against a unit's hull. Gives the distance along the step, 0 when starting
	 *  inside, and the impact point. */
	static bool SweepUnit(const FSimUnit& Unit, const FVector& Start, const FVector& Step, double Radius, double& OutDistance, FVector& OutPoint);

private:
	/** Steps one projectile. False when it is spent - hit, body impact or lifetime over. */
	bool StepOne(FSimProjectile& P, float DeltaTime);
	bool IsValidVictim(const FSimProjectile& P, const FSimUnit* Unit) const;
	void HitUnit(FSimProjectile& P, FSimUnit& Unit, const FVector& HitPoint);
	/** A defender's point defence shoots down this homing round. */
	bool IsInterceptedByPointDefence(const FSimProjectile& P);

	FSimWorld& World;
	TArray<FSimProjectile> Active;
	TArray<FSimUnit*> Candidates;
	TArray<FSimUnit*> PdCandidates;
};
