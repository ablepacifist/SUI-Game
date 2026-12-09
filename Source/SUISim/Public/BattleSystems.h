#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"
#include "SuiDefinitions.h"

class FSimUnit;
class FSimWorld;

enum class EReinforceResult : uint8
{
	Accepted,
	NotConfigured,
	UnknownSide,
	UnknownUnit,
	OutOfStock,
	PopulationCap,
	OutsideDropZone
};

/** Reinforcements: each side has a roster, a population cap and drop zones. New ships arrive from hyperspace,
 *  untargetable, then sit vulnerable for a moment, no shields or guns, before joining in. */
class SUISIM_API FReinforcementSystem
{
public:
	explicit FReinforcementSystem(FSimWorld& InWorld) : World(InWorld) {}

	void Reset();
	/** Sets up every side from a battle map - stock, caps, drop zones. */
	void Configure(const FBattleMapDefinition& Map);
	bool IsConfigured() const { return Sides.Num() > 0; }
	int32 ArrivalsInProgress() const { return Arrivals.Num(); }

	const FBattleSide* GetSide(FName FactionId) const;
	int32 PopulationCap(FName FactionId) const;
	/** Population in use: ships alive or arriving plus reinforced squadrons. */
	int32 PopulationUsed(FName FactionId) const;
	FQuat StartingRotation(FName FactionId, const FStartingUnit& Start) const;
	/** Facing the enemy's drop zone along the surface, up = local up. */
	FQuat FacingEnemy(FName FactionId, const FVector& Position) const;
	/** Centre of the first enemy drop zone, or Fallback. */
	FVector EnemyZoneCentre(FName FactionId, const FVector& Fallback) const;
	int32 ReinforcementsCalled(FName FactionId) const;
	/** True while any roster entry still has stock, a side with nothing alive can still fight on. */
	bool HasReinforcementsLeft(FName FactionId) const;
	/** Remaining stock for an entry -1 = unlimited, 0 = none or unknown. */
	int32 StockRemaining(FName FactionId, FName DefinitionId) const;
	/** Would this be accepted right now? The UI asks before sending the command. */
	EReinforceResult CanReinforce(FName FactionId, FName DefinitionId, const FVector& Position, int32& OutPopulationCost) const;
	/** Validates and calls in a reinforcement. On success it starts its hyperspace arrival. */
	EReinforceResult Reinforce(FName FactionId, FName DefinitionId, const FVector& Position, FQuat Rotation);
	/** Places a starting unit without hyperspace. Returns the ship, or a squadron's leader. */
	FSimUnit* SpawnStarting(FName FactionId, const FStartingUnit& Start);

	void SimStep(float DeltaTime);

private:
	struct FSideState
	{
		const FBattleSide* Side = nullptr;
		/** Stock per roster entry, in roster order, deterministic iteration. */
		TArray<TPair<FName, int32>> Stock;
		int32 Called = 0;
		int32* FindStock(FName Id);
		const int32* FindStock(FName Id) const;
	};
	struct FArrival
	{
		FSimUnit* Unit = nullptr;
		FSimEntityId Id;
		FVector From = FVector::ZeroVector;
		FVector To = FVector::ZeroVector;
		float Elapsed = 0.f;
		float Duration = 1.f;
	};
	struct FVulnerable
	{
		FSimUnit* Unit = nullptr;
		FSimEntityId Id;
		float Remaining = 0.f;
	};

	const FSideState* FindSide(FName FactionId) const;
	void BeginArrival(FSimUnit& Unit, const FVector& From, const FVector& To);

	FSimWorld& World;
	TArray<FSideState> Sides;
	TArray<FArrival> Arrivals;
	TArray<FVulnerable> Vulnerable;
};

enum class EMatchState : uint8
{
	NotStarted,
	Running,
	Ended
};

/** Per-side battle statistics for the results screen. */
struct FMatchSideStats
{
	int32 UnitsLost = 0;
	int32 CapitalShipsLost = 0;
	int32 UnitsDestroyed = 0;
	int32 CapitalShipsDestroyed = 0;
	int32 PeakPopulation = 0;
};

/** One battle from setup to result: builds the bounds and both fleets from the map, keeps stats and checks the
 *  victory conditions every tick. */
class SUISIM_API FMatchSystem
{
public:
	explicit FMatchSystem(FSimWorld& InWorld) : World(InWorld) {}

	void Reset();
	/** Sets up a battle: the map's world, see Stage, both sides, and their starting fleets and flagships. The sandboxes
	 *  leave the fleets out and bring their own ships, so everything else is the same as the battle. */
	void Begin(const FBattleMapDefinition& Map, bool bStartingFleets = true);
	/** Builds the map's world without the sides: bounds and bodies, orbits, drop zones and the structures on the ground. */
	void Stage(const FBattleMapDefinition& Map);
	void SimStep(float DeltaTime);
	/** Ends the match now. */
	void End(FName Winner, FName Loser, const FString& Reason);
	/** The battle carries on and can't end again - after a result, or from the start in a sandbox. */
	void KeepPlaying();
	bool CanEnd() const { return bCanEnd; }
	void HandleUnitDestroyed(FSimEntityId VictimId, FSimEntityId KillerId);

	EMatchState GetState() const { return State; }
	bool IsRunning() const { return State == EMatchState::Running; }
	const FBattleMapDefinition* GetMap() const { return Map; }
	/** Winner, None for a draw, loser and why. */
	FName GetWinner() const { return Winner; }
	FName GetLoser() const { return Loser; }
	const FString& GetReason() const { return Reason; }
	float GetElapsedSeconds() const { return ElapsedSeconds; }
	const TArray<FName>& GetFactions() const { return Factions; }
	const FMatchSideStats* StatsFor(FName FactionId) const;
	/** The side's flagship while it is alive, else null. */
	FSimUnit* FlagshipOf(FName FactionId) const;
	bool HasFlagship(FName FactionId) const;
	/** Whether this side had buildings on the ground when the battle began. */
	bool StartedWithGround(FName FactionId) const { return GroundHolders.Contains(FactionId); }
	FName OpponentOf(FName FactionId) const;
	/** Why this side has lost, or empty while it is still in the fight. */
	FString LossReason(FName FactionId) const;

private:
	struct FFlagship
	{
		FName Faction;
		FSimUnit* Unit = nullptr;
		FSimEntityId Id;
	};

	bool AnyAlive(FName FactionId) const;
	FMatchSideStats* MutableStats(FName FactionId);

	FSimWorld& World;
	EMatchState State = EMatchState::NotStarted;
	const FBattleMapDefinition* Map = nullptr;
	int32 Conditions = 0;
	TArray<FName> Factions;
	TArray<FMatchSideStats> Stats; // parallel to Factions
	TArray<FFlagship> Flagships;
	TArray<FName> GroundHolders; // sides that started with buildings on the ground
	FName Winner;
	FName Loser;
	FString Reason;
	float ElapsedSeconds = 0.f;
	bool bCanEnd = true;
};
