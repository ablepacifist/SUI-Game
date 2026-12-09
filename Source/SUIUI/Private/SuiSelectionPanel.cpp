#include "SuiSelectionPanel.h"
#include "SuiHudWidgets.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/SlateApplication.h"

#include "SimHardpoint.h"
#include "SimSquadron.h"
#include "SimTypes.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SuiDefinitions.h"
#include "SuiPlayerController.h"
#include "SuiPointerGate.h"
#include "SuiRtsCameraRig.h"
#include "UnitAbilities.h"

namespace
{
	TSharedRef<SButton> TextButton(const FText& Label, FOnClicked OnClicked, const TAttribute<FSlateColor>& Color = FSlateColor(SuiHud::Text))
	{
		return SNew(SButton).OnClicked(OnClicked).HAlign(HAlign_Center).VAlign(VAlign_Center)
			[ SNew(STextBlock).Font(SuiHud::Font(13)).ColorAndOpacity(Color).Text(Label) ];
	}
}

void SSuiSelectionPanel::Construct(const FArguments& InArgs)
{
	PC = InArgs._PlayerController;
	SetVisibility(EVisibility::SelfHitTestInvisible);

	ChildSlot
	.HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0.f, 0.f, 0.f, 8.f)
	[
		SAssignNew(PanelBox, SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FSlateColor(SuiHud::PanelBg))
		.Padding(FMargin(10.f, 6.f))
		.Visibility(this, &SSuiSelectionPanel::PanelVisibility)
		[
			SNew(SBox).WidthOverride(680.f)
			[
				SNew(SVerticalBox)
				// Title + type cards
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
					[ SNew(STextBlock).Font(SuiHud::BoldFont(16)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).Text(this, &SSuiSelectionPanel::TitleText) ]
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center) [ SAssignNew(TypeCards, SHorizontalBox) ]
				]
				// Hull / shields / status + hardpoints
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()
					[
						SNew(SBox).WidthOverride(240.f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(TEXT("Hull"))) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
							[ SNew(SBox).HeightOverride(8.f)
								[ SNew(SProgressBar).Style(&SuiHud::BarStyle()).Percent(this, &SSuiSelectionPanel::HullPercent)
									.FillColorAndOpacity_Lambda([this]{ TOptional<float> P = HullPercent(); return FSlateColor(SuiHud::HullColor(P.Get(0.f))); }) ] ]
							+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(TEXT("Shields"))) ]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f)
							[ SNew(SBox).HeightOverride(8.f)
								[ SNew(SProgressBar).Style(&SuiHud::BarStyle()).Percent(this, &SSuiSelectionPanel::ShieldPercent).FillColorAndOpacity(FSlateColor(SuiHud::Shield)) ] ]
							+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f) [ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(this, &SSuiSelectionPanel::StatusText) ]
							+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Text)).Visibility(this, &SSuiSelectionPanel::HangarVisibility).Text(this, &SSuiSelectionPanel::HangarText) ]
						]
					]
					+ SHorizontalBox::Slot().FillWidth(1.f).Padding(10.f, 0.f, 0.f, 0.f) [ SAssignNew(Hardpoints, SWrapBox).UseAllottedSize(true) ]
				]
				// Commands
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
				[
					SNew(SHorizontalBox).Visibility(this, &SSuiSelectionPanel::RtsControlsVisibility)
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f) [ TextButton(FText::FromString(TEXT("Stop [X]")), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnStop)) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f) [ TextButton(FText::FromString(TEXT("Fire at will [H]")), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnStance, 0), TAttribute<FSlateColor>::CreateSP(this, &SSuiSelectionPanel::StanceColor, 0)) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f) [ TextButton(FText::FromString(TEXT("Return fire")), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnStance, 1), TAttribute<FSlateColor>::CreateSP(this, &SSuiSelectionPanel::StanceColor, 1)) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f) [ TextButton(FText::FromString(TEXT("Hold fire")), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnStance, 2), TAttribute<FSlateColor>::CreateSP(this, &SSuiSelectionPanel::StanceColor, 2)) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f) [ SNew(SBox).Visibility(this, &SSuiSelectionPanel::FlyVisibility) [ TextButton(FText::FromString(TEXT("Fly [P]")), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnFly)) ] ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f) [ TextButton(FText::FromString(TEXT("Focus [F]")), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnFocus)) ]
					+ SHorizontalBox::Slot().AutoWidth().Padding(2.f, 0.f) [ SNew(SBox).Visibility(this, &SSuiSelectionPanel::HangarVisibility) [ TextButton(FText::FromString(TEXT("Launch [L]")), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnLaunch)) ] ]
				]
				// Abilities + targeting hint
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f)
				[
					SNew(SHorizontalBox).Visibility(this, &SSuiSelectionPanel::RtsControlsVisibility)
					+ SHorizontalBox::Slot().AutoWidth() [ SAssignNew(Abilities, SHorizontalBox) ]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f) [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Warn)).Text(this, &SSuiSelectionPanel::AbilityHintText) ]
					+ SHorizontalBox::Slot().AutoWidth() [ SNew(SBox).Visibility(this, &SSuiSelectionPanel::CancelVisibility) [ TextButton(FText::FromString(TEXT("Cancel [Esc]")), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnCancelAbility)) ] ]
				]
				// Control groups
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f) [ SAssignNew(GroupRow, SHorizontalBox).Visibility(this, &SSuiSelectionPanel::RtsControlsVisibility) ]
			]
		]
	];
}

