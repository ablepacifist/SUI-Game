#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class ASuiPlayerController;
class FSimWorld;
class FSuiReinforcement;
class SVerticalBox;
class SWidget;
struct FBattleSide;

/** The reinforcement panel on the left: a button per roster entry with its cost and stock, greyed out when the player can't
 *  afford it. Clicking one starts placing it. */
class SUIUI_API SSuiReinforcePanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSuiReinforcePanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ASuiPlayerController>, PlayerController)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime) override;

	/** True when the cursor is over the panel, so the player controller skips selecting/ordering/dropping behind it. */
	bool IsCursorOver() const;

private:
	ASuiPlayerController* Controller() const;
	const FSimWorld* World() const;
	FSuiReinforcement* Reinforcement() const;
	FName Faction() const;
	const FBattleSide* Side() const;

	/** Shown only in the command view, when a human commands this side and reinforcements are set up. */
	bool ShouldShow() const;
	bool CanAfford(FName DefinitionId) const;
	int32 CostOf(FName DefinitionId) const;

	FText ButtonText(FName DefinitionId) const;
	FText PopulationText() const;
	FText MessageText() const;
	EVisibility PanelVisibility() const;
	EVisibility CancelVisibility() const;

	/** Builds the roster buttons once the battle exists, and again if the map changes. */
	void RebuildButtons();

	TWeakObjectPtr<ASuiPlayerController> PC;
	TSharedPtr<SWidget> PanelBox;
	TSharedPtr<SVerticalBox> ButtonList;
	FName BuiltForFaction;
	bool bBuilt = false;
};
