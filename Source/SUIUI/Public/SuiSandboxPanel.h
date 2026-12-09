#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class ASuiHud;
class ISuiSandboxHud;
class SBorder;
class SVerticalBox;

/** The sandbox panel, top left: title and key hint, a button per scenario, Engage and Reset, and a stats line. */
class SUIUI_API SSuiSandboxPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSuiSandboxPanel) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ASuiHud>, Hud)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime) override;

	/** True when the cursor is over the panel, so the player controller skips selecting/ordering behind it. */
	bool IsCursorOver() const;

private:
	ISuiSandboxHud* Sandbox() const;
	EVisibility PanelVisibility() const;
	EVisibility EngageVisibility() const;
	FText TitleText() const;
	FText HintText() const;
	FText StatsText() const;
	FText ExtraText() const;
	FReply OnScenario(int32 OneBased);
	FReply OnEngage();
	FReply OnReset();
	FSlateColor ScenarioColor(int32 OneBased) const;

	/** Rebuilds the scenario buttons when the sandbox or its scenario list changes. */
	void RebuildButtons();

	TWeakObjectPtr<ASuiHud> Hud;
	TSharedPtr<SBorder> Box;
	TSharedPtr<SVerticalBox> ButtonList;
	FString BuiltForTitle;
	int32 BuiltCount = -1;
};
