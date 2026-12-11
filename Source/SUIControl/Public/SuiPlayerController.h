#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "SuiOrders.h"
#include "SuiPilot.h"
#include "SuiRadar.h"
#include "SuiReinforcement.h"
#include "SimPathPredictor.h"
#include "SuiRtsCameraRig.h"
#include "SuiSelection.h"
#include "SuiPlayerController.generated.h"

class ASuiBattleView;
class USuiSimSubsystem;
class FSimUnit;
class FSimWorld;

/**
 * The commander's controls.
 *   Camera: WASD/arrows pan, Q/E down/up, middle drag orbits, wheel zooms, F focuses the selection, G globe view.
 *   Select: click, Shift+click to add/remove, drag a box, double-click for every ship of that type, Ctrl+0..9 makes a
 *           group and 0..9 selects it.
 *   Orders: right-click space to move - drag to place, Shift and mouse up/down for height - right-click an enemy to
 *           attack - near a hardpoint: that hardpoint, Shift queues, X stops, H fire stance, Z/C/V abilities,
 *           L launches fighters, O outlines.
 *   Fly:    P takes the controls and P or Backspace hands them back. Hold Alt for a free cursor.
 *           Small craft: mouse steers, W/S throttle, A/D roll, Shift boost, mouse buttons fire, T locks,
 *           1/2/3 wingman orders. Capital ships: W/S throttle, A/D yaw, R/F pitch, Q/E roll, the mouse looks around,
 *           mouse buttons fire every turret that bears on the crosshair.
 */
