#pragma once

#include "CoreMinimal.h"
#include "BattleSystems.h"
#include "CommandQueue.h"
#include "ContentRegistry.h"
#include "CraftCollision.h"
#include "FleetAiCommander.h"
#include "FleetGroupSystem.h"
#include "InteriorWorld.h"
#include "ProjectileSystem.h"
#include "SimClock.h"
#include "SimEntityId.h"
#include "SimEvents.h"
#include "SimRandom.h"
#include "SimSquadron.h"
#include "SimTurret.h"
#include "SimUnit.h"
#include "SpaceFrame.h"
#include "SpatialGrid.h"

/** A hull opening in world space: the door's centre, outward normal, the across U and up V axes and half-size. */
struct FResolvedOpening
{
	FVector Center = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
	FVector TangentU = FVector::ZeroVector;
	FVector TangentV = FVector::ZeroVector;
	FVector2D HalfSize = FVector2D::ZeroVector;
};

/** A hangar bay in world space: its door, and how deep the hollow behind it goes. */
struct FResolvedBay
{
	FResolvedOpening Mouth;
	double Depth = 0.0;
};

/**
 * The whole simulation of one battle: clock, commands, units and every system that moves them. No engine objects
 * and no globals, so it runs headless and ticks deterministically at 30 Hz. Commands go in, events come out.
 */
class SUISIM_API FSimWorld
{
public:
	explicit FSimWorld(const FContentRegistry& InContent);
	~FSimWorld();

	FSimWorld(const FSimWorld&) = delete;
	FSimWorld& operator=(const FSimWorld&) = delete;

	const FContentRegistry& Content;

	FSimClock Clock;
	FSimRandom Random;
	FEntityRegistry Entities;
	FSimEventBus Events;
	FCommandQueue Commands;
	/** Sides whose carriers hold their squadrons until told to launch - the player's, outside watch mode. */
	TSet<FName> ManualLaunchFactions;
	FCommandRecorder Recorder;
	FSpaceFrame SpaceFrame;
	FBattleSpace BattleSpace;
	FSpatialGrid Grid;
	FCraftCollision Collision;
	FFleetGroupSystem Groups;
	FProjectileSystem Projectiles;
	FReinforcementSystem Reinforcements;
	FMatchSystem Match;

	const FCombatRulesDefinition& Rules() const { return RulesOverride ? *RulesOverride : Content.GetCombatRules(); }
	/** The damage table, or null when none is loaded, every multiplier 1. */
	const FDamageTableDefinition* Damage() const;
	const FScaleProfileDefinition& Scale() const;
	/** Tests and special scenarios: use these rules instead of the registry's. */
	void OverrideRules(const FCombatRulesDefinition* InRules) { RulesOverride = InRules; }

	// Units
	FSimUnit* SpawnUnit(const FShipDefinition& Definition, FName FactionId, const FVector& Position, const FQuat& Rotation);
	FSimUnit* SpawnUnit(FName DefinitionId, FName FactionId, const FVector& Position, const FQuat& Rotation);
	/** Stands the ground structures of every surface site on their bodies. Sites on orbiting bodies are skipped. Returns
	 *  how many were placed. */
	int32 SpawnSurfaceStructures();
	/** Where a ground structure of the given definition stands at a surface site, and how it is turned. */
	static void SurfaceStructurePose(const FCelestialBody& Body, const FSurfaceSite& Site, const FSurfaceStructure& Structure,
	                                 const FShipDefinition& Definition, FVector& OutPosition, FQuat& OutRotation);
	/** Removes a unit from the battle. The object stays valid but is marked despawned. */
	void DespawnUnit(FSimUnit& Unit);
	/**
	 * Clears the battle for a new sandbox scenario: despawns every unit and squadron and resets projectiles, commands, AI,
	 * the match and reinforcements. With bFlat the space frame is cleared too, leaving flat space. The clock keeps
	 * running and entity ids keep counting up. Every FSimUnit is freed, so any pointers held to them must be dropped first.
	 */
	void ResetForScenario(bool bFlat = true);
	FSimUnit* FindUnit(FSimEntityId Id) const;
	/** Active units in spawn order. */
	const TArray<FSimUnit*>& GetUnits() const { return Active; }
	int32 GetPendingDespawnCount() const { return PendingDespawns.Num(); }

