#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

class ASuiHud;
class ISuiBattleHud;
class SHorizontalBox;
class SVerticalBox;

/** Before the battle: map, victory rule, difficulty, watch mode, Start. */
class SUIUI_API SSuiStartScreen : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSuiStartScreen) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ASuiHud>, Hud)
	SLATE_END_ARGS()
	void Construct(const FArguments& InArgs);

private:
	ISuiBattleHud* Battle() const;
	EVisibility ScreenVisibility() const;
	FText MapText() const;
	FText VictoryText() const;
	FText HintText() const;
	FSlateColor DifficultyColor(int32 Index) const;
	FReply OnDifficulty(int32 Index);
	void OnWatchChanged(ECheckBoxState State);
	ECheckBoxState WatchState() const;
	FReply OnStart();

	TWeakObjectPtr<ASuiHud> Hud;
	TSharedPtr<SHorizontalBox> DifficultyRow;
};

/** After the battle: VICTORY / DEFEAT / DRAW, the reason, a stats table, Play again. */
class SUIUI_API SSuiResultsScreen : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSuiResultsScreen) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ASuiHud>, Hud)
	SLATE_END_ARGS()
	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime) override;

private:
	ISuiBattleHud* Battle() const;
	EVisibility ScreenVisibility() const;
	FText TitleText() const;
	FSlateColor TitleColor() const;
	FText ReasonText() const;
	FReply OnPlayAgain();
	FReply OnKeepPlaying();
	void RebuildStats();

	TWeakObjectPtr<ASuiHud> Hud;
	TSharedPtr<SVerticalBox> StatsBox;
	bool bBuilt = false;
};

/** Pause menu: Resume, Restart battle, Quit. */
class SUIUI_API SSuiPauseMenu : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSuiPauseMenu) {}
		SLATE_ARGUMENT(TWeakObjectPtr<ASuiHud>, Hud)
	SLATE_END_ARGS()
	void Construct(const FArguments& InArgs);

private:
	ISuiBattleHud* Battle() const;
	EVisibility ScreenVisibility() const;
	FReply OnResume();
	FReply OnRestart();
	FReply OnQuit();

	TWeakObjectPtr<ASuiHud> Hud;
};
