#include "SuiGameMode.h"
#include "SUIGameModule.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SimCommands.h"
#include "SimEvents.h"
#include "SuiBattleView.h"
#include "SuiHud.h"
#include "SuiPlayerController.h"
#include "SuiRtsCameraPawn.h"
#include "SuiSandbox.h"
#include "SimWorld.h"
#include "SuiSimSubsystem.h"
#include "SuiUnits.h"
#include "UnrealClient.h"

int32 ASuiGameMode::SavedDifficulty = 1;
bool ASuiGameMode::SavedWatch = false;

namespace
{
	const TCHAR* DifficultyIds[3] = { TEXT("ai.easy"), TEXT("ai.normal"), TEXT("ai.hard") };

	ASuiGameMode* GameMode(UWorld* World) { return World ? Cast<ASuiGameMode>(World->GetAuthGameMode()) : nullptr; }

	FAutoConsoleCommandWithWorld StartBattleCommand(TEXT("sui.Battle.Start"), TEXT("Starts the battle from the start screen (the Start battle button)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) { if (ASuiGameMode* GM = GameMode(World)) GM->StartBattle(); }));
	FAutoConsoleCommandWithWorld RestartBattleCommand(TEXT("sui.Battle.Restart"), TEXT("Restarts the battle (back to the start screen)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) { if (ASuiGameMode* GM = GameMode(World)) GM->RestartBattle(); }));
	FAutoConsoleCommandWithWorld PauseBattleCommand(TEXT("sui.Battle.Pause"), TEXT("Toggles the pause menu during a battle."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) { if (ASuiGameMode* GM = GameMode(World)) GM->SetPaused(!GM->IsPaused()); }));
	FAutoConsoleCommandWithWorld EndBattleCommand(TEXT("sui.Battle.End"), TEXT("Ends the battle now with you as the winner (testing the results screen)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) { if (ASuiGameMode* GM = GameMode(World)) GM->DebugEndMatch(); }));

	// Sandboxes
	FAutoConsoleCommandWithWorldAndArgs SandboxCommand(TEXT("sui.Sandbox"),
		TEXT("Enters a sandbox: sui.Sandbox <combat|squadrons|possession|movement|visualswap|off> [scenario]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ASuiGameMode* GM = GameMode(World))
			{
				const FString Name = Args.Num() > 0 ? Args[0] : TEXT("off");
				const int32 Scenario = Args.Num() > 1 ? FMath::Max(1, FCString::Atoi(*Args[1])) : 1;
				const ESuiSandbox Which = Name.Equals(TEXT("off"), ESearchCase::IgnoreCase) ? ESuiSandbox::None : FSuiSandbox::Parse(Name);
				GM->EnterSandbox(Which, Scenario);
			}
		}));
	FAutoConsoleCommandWithWorldAndArgs SandboxScenarioCommand(TEXT("sui.Sandbox.Scenario"), TEXT("Loads scenario N in the current sandbox."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ASuiGameMode* GM = GameMode(World)) if (FSuiSandbox* S = GM->GetSandbox()) S->LoadScenario(Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 1);
		}));
	FAutoConsoleCommandWithWorld SandboxEngageCommand(TEXT("sui.Sandbox.Engage"), TEXT("Combat sandbox: both sides open fire."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) { if (ASuiGameMode* GM = GameMode(World)) if (FSuiSandbox* S = GM->GetSandbox()) S->Engage(); }));
	FAutoConsoleCommandWithWorld SandboxResetCommand(TEXT("sui.Sandbox.Reset"), TEXT("Reloads the current sandbox scenario."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) { if (ASuiGameMode* GM = GameMode(World)) if (FSuiSandbox* S = GM->GetSandbox()) S->Reset(); }));
	FAutoConsoleCommandWithWorld SandboxWaveCommand(TEXT("sui.Sandbox.Wave"), TEXT("Possession sandbox: send another enemy bomber wave."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World) { if (ASuiGameMode* GM = GameMode(World)) if (FSuiSandbox* S = GM->GetSandbox()) S->SendWave(); }));
	FAutoConsoleCommandWithWorldAndArgs SandboxHopCommand(TEXT("sui.Sandbox.Hop"), TEXT("Possession sandbox: on death, jump into a wingman (1) or return to the RTS view (0)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ASuiGameMode* GM = GameMode(World)) if (FSuiSandbox* S = GM->GetSandbox()) S->SetHopToWingman(Args.Num() == 0 || FCString::Atoi(*Args[0]) != 0);
		}));
	FAutoConsoleCommandWithWorldAndArgs SandboxFrigateGunsCommand(TEXT("sui.Sandbox.FrigateGuns"), TEXT("Possession sandbox: the guarded frigate helps shoot (1) or holds fire (0)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (ASuiGameMode* GM = GameMode(World)) if (FSuiSandbox* S = GM->GetSandbox()) S->SetFrigateGuns(Args.Num() > 0 && FCString::Atoi(*Args[0]) != 0);
		}));

	// Launches the next flight from a hangar, for example to watch it take off from the deck while standing in the bay.
	FAutoConsoleCommandWithWorldAndArgs HangarLaunchCommand(TEXT("sui.Hangar.Launch"),
		TEXT("Launches the next flight from a hangar: sui.Hangar.Launch [part of a ship's name]. With no name, the ship you're aboard or your first carrier."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			USuiSimSubsystem* SimSys = World ? World->GetSubsystem<USuiSimSubsystem>() : nullptr;
			const ASuiPlayerController* PC = World ? Cast<ASuiPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (SimSys == nullptr) return;
			FSimWorld& Sim = SimSys->GetSim();
			const FString Wanted = Args.Num() > 0 ? Args[0] : FString();
			FSimUnit* Carrier = nullptr;
			if (Wanted.IsEmpty())
			{
				for (const auto& Pair : Sim.GetInteriors())
				{
					FSimUnit* Ship = Pair.Value->GetPlayerAvatar() ? Sim.FindUnit(Pair.Key) : nullptr;
					if (Ship && Ship->Hangar) Carrier = Ship;
				}
			}
			for (FSimUnit* Unit : Sim.GetUnits())
			{
				if (Carrier != nullptr) break;
				if (!Unit->IsAlive() || Unit->Hangar == nullptr || Unit->Definition == nullptr) continue;
				if (Wanted.IsEmpty() ? (PC && Unit->FactionId != PC->GetPlayerFaction()) : !Unit->Definition->Id.ToString().Contains(Wanted)) continue;
				Carrier = Unit;
			}
			if (Carrier) Sim.Commands.Enqueue(MakeShared<FLaunchCommand>(Sim.Clock.CurrentTick + 1, Carrier->Id, NAME_None));
		}));

	// Lowers or raises the planetary shield of every generator the player's side holds, the same as holding E at its console.
	FAutoConsoleCommandWithWorldAndArgs GroundShieldCommand(TEXT("sui.Ground.Shield"),
		TEXT("Planetary shields your side holds: sui.Ground.Shield 0 lowers them, 1 raises them, nothing switches them."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			USuiSimSubsystem* SimSys = World ? World->GetSubsystem<USuiSimSubsystem>() : nullptr;
			const ASuiPlayerController* PC = World ? Cast<ASuiPlayerController>(World->GetFirstPlayerController()) : nullptr;
			if (SimSys == nullptr || PC == nullptr) return;
			for (FSimUnit* Unit : SimSys->GetSim().GetUnits())
			{
				if (!Unit->IsAlive() || Unit->Definition == nullptr || Unit->Definition->PlanetaryShieldRadius <= 0.f || Unit->FactionId != PC->GetPlayerFaction()) continue;
				Unit->bShieldLowered = Args.Num() > 0 ? FCString::Atoi(*Args[0]) == 0 : !Unit->bShieldLowered;
			}
		}));

	// The F3 readout as a console command, for scripted shots.
	FAutoConsoleCommandWithWorld PerfCommand(TEXT("sui.Perf"), TEXT("Shows or hides the performance readout (the same as the F3 key)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			if (ASuiPlayerController* PC = World ? Cast<ASuiPlayerController>(World->GetFirstPlayerController()) : nullptr) PC->TogglePerfStats();
		}));
}