void SSuiSelectionPanel::Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, CurrentTime, DeltaTime);
	if (!ShouldShow()) return;
	FSimUnit* Unit = DisplayUnit();
	const FString Sig = Signature();
	if (Unit && Sig != BuiltSignature) { BuiltSignature = Sig; Rebuild(Unit); }
	RebuildGroups();
}

bool SSuiSelectionPanel::IsCursorOver() const
{
	return ShouldShow() && PanelBox.IsValid() && FSlateApplication::IsInitialized()
		&& PanelBox->GetTickSpaceGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

// --- Data ---

ASuiPlayerController* SSuiSelectionPanel::Controller() const { return PC.Get(); }

TArray<FSimUnit*> SSuiSelectionPanel::Selected() const
{
	ASuiPlayerController* PlayerController = Controller();
	return PlayerController && PlayerController->GetSelection() ? PlayerController->GetSelection()->GetUnits() : TArray<FSimUnit*>();
}

FSimUnit* SSuiSelectionPanel::First() const
{
	const TArray<FSimUnit*> Units = Selected();
	return Units.Num() > 0 ? Units[0] : nullptr;
}

FSimUnit* SSuiSelectionPanel::AboardShip() const
{
	ASuiPlayerController* PlayerController = Controller();
	if (!PlayerController || !PlayerController->IsAboard()) return nullptr;
	const FSimWorld* World = PlayerController->GetSimWorld();
	return World ? World->FindUnit(PlayerController->GetAboardShipId()) : nullptr;
}

FSimUnit* SSuiSelectionPanel::DisplayUnit() const
{
	// Aboard a ship the panel shows that ship, not the last selection.
	if (FSimUnit* Aboard = AboardShip()) return Aboard;
	return First();
}

bool SSuiSelectionPanel::ShouldShow() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return PlayerController && !PlayerController->IsFlying() && !FSuiPointerGate::bMenuOpen && DisplayUnit() != nullptr;
}

EVisibility SSuiSelectionPanel::PanelVisibility() const { return ShouldShow() ? EVisibility::Visible : EVisibility::Collapsed; }

