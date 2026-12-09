#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class ASuiPlayerController;
class FSuiPilot;
class FSimUnit;
class SHorizontalBox;
class SVerticalBox;
class SWrapBox;
class SWidget;
enum class EManualTurretState : uint8;

/**
 * Flight HUD panels: a status box bottom left - name, speed, throttle, shields, hull - and a side box on the right. Small
 * craft get the squadron panel - wingmen, stances, lock, stop flying. Capital ships get the weapons panel: a pip per
 * turret, how many bear on the crosshair, abilities. The crosshair and target box are drawn by ASuiHud.
 */
class SUIUI_API SSuiFlightPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSuiFlightPanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ASuiPlayerController>, PlayerController)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime) override;

	/** True when the cursor is over the side box's buttons, so clicks never fall through to the world. */
	bool IsCursorOver() const;

private:
	ASuiPlayerController* Controller() const;
	FSuiPilot* Pilot() const;
	FSimUnit* Ship() const;
	bool ShouldShow() const;
	bool IsCapital() const;

	EVisibility PanelVisibility() const;
	EVisibility FlagshipVisibility() const;
	FText ShipLine() const;
	TOptional<float> ThrottlePercent() const;
	TOptional<float> ShieldPercent() const;
	TOptional<float> HullPercent() const;

	// Side box, rebuilt when the scheme, the ship or its turret or ability count changes.
	void RebuildSide();
	FString Signature() const;
	FText SquadronLine() const;
	FText TargetLine() const;
	FText TurretLine() const;
	FSlateColor StanceColor(int32 Stance) const;
	FSlateColor OutlineColor() const;
	FSlateColor AltHintColor() const;
	EManualTurretState StateOf(int32 TurretIndex) const;
	TSharedRef<SWidget> MakePip(int32 TurretIndex);

	FReply OnStance(int32 Stance);
	FReply OnLock();
	FReply OnRelease();
	FReply OnRecentre();
	FReply OnAbility(int32 Slot);
	FReply OnOutlines();

	TWeakObjectPtr<ASuiPlayerController> PC;
	TSharedPtr<SWidget> SideBox;
	TSharedPtr<SVerticalBox> SidePanel;
	TSharedPtr<SWrapBox> Pips;
	FString BuiltSignature;
};
