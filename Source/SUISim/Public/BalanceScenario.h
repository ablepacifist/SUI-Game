#pragma once

#include "CoreMinimal.h"

class FContentRegistry;

/** Balance runs: two fleets fight in a bare world until one is gone, and the result is reported. The balance
 *  commandlet runs a matrix of these and writes a report for tuning. */
namespace SuiBalance
{
	/** A number of one ship type on a side. */
	struct FGroup
	{
		FName DefinitionId;
		int32 Count = 1;
	};

	struct FSide
	{
		FName Faction;
		TArray<FGroup> Groups;
	};

	enum class EMode : uint8
	{
		/** Both fleets start within weapon range, stationary, firing at will: a pure firepower/survivability duel. */
		Slugfest,
		/** Each ship is ordered to attack the enemy: tests closing, bringing guns to bear and manoeuvre. */
		OrderedAttack
	};

	struct FScenario
	{
		FString Name;
		FSide A;
		FSide B;
		EMode Mode = EMode::Slugfest;
		/** Start separation for OrderedAttack; Slugfest auto-places both sides inside the shorter max weapon range. */
		double SeparationMeters = 3000.0;
		float TimeCapSeconds = 120.f;
	};

	struct FSideResult
	{
		FName Faction;
		int32 StartCount = 0;
		int32 Survivors = 0;
		double StartHull = 0.0, EndHull = 0.0;
		double StartShields = 0.0, EndShields = 0.0;
		double HullRemainingFraction() const { return StartHull > 0.0 ? EndHull / StartHull : 0.0; }
		double ShieldRemainingFraction() const { return StartShields > 0.0 ? EndShields / StartShields : 0.0; }
	};

	struct FResult
	{
		FString Name;
		FName Winner;       // NAME_None = draw / timed out
		float ElapsedSeconds = 0.f;
		bool bTimedOut = false;
		FSideResult A;
		FSideResult B;
	};

	/** Runs one scenario to a result, one side wiped out, or the time cap, deterministically. */
	SUISIM_API FResult Run(const FContentRegistry& Content, const FScenario& Scenario);

	/** The standard balancing matrix: 1v1 capital pairings, small-craft-vs-capital and anti-fighter role duels. */
	SUISIM_API TArray<FScenario> DefaultMatrix();

	/** A header row and one CSV row for a result - comma-separated, no quoting needed for our field values. */
	SUISIM_API FString CsvHeader();
	SUISIM_API FString CsvRow(const FResult& Result);
}
