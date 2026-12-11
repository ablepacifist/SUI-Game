#pragma once

#include "CoreMinimal.h"
#include "SimCommands.h"
#include "SimTypes.h"

class FSimUnit;
class FSimWorld;
class FSimHangar;
struct FSquadronDefinition;
struct FShipDefinition;
struct FResolvedBay;

enum class ESquadronState : uint8
{
	Launching,
	Escort,
	Patrol,
	Engage,
	AttackApproach,
	AttackRelease,
	AttackExtend,
	ReturnToHangar
};

/** Turns "fly toward this point" into a control intent, so squadron AI flies like a pilot. */
namespace CraftSteering
{
	/** bRouteAroundBodies off flies straight at the point even close over a planet, for a strafing run that pulls up by itself. */
	SUISIM_API FControlIntent Toward(const FSimUnit& Craft, FVector WorldPoint, float Throttle, bool bRouteAroundBodies = true);
	/** Where a target will be when a craft flying at Speed reaches it. */
	SUISIM_API FVector LeadPoint(const FVector& From, double Speed, const FVector& TargetPosition, const FVector& TargetVelocity);
}

/** Small craft flying and fighting together: a leader, wingmen in formation, one target and one state machine.
 *  Decisions run every few ticks. Steering runs every tick. */
class SUISIM_API FSimSquadron
{
public:
	FSimSquadron(FSimWorld& InWorld, FSimEntityId InId, const FSquadronDefinition& InDefinition, FName InFactionId, FSimHangar* InHangar, const FVector& LaunchDirection);

	FSimWorld& World;
	const FSimEntityId Id;
	const FSquadronDefinition& Definition;
	const FName FactionId;
	FSimHangar* const Hangar;
	/** Population counted against the side's cap, 0 when launched from a carrier. */
	int32 PopulationCost = 0;

	FSimUnit* Carrier() const;
	ESquadronState GetState() const { return State; }
	FSimUnit* GetTarget() const { return Target; }
	bool IsStrafingTroops() const { return bStrafingTroops; }
	FSimUnit* GetOrderedTarget() const { return OrderedTarget; }
	int32 GetRunsCompleted() const { return RunsCompleted; }
	/** After a stop order: escorts its carrier without chasing enemies until told otherwise. */
	bool IsStoodDown() const { return bStandDown; }
	/** Flying to an ordered point, ignoring enemies on the way until it arrives. */
	bool IsTravelling() const { return bTravelling; }
	const TArray<FSimUnit*>& GetMembers() const { return Members; }
	int32 AliveCount() const { return Members.Num(); }
	bool IsWipedOut() const { return Members.Num() == 0; }
	FSimUnit* Leader() const { return Members.Num() > 0 ? Members[0] : nullptr; }
	float GetLastNearestEnemyDistance() const { return LastNearestEnemyDistance; }
	int32 GetCurrentDecisionInterval() const { return CurrentDecisionInterval; }
	/** The player-flown member, always the leader while set, or null. */
	FSimUnit* GetPossessedCraft() const { return PossessedCraft; }
	EWingmanStance GetWingmanStance() const { return WingmanStance; }

	void AddMember(FSimUnit& Craft);
	void SetPossessed(FSimUnit& Craft);
	void ReleasePossessed(FSimUnit& Craft);
	void SetWingmanStance(EWingmanStance Stance);

	/** Attack a specific target with the whole squadron, null clears the order. */
	void OrderAttack(FSimUnit* InTarget);
	/** Patrols around a point. With bIgnoreEnemiesOnTheWay it gets there first, then fights. */
	void OrderPatrol(const FVector& Point, bool bIgnoreEnemiesOnTheWay = false);
	/** Breaks off and escorts the carrier, or holds position without one, until a new order. */
	void OrderEscort();
	void OrderReturnToHangar();
	/** Passes the patrol point and anchor to Carry, which may move them. */
	void CarryPoints(TFunctionRef<void(FVector&)> Carry) { Carry(PatrolPoint); Carry(LastAnchor); }

	void SimStep(float DeltaTime);

private:
	void StepPossessed();
	void PruneLost();
	void SetState(ESquadronState NewState);
	void SetTarget(FSimUnit* NewTarget);
	void EnterCombatState(FSimUnit* InTarget);
	void ResumeAi();
	ESquadronState IdleState() const;
	FVector Anchor();
	void Decide();
	double DistanceToTarget() const;
	static double SurfaceDistance(const FSimUnit& From, const FSimUnit& InTarget);
	void Steer();
	double OrbitRadius() const;
	FControlIntent SteerOrbit(const FSimUnit& InLeader, const FVector& InAnchor, double Radius, float Throttle) const;
	FControlIntent SteerSlot(const FSimUnit& Craft, const FSimUnit& InLeader, int32 Index, float BaseThrottle) const;
	FControlIntent SteerEngage(const FSimUnit& Craft, int32 Index);
	/** A strafing run at a point on the ground: dive at it, pull up low over the ground, climb away, come round again. */
	FControlIntent SteerStrafe(const FSimUnit& Craft, int32 Index, const FVector& Point);
	/** Strafe an enemy trooper on the ground, when there's no ship or ground target to fight. */
	void StartStrafing(FSimEntityId SiteId, FSimEntityId TroopId);
	void StopStrafing();
	/** Steers a craft home and docks it when close. False once docked. */
	bool SteerReturn(FSimUnit& Craft, int32 Index, FControlIntent& OutIntent);

