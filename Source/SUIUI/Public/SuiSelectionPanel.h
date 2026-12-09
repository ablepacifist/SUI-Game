#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class ASuiPlayerController;
class FSimUnit;
class SHorizontalBox;
class SWrapBox;
class SWidget;
struct FShipDefinition;

/** The selection panel, bottom centre: name or type cards, hull, shields and hardpoints, the hangar line, and the
 *  commands - stop, stance, fly, focus, abilities, control groups. */
class SUIUI_API SSuiSelectionPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSuiSelectionPanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ASuiPlayerController>, PlayerController)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime) override;

	/** True when the cursor is over the panel, so the player controller skips selecting/ordering behind it. */
	bool IsCursorOver() const;

private:
	ASuiPlayerController* Controller() const;
	TArray<FSimUnit*> Selected() const;
	FSimUnit* First() const;
	/** The ship whose interior the player is walking, if aboard one - otherwise null. */
	FSimUnit* AboardShip() const;
	/** What the panel reads for its name/hull/shields: the ship the player is aboard takes priority over the RTS selection. */
	FSimUnit* DisplayUnit() const;
	bool ShouldShow() const;

	EVisibility PanelVisibility() const;
	FText TitleText() const;
	TOptional<float> HullPercent() const;
	TOptional<float> ShieldPercent() const;
	FText StatusText() const;
	FText HangarText() const;
	EVisibility HangarVisibility() const;
	EVisibility FlyVisibility() const;
	/** The command rows collapse while the player is on foot aboard a ship. */
	EVisibility RtsControlsVisibility() const;
	FSlateColor StanceColor(int32 Stance) const;
	FText AbilityHintText() const;
	EVisibility CancelVisibility() const;

	void Rebuild(FSimUnit* First);
	void RebuildGroups();
	FString Signature() const;

	FReply OnStop();
	FReply OnStance(int32 Stance);
	FReply OnFly();
	FReply OnFocus();
	FReply OnLaunch();
	FReply OnAbility(int32 Slot);
	FReply OnCancelAbility();
	FReply OnKeepType(const FShipDefinition* Definition);
	FReply OnRecallGroup(int32 Group);
	FReply OnSaveGroup(int32 Group);

	TWeakObjectPtr<ASuiPlayerController> PC;
	TSharedPtr<SWidget> PanelBox;
	TSharedPtr<SHorizontalBox> TypeCards, Abilities, GroupRow;
	TSharedPtr<SWrapBox> Hardpoints;
	FString BuiltSignature;
	int32 BuiltGroupSignature = -1;
};
