#pragma once

#include "CoreMinimal.h"

/** The battle's flow phase. The simulation is paused in Setup and Results. */
enum class ESuiBattlePhase : uint8
{
	Setup,   // fleets placed, start screen up, simulation paused until Start
	Battle,  // running
	Results  // a side has won. Results screen up, simulation paused
};

/** What the HUD needs from the game mode to run the start screen, the results screen and the pause menu. The UI only
 *  holds this interface, so it never depends on the game module. */
class ISuiBattleHud
{
public:
	virtual ~ISuiBattleHud() = default;

	virtual ESuiBattlePhase GetBattlePhase() const = 0;

	// Start screen
	virtual FString GetMapName() const = 0;
	virtual FString GetVictoryText() const = 0;
	virtual const TArray<FString>& GetDifficultyNames() const = 0;
	virtual int32 GetDifficulty() const = 0;
	virtual void SetDifficulty(int32 Index) = 0;
	virtual FString GetDifficultyHint(int32 Index) const = 0;
	virtual bool GetWatchMode() const = 0;
	virtual void SetWatchMode(bool bWatch) = 0;
	virtual void StartBattle() = 0;

	// Results screen
	/** "VICTORY", "DEFEAT" or "DRAW". */
	virtual FString GetResultTitle() const = 0;
	virtual FString GetResultReason() const = 0;
	/** Rows of {label, player's, enemy's} for the stats table. */
	virtual void GetResultStats(TArray<TArray<FString>>& OutRows) const = 0;
	virtual void PlayAgain() = 0;
	/** Closes the results and carries on playing. The battle can't end again. */
	virtual void KeepPlaying() = 0;

	// Pause menu
	virtual bool IsPaused() const = 0;
	virtual void SetPaused(bool bPaused) = 0;
	virtual void RestartBattle() = 0;
	virtual void QuitBattle() = 0;
};
