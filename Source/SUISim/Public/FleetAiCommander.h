#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"
#include "SimRandom.h"
#include "SuiEnums.h"

class FSimUnit;
class FSimWorld;
struct FAiProfileDefinition;

enum class EAiFleetMode : uint8
{
	/** Capital ships assemble at the rally point in front of their home jump point. */
	Gathering,
	/** The fleet attack-moves on the enemy and fights. */
	Attacking
};

/**
 * The enemy admiral for one side. It plays through the same commands a player uses, so it can't break the rules:
 * reinforces on a timer and counter-picks, gathers and attacks together, regroups when worn down, sends bombers at
 * capital ships and fighters at small craft, and uses abilities. The flagship hangs back. Seeded, so it replays.
 */
class SUISIM_API FFleetAiCommander
{
public:
	FFleetAiCommander(FSimWorld& InWorld, FName InFactionId, FName InEnemyFactionId, const FAiProfileDefinition& InProfile, uint32 Seed);

	void SimStep(float DeltaTime);

	FSimWorld& World;
	const FName FactionId;
	const FName EnemyFactionId;
	const FAiProfileDefinition& Profile;

	EAiFleetMode GetMode() const { return Mode; }
	FSimUnit* GetFocusTarget() const { return FocusTarget; }
	const FVector& GetRallyPoint() const { return RallyPoint; }
	const FVector& GetFleetCentre() const { return FleetCentre; }
	/** Endgame: everything that flies goes for the enemy flagship. */
	bool IsAllIn() const { return bAllIn; }
	/** After this long any commander goes all-in, so AI-vs-AI battles always finish. */
	static constexpr float AllInAfterSeconds = 15.f * 60.f;

	// Counters for tests and the results screen.
	int32 Decisions = 0;
	int32 ReinforcementsCalled = 0;
	int32 AttackOrdersIssued = 0;
	int32 MoveOrdersIssued = 0;
	int32 SquadronOrdersIssued = 0;
	int32 AbilitiesUsed = 0;
	int32 TimesAttacked = 0;
	int32 TroopLandings = 0;

private:
	struct FIssuedOrder
	{
		bool bIsAttack = false;
		FSimEntityId Target;
		FName Slot;
		FVector Point = FVector::ZeroVector;
	};

	void CollectUnits();
	bool TryReinforce();
	FVector2D RandomInsideCircle();
	void UpdateMode(FSimUnit*& OutThreatAtRally);
	FVector ChooseObjective(const FSimUnit* ThreatAtRally) const;
	FSimUnit* NearestEnemy(const FVector& From, double MaxDistance, bool bCapitalOnly) const;
	FSimUnit* ChooseFocusTarget() const;
	void CommandShips(const FVector& Objective, const FSimUnit* ThreatAtRally);
	FVector HomePoint() const;
	FSimUnit* ChooseTarget(const FSimUnit& Ship, double Range) const;
	FName ChooseSubsystem(const FSimUnit& Target) const;
	void IssueAttack(const FSimUnit& Ship, const FSimUnit& Target, FName Slot);
	void IssueMove(const FSimUnit& Ship, const FVector& Destination);
	void CommandSquadrons();
	/** When a carrier is free and a boardable enemy is in reach, launches a boarding craft at it, one at a time. A ship
	 *  just captured from us counts, which is how we take it back. */
	void TryBoard();
	/** Lands a squad to take back our ground when the enemy holds a building of ours or fights our troops there. */
	void TryLandTroops();
	FSimUnit* ChooseBomberTarget() const;
	FSimUnit* NearestEnemyCapital(const FVector& From, double MaxDistance, const FSimUnit* Except) const;
	FSimUnit* NearestSmallCraft(const FVector& From, const FVector& GuardPoint, double GuardRadius) const;
	void UseAbilities(const FVector& Objective);
	FSimUnit* BestAbilityTarget(const FSimUnit& Ship, double Range) const;
	static int32 PopulationOf(const FSimUnit& U);
	static float Matchup(EShipClass Shooter, EShipClass Target);

	FSimRandom Random;
	TMap<FSimEntityId, FIssuedOrder> Orders;
	TMap<FSimEntityId, FVector> SquadronMoves;
	TArray<FSimUnit*> Ships;
	TArray<FSimUnit*> Enemies;
	float DecisionTimer = 0.f;
	float ReinforceTimer = 2.f; // first call shortly after the start
	float GatherTimer = 0.f;
	float BoardCooldown = 0.f; // seconds before the next boarding launch
	float LandingCooldown = 0.f; // seconds before the next troop landing
	EAiFleetMode Mode = EAiFleetMode::Gathering;
	FSimUnit* FocusTarget = nullptr;
	FVector RallyPoint = FVector::ZeroVector;
	FVector FleetCentre = FVector::ZeroVector;
	bool bAllIn = false;
};