	// Squadrons
	/** Spawns a squadron in formation around a point, facing Direction. With SlotPositions, one per craft such as launch
	 *  lanes in a hangar, each craft goes on its slot with SlotRotation instead. Hangar may be null. */
	FSimSquadron* CreateSquadron(const FSquadronDefinition& Definition, FName FactionId, const FVector& Position, const FVector& Direction, FSimHangar* Hangar,
		const TArray<FVector>* SlotPositions = nullptr, const FQuat& SlotRotation = FQuat::Identity);
	/** A squadron made of craft that already exist, for example the flight parked on a carrier's deck. */
	FSimSquadron* FormSquadron(const FSquadronDefinition& Definition, FName FactionId, const FVector& Direction, FSimHangar* Hangar, const TArray<FSimUnit*>& Craft);
	/** Live squadrons in creation order. */
	const TArray<FSimSquadron*>& GetSquadrons() const { return ActiveSquadrons; }
	/** Decision interval in ticks. Slower for squadrons far from any enemy. */
	int32 SquadronDecisionInterval(const FSimSquadron& Squadron) const;
	/** Best target within Range of Anchor: fighters prefer small craft, bombers capital ships, nearer first. Also
	 *  reports the distance to the nearest enemy. */
	FSimUnit* FindSquadronTarget(FName FactionId, const FVector& SquadronPosition, const FVector& Anchor, double Range, bool bPreferCapitalShips, float& OutNearestEnemyDistance) const;
	/** An enemy trooper on the ground for a squadron to strafe, the nearest within Range of Anchor or of the squadron,
	 *  in sight and not under a shield it can't get into. False when there is none. */
	bool FindGroundTroopTarget(FName FactionId, const FVector& SquadronPosition, const FVector& Anchor, double Range, FSimEntityId& OutSiteId, FSimEntityId& OutTroopId) const;
	/** Where a trooper on a ground site stands in the world. False once it is dead or gone. */
	bool GroundTroopPosition(FSimEntityId SiteId, FSimEntityId TroopId, FVector& OutWorld) const;
	/** A fighter's shot that struck the ground: it hurts enemy troopers right where it lands. */
	void DamageGroundAt(const FVector& WorldPoint, float Damage, FName ShooterFaction);

	// Interiors, simulated only while someone is aboard
	/** Goes aboard a ship: creates its interior if needed and spawns a controlled crew member. Null if it has none.
	 *  Given a craft parked in the ship's hangar, the crew member starts on the deck beside it. */
	FInteriorWorld* EnterInterior(FSimEntityId ShipId, FSimEntityId BesideCraftId = FSimEntityId::Invalid());
	/** Leaves a ship's interior. The interior is dropped once nobody is aboard. */
	void ExitInterior(FSimEntityId ShipId);
	/** The interior of an occupied ship, or null. */
	FInteriorWorld* GetInterior(FSimEntityId ShipId) const;
	const TMap<FSimEntityId, TUniquePtr<FInteriorWorld>>& GetInteriors() const { return Interiors; }
	/** Drops a squad of enemy marines into an occupied ship. Returns how many spawned. */
	int32 SpawnInteriorEnemies(FSimEntityId ShipId, int32 Count);
	/** Puts a boarding party of AttackerFaction marines into the target's hangar. Its crew defend. bPossessFirstBoarder
	 *  gives the player the first boarder. Returns the interior, or null if the ship has none. */
	FInteriorWorld* BoardShip(FSimEntityId TargetShipId, FName AttackerFaction, int32 PartySize, bool bPossessFirstBoarder = false);
	/** The ship changes side and drops its orders. Its interior is left alone, so the old crew keep fighting. */
	void CaptureShip(FSimUnit& Ship, FName NewFaction);

	// Boarding runs
	/** Launches a boarding craft from Carrier toward Target. It flies to the target's hangar and breaches with an AI
	 *  boarding party. Null if the carrier has no working hangar or there is no transport type. */
	FSimUnit* LaunchBoardingCraft(FSimUnit& Carrier, FSimUnit& Target);
	/** True while this faction already has a boarding craft on its way. */
	bool HasBoardingRunInFlight(FName Faction) const;
	/** True once the boarding craft is lined up with the target's door and flying straight in, so avoidance stops
	 *  pushing it away from that hull. The hull stays solid the whole time. */
	bool IsBoardingCraftOnFinalApproach(FSimEntityId CraftId, FSimEntityId TargetId) const;
	/** True when Ship can be boarded: it has an interior and a working hangar to fly into. */
	static bool IsBoardable(const FSimUnit& Ship);

	// Landing runs: an AI transport flies from its carrier's hangar down to the ground and puts its squad out
	/** Sends the transport parked on Carrier's deck to land at a point on the ground. Null if it has none. */
	FSimUnit* SendLandingCraft(FSimUnit& Carrier, const FVector& GroundPoint);
	bool HasLandingRunInFlight(FName Faction) const;