	TArray<FSimUnit*> Members;
	TArray<float> ExtendTimers;
	ESquadronState State = ESquadronState::Launching;
	FSimUnit* Target = nullptr;
	FSimUnit* OrderedTarget = nullptr;
	FSimUnit* PossessedCraft = nullptr;
	bool bStrafingTroops = false;
	FSimEntityId StrafeSiteId;
	FSimEntityId StrafeTroopId;
	EWingmanStance WingmanStance = EWingmanStance::FollowMe;
	FVector PatrolPoint = FVector::ZeroVector;
	bool bHasPatrolPoint = false;
	FVector LaunchDirection = FVector::ForwardVector;
	FVector ExtendDirection = FVector::ForwardVector;
	FVector LastAnchor = FVector::ZeroVector;
	float StateTimer = 0.f;
	int32 DecisionCountdown = 0;
	int32 RunsCompleted = 0;
	bool bStandDown = false;
	bool bTravelling = false;
	float TravelTimer = 0.f;
	float LastNearestEnemyDistance = TNumericLimits<float>::Max();
	int32 CurrentDecisionInterval = 1;
};

/**
 * A carrier's hangar. Launches squadrons on its own or on command, at most HangarCapacity out at once and
 * LaunchInterval apart, from a reserve. Docked squadrons go back to the reserve. A destroyed hangar hardpoint stops
 * launches. If the hull has a real bay, craft start inside it on launch lanes and come home through its door.
 */
class SUISIM_API FSimHangar
{
public:
	FSimHangar(FSimUnit& InCarrier, const FShipDefinition& Definition);

	FSimUnit& Carrier;
	const int32 MaxActive;
	const float LaunchInterval;
	/** When true the hangar launches by itself whenever it can. */
	bool bAutoLaunch = true;

	/** Squadrons left to launch, -1 = unlimited. */
	int32 GetReserves() const { return Reserves; }
	float GetLaunchCooldown() const { return LaunchCooldown; }
	const TArray<FSimSquadron*>& GetActiveSquadrons() const { return ActiveSquadrons; }
	const TArray<const FSquadronDefinition*>& GetSquadronTypes() const { return Types; }

	bool IsOperational() const;
	/** True when a launch would succeed right now, ignoring which type. */
	bool CanLaunch() const;
	void SimStep(float DeltaTime);
	/** Launches the given type, or the next in rotation. Null if it cannot launch now. */
	FSimSquadron* Launch(const FSquadronDefinition* Type);
	/** Launch point and direction: the middle of the bay door facing out, or the hangar hardpoint without a bay. */
	void GetLaunchPose(FVector& OutPosition, FVector& OutDirection) const;
	FVector GetDockPoint() const;

	/** True when the hull has a real hangar bay. */
	bool HasBay() const;
	/** The bay in world space, it rides the carrier. False without one. */
	bool GetBay(FResolvedBay& Out) const;
	/** Launch lanes for Count craft: where each starts in the bay and where its lane ends outside the door, and the
	 *  rotation they sit at. False without a bay, or if the craft don't fit. */
	bool GetLaunchLanes(const FShipDefinition& Craft, int32 Count, TArray<FVector>& OutStarts, TArray<FVector>& OutExits, FQuat& OutRotation) const;
	/** Puts a craft on its launch lane: it is flung from Start to Exit in the carrier's frame, then flies free. */
	void BeginCatapult(FSimUnit& Craft, const FVector& Start, const FVector& Exit, const FQuat& Rotation) const;
	/** A point lined up in front of the bay door, close enough to fly straight in. */
	bool IsOnFinal(const FVector& WorldPoint) const;
	/** The last craft of a squadron docked: it returns to the reserve. */
	void OnSquadronDocked(FSimSquadron& Squadron);

	/** The next flight waits on the deck: SquadronSize craft of the next type in the rotation, parked where a trooper can walk
	 *  up to them. A launch takes off from there. Tops the deck up when nothing is taking off or landing. */
	void ParkNextFlight();
	/** Craft of this hangar parked on its deck, ready to launch, not ones the player has taken. */
	TArray<FSimUnit*> GetParkedCraft(const FSquadronDefinition* Type = nullptr) const;
	/** The type the parked flight is, or null. */
	const FSquadronDefinition* GetNextFlightType() const;
	/** A craft coming home lands on a free berth on the deck and stays there. False if the deck is full. */
	bool ParkReturningCraft(FSimUnit& Craft);

private:
	void PruneGone();
	void ResolveBayOnce() const;
	/** Is any of this hangar's craft taking off or landing right now? */
	bool IsDeckBusy() const;

	TArray<FSimEntityId> Parked; // craft waiting on the deck, in the order they were parked
	float ParkCooldown = 0.f; // after the deck turned out full, wait before trying again

	// The bay in the carrier's frame, found once.
	mutable bool bBayResolved = false;
	mutable bool bHasBay = false;
	mutable FVector BayMouthLocal = FVector::ZeroVector;
	mutable FVector BayNormalLocal = FVector::ZeroVector;
	mutable FVector BayULocal = FVector::ZeroVector;
	mutable FVector BayVLocal = FVector::ZeroVector;
	mutable FVector2D BayHalfSize = FVector2D::ZeroVector;
	mutable double BayDepth = 0.0;

	TArray<const FSquadronDefinition*> Types;
	TArray<FSimSquadron*> ActiveSquadrons;
	int32 NextTypeIndex = 0;
	int32 Reserves = -1;
	float LaunchCooldown = 0.f;
};
