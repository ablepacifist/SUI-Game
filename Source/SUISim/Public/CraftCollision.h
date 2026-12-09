#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"

class FSimUnit;
class FSimWorld;

/**
 * Keeps ships and craft out of each other.
 * Avoidance, before the motors: AI ships bend their course around hulls ahead. Small craft keep apart and give way
 * to capital ships, which only make small corrections. The player's craft is never steered, only warned.
 * Contacts, after the motors: overlapping hulls are pushed apart, and anything hitting a hull loses speed.
 * Craft launching from or landing on their own carrier ignore it.
 */
class SUISIM_API FCraftCollision
{
public:
	explicit FCraftCollision(FSimWorld& InWorld) : World(InWorld) {}

	void Reset();

	/** Bends this unit's intent round obstacles. Call after AI/navigation set the intent, before the motor step. */
	void ApplyAvoidance(FSimUnit& Unit);

	/** Pushes apart every pair of overlapping hulls. Runs after the motors. */
	void ResolveContacts(const TArray<FSimUnit*>& Units);

	/** Pairs overlapping right now - tests; 0 after ResolveContacts. */
	int32 CountOverlaps(const TArray<FSimUnit*>& Units) const;

	/** Is Probe within Clearance of the other ship? OutAway = way to steer off, OutCloseness 0..1, 1 = touching. */
	static bool ProbeBox(const FSimUnit& Other, const FVector& Probe, double Clearance, FVector& OutAway, double& OutCloseness);

	/** Separating-axis test of two hulls. OutDirectionAOut moves A out of B. */
	static bool ComputePenetration(const FSimUnit& A, const FSimUnit& B, FVector& OutDirectionAOut, double& OutDepth, bool* bOutDeeplyInterlocked = nullptr);

	/** Substeps a pair needs this tick so a fast mover can't skip through the other's thinnest part, 1 to 8. */
	static int32 SweptSubsteps(const FSimUnit& A, const FSimUnit& B);

	/** Sweeps the pair along this tick's motion and returns the first substep where they overlap, so a craft that
	 *  passed right through a hull in one tick is still caught. OutToi is the fraction of the tick at contact. */
	static bool SweptPenetration(const FSimUnit& A, const FSimUnit& B, FVector& OutDirectionAOut, double& OutDepth, double& OutToi);

	/** The point of the hull deepest inside a body's surface. False when nothing touches. OutNormal points out of the
	 *  ground. A terrain heightfield would replace the inside of this. */
	static bool DeepestGroundContact(const FSimUnit& Unit, const FVector& BodyCenter, double BodyRadius, FVector& OutPoint, FVector& OutNormal, double& OutDepth);

	/** Craft launching from or landing on their own carrier do not avoid or bump into it. */
	bool IgnoresForLanding(const FSimUnit& Craft, const FSimUnit& Other) const;

	int32 ContactsResolvedTotal = 0;
	int32 ContactsResolvedThisTick = 0;
	// Profiling only: this tick's contact work.
	struct FContactStats { int32 Pairs = 0; int32 PenetrationCalls = 0; int64 BoxTests = 0; int32 SweptCalls = 0; int32 MaxedPairs = 0; };
	static FContactStats Stats;

private:
	void ResolvePass(const TArray<FSimUnit*>& Units, int32 Pass);
	/** This hull against every planet, moon and asteroid. */
	void ResolveBodyContacts(FSimUnit& Unit, bool bFirstPass);
	/** Pushes the deepest part of the hull out of the ground, moving and turning the ship, with friction. */
	void ResolveBodyContact(FSimUnit& Unit, const FVector& BodyCenter, double BodyRadius, bool bFirstPass);
	void Separate(FSimUnit& A, FSimUnit& B, const FVector& DirectionAOut, double Depth, bool bImpact = true);
	/** Turns a collision impulse into spin. Lever is the contact point from the ship's centre. */
	void ApplySpinImpulse(FSimUnit& Unit, const FVector& Lever, const FVector& Impulse);
	void RamDamage(FSimUnit& Pilot, const FSimUnit* Hit, double ImpactSpeed);
	void QueryNeighbours(const FVector& Center, double Radius, bool bShipsOnly = false);

	FSimWorld& World;
	TArray<FSimUnit*> Neighbours;
	TMap<FSimEntityId, uint32> LastRamTick;
};