ASuiGameMode::ASuiGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	DefaultPawnClass = ASuiRtsCameraPawn::StaticClass();
	PlayerControllerClass = ASuiPlayerController::StaticClass();
	HUDClass = ASuiHud::StaticClass();
	DifficultyNames = { TEXT("Easy"), TEXT("Normal"), TEXT("Hard") };
}

USuiSimSubsystem* ASuiGameMode::Sim() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<USuiSimSubsystem>() : nullptr;
}

void ASuiGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	const FString MapOption = UGameplayStatics::ParseOption(Options, TEXT("Map"));
	if (!MapOption.IsEmpty()) MapId = FName(*MapOption);
	// Watch mode, both sides flown by the AI: ?Watch=1 or -SuiWatch.
	bWatch = UGameplayStatics::ParseOption(Options, TEXT("Watch")) == TEXT("1") || FParse::Param(FCommandLine::Get(), TEXT("SuiWatch"));
	bShotShowUI = FParse::Param(FCommandLine::Get(), TEXT("SuiShotUI"));

	FString Shot;
	if (FParse::Value(FCommandLine::Get(), TEXT("SuiAutoShot="), Shot, /*bShouldStopOnSeparator*/ false))
	{
		FString Seconds, File;
		if (Shot.Split(TEXT(","), &Seconds, &File))
		{
			AutoShotSeconds = FCString::Atof(*Seconds);
			AutoShotFile = File.TrimQuotes();
		}
	}
	FString ExecAt;
	if (FParse::Value(FCommandLine::Get(), TEXT("SuiExecAt="), ExecAt, /*bShouldStopOnSeparator*/ false))
	{
		TArray<FString> Groups;
		ExecAt.TrimQuotes().ParseIntoArray(Groups, TEXT(";"));
		for (const FString& G : Groups)
		{
			TArray<FString> Parts;
			G.ParseIntoArray(Parts, TEXT("|"));
			if (Parts.Num() < 2) continue;
			FTimedCommands& T = ExecAtGroups.AddDefaulted_GetRef();
			T.Seconds = FCString::Atof(*Parts[0]);
			Parts.RemoveAt(0);
			T.Commands = MoveTemp(Parts);
		}
	}
	FString ViewFrom;
	if (FParse::Value(FCommandLine::Get(), TEXT("SuiViewFrom="), ViewFrom)) ViewFaction = FName(*ViewFrom);
	FString CmdMap;
	if (FParse::Value(FCommandLine::Get(), TEXT("SuiMap="), CmdMap)) MapId = FName(*CmdMap);

	// Sandboxes: ?Sandbox=combat or -SuiSandbox=combat[,<scenario>].
	FString SandboxOpt = UGameplayStatics::ParseOption(Options, TEXT("Sandbox"));
	FString CmdSandbox;
	if (FParse::Value(FCommandLine::Get(), TEXT("SuiSandbox="), CmdSandbox, /*bShouldStopOnSeparator*/ false)) SandboxOpt = CmdSandbox;
	if (!SandboxOpt.IsEmpty())
	{
		FString Name = SandboxOpt.TrimQuotes(), ScenarioStr;
		if (Name.Split(TEXT(","), &Name, &ScenarioStr)) RequestedScenario = FMath::Max(1, FCString::Atoi(*ScenarioStr));
		RequestedSandbox = FSuiSandbox::Parse(Name);
	}

	Difficulty = FMath::Clamp(SavedDifficulty, 0, 2);
	bWatchChoice = SavedWatch;
	// Interactive play shows the start screen. Scripted runs start at once unless -SuiStartScreen is given. Sandboxes
	// never show it.
	const bool bScripted = bWatch || AutoShotSeconds >= 0.f || ExecAtGroups.Num() > 0;
	bShowStartScreen = FParse::Param(FCommandLine::Get(), TEXT("SuiStartScreen")) || !bScripted;
	if (RequestedSandbox != ESuiSandbox::None) bShowStartScreen = false;
}

