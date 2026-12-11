#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"
#include "SimRandom.h"

struct FInteriorLayoutDefinition;
struct FTroopDefinition;

/** What a crew member does when the player isn't controlling it. */
enum class EInteriorBehaviour : uint8
{
	Idle, // stand around, turning now and then
	Patrol, // walk a loop between rooms
	Guard, // stay near a post, usually a system room
	Assault, // open ground: take the nearest objective that isn't ours, then hold it
	Follow // open ground: keep up with our player-controlled trooper
};

/** A person aboard a ship or on a ground site. Position and facing are ship-local - yaw 0 = toward the bow, +X. The
 *  interior never sees the ship's own motion. */
class SUISIM_API FInteriorUnit
{
public:
	FSimEntityId Id;
	FName FactionId;
	const FTroopDefinition* Definition = nullptr;

	FVector Position = FVector::ZeroVector;      // ship-local metres, on the floor
	FVector PreviousPosition = FVector::ZeroVector;
	double FacingYawDegrees = 0.0;                   // 0 = facing the bow +X
	double PreviousFacingYawDegrees = 0.0;
	bool bPlayerControlled = false;
	float Health = 100.f;
	bool bAlive = true;

	float WalkSpeed = 4.f; // m/s
	float RunSpeed = 7.f;

	// Movement intent for the next step, from FInteriorMoveCommand or the AI.
	float IntentForward = 0.f; // -1..1
	float IntentRight = 0.f;   // -1..1
	bool bRun = false;
	double IntentYawDegrees = 0.0;
	bool bPlayerFire = false; // left mouse
	bool bPlayerSabotage = false; // hold E in a system room

	// Combat
	FSimEntityId TargetId; // the enemy it is fighting
	float FireCooldown = 0.f;  // seconds until it can fire again
	float DeathTimer = 0.f;    // seconds a corpse lingers before removal

	// AI, ignored while player controlled
	EInteriorBehaviour Behaviour = EInteriorBehaviour::Idle;
	FVector HomePost = FVector::ZeroVector; // the post it guards
	TArray<FVector> PathWaypoints;          // ship-local points to walk through in order
	int32 PathIndex = 0;
	int32 DecisionCountdown = 0; // ticks until the next AI decision, staggered per unit

	FVector InterpolatedPosition(float Alpha) const { return FMath::Lerp(PreviousPosition, Position, static_cast<double>(Alpha)); }
	double InterpolatedYawDegrees(float Alpha) const;
};

/**
 * A ship's walkable interior, simulated in ship-local metres on the world's 30 Hz tick and drawn riding the ship.
 * Movement is a capsule kept inside the room boxes, with no engine physics, so it stays deterministic. Crew find their
 * way over a graph of rooms and doorways. The player controls one of them.
 */
class SUISIM_API FInteriorWorld
{
public:
	FInteriorWorld(const FInteriorLayoutDefinition& InLayout, FSimEntityId InShipId);

	FInteriorWorld(const FInteriorWorld&) = delete;
	FInteriorWorld& operator=(const FInteriorWorld&) = delete;

	FSimEntityId GetShipId() const { return ShipId; }
	const FInteriorLayoutDefinition& GetLayout() const { return Layout; }

	/** Spawns a lone controllable avatar at the first spawn point, for ships with no crew. */
	FInteriorUnit* SpawnAvatar(FSimEntityId Id, bool bPlayerControlled);
	/** Spawns a crew member of the given type and faction at a post with an AI behaviour. */
	FInteriorUnit* SpawnTroop(FSimEntityId Id, const FTroopDefinition& Definition, FName Faction, const FVector& PostShipLocal, EInteriorBehaviour Behaviour);
	void RemoveAvatar(FSimEntityId Id);
	FInteriorUnit* FindAvatar(FSimEntityId Id) const;
	/** The single player-controlled unit, a possessed crew member or a lone avatar, or null. */
	FInteriorUnit* GetPlayerAvatar() const;
	/** Crew of a faction, for cycling possession. */
	TArray<FInteriorUnit*> CrewOfFaction(FName Faction) const;
	/** Make a unit player-controlled or hand it back to its AI. */
	void SetUnitPlayerControlled(FSimEntityId Id, bool bControlled);
	const TArray<TUniquePtr<FInteriorUnit>>& GetUnits() const { return Units; }
	bool IsEmpty() const { return Units.Num() == 0; }
	/** A shot from the sky landing at a local point: hurts every living trooper not of the shooter's side within Radius.
	 *  Returns how many were hit. */
	int32 DamageTroopsNear(const FVector& LocalPoint, double Radius, float Damage, FName ShooterFaction);

	/** Sets the player-controlled unit's intent for the next step, from FInteriorMoveCommand. */
	void SetPlayerIntent(float Forward, float Right, bool bRun, double YawDegrees, bool bFire, bool bSabotage);

