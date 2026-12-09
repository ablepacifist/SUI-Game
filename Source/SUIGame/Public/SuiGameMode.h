#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "SuiBattleHud.h"
#include "SuiSandbox.h"
#include "SuiSandboxHud.h"
#include "SuiGameMode.generated.h"

class ASuiBattleView;
class USuiSimSubsystem;
struct FMatchEndedEvent;

/**
 * Starts a battle from data, ?Map=map.orbit.planet02, and runs its flow: the start screen, the battle, the pause menu
 * and the results. Scripted runs -SuiWatch, -SuiAutoShot, -SuiExecAt - skip the start screen.
 * Command line: -SuiAutoShot=<seconds>,<file.png> takes a screenshot and quits; -SuiViewFrom=<faction> frames that
 * fleet; -SuiShotUI keeps the HUD in screenshots; -SuiStartScreen forces the start screen.
 */
UCLASS()
class SUIGAME_API ASuiGameMode : public AGameModeBase, public ISuiBattleHud, public ISuiSandboxHud
{
	GENERATED_BODY()

public:
	ASuiGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	ASuiBattleView* GetBattleView() const { return BattleView; }

	// ISuiBattleHud
	virtual ESuiBattlePhase GetBattlePhase() const override { return Phase; }
	virtual FString GetMapName() const override;
	virtual FString GetVictoryText() const override;
	virtual const TArray<FString>& GetDifficultyNames() const override { return DifficultyNames; }
	virtual int32 GetDifficulty() const override { return Difficulty; }
	virtual void SetDifficulty(int32 Index) override;
	virtual FString GetDifficultyHint(int32 Index) const override;
	virtual bool GetWatchMode() const override { return bWatchChoice; }
	virtual void SetWatchMode(bool bInWatch) override { bWatchChoice = bInWatch; }
	virtual void StartBattle() override;
	virtual FString GetResultTitle() const override;
	virtual FString GetResultReason() const override;
	virtual void GetResultStats(TArray<TArray<FString>>& OutRows) const override;
	virtual void PlayAgain() override;
	virtual void KeepPlaying() override;
	virtual bool IsPaused() const override;
	virtual void SetPaused(bool bPaused) override;
	virtual void RestartBattle() override;
	virtual void QuitBattle() override;

	/** Ends the running battle now with the player as the winner, console command sui.Battle.End, for testing the results screen. */
	void DebugEndMatch();

	// ISuiSandboxHud
	virtual bool IsSandboxActive() const override { return Sandbox.IsValid() && Sandbox->IsActive(); }
	virtual FString GetSandboxTitle() const override { return Sandbox.IsValid() ? Sandbox->Title() : FString(); }
	virtual FString GetSandboxHint() const override { return Sandbox.IsValid() ? Sandbox->Hint() : FString(); }
	virtual const TArray<FString>& GetSandboxScenarioNames() const override;
	virtual int32 GetSandboxScenario() const override { return Sandbox.IsValid() ? Sandbox->CurrentScenario() : 0; }
	virtual bool SandboxUsesEngage() const override { return Sandbox.IsValid() && Sandbox->UsesEngage(); }
	virtual FString GetSandboxStatsLine() const override { return Sandbox.IsValid() ? Sandbox->StatsLine() : FString(); }
	virtual FString GetSandboxExtraLine() const override { return Sandbox.IsValid() ? Sandbox->ExtraLine() : FString(); }
	virtual void SandboxLoadScenario(int32 OneBased) override { if (Sandbox.IsValid()) Sandbox->LoadScenario(OneBased); }
	virtual void SandboxEngage() override { if (Sandbox.IsValid()) Sandbox->Engage(); }
	virtual void SandboxReset() override { if (Sandbox.IsValid()) Sandbox->Reset(); }

	/** Enters a sandbox, console command sui.Sandbox, clearing the battle; None leaves it. */
	void EnterSandbox(ESuiSandbox InSandbox, int32 Scenario);
	FSuiSandbox* GetSandbox() const { return Sandbox.Get(); }

private:
	void SetUpBattle();
	/** Creates the sandbox once the sim, the player controller and the battle view exist. */
	void EnsureSandbox();
	/** Gives each player's HUD this battle-flow interface, once the HUD exists. */
	void WireHud();
	void HandleMatchEnded(const FMatchEndedEvent& Event);
	/** The rules that come with a human commanding a side, the same in a battle and a sandbox. */
	void ApplyPlayerSideRules(FSimWorld& World) const;
	void LogFleetPositions() const;
	USuiSimSubsystem* Sim() const;
	void ReloadLevel();

	UPROPERTY() TObjectPtr<ASuiBattleView> BattleView;
	TUniquePtr<FSuiSandbox> Sandbox;
	ESuiSandbox RequestedSandbox = ESuiSandbox::None; // -SuiSandbox=<name>[,<scenario>] / ?Sandbox=
	int32 RequestedScenario = 1;
	FName MapId = TEXT("map.orbit.planet02");
	FName PlayerFaction = TEXT("faction.republic");
	FName ViewFaction; // -SuiViewFrom=<faction>: start the camera behind that fleet
	bool bWatch = false; // -SuiWatch or ?Watch=1: both sides AI, start at once
	bool bShotShowUI = false; // -SuiShotUI: keep the HUD in screenshots
	bool bShowStartScreen = true;

	ESuiBattlePhase Phase = ESuiBattlePhase::Setup;
	int32 Difficulty = 1;      // 0 easy, 1 normal, 2 hard
	bool bWatchChoice = false; // the start screen's watch-mode toggle
	TArray<FString> DifficultyNames;
	FDelegateHandle MatchEndedHandle;
	bool bHudWired = false;

	// Kept across Play again and Restart, which reload the level.
	static int32 SavedDifficulty;
	static bool SavedWatch;

	float AutoShotSeconds = -1.f;
	FString AutoShotFile;
	float Elapsed = 0.f;
	struct FTimedCommands
	{
		float Seconds = 0.f;
		TArray<FString> Commands;
		bool bDone = false;
	};
	TArray<FTimedCommands> ExecAtGroups;
	int32 QuitCountdown = -1;
};