void ASuiGameMode::StartPlay()
{
	SetUpBattle();
	Super::StartPlay();
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ASuiPlayerController* Controller = Cast<ASuiPlayerController>(It->Get()))
		{
			Controller->SetPlayerCommands(!bWatch);
			Controller->BeginBattle(PlayerFaction, ViewFaction);
		}
	}
	WireHud();
	if (RequestedSandbox != ESuiSandbox::None)
	{
		EnsureSandbox();
		if (USuiSimSubsystem* SimSys = Sim()) ApplyPlayerSideRules(SimSys->GetSim());
		if (Sandbox) Sandbox->Enter(RequestedSandbox, RequestedScenario);
	}
	else if (!bShowStartScreen)
	{
		StartBattle(); // scripted or watching: no start screen
	}
}

void ASuiGameMode::EnsureSandbox()
{
	if (Sandbox.IsValid()) return;
	USuiSimSubsystem* SimSys = Sim();
	ASuiPlayerController* Controller = Cast<ASuiPlayerController>(GetWorld()->GetFirstPlayerController());
	if (SimSys && Controller)
	{
		// Sandboxes play on the battle's map, so they have everything the battle has.
		const FBattleMapDefinition* Map = SimSys->GetSim().Content.Find<FBattleMapDefinition>(MapId);
		Sandbox = MakeUnique<FSuiSandbox>(SimSys->GetSim(), Controller, BattleView, Map);
	}
}