	// Sabotage: planting a charge in a system room destroys its hardpoint outside
	/** True while the controlled trooper stands in a system room. bOutDestroyed is set once that system is gone. */
	bool GetSabotageStatus(FName& OutSlotId, float& OutProgress, bool& bOutDestroyed) const;
	/** Returns and clears the system slots destroyed since the last call. */
	TArray<FName> DrainDestroyedSystems();
	/** Finishes sabotaging the player's current system room at once. */
	void DebugCompleteSabotage();

	// Capture: holding the bridge takes the ship
	/** Who owns the ship right now, set by the host before Step. */
	void SetOwnerFaction(FName Faction) { OwnerFaction = Faction; }
	FName GetOwnerFaction() const { return OwnerFaction; }
	/** Bridge capture state for the HUD, true while the controlled trooper is on the bridge. bOutOwn = it's already
	 *  the player's ship. BOutContested = a defender is in the room too. */
	bool GetBridgeCaptureStatus(float& OutProgress, bool& bOutContested, bool& bOutOwn) const;
	/** Returns and clears the faction that just took the bridge, or NAME_None. */
	FName TakePendingCapture();
	/** Marks the ship as captured, for the HUD. */
	void MarkCaptured() { bCaptured = true; }
	bool WasCaptured() const { return bCaptured; }
	/** Completes the bridge capture at once if the player is on the bridge. */
	void DebugCaptureBridge();
	/** True when the room at this index is the bridge, the capture room. */
	bool IsBridgeRoom(int32 RoomIndex) const;

	/** Returns true and restarts once Interval has passed. Times crew reinforcements. */
	bool TakeRespawnTick(float DeltaTime, float Interval);
	/** Living units of a faction. */
	int32 CountAlive(FName Faction) const;
	/** The player stops controlling their avatar. The interior keeps running. */
	void ReleasePlayerControl();
	/** How many factions still have someone alive aboard, 2 or more means a fight is on. */
	int32 FactionsPresent() const;

	/** Advances every person by one fixed tick. */
	void Step(float DeltaTime);

	/** A blaster shot this tick, for presentation. */
	struct FInteriorShot { FVector From = FVector::ZeroVector; FVector To = FVector::ZeroVector; bool bHit = false; FName FactionId; };
	const TArray<FInteriorShot>& GetShotsThisTick() const { return ShotsThisTick; }

	/** True when a straight line stays inside the rooms, walls block fire and sight. */
	bool LineOfSightClear(const FVector& From, const FVector& To) const;

	/** True when the point is inside a room, inset by the capsule radius. */
	bool IsWalkable(const FVector& ShipLocalPoint) const;
	/** Moves From toward To inside the rooms, sliding along walls. */
	FVector ClampMove(const FVector& From, const FVector& To) const;
	/** Floor height under - X, Y, or 0 outside every room. */
	double FloorAt(double X, double Y) const;

	/** The index of the room containing - X, Y, or INDEX_NONE. */
	int32 RoomIndexAt(const FVector& P) const;
	/** True when the player-controlled unit stands in this room. */
	bool PlayerInRoom(FName RoomId) const;
	/** True once the room's system has been destroyed. */
	bool IsRoomDestroyed(int32 RoomIndex) const { return SystemDestroyed.IsValidIndex(RoomIndex) && SystemDestroyed[RoomIndex]; }
	/** Room-to-room path through the doorways. False if unreachable. */
	bool FindPath(int32 FromRoom, int32 ToRoom, TArray<FVector>& OutWaypoints) const;

	/** A hash of every person's state, for determinism checks. */
	uint32 StateHash() const;

	// Open ground: the same people on a planet's surface
	/** Makes the floor follow a sphere of this radius with its top at the origin. 0 = flat floors, a ship. */
	void SetGroundSphere(double Radius) { GroundRadius = FMath::Max(0.0, Radius); }
	bool IsGround() const { return GroundRadius > 0.0; }
	double GetGroundRadius() const { return GroundRadius; }
	/** A footprint on the ground nobody walks into - a landed craft, a structure. */
	struct FObstacle { FVector2D Center = FVector2D::ZeroVector; FVector2D Half = FVector2D::ZeroVector; double YawDegrees = 0.0; };
	/** Replaces the footprints. The host refreshes them every tick. */
	void SetObstacles(const TArray<FObstacle>& InObstacles) { Obstacles = FixedObstacles; Obstacles.Append(InObstacles); }
	const TArray<FObstacle>& GetObstacles() const { return Obstacles; }
	/** True when the point is inside a footprint grown by Margin. */
	bool InObstacle(const FVector& Local, double Margin) const;
	/** True when walking straight from A to B misses every footprint grown by Margin. Footprints that already hold A or
	 *  B are ignored. */
	bool GroundSegmentClear(const FVector2D& A, const FVector2D& B, double Margin) const;
	/** A path from Start to Goal around the footprints in the way: the corners to pass, then the goal. */
	void PlanGroundPath(const FVector2D& Start, const FVector2D& Goal, TArray<FVector>& OutWaypoints) const;