UCLASS()
class SUICONTROL_API ASuiPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ASuiPlayerController();

	/** Called by the game mode once the fleets exist. Frames the player's fleet, or FrameFaction's. */
	void BeginBattle(FName InPlayerFaction, FName FrameFaction = NAME_None);

	FName GetPlayerFaction() const { return PlayerFaction; }
	FSuiRtsCameraRig* GetRig() const { return Rig.Get(); }
	FSuiSelection* GetSelection() const { return Selection.Get(); }
	FSuiOrderIssuer* GetOrders() const { return Orders.Get(); }
	FSuiPilot* GetPilot() const { return Pilot.Get(); }
	/** Reinforcement placement, read by the HUD. Null before the battle exists. */
	FSuiReinforcement* GetReinforcement() const { return Reinforcement.Get(); }
	/** The radar's projection, configured each frame, the HUD draws from it. */
	const FSuiRadar* GetRadar() const { return Radar.Get(); }
	/** True when a human commands this side, false in watch mode. */
	bool PlayerCommands() const { return bPlayerCommands; }
	void SetPlayerCommands(bool bInCommands) { bPlayerCommands = bInCommands; }
	/** The battle's simulation, null before it exists, for the HUD. */
	const FSimWorld* GetSimWorld() const;
	/** Where a selected ship will really fly under its current orders, refreshed a few times a second. */
	const TArray<FVector>* GetPredictedPath(const FSimUnit& Unit);
	/** Where it would fly if ordered to a point now, move-order preview while dragging. */
	const TArray<FVector>* GetPreviewPath(const FSimUnit& Unit, const FVector& Destination);

	/** Sim time between ticks (0..1), for drawing moving things smoothly. */
	float GetInterpolationAlpha() const;
	bool IsFlying() const { return Pilot && Pilot->IsFlying(); }
	/** Capital ships: the point under the crosshair this frame, valid while flying one. */
	bool GetAimPoint(FVector& OutPoint) const { OutPoint = AimPoint; return bHasAimPoint; }
	/** Flying: Alt is held, the cursor is free and the mouse doesn't steer. */
	bool IsCursorFree() const { return bCursorFree; }
	/** Small craft: the virtual stick (-1..1), for the HUD. */
	FVector2D GetStick() const { return Stick; }

	/** Takes the controls of a ship, key P. */
	bool PossessUnit(FSimUnit* Unit, bool bFromHangar = false);
	/** Hands the ship back to the AI and returns to the RTS view - P, Backspace. */
	void ReleaseUnit();
	/** Flying: locks the best enemy ahead, key T. Pressing again picks the next one. */
	void LockTargetAhead();

	/** Box selection in progress, screen pixels, for the HUD. */
	bool IsBoxSelecting(FVector2D& OutStart, FVector2D& OutEnd) const;
	/** The selected units that are the player's to command. */
	TArray<FSimUnit*> CommandableSelection() const;
	// Debug and scripted checks, using the same paths as the mouse and keys.
	void DebugSelect(const FString& What);
	void DebugMoveTo(double LatitudeDeg, double LongitudeDeg, double Altitude);
	void DebugFollowSelection(double DistanceMeters = -1.0);
	void DebugToggleGlobe();
	void DebugToggleSystemView();
	/** Flies the camera to a body by id, over a latitude and longitude on it. */
	void DebugFlyToBody(const FString& BodyId, double LatitudeDeg, double LongitudeDeg);
	void DebugFly(const FString& What);
	void DebugLock();
	/** Orders the selection to attack the nearest enemy ship. */
	void DebugAttack();
	/** Moves the selection to a latitude, longitude and altitude round a named body, console command sui.Order.MoveToBody. */
	void DebugMoveToBody(const FString& BodyId, double LatitudeDeg, double LongitudeDeg, double Altitude);
	/** Sends the selection out through the nearest jump point, console command sui.JumpOut. */
	void DebugJumpOut();
	void DebugView(double LatitudeDeg, double LongitudeDeg, double Altitude, double Pitch, double Distance);
	/** Puts the camera at a ship-local point looking at another, console command sui.Camera.Bay. */
	void DebugCameraBay(const TArray<FString>& Args);
	/** Moves the player's trooper to a room of the ship they're aboard, console command sui.Interior.Goto. */
	void DebugInteriorGoto(const FString& RoomId);
	/** Pulls the camera in along the boom from Pivot until it is clear of every hull, so it never shows a ship from
	 *  inside. */
	FVector ClearOfHulls(const FVector& Pivot, const FVector& Want, const FSimUnit* Self) const;
	void DebugCameraFree(const TArray<FString>& Args);
	/** Calls in a reinforcement at the zone centre or at a latitude and longitude, console command sui.Reinforce. */
	void DebugReinforce(const FString& DefinitionId, double LatitudeDeg, double LongitudeDeg);
	/** Sets a transport down on the planet at a latitude and longitude and gets out with its squad, console command sui.Ground.Land. */
	void DebugGroundLand(double LatitudeDeg, double LongitudeDeg);
	/** Lands the flown craft on the hangar floor of a ship, as if it had flown in, console command sui.Pilot.ParkIn. */
	void DebugParkIn(const FString& ShipName);
	/** Gets out of a landed craft, the same as F, console command sui.Pilot.GetOut. */
	void DebugGetOut();
	/** The player's squad order on the ground, like the G key: 0 guard, 1 take the objective, 2 follow me. */
	void DebugSquadOrder(int32 Order);

	/** A short status line for the HUD - last order, ability targeting... */
	const FString& GetStatus() const { return Status; }
	/** The player's standing squad order on the ground, for the HUD. */
	FString GetSquadOrderLabel() const;

	/** Friend/foe outlines, the O key / the top bar's Outlines button. */
	bool AreOutlinesEnabled() const;
	void ToggleOutlines();

	/** The F3 performance readout. */
	bool ArePerfStatsShown() const { return bShowPerf; }
	void TogglePerfStats() { bShowPerf = !bShowPerf; }

	// Interiors and boarding
	/** Goes aboard one of the player's ships with an interior and takes control of a crew member, key B. Getting out of
	 *  a craft parked in its hangar passes that craft, so you start beside it. */
	bool EnterInteriorOf(FSimUnit* Ship, const FSimUnit* BesideCraft = nullptr);
	/** Leaves the interior and returns to the command view. */
	void ExitInterior();
	bool IsAboard() const { return AboardShipId.IsValid(); }
	FSimEntityId GetAboardShipId() const { return AboardShipId; }
	bool IsTrooperThirdPerson() const { return bTrooperThirdPerson; }
	void ToggleTrooperView() { bTrooperThirdPerson = !bTrooperThirdPerson; }
	/** Switches to another crew member aboard, key Tab; Index < 0 = the next one. */
	void PossessCrew(int32 Index);
	/** Drops a squad of enemy marines into the ship the player is aboard. */
	void DebugSpawnInteriorEnemies(int32 Count);
	/** Breaches the nearest boardable enemy ship while flying, key B. */
	void DebugBoard();
	/** Finishes sabotaging the current system room at once. */
	void DebugSabotage();
	/** Finishes capturing the current bridge at once. */
	void DebugCapture();
	/** Makes an enemy carrier send a boarding party at one of the player's ships. */
	void DebugEnemyBoard();
	/** Takes a troop transport out of the hangar and flies it. bRequireHangarRoom checks the trooper is in the hangar. */
	void LaunchFromHangar(bool bRequireHangarRoom);
	/** Goes aboard the selected, or first owned, ship with an interior; "off" leaves. */
	void DebugEnterInterior(const FString& What);

