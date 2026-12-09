#include "SuiBattleScreens.h"
#include "SuiBattleHud.h"
#include "SuiHud.h"
#include "SuiHudWidgets.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"

namespace
{
	// A full-screen dimmed overlay with a centred dark-blue box. The box's content goes in the slot.
	TSharedRef<SBorder> Overlay(float Width, const TSharedRef<SWidget>& Content)
	{
		return SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FSlateColor(FLinearColor(0.f, 0.f, 0.f, 0.45f)))
			.HAlign(HAlign_Fill).VAlign(VAlign_Fill)
			[
				SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FSlateColor(SuiHud::PanelBg)).Padding(FMargin(18.f, 14.f))
					[ SNew(SBox).WidthOverride(Width)[ Content ] ]
				]
			];
	}

	TSharedRef<SButton> BigButton(const FText& Label, FOnClicked OnClicked)
	{
		return SNew(SButton).OnClicked(OnClicked).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[ SNew(STextBlock).Font(SuiHud::BoldFont(18)).ColorAndOpacity(FSlateColor(SuiHud::Text)).Text(Label) ];
	}
}

// --- Start screen ---

void SSuiStartScreen::Construct(const FArguments& InArgs)
{
	Hud = InArgs._Hud;
	SetVisibility(TAttribute<EVisibility>::CreateSP(this, &SSuiStartScreen::ScreenVisibility));

	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 0.f, 0.f, 6.f) [ SNew(STextBlock).Font(SuiHud::BoldFont(26)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).Text(this, &SSuiStartScreen::MapText) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f) [ SNew(STextBlock).Font(SuiHud::Font(13)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).AutoWrapText(true).Text(this, &SSuiStartScreen::VictoryText) ]
		+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::BoldFont(15)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).Text(FText::FromString(TEXT("Enemy commander difficulty"))) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f) [ SAssignNew(DifficultyRow, SHorizontalBox) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f) [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).AutoWrapText(true).Text(this, &SSuiStartScreen::HintText) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 10.f)
		[
			SNew(SCheckBox).IsChecked(this, &SSuiStartScreen::WatchState).OnCheckStateChanged(this, &SSuiStartScreen::OnWatchChanged)
			[ SNew(STextBlock).Font(SuiHud::Font(13)).ColorAndOpacity(FSlateColor(SuiHud::Text)).Text(FText::FromString(TEXT(" Watch mode: the AI also commands my side"))) ]
		]
		+ SVerticalBox::Slot().AutoHeight() [ SNew(SBox).HeightOverride(40.f) [ BigButton(FText::FromString(TEXT("Start battle")), FOnClicked::CreateSP(this, &SSuiStartScreen::OnStart)) ] ];

	const TCHAR* Labels[3] = { TEXT("Easy"), TEXT("Normal"), TEXT("Hard") };
	for (int32 i = 0; i < 3; ++i)
	{
		DifficultyRow->AddSlot().AutoWidth().Padding(3.f, 0.f)
		[
			SNew(SBox).WidthOverride(120.f).HeightOverride(30.f)
			[
				SNew(SButton).OnClicked(FOnClicked::CreateSP(this, &SSuiStartScreen::OnDifficulty, i)).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[ SNew(STextBlock).Font(SuiHud::BoldFont(14)).ColorAndOpacity(TAttribute<FSlateColor>::CreateSP(this, &SSuiStartScreen::DifficultyColor, i)).Text(FText::FromString(Labels[i])) ]
			]
		];
	}

	ChildSlot [ Overlay(520.f, Box) ];
}

ISuiBattleHud* SSuiStartScreen::Battle() const { return Hud.IsValid() ? Hud->GetBattleHud() : nullptr; }
EVisibility SSuiStartScreen::ScreenVisibility() const { const ISuiBattleHud* B = Battle(); return B && B->GetBattlePhase() == ESuiBattlePhase::Setup ? EVisibility::Visible : EVisibility::Collapsed; }
FText SSuiStartScreen::MapText() const { const ISuiBattleHud* B = Battle(); return B ? FText::FromString(B->GetMapName()) : FText::GetEmpty(); }
FText SSuiStartScreen::VictoryText() const { const ISuiBattleHud* B = Battle(); return B ? FText::FromString(B->GetVictoryText()) : FText::GetEmpty(); }
FText SSuiStartScreen::HintText() const { const ISuiBattleHud* B = Battle(); return B ? FText::FromString(B->GetDifficultyHint(B->GetDifficulty())) : FText::GetEmpty(); }
FSlateColor SSuiStartScreen::DifficultyColor(int32 Index) const { const ISuiBattleHud* B = Battle(); return B && B->GetDifficulty() == Index ? FSlateColor(SuiHud::Good) : FSlateColor(SuiHud::Text); }
FReply SSuiStartScreen::OnDifficulty(int32 Index) { if (ISuiBattleHud* B = Battle()) B->SetDifficulty(Index); return FReply::Handled(); }
void SSuiStartScreen::OnWatchChanged(ECheckBoxState State) { if (ISuiBattleHud* B = Battle()) B->SetWatchMode(State == ECheckBoxState::Checked); }
ECheckBoxState SSuiStartScreen::WatchState() const { const ISuiBattleHud* B = Battle(); return B && B->GetWatchMode() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; }
FReply SSuiStartScreen::OnStart() { if (ISuiBattleHud* B = Battle()) B->StartBattle(); return FReply::Handled(); }

// --- Results screen ---