	// Ground: troops on a planet's surface
	/** The ground site containing this point, or Invalid. A site is an ordinary interior laid on the curved surface,
	 *  riding an invisible anchor unit at its centre, so troops on the ground work like troops aboard ships. */
	FSimEntityId FindGroundSite(const FVector& WorldPoint) const;
	/** FindGroundSite, or a new site of this radius on the surface below the point. Never on an orbiting body. */
	FSimEntityId FindOrCreateGroundSite(const FVector& WorldPoint, double Radius = 300.0);
	bool IsGroundSite(FSimEntityId Id) const;
	/** A landed craft puts PartySize troops out beside it. bPossessFirst puts the player in the first one. */
	FInteriorWorld* DisembarkOnSurface(FSimUnit& Craft, FName Faction, int32 PartySize, bool bPossessFirst);
	/** A trooper climbs back into a landed craft within reach and leaves the ground. */
	bool EmbarkFromSurface(FSimEntityId SiteId, FSimEntityId TroopId, FSimUnit& Craft);
	/** How close a trooper must be to the craft's edge to climb in. */
	static constexpr double EmbarkReach = 12.0;
	/** A landing this far outside a map site's radius still joins that site's ground fight. */
	static constexpr double OutpostApproach = 600.0;

	// Profiling, never read by the simulation
	/** Milliseconds spent in each part of the last Step. */
	enum EStepPhase : uint8 { PhaseAi, PhaseSquadrons, PhaseGrid, PhasePursuit, PhaseNav, PhaseAvoid, PhaseMotor, PhaseTurret,
		PhaseDocking, PhaseContacts, PhaseProjectiles, PhaseRest, PhaseCount };
	double PhaseMilliseconds[PhaseCount] = {};
	static const TCHAR* PhaseName(int32 Phase);

	// Planetary shields
	/** A shield generator's dome. Shots from outside stop on it, whoever fired them, and enemy ships can't fly in. Fire
	 *  from under it gets out. Rebuilt every tick from the live generators that aren't lowered, so it drops when the
	 *  generator dies or its side lowers it, and a captured generator keeps it up for its new side. */
	struct FPlanetaryShield { FSimEntityId GeneratorId; FVector Center = FVector::ZeroVector; double Radius = 0.0; FName Owner; };
	const TArray<FPlanetaryShield>& GetPlanetaryShields() const { return PlanetaryShields; }
	/** The first dome a shot from From along Step would hit coming in from outside. Every dome stops shots from outside,
	 *  the owner's too. Its side lowers it at the generator's console to bombard what's under it. */
	bool ShieldStopsShot(const FVector& From, const FVector& Step, double& OutDistance, int32& OutIndex) const;
	/** True when a point is under a dome owned by someone other than Faction. */
	bool IsUnderEnemyShield(FName Faction, const FVector& Point) const;

	/** Finds a hull opening, for example "hangar", in world space, from authored data or from the hangar hardpoint. */
	bool ResolveOpening(const FSimUnit& Ship, FName Kind, FResolvedOpening& Out) const;
	/** The ship's hangar bay: its door plus how deep the hollow behind it goes. False if there is no hollow. */
	bool ResolveBay(const FSimUnit& Ship, FResolvedBay& Out) const;
	/** Is this world point inside the ship's solid hull, any of its collision boxes? */
	static bool IsInsideHull(const FSimUnit& Ship, const FVector& WorldPoint);
	/** Where a craft parks inside Target's hangar: on the floor, nose in, level with the ship. bFarFromDoor puts it at the
	 *  back of the bay instead of nearest the door, out of the way of craft launching. */
	bool FindBerth(const FSimUnit& Craft, const FSimUnit& Target, FVector& OutSeatWorld, FQuat& OutSeatRotationWorld, bool bFarFromDoor = false) const;
	/** Puts a new craft on a free berth in Ship's hangar, parked. Null if the deck has no room for it. */
	FSimUnit* ParkCraft(FSimUnit& Ship, const FShipDefinition& Craft, bool bFarFromDoor = false);
	/** A craft parked in its carrier's bay lifts off, lines up with the door and flies out through it. Lane spreads a flight
	 *  across the door - 0 = middle, then alternating sides; Delay holds it on the deck first. False without a bay room. */
	bool BeginTakeOff(FSimUnit& Craft, const FSimUnit& Carrier, int32 Lane, float Delay);
	/** Can this craft pass the bay's door, level, through the floor or roof, or pointing out, through a side door? */
	static bool FitsThroughDoor(const FShipDefinition& Craft, const FHangarBay& Bay);
	/** Sets a craft down on a berth inside Target's bay: in through the door, then across the deck onto the berth. */
	void BeginBayLanding(FSimUnit& Craft, const FSimUnit& Target, const FVector& SeatWorld, const FQuat& SeatRotationWorld);
	/** The transport parked on Ship's deck, or null. */
	FSimUnit* GetDeckTransport(const FSimUnit& Ship) const;
	/** Parks a transport, its squad aboard, on the deck of a ship with a bay and an interior, unless one is already there.
	 *  Returns the parked transport, or null. */
	FSimUnit* EnsureDeckTransport(FSimUnit& Ship);

