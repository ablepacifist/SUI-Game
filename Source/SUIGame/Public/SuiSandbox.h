#pragma once

#include "CoreMinimal.h"
#include "SimCommands.h"

class FSimWorld;
class FSimUnit;
class FSimSquadron;
class FSimHangar;
class ASuiPlayerController;
class ASuiBattleView;
struct FBattleMapDefinition;
struct FUnitDestroyedEvent;

/** The test sandboxes. */
enum class ESuiSandbox : uint8
{
	None,
	Combat,      // turrets, arcs, hardpoints, shields, ion, torpedoes, fire stances, death
	Squadrons,   // carriers, fighters and bombers, squadron AI, the stress and target loads
	Possession,  // fly a fighter, boarding, landing in bays and on the ground, the planetary shield
	Movement,    // formation flying to waypoints, and flying the demo fighter
	VisualSwap   // live art/visual-set swapping
};

/** Runs the sandboxes: clears the running simulation, spawns a scenario into it, frames the camera and pre-selects.
 *  A sandbox reuses the battle world, view, HUD and controls rather than being its own level, and it plays on the
 *  battle's own map - its moon, planet, outpost and planetary shield, and its ship art - with only the units changed. */
class SUIGAME_API FSuiSandbox
{
public:
	FSuiSandbox(FSimWorld& InWorld, ASuiPlayerController* InPC, ASuiBattleView* InView, const FBattleMapDefinition* InMap);
	~FSuiSandbox();

	static ESuiSandbox Parse(const FString& Name);
	static FString ShortName(ESuiSandbox Sandbox);

	/** Enters a sandbox and loads a scenario 1-based. */
	void Enter(ESuiSandbox Sandbox, int32 Scenario = 1);
	ESuiSandbox GetSandbox() const { return Current; }
	bool IsActive() const { return Current != ESuiSandbox::None; }

	void LoadScenario(int32 OneBased);
	void Reset() { LoadScenario(Scenario); }
	/** Combat: both sides open fire - scenario 4 leaves the Separatists holding. Scenario 3 sends the bombers in. */
	void Engage();
	/** VisualSwap: toggle the map's art <-> the mismatched test art set, live. */
	void SwapVisualSet();
	/** VisualSwap scenario 3: the fighter row flies 1.5 km straight ahead, call again to bring it back. */
	void FlyTheRow();
	/** VisualSwap / Movement: frame the camera on ship N 1-based. */
	void FocusShip(int32 OneBased);
	/** Movement: send the fleet to waypoint N (1..3) in formation. */
	void SendWaypoint(int32 OneBased);
	FVector WaypointPosition(int32 OneBased) const;
	/** Possession: spawn another enemy bomber wave - scenario 5: an enemy ship comes to shell the outpost. */
	void SendWave();
	/** Possession: whether a kill is credited to the player hops with them, off = back to the RTS view on death. */
	void SetHopToWingman(bool bHop);
	/** Possession: the guarded frigate helps shoot down bombers - off by default: the player is the defence. */
	void SetFrigateGuns(bool bOn);

	/** Reads the scenario keys - Alt+1..N, Space, R, Tab/F1 - from the controller. Call each game-mode tick. */
	void PollInput(ASuiPlayerController& Controller, bool bFlying);
	/** Smooths the on-panel frame time. Call each game-mode tick. */
	void Tick(float DeltaSeconds);

	// For the sandbox panel
	FString Title() const;
	FString Hint() const;
	const TArray<FString>& ScenarioNames() const;
	int32 CurrentScenario() const { return Scenario; }
	bool UsesEngage() const { return Current == ESuiSandbox::Combat; }
	FString StatsLine() const;
	/** A second line under the stats, the bomber-kill counter in Possession, or empty. */
	FString ExtraLine() const;

private:
	FSimUnit* SpawnShip(const TCHAR* DefinitionId, FName Faction, double UnityX, double UnityY, double UnityZ, double YawDegrees);
	/** Parks Count fighters on free berths in a ship's hangar. */
	void ParkFighters(FSimUnit& Ship, int32 Count);
	FSimSquadron* SpawnSquadron(const TCHAR* DefinitionId, FName Faction, double UnityX, double UnityY, double UnityZ, const FVector& Direction, FSimHangar* Hangar);
	void SpawnTargetLoad(FName Faction, double Side);
	void ClearField();
	/** Picks the spot the scenarios are laid out around: in orbit on the far side of the body from its outpost. */
	void PlaceScenarioSpot();
	/** A scenario position - x right, y up, z forward around the spot - in the world. Around a body the layout wraps over
	 *  its curve: distances across are walked along the surface, so everything keeps its height. */
	FVector Place(double UnityX, double UnityY, double UnityZ) const;
	/** The spot's frame carried across to a scenario position, level with the surface there. */
	FQuat FrameAt(double UnityX, double UnityZ) const;
	/** A heading around the local up at a scenario position. */
	FQuat Heading(double UnityX, double UnityZ, double YawDegrees) const;
	FName MapVisualSet() const;
	const FSimUnit* FindShieldGenerator() const;
	void Frame(double UnityPivotX, double UnityPivotY, double UnityPivotZ, double YawDegrees, double PitchDegrees, double Distance);
	void Focus(double UnityPivotX, double UnityPivotY, double UnityPivotZ, double Distance);
	void SetStance(const TArray<FSimUnit*>& Units, EFireStance Stance);
	void OrderAttack(const TArray<FSimUnit*>& Attackers, const FSimUnit* Target);
	void SelectRepublic();
	void HandleDestroyed(const FUnitDestroyedEvent& Event);
	uint32 NextTick() const;

	FSimWorld& World;
	TWeakObjectPtr<ASuiPlayerController> PC;
	TWeakObjectPtr<ASuiBattleView> View;
	const FBattleMapDefinition* Map = nullptr;
	FVector SpotOrigin = FVector::ZeroVector;
	FQuat SpotRotation = FQuat::Identity;
	ESuiSandbox Current = ESuiSandbox::None;
	int32 Scenario = 1;

	TArray<FSimUnit*> Republic;
	TArray<FSimUnit*> Separatist;
	TArray<FSimUnit*> AllShips; // VisualSwap focus order and Movement escorts

	// Combat: the bomber squadron in scenario 3, held until Space.
	FSimSquadron* CombatBombers = nullptr;

	// Possession
	FSimSquadron* PlayerSquadron = nullptr;
	FSimUnit* GuardedFrigate = nullptr;
	bool bFrigateGuns = false;
	int32 BombersKilled = 0;
	TSet<uint32> FlownCraftIds;

	// VisualSwap
	bool bMismatchedArt = false;
	bool bRowFlownOut = false; // the fighter row in scenario 3 is out ahead, Space brings it back

	float SmoothedFrameMs = 16.f;
	FDelegateHandle DestroyedHandle;
};