void ASuiGameMode::EnterSandbox(ESuiSandbox InSandbox, int32 Scenario)
{
	if (InSandbox == ESuiSandbox::None)
	{
		// Leaving a sandbox: reload the level, which rebuilds the normal battle from the start screen.
		RequestedSandbox = ESuiSandbox::None;
		ReloadLevel();
		return;
	}
	// Drop a normal battle's match-ended hook before the sandbox resets the match out from under it.
	if (MatchEndedHandle.IsValid())
	{
		if (USuiSimSubsystem* SimSys = Sim()) SimSys->GetSim().Events.OnMatchEnded.Remove(MatchEndedHandle);
		MatchEndedHandle.Reset();
	}
	EnsureSandbox();
	if (!Sandbox) return;
	if (USuiSimSubsystem* SimSys = Sim())
	{
		ApplyPlayerSideRules(SimSys->GetSim());
		SimSys->bPaused = false;
	}
	Phase = ESuiBattlePhase::Battle;
	RequestedSandbox = InSandbox;
	RequestedScenario = Scenario;
	Sandbox->Enter(InSandbox, Scenario);
}

const TArray<FString>& ASuiGameMode::GetSandboxScenarioNames() const
{
	static const TArray<FString> Empty;
	return Sandbox.IsValid() ? Sandbox->ScenarioNames() : Empty;
}

void ASuiGameMode::SetUpBattle()
{
	USuiSimSubsystem* SimSys = Sim();
	if (!SimSys) return;
	FSimWorld& World = SimSys->GetSim();
	const bool bSandbox = RequestedSandbox != ESuiSandbox::None;
	if (!bSandbox) // a sandbox spawns its own scenario
	{
		const FBattleMapDefinition* Map = World.Content.Find<FBattleMapDefinition>(MapId);
		if (!Map)
		{
			UE_LOG(LogSUIGame, Error, TEXT("Battle map '%s' not found; starting empty space."), *MapId.ToString());
		}
		else
		{
			World.Match.Begin(*Map); // places both fleets. The AI joins on Start
		}
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	BattleView = GetWorld()->SpawnActor<ASuiBattleView>(ASuiBattleView::StaticClass(), FTransform::Identity, Params);
	if (BattleView) BattleView->SetLocalFaction(PlayerFaction);

	// A sandbox runs at once. A battle waits behind the start screen.
	SimSys->bPaused = !bSandbox;
	Phase = bSandbox ? ESuiBattlePhase::Battle : ESuiBattlePhase::Setup;
	if (bSandbox) { UE_LOG(LogSUIGame, Log, TEXT("Sandbox '%s' set up (scenario %d)."), *FSuiSandbox::ShortName(RequestedSandbox), RequestedScenario); }
	else { UE_LOG(LogSUIGame, Log, TEXT("Battle set up on %s; %s."), *MapId.ToString(), bShowStartScreen ? TEXT("start screen up") : TEXT("starting at once")); }
}

void ASuiGameMode::WireHud()
{
	if (bHudWired) return;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ASuiHud* Hud = It->Get() ? Cast<ASuiHud>(It->Get()->GetHUD()) : nullptr)
		{
			Hud->SetBattleHud(this);
			Hud->SetSandboxHud(this);
			bHudWired = true;
		}
	}
}