FText SSuiSelectionPanel::TitleText() const
{
	if (const FSimUnit* Aboard = AboardShip())
	{
		const FShipDefinition* Definition = Aboard->Definition;
		return FText::FromString(FString::Printf(TEXT("Aboard: %s"), Definition ? *Definition->GetDisplayName() : TEXT("ship")));
	}
	const TArray<FSimUnit*> Units = Selected();
	if (Units.Num() == 0) return FText::GetEmpty();
	const FShipDefinition* Definition = Units[0]->Definition;
	if (Units.Num() == 1) return FText::FromString(Definition ? Definition->GetDisplayName() : TEXT("Ship"));
	// All one type, for example a squadron: name it rather than "5 selected".
	bool bUniform = Definition != nullptr;
	for (const FSimUnit* Unit : Units) if (Unit->Definition != Definition) { bUniform = false; break; }
	if (bUniform) return FText::FromString(FString::Printf(TEXT("%s x%d"), *Definition->GetDisplayName(), Units.Num()));
	return FText::FromString(FString::Printf(TEXT("%d selected"), Units.Num()));
}

TOptional<float> SSuiSelectionPanel::HullPercent() const
{
	const FSimUnit* Unit = DisplayUnit();
	return Unit && Unit->GetMaxHull() > 0.f ? FMath::Clamp(Unit->CurrentHull / Unit->GetMaxHull(), 0.f, 1.f) : 0.f;
}

TOptional<float> SSuiSelectionPanel::ShieldPercent() const
{
	const FSimUnit* Unit = DisplayUnit();
	return Unit && Unit->GetMaxShields() > 0.f ? FMath::Clamp(Unit->CurrentShields / Unit->GetMaxShields(), 0.f, 1.f) : 0.f;
}

FText SSuiSelectionPanel::StatusText() const
{
	const FSimUnit* Unit = DisplayUnit();
	if (!Unit) return FText::GetEmpty();
	FString S = FString::Printf(TEXT("%.0f / %.0f hull   %.0f shields"), Unit->CurrentHull, Unit->GetMaxHull(), Unit->CurrentShields);
	if (Unit->GetShieldRegenCooldown() > 0.f && Unit->CurrentShields < Unit->GetMaxShields()) S += FString::Printf(TEXT("   recharge %.1fs"), Unit->GetShieldRegenCooldown());
	if (Unit->ArrivalPhase != EArrivalPhase::None) S += TEXT("   arriving");
	return FText::FromString(S);
}

FText SSuiSelectionPanel::HangarText() const
{
	for (const FSimUnit* Unit : Selected())
	{
		if (!Unit->Hangar) continue;
		const int32 Reserves = Unit->Hangar->GetReserves();
		return FText::FromString(FString::Printf(TEXT("Hangar %d/%d out, %s in reserve, %s"),
			Unit->Hangar->GetActiveSquadrons().Num(), Unit->Hangar->MaxActive,
			Reserves < 0 ? TEXT("unlimited") : *FString::FromInt(Reserves), Unit->Hangar->bAutoLaunch ? TEXT("launching") : TEXT("holding")));
	}
	return FText::GetEmpty();
}

EVisibility SSuiSelectionPanel::HangarVisibility() const
{
	if (AboardShip()) return EVisibility::Collapsed; // on foot the launch line doesn't apply
	for (const FSimUnit* Unit : Selected()) if (Unit->Hangar) return EVisibility::Visible;
	return EVisibility::Collapsed;
}

EVisibility SSuiSelectionPanel::FlyVisibility() const
{
	if (AboardShip()) return EVisibility::Collapsed;
	for (const FSimUnit* Unit : Selected()) if (Unit->CanBePossessed()) return EVisibility::Visible;
	return EVisibility::Collapsed;
}

EVisibility SSuiSelectionPanel::RtsControlsVisibility() const
{
	// The command rows act on the selection, so hide them on foot.
	return AboardShip() ? EVisibility::Collapsed : EVisibility::Visible;
}

FSlateColor SSuiSelectionPanel::StanceColor(int32 Stance) const
{
	const FSimUnit* Unit = First();
	return Unit && static_cast<int32>(Unit->FireStance) == Stance ? FSlateColor(SuiHud::Good) : FSlateColor(SuiHud::Text);
}

FText SSuiSelectionPanel::AbilityHintText() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return PlayerController && PlayerController->GetOrders() && !PlayerController->GetOrders()->GetPendingAbility().IsNone() ? FText::FromString(TEXT("Right-click an enemy ship to use the ability.")) : FText::GetEmpty();
}