protected:
	virtual void BeginPlay() override;
	virtual void PlayerTick(float DeltaTime) override;

private:
	bool EnsureBattle();
	void UpdateCamera(float DeltaTime);
	void UpdateSelection();
	void UpdateOrders();
	/** Sets up the radar from the viewport and the camera. */
	void UpdateRadar();
	/** Reinforcement placement: the marker follows the cursor. Click drops, right-click or Esc cancels. */
	void UpdatePlacement();
	/** The point on the cursor ray nearest the centre of the jump point it passes closest to. */
	bool PickDropPoint(const FVector& Origin, const FVector& Direction, FVector& OutPoint) const;
	void UpdateHotkeys();
	void ApplyCameraToPawn();
	void UpdateFlight(float DeltaTime);
	/** Aboard a ship: turns WASD and the mouse into a move command and places the camera. */
	void UpdateTrooper(float DeltaTime);
	void EnterFlightView();
	void ExitFlightView(const FVector& Focus);
	/** The nearest boardable enemy ship within RangeMeters of the flown craft, or null. */
	FSimUnit* FindBreachTarget(double RangeMeters) const;
	/** Somewhere to land below the flown craft within RangeMeters: a ship's hull or bay, or the planet. Fills the seat
	 *  and returns the ship, or null for the ground. */
	bool ComputeLandingSpot(const FSimUnit& Craft, double RangeMeters, FSimUnit*& OutShip, FVector& OutSeatWorld, FQuat& OutSeatRotationWorld, bool& bOutBay) const;
	void TryLand(); // SPACE: start a landing, in a hangar bay if near one, otherwise on the surface below
	/** Puts a boarding party into Target and takes control of a boarder. */
	void BreachInto(FSimUnit* Target);
	/** Gets out of a docked craft, key F: boards an enemy ship or joins the crew of the player's own. */
	void Disembark();
	void SetCursorFree(bool bFree);
	/** The ray under the mouse, in sim metres. */
	bool CursorRay(FVector& OutOrigin, FVector& OutDirection) const;
	/** The unit under the mouse: its hull, or near its centre on screen for small craft. */
	FSimUnit* UnitUnderCursor(FVector* OutHitPoint = nullptr, bool bNearbyOnlySmallCraft = false) const;
	/** The planet, moon or asteroid under the cursor and the spot on it facing the camera. Far out, a body whose icon is
	 *  near the cursor counts too. */
	bool BodyUnderCursor(int32& OutBodyIndex, FVector& OutPoint) const;
	bool ProjectUnit(const FSimUnit& Unit, FVector2D& OutScreen) const;
	FVector InterpolatedPosition(const FSimUnit& Unit) const;
	bool KeyPressed(const FKey& Key) const { return WasInputKeyJustPressed(Key); }
	bool KeyDown(const FKey& Key) const { return IsInputKeyDown(Key); }
	bool ShiftDown() const;
	bool CtrlDown() const;

	UPROPERTY() TObjectPtr<USuiSimSubsystem> Sim;
	TWeakObjectPtr<ASuiBattleView> View;
	TUniquePtr<FSuiRtsCameraRig> Rig;
	TUniquePtr<FSuiSelection> Selection;
	TUniquePtr<FSuiOrderIssuer> Orders;
	TUniquePtr<FSuiPilot> Pilot;
	TUniquePtr<FSuiReinforcement> Reinforcement;
	TUniquePtr<FSuiRadar> Radar;
	TUniquePtr<FSimPathPredictor> Predictor;
	struct FPathCache
	{
		TArray<FVector> Points;
		double Time = -1.0;
		FVector Destination = FVector::ZeroVector;
	};
	TMap<FSimEntityId, FPathCache> PathCache;
	TMap<FSimEntityId, FPathCache> PreviewCache;
	FVector2D Stick = FVector2D::ZeroVector;
	FVector AimPoint = FVector::ZeroVector;
	bool bHasAimPoint = false;
	bool bCursorFree = true;
	bool bChaseSnapped = false;
	FVector ChaseLocation = FVector::ZeroVector;
	FQuat ChaseRotation = FQuat::Identity;
	// While a landed craft sits on its seat the mouse swings the camera around it.
	bool bLandedCameraReady = false;
	float LandedCameraYawDegrees = 0.f;
	float LandedCameraPitchDegrees = 18.f;
	FName PlayerFaction = TEXT("faction.republic");
	bool bPlayerCommands = true;
	bool bShowPerf = false;

	// The ship we're aboard, invalid = command view, and the camera.
	FSimEntityId AboardShipId;
	double TrooperYawDegrees = 0.0; // facing in ship-local degrees
	float TrooperPitchDegrees = 0.f;  // camera pitch, mouse Y
	bool bTrooperThirdPerson = false;
	// Flying: the craft has landed at a ship and waits for F to get out.
	bool bDocked = false;
	bool bDockedInBay = false; // landed inside a hangar bay, not just on the hull
	FSimEntityId DockedShipId;
	// Getting out on a planet: the craft and place, until the sim has put our trooper on the ground next tick.
	FSimEntityId PendingGroundCraftId;
	FVector PendingGroundPoint = FVector::ZeroVector;
	float PendingGroundSeconds = 0.f;
	/** True while still waiting to get out on the ground. */
	bool UpdatePendingGround(float DeltaTime);
	/** On the ground: climb back into the landed craft when standing next to it, key F. */
	void GetBackIntoCraft();
	/** On the ground, G cycles the squad order: guard, take the objective, follow me. */
	void CycleSquadOrder();
	uint8 GroundSquadOrder = 0; // 0 guard, 1 take the objective, 2 follow me

	bool bBoxPending = false;
	FVector2D BoxStart = FVector2D::ZeroVector;
	double LastClickTime = -1.0;
	const FSimUnit* LastClicked = nullptr;
	double LastBodyClickTime = -1.0;
	int32 LastClickedBody = INDEX_NONE;
	// A middle-mouse drag that started on a body turns the globe, one that started on empty space turns the camera.
	int32 SpinDragBody = INDEX_NONE;
	FString Status;

	// Reinforcement placement: the point on the zone plane, and the last mouse position for the Shift height change.
	FName PlacementActiveId;
	FVector PlacementPlanePoint = FVector::ZeroVector;
	FVector2D PlacementLastMouse = FVector2D::ZeroVector;
	bool bPlacementMouseValid = false;
};
