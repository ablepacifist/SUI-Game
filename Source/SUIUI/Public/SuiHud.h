#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "SuiHud.generated.h"

class ASuiPlayerController;
class ISuiBattleHud;
class ISuiSandboxHud;

/** Canvas drawing: box selection, the move-order marker with its height stem, ship bars, the radar, the status line,
 *  and while flying the crosshair and the locked target. The panels are Slate widgets added on top. */
UCLASS()
class SUIUI_API ASuiHud : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

	/** The game mode gives the HUD the battle-flow interface, start/results/pause screens read it. */
	void SetBattleHud(ISuiBattleHud* InBattleHud) { BattleHud = InBattleHud; }
	ISuiBattleHud* GetBattleHud() const { return BattleHud; }

	/** The sandbox interface for the sandbox panel. Null outside a sandbox. */
	void SetSandboxHud(ISuiSandboxHud* InSandboxHud) { SandboxHud = InSandboxHud; }
	ISuiSandboxHud* GetSandboxHud() const { return SandboxHud; }

protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	/** Creates the Slate panels once the controller and viewport exist. */
	void EnsureWidgets();
	void DrawBox(ASuiPlayerController& PC);
	void DrawMoveMarker(ASuiPlayerController& PC);
	/** The drop height readout at the reinforcement placement marker, Shift raises/lowers it. */
	void DrawPlacementHeight(ASuiPlayerController& PC);
	/** Floating hull and shield bars over capital ships and the selection. */
	void DrawShipBars(ASuiPlayerController& PC);
	/** The bottom-right radar: the planet unrolled round the camera, with ships, jump points and the camera. */
	void DrawRadar(ASuiPlayerController& PC);
	/** Far out: a ring and name for every planet and moon, and how many ships each side has at each. */
	void DrawSystemIcons(ASuiPlayerController& PC);
	/** A circle outline on the canvas, segments. */
	void DrawCircle(const FVector2D& Centre, float Radius, const FLinearColor& Color, float Thickness = 1.2f, int32 Segments = 28);
	/** Selected ships: a green line along each one's route and a red line to its target. */
	void DrawOrderLines(ASuiPlayerController& PC);
	/** A ship's predicted flight path - its real turns, climbs and route round the planet. */
	void DrawPath(const class FSimWorld& World, const ASuiPlayerController& PC, const TArray<FVector>& Path, const FLinearColor& Color, float Thickness);
	void DrawStatus(ASuiPlayerController& PC);
	/** Small health bars over the troops while aboard. */
	void DrawInteriorTroops(ASuiPlayerController& PC);
	void DrawInteriorRoomLabels(ASuiPlayerController& PC);
	/** The boarding panel while aboard: whose ship, the player's party against the crew, the systems, the objective. */
	void DrawBoardingPanel(ASuiPlayerController& PC);
	void DrawFlight(ASuiPlayerController& PC);
	/** The F3 performance readout. */
	void DrawPerf(ASuiPlayerController& PC);
	bool Project(const FVector& SimPoint, FVector2D& Out) const;
	void Line3D(const FVector& A, const FVector& B, const FLinearColor& Color, float Thickness = 1.5f);

	TSharedPtr<class SSuiReinforcePanel> ReinforcePanel;
	TSharedPtr<class SSuiTopBar> TopBar;
	TSharedPtr<class SSuiSelectionPanel> SelectionPanel;
	TSharedPtr<class SSuiFlightPanel> FlightPanel;
	TSharedPtr<class SSuiStartScreen> StartScreen;
	TSharedPtr<class SSuiResultsScreen> ResultsScreen;
	TSharedPtr<class SSuiPauseMenu> PauseMenu;
	TSharedPtr<class SSuiSandboxPanel> SandboxPanel;
	ISuiBattleHud* BattleHud = nullptr;
	ISuiSandboxHud* SandboxHud = nullptr;
	bool bWidgetsAdded = false;

	// F3 readout: the last half second of frame samples.
	struct FPerfSample { double Time = 0.0; float FrameMs = 0.f; float SimMs = 0.f; };
	TArray<FPerfSample> PerfSamples;
};
