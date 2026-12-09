#include "SuiTopBar.h"
#include "SuiHudWidgets.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Styling/CoreStyle.h"

#include "BattleSystems.h"
#include "SimWorld.h"
#include "SuiBattleHud.h"
#include "SuiHud.h"
#include "SuiPlayerController.h"
#include "SuiPointerGate.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"

#define LOCTEXT_NAMESPACE "SuiTopBar"

namespace
{
	TSharedRef<SWidget> Flagship(const TAttribute<FText>& Label, const TAttribute<EVisibility>& Vis,
		const TAttribute<TOptional<float>>& Hull, const FLinearColor& FillColor)
	{
		return SNew(SHorizontalBox).Visibility(Vis)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 4.f, 0.f)
			[ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(Label) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[ SNew(SBox).WidthOverride(90.f).HeightOverride(8.f)
				[ SNew(SProgressBar).Style(&SuiHud::BarStyle()).Percent(Hull).FillColorAndOpacity(FillColor) ] ];
	}
}

void SSuiTopBar::Construct(const FArguments& InArgs)
{
	PC = InArgs._PlayerController;
	SetVisibility(EVisibility::SelfHitTestInvisible);

	ChildSlot
	.HAlign(HAlign_Fill).VAlign(VAlign_Top).Padding(380.f, 8.f, 8.f, 0.f)
	[
		SAssignNew(PanelBox, SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FSlateColor(SuiHud::PanelBg))
		.Padding(FMargin(8.f, 4.f))
		.Visibility(this, &SSuiTopBar::BarVisibility)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
			[ SNew(SButton).OnClicked(this, &SSuiTopBar::OnPause) [ SNew(STextBlock).Font(SuiHud::Font(13)).Text(FText::FromString(TEXT("Pause"))) ] ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
			[ SNew(STextBlock).Font(SuiHud::BoldFont(16)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).Text(this, &SSuiTopBar::ClockText) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[ SNew(STextBlock).Font(SuiHud::Font(13)).ColorAndOpacity(FSlateColor(SuiHud::Text)).Text(this, &SSuiTopBar::PopulationText) ]
			+ SHorizontalBox::Slot().AutoWidth()
			[ Flagship(TAttribute<FText>::CreateSP(this, &SSuiTopBar::FlagshipText, true),
				TAttribute<EVisibility>::CreateSP(this, &SSuiTopBar::FlagshipVisibility, true),
				TAttribute<TOptional<float>>::CreateSP(this, &SSuiTopBar::FlagshipHull, true), SuiHud::Good) ]
			+ SHorizontalBox::Slot().AutoWidth()
			[ Flagship(TAttribute<FText>::CreateSP(this, &SSuiTopBar::FlagshipText, false),
				TAttribute<EVisibility>::CreateSP(this, &SSuiTopBar::FlagshipVisibility, false),
				TAttribute<TOptional<float>>::CreateSP(this, &SSuiTopBar::FlagshipHull, false), SuiHud::Bad) ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)
			[ SNew(STextBlock).Font(SuiHud::Font(13)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(this, &SSuiTopBar::EnemyPopulationText) ]
			+ SHorizontalBox::Slot().FillWidth(1.f) [ SNullWidget::NullWidget ]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[ SNew(SButton).OnClicked(this, &SSuiTopBar::OnOutlines)
				[ SNew(STextBlock).Font(SuiHud::Font(13)).Text(this, &SSuiTopBar::OutlinesText) ] ]
		]
	];
}

bool SSuiTopBar::IsCursorOver() const
{
	return BarVisibility() == EVisibility::Visible && PanelBox.IsValid() && FSlateApplication::IsInitialized()
		&& PanelBox->GetTickSpaceGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

ASuiPlayerController* SSuiTopBar::Controller() const { return PC.Get(); }
const FSimWorld* SSuiTopBar::World() const { const ASuiPlayerController* C = Controller(); return C ? C->GetSimWorld() : nullptr; }
FName SSuiTopBar::Faction() const { const ASuiPlayerController* C = Controller(); return C ? C->GetPlayerFaction() : NAME_None; }
FName SSuiTopBar::EnemyFaction() const { const FSimWorld* W = World(); return W ? W->Match.OpponentOf(Faction()) : NAME_None; }

EVisibility SSuiTopBar::BarVisibility() const
{
	const ASuiPlayerController* PlayerController = Controller();
	const FSimWorld* W = World();
	const bool bShow = PlayerController && PlayerController->PlayerCommands() && !PlayerController->IsFlying() && !FSuiPointerGate::bMenuOpen && W && W->Match.GetMap() != nullptr;
	return bShow ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SSuiTopBar::ClockText() const
{
	const FSimWorld* W = World();
	const int32 S = W ? FMath::FloorToInt(W->Match.GetElapsedSeconds()) : 0;
	return FText::FromString(FString::Printf(TEXT("%d:%02d"), S / 60, S % 60));
}

FText SSuiTopBar::PopulationText() const
{
	const FSimWorld* W = World();
	if (!W) return FText::GetEmpty();
	return FText::FromString(FString::Printf(TEXT("Population %d / %d"), W->Reinforcements.PopulationUsed(Faction()), W->Reinforcements.PopulationCap(Faction())));
}

FText SSuiTopBar::EnemyPopulationText() const
{
	const FSimWorld* W = World();
	if (!W) return FText::GetEmpty();
	const FName E = EnemyFaction();
	return FText::FromString(FString::Printf(TEXT("Enemy %d / %d"), W->Reinforcements.PopulationUsed(E), W->Reinforcements.PopulationCap(E)));
}

FText SSuiTopBar::FlagshipText(bool bMine) const
{
	const FSimWorld* W = World();
	const FName F = bMine ? Faction() : EnemyFaction();
	const bool bAlive = W && W->Match.FlagshipOf(F) != nullptr;
	const TCHAR* Who = bMine ? TEXT("Your flagship") : TEXT("Enemy flagship");
	return FText::FromString(bAlive ? Who : FString::Printf(TEXT("%s: lost"), Who));
}

TOptional<float> SSuiTopBar::FlagshipHull(bool bMine) const
{
	const FSimWorld* W = World();
	if (!W) return TOptional<float>(0.f);
	const FSimUnit* Unit = W->Match.FlagshipOf(bMine ? Faction() : EnemyFaction());
	return Unit && Unit->GetMaxHull() > 0.f ? FMath::Clamp(Unit->CurrentHull / Unit->GetMaxHull(), 0.f, 1.f) : 0.f;
}

EVisibility SSuiTopBar::FlagshipVisibility(bool bMine) const
{
	const FSimWorld* W = World();
	return W && W->Match.HasFlagship(bMine ? Faction() : EnemyFaction()) ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SSuiTopBar::OutlinesText() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return FText::FromString(PlayerController && PlayerController->AreOutlinesEnabled() ? TEXT("Outlines: on  [O]") : TEXT("Outlines: off  [O]"));
}

FReply SSuiTopBar::OnOutlines()
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->ToggleOutlines();
	return FReply::Handled();
}

ISuiBattleHud* SSuiTopBar::Battle() const
{
	const ASuiPlayerController* PlayerController = Controller();
	const ASuiHud* Hud = PlayerController ? Cast<ASuiHud>(PlayerController->GetHUD()) : nullptr;
	return Hud ? Hud->GetBattleHud() : nullptr;
}

FReply SSuiTopBar::OnPause()
{
	if (ISuiBattleHud* B = Battle()) B->SetPaused(true);
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