EVisibility SSuiSelectionPanel::CancelVisibility() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return PlayerController && PlayerController->GetOrders() && !PlayerController->GetOrders()->GetPendingAbility().IsNone() ? EVisibility::Visible : EVisibility::Collapsed;
}

FString SSuiSelectionPanel::Signature() const
{
	const FSimUnit* Unit = DisplayUnit();
	if (!Unit) return FString();
	// Include whether we're aboard so the panel rebuilds on boarding or leaving.
	FString S = FString::Printf(TEXT("%c%d:%d:%d|"), AboardShip() ? TEXT('A') : TEXT('S'), Unit->Id.Value, Unit->Abilities.GetStates().Num(), Unit->Hardpoints.Num());
	for (const FSimUnit* Other : Selected()) S += FString::Printf(TEXT("%d,"), Other->Id.Value);
	return S;
}

// --- Rebuild ---

void SSuiSelectionPanel::Rebuild(FSimUnit* Unit)
{
	// Type cards when several types are selected, never aboard.
	TypeCards->ClearChildren();
	TMap<const FShipDefinition*, int32> Types;
	if (!AboardShip()) for (const FSimUnit* Other : Selected()) if (Other->Definition) Types.FindOrAdd(Other->Definition)++;
	if (Types.Num() > 1)
	{
		for (const TPair<const FShipDefinition*, int32>& Pair : Types)
		{
			const FShipDefinition* Definition = Pair.Key;
			TypeCards->AddSlot().AutoWidth().Padding(2.f, 0.f)
			[ TextButton(FText::FromString(FString::Printf(TEXT("%s x%d"), *Definition->GetDisplayName(), Pair.Value)), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnKeepType, Definition)) ];
		}
	}

	// Hardpoint bars of the first unit.
	Hardpoints->ClearChildren();
	for (int32 i = 0; i < Unit->Hardpoints.Num() && i < 14; ++i)
	{
		Hardpoints->AddSlot().Padding(3.f, 1.f)
		[
			SNew(SBox).WidthOverride(120.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::Font(10)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(Unit->Hardpoints[i].SlotId.ToString())) ]
				+ SVerticalBox::Slot().AutoHeight()
				[ SNew(SBox).HeightOverride(6.f)
					[ SNew(SProgressBar).Style(&SuiHud::BarStyle())
						.Percent_Lambda([this, i]{ const FSimUnit* Other = DisplayUnit(); return Other && Other->Hardpoints.IsValidIndex(i) && Other->Hardpoints[i].MaxHealth > 0.f ? FMath::Clamp(Other->Hardpoints[i].CurrentHealth / Other->Hardpoints[i].MaxHealth, 0.f, 1.f) : 0.f; })
						.FillColorAndOpacity_Lambda([this, i]{ const FSimUnit* Other = DisplayUnit(); const bool bDown = Other && Other->Hardpoints.IsValidIndex(i) && Other->Hardpoints[i].bIsDestroyed; return FSlateColor(bDown ? SuiHud::Bad : SuiHud::Good); }) ] ]
			]
		];
	}

	// Ability buttons of the first unit.
	Abilities->ClearChildren();
	static const TCHAR* Keys[3] = { TEXT("Z"), TEXT("C"), TEXT("V") };
	const TArray<FSimAbilityState>& States = Unit->Abilities.GetStates();
	for (int32 i = 0; i < States.Num(); ++i)
	{
		const int32 Slot = i;
		Abilities->AddSlot().AutoWidth().Padding(2.f, 0.f)
		[
			SNew(SButton).OnClicked(FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnAbility, Slot))
			.IsEnabled_Lambda([this, Slot]{ const FSimUnit* Other = DisplayUnit(); const TArray<FSimAbilityState>* St = Other ? &Other->Abilities.GetStates() : nullptr; return St && St->IsValidIndex(Slot) && (*St)[Slot].IsReady() && !(*St)[Slot].IsActive(); })
			[
				SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Text))
				.Text_Lambda([this, Slot]
				{
					const FSimUnit* Other = DisplayUnit();
					const TArray<FSimAbilityState>* St = Other ? &Other->Abilities.GetStates() : nullptr;
					if (!St || !St->IsValidIndex(Slot) || !(*St)[Slot].Definition) return FText::GetEmpty();
					const FSimAbilityState& A = (*St)[Slot];
					FString T = A.Definition->GetDisplayName();
					if (Slot < 3) T += FString::Printf(TEXT(" [%s]"), Keys[Slot]);
					if (A.IsActive()) T += FString::Printf(TEXT("  active %.0fs"), A.ActiveRemaining);
					else if (!A.IsReady()) T += FString::Printf(TEXT("  %.0fs"), A.CooldownRemaining);
					return FText::FromString(T);
				})
			]
		];
	}
}

