#include "SuiReinforcePanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/SlateApplication.h"

#include "BattleSystems.h"
#include "SimWorld.h"
#include "SuiPlayerController.h"
#include "SuiPointerGate.h"
#include "SuiReinforcement.h"

namespace
{
	// Dark blue panel with a blue accent.
	const FLinearColor PanelBg(0.03f, 0.055f, 0.1f, 0.86f);
	const FLinearColor TextColor(0.84f, 0.9f, 0.96f);
	const FLinearColor DimColor(0.55f, 0.63f, 0.72f);
	const FLinearColor AccentColor(0.43f, 0.75f, 1.f);
	FSlateFontInfo Font(int32 Size) { return FCoreStyle::GetDefaultFontStyle("Regular", Size); }
	FSlateFontInfo BoldFont(int32 Size) { return FCoreStyle::GetDefaultFontStyle("Bold", Size); }
}

void SSuiReinforcePanel::Construct(const FArguments& InArgs)
{
	PC = InArgs._PlayerController;
	SetVisibility(EVisibility::SelfHitTestInvisible); // only the panel box below takes clicks, not the whole screen

	ChildSlot
	.HAlign(HAlign_Left)
	.VAlign(VAlign_Top)
	.Padding(6.f, 60.f, 0.f, 0.f)
	[
		SAssignNew(PanelBox, SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FSlateColor(PanelBg))
		.Padding(FMargin(8.f, 6.f))
		.Visibility(this, &SSuiReinforcePanel::PanelVisibility)
		[
			SNew(SBox).WidthOverride(360.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 2.f)
				[
					SNew(STextBlock).Font(BoldFont(16)).ColorAndOpacity(FSlateColor(AccentColor))
					.Text(FText::FromString(TEXT("Reinforcements")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(STextBlock).Font(Font(11)).ColorAndOpacity(FSlateColor(DimColor)).AutoWrapText(true)
					.Text(FText::FromString(TEXT("Click a ship, then left-click inside a jump point (blue sphere).")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
				[
					SNew(STextBlock).Font(Font(13)).ColorAndOpacity(FSlateColor(TextColor))
					.Text(this, &SSuiReinforcePanel::PopulationText)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SAssignNew(ButtonList, SVerticalBox)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
				[
					SNew(SButton).HAlign(HAlign_Center)
					.Visibility(this, &SSuiReinforcePanel::CancelVisibility)
					.OnClicked_Lambda([this]()
					{
						if (FSuiReinforcement* R = Reinforcement()) { R->CancelPlacement(); R->SetLastMessage(TEXT("Drop cancelled.")); }
						return FReply::Handled();
					})
					[
						SNew(STextBlock).Font(Font(13)).Text(FText::FromString(TEXT("Cancel drop  [right-click]")))
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
				[
					SNew(STextBlock).Font(Font(12)).ColorAndOpacity(FSlateColor(DimColor)).AutoWrapText(true)
					.Text(this, &SSuiReinforcePanel::MessageText)
				]
			]
		]
	];
}

void SSuiReinforcePanel::Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, CurrentTime, DeltaTime);
	if (ShouldShow() && (!bBuilt || BuiltForFaction != Faction())) RebuildButtons();
}

bool SSuiReinforcePanel::IsCursorOver() const
{
	return ShouldShow() && PanelBox.IsValid() && FSlateApplication::IsInitialized()
		&& PanelBox->GetTickSpaceGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

void SSuiReinforcePanel::RebuildButtons()
{
	if (!ButtonList) return;
	ButtonList->ClearChildren();
	const FBattleSide* BattleSide = Side();
	if (!BattleSide || !BattleSide->RosterDefinition) { bBuilt = false; return; }
	for (const FFleetRosterEntry& Entry : BattleSide->RosterDefinition->Entries)
	{
		const FName Id = Entry.GetId();
		if (Id.IsNone()) continue;
		ButtonList->AddSlot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SButton)
			.HAlign(HAlign_Left)
			.IsEnabled_Lambda([this, Id]() { return CanAfford(Id); })
			.OnClicked_Lambda([this, Id]()
			{
				if (FSuiReinforcement* R = Reinforcement()) R->BeginPlacement(Id);
				return FReply::Handled();
			})
			[
				SNew(STextBlock).Font(Font(13)).ColorAndOpacity(FSlateColor(TextColor))
				.Text_Lambda([this, Id]() { return ButtonText(Id); })
			]
		];
	}
	BuiltForFaction = Faction();
	bBuilt = true;
}

ASuiPlayerController* SSuiReinforcePanel::Controller() const { return PC.Get(); }

const FSimWorld* SSuiReinforcePanel::World() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return PlayerController ? PlayerController->GetSimWorld() : nullptr;
}

FSuiReinforcement* SSuiReinforcePanel::Reinforcement() const
{
	ASuiPlayerController* PlayerController = Controller();
	return PlayerController ? PlayerController->GetReinforcement() : nullptr;
}

FName SSuiReinforcePanel::Faction() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return PlayerController ? PlayerController->GetPlayerFaction() : NAME_None;
}

const FBattleSide* SSuiReinforcePanel::Side() const
{
	const FSimWorld* W = World();
	return W ? W->Reinforcements.GetSide(Faction()) : nullptr;
}

bool SSuiReinforcePanel::ShouldShow() const
{
	const ASuiPlayerController* PlayerController = Controller();
	const FSimWorld* W = World();
	return PlayerController && PlayerController->PlayerCommands() && !PlayerController->IsFlying() && !FSuiPointerGate::bMenuOpen && W && W->Reinforcements.IsConfigured();
}

int32 SSuiReinforcePanel::CostOf(FName DefinitionId) const
{
	const FBattleSide* BattleSide = Side();
	const FFleetRosterEntry* E = BattleSide && BattleSide->RosterDefinition ? BattleSide->RosterDefinition->Find(DefinitionId) : nullptr;
	if (!E) return 0;
	return E->ShipDefinition ? E->ShipDefinition->GetPopulationCost() : E->SquadronDefinition ? E->SquadronDefinition->GetPopulationCost() : 0;
}

bool SSuiReinforcePanel::CanAfford(FName DefinitionId) const
{
	const FSimWorld* W = World();
	if (!W) return false;
	const FName F = Faction();
	const int32 Stock = W->Reinforcements.StockRemaining(F, DefinitionId);
	return Stock != 0 && W->Reinforcements.PopulationUsed(F) + CostOf(DefinitionId) <= W->Reinforcements.PopulationCap(F);
}

FText SSuiReinforcePanel::ButtonText(FName DefinitionId) const
{
	const FSimWorld* W = World();
	FSuiReinforcement* R = Reinforcement();
	if (!W || !R) return FText::GetEmpty();
	const int32 Stock = W->Reinforcements.StockRemaining(Faction(), DefinitionId);
	const FString Left = Stock < 0 ? FString(TEXT("unlimited")) : FString::FromInt(Stock);
	const FString Marker = R->GetPlacingId() == DefinitionId ? TEXT("> ") : TEXT("");
	return FText::FromString(FString::Printf(TEXT("%s%s    pop %d, %s left"), *Marker, *R->DisplayName(DefinitionId), CostOf(DefinitionId), *Left));
}

FText SSuiReinforcePanel::PopulationText() const
{
	const FSimWorld* W = World();
	if (!W) return FText::GetEmpty();
	const FName F = Faction();
	return FText::FromString(FString::Printf(TEXT("Population %d / %d"), W->Reinforcements.PopulationUsed(F), W->Reinforcements.PopulationCap(F)));
}

FText SSuiReinforcePanel::MessageText() const
{
	FSuiReinforcement* R = Reinforcement();
	return R ? FText::FromString(R->GetLastMessage()) : FText::GetEmpty();
}

EVisibility SSuiReinforcePanel::PanelVisibility() const
{
	return ShouldShow() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SSuiReinforcePanel::CancelVisibility() const
{
	FSuiReinforcement* R = Reinforcement();
	return R && R->IsPlacing() ? EVisibility::Visible : EVisibility::Collapsed;
}
