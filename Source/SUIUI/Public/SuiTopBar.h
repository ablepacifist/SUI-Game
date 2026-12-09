#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class ASuiPlayerController;
class FSimWorld;
class ISuiBattleHud;
class SWidget;

/** The top bar: battle clock, both sides' population, both flagships' hull and the outlines toggle. */
class SUIUI_API SSuiTopBar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSuiTopBar) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ASuiPlayerController>, PlayerController)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** True when the cursor is over the bar, so clicks on it never reach the world. */
	bool IsCursorOver() const;

private:
	ASuiPlayerController* Controller() const;
	const FSimWorld* World() const;
	FName Faction() const;
	FName EnemyFaction() const;

	EVisibility BarVisibility() const;
	FText ClockText() const;
	FText PopulationText() const;
	FText EnemyPopulationText() const;
	FText FlagshipText(bool bMine) const;
	TOptional<float> FlagshipHull(bool bMine) const;
	EVisibility FlagshipVisibility(bool bMine) const;
	FText OutlinesText() const;
	FReply OnOutlines();
	ISuiBattleHud* Battle() const;
	FReply OnPause();

	TWeakObjectPtr<ASuiPlayerController> PC;
	TSharedPtr<SWidget> PanelBox;
};