	// Objectives on open ground
	/** A structure's capture point. One side standing in it with none of the owner's side takes it over
	 *  GroundCaptureSeconds. Both sides in it means contested. Progress carries over by id when the host refreshes. */
	struct FCapturePoint
	{
		FSimEntityId StructureId;
		FVector2D Center = FVector2D::ZeroVector; // local x, y
		double Radius = 8.0;
		FName Owner; // the structure's side
		FName Holder; // the side taking it
		float Progress = 0.f; // 0..1
		bool bContested = false; // both sides are in it
		bool bShieldConsole = false; // a shield generator: its side lowers or raises the dome here
	};
	void SetCapturePoints(TArray<FCapturePoint> InPoints);
	const TArray<FCapturePoint>& GetCapturePoints() const { return CapturePoints; }
	/** The capture point holding this local point, or null. */
	const FCapturePoint* CapturePointAt(const FVector& Local) const;
	/** Structures taken since the last call, with the side that took each. */
	TArray<TPair<FSimEntityId, FName>> DrainCapturedStructures();
	/** The console of a shield generator the player's side holds, if their trooper stands at it, its capture point, else null.
	 *  Holding E there for ShieldConsoleSeconds lowers the dome, or raises it again. */
	const FCapturePoint* ShieldConsoleInReach() const;
	float GetShieldConsoleProgress() const { return ShieldConsoleProgress; }
	/** Generators whose dome was lowered or raised since the last call. */
	TArray<FSimEntityId> DrainShieldToggles();
	static constexpr float ShieldConsoleSeconds = 3.f;
	/** A standing order for every trooper of a side, including the player's own trooper for when they switch away. */
	void OrderFaction(FName Faction, EInteriorBehaviour Order);
	static constexpr float GroundCaptureSeconds = 8.f;

	/** Forward direction for a yaw - 0 = +X, the bow. */
	static FVector ForwardFor(double YawDegrees);
	static FVector RightFor(double YawDegrees);

	static constexpr float CapsuleRadius = 0.35f;

private:
	struct FNavEdge { int32 To; FVector Door; };

	void BuildNavGraph();
	void MoveUnit(FInteriorUnit& Unit, float DeltaTime) const;
	void SeparateUnits(); // nobody stands inside anybody
	void MoveOutOfObstacles(); // anyone a craft or structure ended up on top of steps out beside it
	FVector StepRoundPeople(const FInteriorUnit& Unit, const FVector& To) const; // a step that doesn't end inside anyone
	void StepTroopAi(FInteriorUnit& Unit);
	void DecideTroop(FInteriorUnit& Unit);
	void PathToward(FInteriorUnit& Unit, const FVector& Goal) const;

	// Combat
	FInteriorUnit* FindLiving(FSimEntityId Id) const;
	FInteriorUnit* NearestEnemyInSight(const FInteriorUnit& Unit) const;
	FInteriorUnit* BestEnemyInFront(const FInteriorUnit& Unit) const;
	bool EngageTarget(FInteriorUnit& Unit, FInteriorUnit& Target); // face, approach and fire. True when handled
	void Fire(FInteriorUnit& Shooter, FInteriorUnit* Target, const FVector& FallbackDirection);
	void ApplyTroopDamage(FInteriorUnit& Target, float Damage);

	void StepSabotage(float DeltaTime);
	void StepBridgeCapture(float DeltaTime);
	void StepShieldConsole(float DeltaTime);
	float ShieldConsoleProgress = 0.f;
	bool bShieldConsoleWaitsForRelease = false; // one toggle per press
	TArray<FSimEntityId> PendingShieldToggles;

	const FInteriorLayoutDefinition& Layout;
	FSimEntityId ShipId;
	TArray<TUniquePtr<FInteriorUnit>> Units;
	TArray<TArray<FNavEdge>> Adjacency; // room graph - nodes = rooms, edges = doorways
	FSimRandom Random; // seeded from the ship id
	TArray<FInteriorShot> ShotsThisTick;
	TArray<float> SabotageProgress; // per room, 0..1
	TArray<bool> SystemDestroyed;       // per room
	TArray<FName> PendingDestroyedSystems; // for the host to apply
	FName PendingCaptureFaction; // took the bridge this step, for the host to apply
	FName OwnerFaction; // set by the host each tick
	FName BridgeCaptureFaction; // progress restarts when the holder changes
	float BridgeCaptureProgress = 0.f;  // 0..1 toward seizing the bridge
	bool bCaptured = false; // for the HUD
	float RespawnTimer = 0.f; // time toward the next crew reinforcement
	double GroundRadius = 0.0; // above zero on open ground
	TArray<FObstacle> FixedObstacles; // holes in the deck
	TArray<FObstacle> Obstacles;      // the fixed ones plus whatever stands on the floor this tick
	TArray<FCapturePoint> CapturePoints; // in the host's order
	TArray<TPair<FSimEntityId, FName>> PendingCapturedStructures;
	void StepGroundCapture(float DeltaTime);
	bool DecideGroundOrder(FInteriorUnit& Unit); // Assault / Follow on open ground. False = normal behaviour
};