void ASuiGameMode::StartBattle()
{
	if (Phase != ESuiBattlePhase::Setup) return;
	USuiSimSubsystem* SimSys = Sim();
	if (!SimSys) return;
	FSimWorld& World = SimSys->GetSim();

	const bool bWatching = bWatch || bWatchChoice;
	ApplyPlayerSideRules(World);

	const int32 D = FMath::Clamp(bWatch ? 2 : Difficulty, 0, 2); // watch mode from the command line uses Hard
	if (const FAiProfileDefinition* Enemy = World.Content.Find<FAiProfileDefinition>(DifficultyIds[D]))
	{
		World.AddAiCommander(TEXT("faction.separatist"), *Enemy);
		if (bWatching) World.AddAiCommander(PlayerFaction, *Enemy, 777); // watching: an AI flies the player's side too
	}

	MatchEndedHandle = World.Events.OnMatchEnded.AddUObject(this, &ASuiGameMode::HandleMatchEnded);
	SimSys->bPaused = false;
	Phase = ESuiBattlePhase::Battle;
	SavedDifficulty = Difficulty;
	SavedWatch = bWatchChoice;
	UE_LOG(LogSUIGame, Log, TEXT("Battle started (%s)."), bWatching ? TEXT("AI vs AI") : TEXT("player vs AI"));
}

void ASuiGameMode::ApplyPlayerSideRules(FSimWorld& World) const
{
	// The player's carriers hold their squadrons until told to launch, key L, in a battle and in every sandbox alike.
	if (!(bWatch || bWatchChoice)) World.ManualLaunchFactions.Add(PlayerFaction);
	else World.ManualLaunchFactions.Remove(PlayerFaction);
}

void ASuiGameMode::HandleMatchEnded(const FMatchEndedEvent& Event)
{
	Phase = ESuiBattlePhase::Results;
	if (USuiSimSubsystem* SimSys = Sim()) SimSys->bPaused = true;
	// Hand any flown ship back so the cursor is free for the results screen.
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ASuiPlayerController* Controller = Cast<ASuiPlayerController>(It->Get()); Controller && Controller->IsFlying()) Controller->ReleaseUnit();
	}
	UE_LOG(LogSUIGame, Log, TEXT("Match ended: winner %s (%s)."), *Event.WinnerFactionId.ToString(), *Event.Reason);
}

// --- ISuiBattleHud ---

FString ASuiGameMode::GetMapName() const
{
	const USuiSimSubsystem* SimSys = Sim();
	const FBattleMapDefinition* Map = SimSys ? SimSys->GetSim().Match.GetMap() : nullptr;
	return Map ? Map->GetDisplayName() : TEXT("Battle");
}

FString ASuiGameMode::GetVictoryText() const
{
	const USuiSimSubsystem* SimSys = Sim();
	if (!SimSys) return FString();
	const FSimWorld& World = SimSys->GetSim();
	const FBattleMapDefinition* Map = World.Match.GetMap();
	if (!Map) return FString();
	const bool bFlag = Map->HasVictoryCondition(EVictoryConditions::FlagshipDestroyed);
	const bool bFleet = Map->HasVictoryCondition(EVictoryConditions::FleetDestroyed);
	const FSimUnit* Own = World.Match.FlagshipOf(PlayerFaction);
	const FString Flagship = Own && Own->Definition ? Own->Definition->GetDisplayName() : TEXT("flagship");
	FString Win = bFlag && bFleet ? TEXT("Win by destroying the enemy flagship or their whole fleet.")
		: bFlag ? TEXT("Win by destroying the enemy flagship.") : TEXT("Win by destroying the enemy's whole fleet.");
	if (bFlag) Win += FString::Printf(TEXT(" Protect your own flagship, the %s: lose it and you lose."), *Flagship);
	return Win;
}