void SSuiSelectionPanel::RebuildGroups()
{
	ASuiPlayerController* PlayerController = Controller();
	FSuiSelection* Sel = PlayerController ? PlayerController->GetSelection() : nullptr;
	if (!Sel || !GroupRow) return;
	int32 Sig = 0;
	for (int32 g = 1; g <= 9; ++g) Sig = Sig * 31 + Sel->ControlGroupSize(g);
	Sig = Sig * 31 + Sel->Num();
	if (Sig == BuiltGroupSignature) return;
	BuiltGroupSignature = Sig;

	GroupRow->ClearChildren();
	GroupRow->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f) [ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(TEXT("Groups"))) ];
	int32 FirstFree = -1;
	for (int32 g = 1; g <= 9; ++g)
	{
		const int32 Size = Sel->ControlGroupSize(g);
		if (Size == 0) { if (FirstFree < 0) FirstFree = g; continue; }
		GroupRow->AddSlot().AutoWidth().Padding(2.f, 0.f) [ TextButton(FText::FromString(FString::Printf(TEXT("%d (%d)"), g, Size)), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnRecallGroup, g)) ];
	}
	if (FirstFree > 0 && Sel->Num() > 0)
	{
		GroupRow->AddSlot().AutoWidth().Padding(6.f, 0.f, 0.f, 0.f) [ TextButton(FText::FromString(FString::Printf(TEXT("+ Group %d"), FirstFree)), FOnClicked::CreateSP(this, &SSuiSelectionPanel::OnSaveGroup, FirstFree)) ];
	}
}

// --- Actions ---

FReply SSuiSelectionPanel::OnStop()
{
	if (ASuiPlayerController* PlayerController = Controller()) { PlayerController->GetOrders()->IssueStop(PlayerController->CommandableSelection()); }
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnStance(int32 Stance)
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->GetOrders()->IssueFireStance(PlayerController->CommandableSelection(), static_cast<EFireStance>(Stance));
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnFly()
{
	if (ASuiPlayerController* PlayerController = Controller())
	{
		for (FSimUnit* Unit : PlayerController->CommandableSelection()) if (Unit->CanBePossessed() && PlayerController->PossessUnit(Unit)) break;
	}
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnFocus()
{
	if (ASuiPlayerController* PlayerController = Controller(); PlayerController && PlayerController->GetRig() && PlayerController->GetSelection()->Num() > 0) PlayerController->GetRig()->FocusOn(PlayerController->GetSelection()->GetCenter());
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnLaunch()
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->GetOrders()->ToggleLaunching(PlayerController->CommandableSelection());
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnAbility(int32 Slot)
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->GetOrders()->BeginAbility(PlayerController->CommandableSelection(), Slot);
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnCancelAbility()
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->GetOrders()->CancelAbilityTargeting();
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnKeepType(const FShipDefinition* Definition)
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->GetSelection()->KeepOnlyType(Definition);
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnRecallGroup(int32 Group)
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->GetSelection()->SelectControlGroup(Group);
	return FReply::Handled();
}

FReply SSuiSelectionPanel::OnSaveGroup(int32 Group)
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->GetSelection()->AssignControlGroup(Group);
	return FReply::Handled();
}
