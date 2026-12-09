#include "SuiSandboxPanel.h"
#include "SuiHud.h"
#include "SuiHudWidgets.h"
#include "SuiSandboxHud.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/SlateApplication.h"

void SSuiSandboxPanel::Construct(const FArguments& InArgs)
{
	Hud = InArgs._Hud;
	SetVisibility(EVisibility::SelfHitTestInvisible); // only the box below takes clicks, not the whole screen

	TSharedPtr<SBorder> PanelBox;
	ChildSlot
	.HAlign(HAlign_Left)
	.VAlign(VAlign_Top)
	.Padding(6.f, 60.f, 0.f, 0.f)
	[
		SAssignNew(PanelBox, SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FSlateColor(SuiHud::PanelBg))
		.Padding(FMargin(8.f, 6.f))
		.Visibility(this, &SSuiSandboxPanel::PanelVisibility)
		[
			SNew(SBox).WidthOverride(380.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 2.f)
				[ SNew(STextBlock).Font(SuiHud::BoldFont(16)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).Text(this, &SSuiSandboxPanel::TitleText) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 4.f)
				[ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).AutoWrapText(true).Text(this, &SSuiSandboxPanel::HintText) ]
				+ SVerticalBox::Slot().AutoHeight()
				[ SAssignNew(ButtonList, SVerticalBox) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(SButton).HAlign(HAlign_Center).Visibility(this, &SSuiSandboxPanel::EngageVisibility)
						.OnClicked(FOnClicked::CreateSP(this, &SSuiSandboxPanel::OnEngage))
						[ SNew(STextBlock).Font(SuiHud::Font(13)).Text(FText::FromString(TEXT("Engage  [Space]"))) ]
					]
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SButton).HAlign(HAlign_Center).OnClicked(FOnClicked::CreateSP(this, &SSuiSandboxPanel::OnReset))
						[ SNew(STextBlock).Font(SuiHud::Font(13)).Text(FText::FromString(TEXT("Reset  [R]"))) ]
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
				[ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Text)).AutoWrapText(true).Text(this, &SSuiSandboxPanel::StatsText) ]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
				[ SNew(STextBlock).Font(SuiHud::BoldFont(13)).ColorAndOpacity(FSlateColor(SuiHud::Good)).Text(this, &SSuiSandboxPanel::ExtraText) ]
			]
		]
	];
	Box = PanelBox;
}

void SSuiSandboxPanel::Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, CurrentTime, DeltaTime);
	const ISuiSandboxHud* S = Sandbox();
	const FString Title = S ? S->GetSandboxTitle() : FString();
	const int32 Count = S ? S->GetSandboxScenarioNames().Num() : 0;
	if (Title != BuiltForTitle || Count != BuiltCount) RebuildButtons();
}

void SSuiSandboxPanel::RebuildButtons()
{
	if (!ButtonList) return;
	ButtonList->ClearChildren();
	const ISuiSandboxHud* S = Sandbox();
	BuiltForTitle = S ? S->GetSandboxTitle() : FString();
	BuiltCount = S ? S->GetSandboxScenarioNames().Num() : 0;
	if (!S) return;
	const TArray<FString>& Names = S->GetSandboxScenarioNames();
	for (int32 i = 0; i < Names.Num(); ++i)
	{
		const int32 OneBased = i + 1;
		const FString Label = Names[i];
		ButtonList->AddSlot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SButton).HAlign(HAlign_Left).OnClicked(FOnClicked::CreateSP(this, &SSuiSandboxPanel::OnScenario, OneBased))
			[
				SNew(STextBlock).Font(SuiHud::Font(13))
				.ColorAndOpacity(TAttribute<FSlateColor>::CreateSP(this, &SSuiSandboxPanel::ScenarioColor, OneBased))
				.Text_Lambda([OneBased, Label, this]()
				{
					const ISuiSandboxHud* Sb = Sandbox();
					const bool bCurrent = Sb && Sb->GetSandboxScenario() == OneBased;
					return FText::FromString((bCurrent ? TEXT("> ") : TEXT("   ")) + Label);
				})
			]
		];
	}
}

ISuiSandboxHud* SSuiSandboxPanel::Sandbox() const { return Hud.IsValid() ? Hud->GetSandboxHud() : nullptr; }

bool SSuiSandboxPanel::IsCursorOver() const
{
	const ISuiSandboxHud* S = Sandbox();
	return S && S->IsSandboxActive() && Box.IsValid() && FSlateApplication::IsInitialized()
		&& Box->GetTickSpaceGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

EVisibility SSuiSandboxPanel::PanelVisibility() const
{
	const ISuiSandboxHud* S = Sandbox();
	return S && S->IsSandboxActive() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility SSuiSandboxPanel::EngageVisibility() const
{
	const ISuiSandboxHud* S = Sandbox();
	return S && S->SandboxUsesEngage() ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SSuiSandboxPanel::TitleText() const { const ISuiSandboxHud* S = Sandbox(); return S ? FText::FromString(S->GetSandboxTitle()) : FText::GetEmpty(); }
FText SSuiSandboxPanel::HintText() const { const ISuiSandboxHud* S = Sandbox(); return S ? FText::FromString(S->GetSandboxHint()) : FText::GetEmpty(); }
FText SSuiSandboxPanel::StatsText() const { const ISuiSandboxHud* S = Sandbox(); return S ? FText::FromString(S->GetSandboxStatsLine()) : FText::GetEmpty(); }
FText SSuiSandboxPanel::ExtraText() const { const ISuiSandboxHud* S = Sandbox(); return S ? FText::FromString(S->GetSandboxExtraLine()) : FText::GetEmpty(); }

FSlateColor SSuiSandboxPanel::ScenarioColor(int32 OneBased) const
{
	const ISuiSandboxHud* S = Sandbox();
	return S && S->GetSandboxScenario() == OneBased ? FSlateColor(SuiHud::Good) : FSlateColor(SuiHud::Text);
}

FReply SSuiSandboxPanel::OnScenario(int32 OneBased) { if (ISuiSandboxHud* S = Sandbox()) S->SandboxLoadScenario(OneBased); return FReply::Handled(); }
FReply SSuiSandboxPanel::OnEngage() { if (ISuiSandboxHud* S = Sandbox()) S->SandboxEngage(); return FReply::Handled(); }
FReply SSuiSandboxPanel::OnReset() { if (ISuiSandboxHud* S = Sandbox()) S->SandboxReset(); return FReply::Handled(); }