void ASuiGameMode::SetDifficulty(int32 Index)
{
	Difficulty = FMath::Clamp(Index, 0, DifficultyNames.Num() - 1);
}

FString ASuiGameMode::GetDifficultyHint(int32 Index) const
{
	switch (Index)
	{
	case 0:  return TEXT("Slow to react and to call in ships; rarely uses abilities.");
	case 2:  return TEXT("Quick, focuses fire, targets shield generators, hunts your flagship with bombers.");
	default: return TEXT("Gathers a fleet, attacks together and uses abilities.");
	}
}

FString ASuiGameMode::GetResultTitle() const
{
	const USuiSimSubsystem* SimSys = Sim();
	if (!SimSys) return FString();
	const FName Winner = SimSys->GetSim().Match.GetWinner();
	if (Winner.IsNone()) return TEXT("DRAW");
	return Winner == PlayerFaction ? TEXT("VICTORY") : TEXT("DEFEAT");
}

FString ASuiGameMode::GetResultReason() const
{
	const USuiSimSubsystem* SimSys = Sim();
	if (!SimSys) return FString();
	const FMatchSystem& Match = SimSys->GetSim().Match;
	const FName Loser = Match.GetLoser();
	const FString Whose = Loser == PlayerFaction ? TEXT("Your") : !Loser.IsNone() ? TEXT("Enemy") : TEXT("");
	const int32 S = FMath::FloorToInt(Match.GetElapsedSeconds());
	return FString::Printf(TEXT("%s %s.  Battle time %d:%02d."), *Whose, *Match.GetReason(), S / 60, S % 60);
}

void ASuiGameMode::GetResultStats(TArray<TArray<FString>>& OutRows) const
{
	OutRows.Reset();
	const USuiSimSubsystem* SimSys = Sim();
	if (!SimSys) return;
	const FSimWorld& World = SimSys->GetSim();
	const FName Me = PlayerFaction, Them = World.Match.OpponentOf(PlayerFaction);
	static const FMatchSideStats Empty;
	const FMatchSideStats& A = World.Match.StatsFor(Me) ? *World.Match.StatsFor(Me) : Empty;
	const FMatchSideStats& B = World.Match.StatsFor(Them) ? *World.Match.StatsFor(Them) : Empty;
	auto Row = [&](const FString& Label, int32 Mine, int32 Theirs) { OutRows.Add({ Label, FString::FromInt(Mine), FString::FromInt(Theirs) }); };
	OutRows.Add({ TEXT(""), TEXT("You"), TEXT("Enemy") });
	Row(TEXT("Ships and craft destroyed"), A.UnitsDestroyed, B.UnitsDestroyed);
	Row(TEXT("  of which capital ships"), A.CapitalShipsDestroyed, B.CapitalShipsDestroyed);
	Row(TEXT("Ships and craft lost"), A.UnitsLost, B.UnitsLost);
	Row(TEXT("Reinforcements called"), World.Reinforcements.ReinforcementsCalled(Me), World.Reinforcements.ReinforcementsCalled(Them));
	Row(TEXT("Peak population"), A.PeakPopulation, B.PeakPopulation);
}

void ASuiGameMode::PlayAgain()
{
	SavedDifficulty = Difficulty;
	SavedWatch = bWatchChoice;
	ReloadLevel();
}

void ASuiGameMode::KeepPlaying()
{
	if (Phase != ESuiBattlePhase::Results) return;
	Phase = ESuiBattlePhase::Battle;
	if (USuiSimSubsystem* SimSys = Sim())
	{
		SimSys->GetSim().Match.KeepPlaying(); // the AI keeps fighting, and nobody can win again
		SimSys->bPaused = false;
	}
}