	// AI
	/** Puts a side under AI control for the match. Seeded, so a match replays the same. */
	FFleetAiCommander* AddAiCommander(FName FactionId, const FAiProfileDefinition& Profile, uint32 Seed = 12345);
	FFleetAiCommander* GetAiCommander(FName FactionId) const;
	const TArray<TUniquePtr<FFleetAiCommander>>& GetAiCommanders() const { return AiCommanders; }

	/** Advances the whole simulation by one tick. */
	void Step();

	/** Where an attacker stops for an attack order: on the line to the target at part of its shortest weapon range,
	 *  or around the planet on our side when the line is blocked. */
	FVector ComputeStandOffPoint(const FSimUnit& Attacker, const FSimUnit& Target) const;

	/** Where an attacker steers while engaging its target. Out of range: the stand-off point. In range: a ship with
	 *  forward guns holds nose-on. A broadside ship circles slowly at firing range. */
	FVector ComputeAttackPosition(const FSimUnit& Attacker, const FSimUnit& Target) const;

	/** The rotation that brings the most guns to bear, held without circling. The best facing is laid along the real
	 *  line to the target, so the ship pitches and rolls as needed against a target above or below it. */
	FQuat ComputeBearingRotation(const FSimUnit& Attacker, const FSimUnit& Target) const;

	/** Ship-local direction a target should be in for the most guns to bear, from the weapon arcs. Returns how many
	 *  bear. Ties prefer level with the deck, then nose-on, then a beam. */
	static int32 BestBearingFacing(const FSimUnit& Ship, FVector& OutTargetDirectionLocal);

	/** A bPrefersBroadside ship circles only while a beam bears at least as many guns as its bow. */
	static bool OrbitsToBroadside(const FSimUnit& Ship);

	/** Routes Unit to Goal around hulls and planets and loads the route into its navigator. The player's own craft is
	 *  never routed. */
	void PlanAndSetDestination(FSimUnit& Unit, const FVector& Goal);

	/** Gravity at a world point: the sum of every body's pull toward its centre, falling off with distance and stopping
	 *  at the top of each body's pull. Zero in deep space. */
	FVector GravityAt(const FVector& Position) const;
	/** A body's surface gravity: authored, or from its size. */
	double SurfaceGravityOf(const FCelestialBody& Body) const;
	/** How high a body's pull reaches: authored, or a fraction of its radius. */
	double GravityPullTopOf(const FCelestialBody& Body) const;

	// Gravity wells
	/** Radius of a body's gravity well from its centre: authored, or a multiple of its radius. */
	double GravityWellRadiusOf(const FCelestialBody& Body) const;
	/** How deep a point sits in any gravity well, bodies' and ships': 1 inside one, falling to 0 a ramp past the edge. */
	double GravityWellDepthAt(const FVector& Position) const;
	/** Engine speed multiplier at a point: 1 inside a gravity well, up to the cruise multiplier far from every well. */
	double CruiseMultiplierAt(const FVector& Position) const;
	/** The body whose gravity well holds this point, the innermost if wells overlap. INDEX_NONE in open space. */
	int32 GravityWellBodyAt(const FVector& Position) const;

	// Called by units and systems
	void OnUnitPossessionChanged(FSimUnit& Unit, bool bPossessed);
	void OnUnitOrderedTargetChanged(FSimUnit& Unit);
	void FireAbilitySalvo(FSimUnit& Caster, const FAbilityDefinition& Ability, FSimUnit& Target, float DamageMultiplier);
	/** A squadron craft launching from or docking with Other, its own carrier. */
	static bool IsLaunchingFromOrDockingWith(const FSimUnit& Craft, const FSimUnit& Other);
	/** A craft coming home that is lined up with its carrier's door and flying in. */
	static bool IsOnHangarFinal(const FSimUnit& Craft, const FSimUnit& Other);