void SSuiResultsScreen::Construct(const FArguments& InArgs)
{
	Hud = InArgs._Hud;
	SetVisibility(TAttribute<EVisibility>::CreateSP(this, &SSuiResultsScreen::ScreenVisibility));

	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 0.f, 0.f, 6.f) [ SNew(STextBlock).Font(SuiHud::BoldFont(28)).ColorAndOpacity(this, &SSuiResultsScreen::TitleColor).Text(this, &SSuiResultsScreen::TitleText) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f) [ SNew(STextBlock).Font(SuiHud::Font(13)).ColorAndOpacity(FSlateColor(SuiHud::Text)).AutoWrapText(true).Text(this, &SSuiResultsScreen::ReasonText) ]
		+ SVerticalBox::Slot().AutoHeight() [ SAssignNew(StatsBox, SVerticalBox) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f) [ SNew(SBox).HeightOverride(40.f) [ BigButton(FText::FromString(TEXT("Keep playing")), FOnClicked::CreateSP(this, &SSuiResultsScreen::OnKeepPlaying)) ] ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f) [ SNew(SBox).HeightOverride(40.f) [ BigButton(FText::FromString(TEXT("Play again")), FOnClicked::CreateSP(this, &SSuiResultsScreen::OnPlayAgain)) ] ];

	ChildSlot [ Overlay(520.f, Box) ];
}

void SSuiResultsScreen::Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, CurrentTime, DeltaTime);
	const ISuiBattleHud* B = Battle();
	const bool bResults = B && B->GetBattlePhase() == ESuiBattlePhase::Results;
	if (bResults && !bBuilt) { RebuildStats(); bBuilt = true; }
	else if (!bResults) bBuilt = false;
}

void SSuiResultsScreen::RebuildStats()
{
	if (!StatsBox) return;
	StatsBox->ClearChildren();
	ISuiBattleHud* B = Battle();
	if (!B) return;
	TArray<TArray<FString>> Rows;
	B->GetResultStats(Rows);
	for (const TArray<FString>& R : Rows)
	{
		if (R.Num() < 3) continue;
		StatsBox->AddSlot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.56f) [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(R[0])) ]
			+ SHorizontalBox::Slot().FillWidth(0.22f).HAlign(HAlign_Center) [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Text)).Text(FText::FromString(R[1])) ]
			+ SHorizontalBox::Slot().FillWidth(0.22f).HAlign(HAlign_Center) [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Text)).Text(FText::FromString(R[2])) ]
		];
	}
}

ISuiBattleHud* SSuiResultsScreen::Battle() const { return Hud.IsValid() ? Hud->GetBattleHud() : nullptr; }
EVisibility SSuiResultsScreen::ScreenVisibility() const { const ISuiBattleHud* B = Battle(); return B && B->GetBattlePhase() == ESuiBattlePhase::Results ? EVisibility::Visible : EVisibility::Collapsed; }
FText SSuiResultsScreen::TitleText() const { const ISuiBattleHud* B = Battle(); return B ? FText::FromString(B->GetResultTitle()) : FText::GetEmpty(); }
FText SSuiResultsScreen::ReasonText() const { const ISuiBattleHud* B = Battle(); return B ? FText::FromString(B->GetResultReason()) : FText::GetEmpty(); }
FReply SSuiResultsScreen::OnPlayAgain() { if (ISuiBattleHud* B = Battle()) B->PlayAgain(); return FReply::Handled(); }
FReply SSuiResultsScreen::OnKeepPlaying() { if (ISuiBattleHud* B = Battle()) B->KeepPlaying(); return FReply::Handled(); }

FSlateColor SSuiResultsScreen::TitleColor() const
{
	const ISuiBattleHud* B = Battle();
	const FString T = B ? B->GetResultTitle() : FString();
	return FSlateColor(T == TEXT("VICTORY") ? SuiHud::Good : T == TEXT("DEFEAT") ? SuiHud::Bad : SuiHud::Warn);
}

// --- Pause menu ---

void SSuiPauseMenu::Construct(const FArguments& InArgs)
{
	Hud = InArgs._Hud;
	SetVisibility(TAttribute<EVisibility>::CreateSP(this, &SSuiPauseMenu::ScreenVisibility));

	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 0.f, 0.f, 10.f) [ SNew(STextBlock).Font(SuiHud::BoldFont(26)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).Text(FText::FromString(TEXT("Paused"))) ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f) [ SNew(SBox).HeightOverride(40.f) [ BigButton(FText::FromString(TEXT("Resume")), FOnClicked::CreateSP(this, &SSuiPauseMenu::OnResume)) ] ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f) [ SNew(SBox).HeightOverride(40.f) [ BigButton(FText::FromString(TEXT("Restart battle")), FOnClicked::CreateSP(this, &SSuiPauseMenu::OnRestart)) ] ]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f) [ SNew(SBox).HeightOverride(40.f) [ BigButton(FText::FromString(TEXT("Quit")), FOnClicked::CreateSP(this, &SSuiPauseMenu::OnQuit)) ] ];

	ChildSlot [ Overlay(360.f, Box) ];
}

ISuiBattleHud* SSuiPauseMenu::Battle() const { return Hud.IsValid() ? Hud->GetBattleHud() : nullptr; }
EVisibility SSuiPauseMenu::ScreenVisibility() const { const ISuiBattleHud* B = Battle(); return B && B->GetBattlePhase() == ESuiBattlePhase::Battle && B->IsPaused() ? EVisibility::Visible : EVisibility::Collapsed; }
FReply SSuiPauseMenu::OnResume() { if (ISuiBattleHud* B = Battle()) B->SetPaused(false); return FReply::Handled(); }
FReply SSuiPauseMenu::OnRestart() { if (ISuiBattleHud* B = Battle()) B->RestartBattle(); return FReply::Handled(); }
FReply SSuiPauseMenu::OnQuit() { if (ISuiBattleHud* B = Battle()) B->QuitBattle(); return FReply::Handled(); }