void ASuiGameMode::RestartBattle()
{
	SavedDifficulty = Difficulty;
	SavedWatch = bWatchChoice;
	ReloadLevel();
}

void ASuiGameMode::ReloadLevel()
{
	UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this, true)));
}

void ASuiGameMode::DebugEndMatch()
{
	if (USuiSimSubsystem* SimSys = Sim(); SimSys && Phase == ESuiBattlePhase::Battle)
	{
		FMatchSystem& Match = SimSys->GetSim().Match;
		Match.End(PlayerFaction, Match.OpponentOf(PlayerFaction), TEXT("fleet destroyed (forced for testing)"));
	}
}

bool ASuiGameMode::IsPaused() const
{
	const USuiSimSubsystem* SimSys = Sim();
	return SimSys && SimSys->bPaused;
}

void ASuiGameMode::SetPaused(bool bPaused)
{
	if (USuiSimSubsystem* SimSys = Sim()) SimSys->bPaused = bPaused;
}

void ASuiGameMode::QuitBattle()
{
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController()) PC->ConsoleCommand(TEXT("quit"));
}

// --- Tick and lifecycle ---

void ASuiGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bHudWired) WireHud();
	if (Sandbox.IsValid() && Sandbox->IsActive())
	{
		Sandbox->Tick(DeltaSeconds);
		if (ASuiPlayerController* Controller = Cast<ASuiPlayerController>(GetWorld()->GetFirstPlayerController())) Sandbox->PollInput(*Controller, Controller->IsFlying());
	}
	Elapsed += DeltaSeconds;
	for (FTimedCommands& T : ExecAtGroups)
	{
		if (T.bDone || Elapsed < T.Seconds) continue;
		T.bDone = true;
		if (APlayerController* Controller = GetWorld()->GetFirstPlayerController())
		{
			for (const FString& Cmd : T.Commands) Controller->ConsoleCommand(Cmd.TrimStartAndEnd());
		}
	}
	if (QuitCountdown > 0 && --QuitCountdown == 0)
	{
		FPlatformMisc::RequestExit(false, TEXT("SuiAutoShot"));
	}
	if (AutoShotSeconds >= 0.f && Elapsed >= AutoShotSeconds && QuitCountdown < 0)
	{
		FScreenshotRequest::RequestScreenshot(AutoShotFile, bShotShowUI, false);
		LogFleetPositions();
		UE_LOG(LogSUIGame, Display, TEXT("SuiAutoShot: screenshot requested to %s"), *AutoShotFile);
		QuitCountdown = 10; // let the screenshot frame render and save
	}
}

void ASuiGameMode::EndPlay(const EEndPlayReason::Type Reason)
{
	Sandbox.Reset(); // unhooks its events while the sim still exists
	if (MatchEndedHandle.IsValid())
	{
		if (USuiSimSubsystem* SimSys = Sim()) SimSys->GetSim().Events.OnMatchEnded.Remove(MatchEndedHandle);
		MatchEndedHandle.Reset();
	}
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ASuiHud* Hud = It->Get() ? Cast<ASuiHud>(It->Get()->GetHUD()) : nullptr) { Hud->SetBattleHud(nullptr); Hud->SetSandboxHud(nullptr); }
	}
	Super::EndPlay(Reason);
}

void ASuiGameMode::LogFleetPositions() const
{
	const USuiSimSubsystem* SimSys = Sim();
	if (!SimSys) return;
	const FSimWorld& World = SimSys->GetSim();
	if (!World.SpaceFrame.HasFrameBody()) return;
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (!Unit->IsAlive() || Unit->Squadron) continue;
		double Latitude, Longitude, Altitude;
		FSpaceFrame::WorldToSurface(World.SpaceFrame.GetPrimary(), Unit->Position, Latitude, Longitude, Altitude);
		UE_LOG(LogSUIGame, Display, TEXT("SuiFleet: %s %s lat %.1f lon %.1f alt %.0f"), *Unit->FactionId.ToString(), *Unit->Definition->Id.ToString(), Latitude, Longitude, Altitude);
	}
}