	/** A hash of every unit's state and the projectiles, for determinism checks. */
	uint32 StateHash() const;

private:
	void HandleCommand(const FSimCommandRef& Command);
	bool RouteToSquadron(const FSimCommand& Command, FSimUnit& Issuer);
	void HandleUnitDestroyed(const FUnitDestroyedEvent& Event);
	void StepSquadrons(float DeltaTime);
	/** Docked craft ride their carrier, landing craft settle onto their seat, launched craft fly free once clear. */
	void StepDocking(float DeltaTime);
	/** Flies each boarding craft to its target's hangar and breaches on arrival. */
	void StepBoardingRuns(float DeltaTime);
	/** Keeps a transport parked on the deck of every ship with a bay and an interior. */
	void StepHangarDecks(float DeltaTime);
	/** Flies each landing craft down to its spot, sets it down and sends its squad in. */
	void StepLandingRuns(float DeltaTime);
	struct FLandingRun { FSimEntityId CraftId; FVector GroundPoint = FVector::ZeroVector; FName Faction; };
	TArray<FLandingRun> LandingRuns;
	/** Rechecks the current leg of a planned route and replans when it is blocked or the replan interval has passed. */
	void RevalidatePlan(FSimUnit& Unit);
	void StepLifecycle();
	/** Moves everything inside an orbiting body's gravity well along with the body this tick: units, shots, orders. */
	void CarryWithBodies(const TArray<FVector>& BodyMoves);
	/** Ships that project a gravity well, gathered each tick. */
	TArray<const FSimUnit*> WellShips;

	/** A boarding craft on its way. A list rather than a map so the order stays deterministic. */
	struct FBoardingRun { FSimEntityId CraftId; FSimEntityId TargetId; FName Faction; int32 PartySize = 1; bool bFinalApproach = false; };
	TArray<FBoardingRun> BoardingRuns;

	struct FPendingDespawn
	{
		FSimUnit* Unit = nullptr;
		FSimEntityId Id;
		uint32 DueTick = 0;
	};

	TArray<TUniquePtr<FSimUnit>> Storage;
	TArray<FSimUnit*> Active;
	TMap<FSimEntityId, FSimUnit*> ById;
	TArray<FPendingDespawn> PendingDespawns;
	TArray<TUniquePtr<FSimSquadron>> SquadronStorage;
	TArray<FSimSquadron*> ActiveSquadrons;
	TArray<TUniquePtr<FFleetAiCommander>> AiCommanders;
	TMap<FSimEntityId, TUniquePtr<FInteriorWorld>> Interiors; // boarded ships and ground sites
	struct FGroundSite
	{
		FSimEntityId AnchorId; // the invisible unit at its centre, not in Active
		int32 BodyIndex = INDEX_NONE;
		double Radius = 0.0;
		TUniquePtr<FInteriorLayoutDefinition> Layout; // its open-ground floor
		TUniquePtr<FShipDefinition> AnchorDefinition;
	};
	TArray<FGroundSite> GroundSites;
	TArray<FPlanetaryShield> PlanetaryShields;
	void RefreshPlanetaryShields();
	void KeepHostilesOutOfShields();
	/** The keep-out footprints of everything standing on a ground site this tick - landed craft, structures. */
	void RefreshGroundObstacles(FInteriorWorld& Site, const FSimUnit& Anchor) const;
	/** The footprints of the craft parked in a ship's hangar, so nobody aboard walks through them. */
	void RefreshHangarObstacles(FInteriorWorld& Interior, const FSimUnit& Ship) const;
	/** Moves a person to clear deck beside a craft parked in the ship's hangar, facing the way the craft faces. */
	void PlaceBesideCraft(FInteriorWorld& Interior, const FSimUnit& Ship, const FSimUnit& Craft, FInteriorUnit& Person) const;
	/** The capture points of the structures in a ground site, and their guards the first time a fight opens there. */
	void RefreshGroundObjectives(FInteriorWorld& Site, const FSimUnit& Anchor);
	const FCombatRulesDefinition* RulesOverride = nullptr;

	void StepInteriors(float DeltaTime);
	/** Spawns a ship's troop complement, shared out over the posts with system rooms guarded first. */
	void SpawnCrew(FInteriorWorld& Interior, const FSimUnit& Ship);
	/** Tops the crew back up to the complement over time. */
	void ReinforceCrew(FInteriorWorld& Interior, const FSimUnit& Ship);
};
