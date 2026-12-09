#include "SuiFlightPanel.h"
#include "SuiHudWidgets.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Styling/CoreStyle.h"
#include "Framework/Application/SlateApplication.h"

#include "BattleSystems.h"
#include "SimCommands.h"
#include "SimHardpoint.h"
#include "SimSquadron.h"
#include "SimTurret.h"
#include "SimTypes.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SuiDefinitions.h"
#include "SuiPilot.h"
#include "SuiPlayerController.h"
#include "SuiPointerGate.h"
#include "UnitAbilities.h"

namespace
{
	const FLinearColor Clear(0.f, 0.f, 0.f, 0.f);
	static const TCHAR* AbilityKeys[3] = { TEXT("Z"), TEXT("C"), TEXT("V") };

	// A pip in the capital ship's weapons panel: a dot coloured by what the turret is doing, or a hollow blue ring for
	// point defence.
	struct FPipLook { FLinearColor Fill; FLinearColor Ring; };
	FPipLook PipLook(EManualTurretState State)
	{
		switch (State)
		{
		case EManualTurretState::Ready:      return { FLinearColor(0.3f, 0.95f, 0.4f), Clear };
		case EManualTurretState::Reloading:  return { FLinearColor(1.f, 0.85f, 0.25f), Clear };
		case EManualTurretState::Slewing:    return { FLinearColor(0.35f, 0.75f, 1.f), Clear };
		case EManualTurretState::OutOfRange: return { FLinearColor(1.f, 0.55f, 0.2f), Clear };
		case EManualTurretState::Blocked:    return { FLinearColor(1.f, 0.3f, 0.3f), Clear };
		case EManualTurretState::Automatic:  return { Clear, FLinearColor(0.35f, 0.75f, 1.f) };
		default:                             return { FLinearColor(0.4f, 0.42f, 0.48f), Clear }; // out of arc, idle, destroyed
		}
	}

	TSharedRef<SButton> TextButton(const FText& Label, const TCHAR* Key, FOnClicked OnClicked, const TAttribute<FSlateColor>& Color = FSlateColor(SuiHud::Text), const TAttribute<bool>& Enabled = true)
	{
		const FText Full = (Key && *Key) ? FText::FromString(FString::Printf(TEXT("%s  [%s]"), *Label.ToString(), Key)) : Label;
		return SNew(SButton).OnClicked(OnClicked).HAlign(HAlign_Left).VAlign(VAlign_Center).IsEnabled(Enabled)
			[ SNew(STextBlock).Font(SuiHud::Font(13)).ColorAndOpacity(Color).Text(Full) ];
	}
}

void SSuiFlightPanel::Construct(const FArguments& InArgs)
{
	PC = InArgs._PlayerController;
	SetVisibility(EVisibility::SelfHitTestInvisible); // only the side box's buttons take clicks

	ChildSlot
	[
		SNew(SOverlay)
		// Status box: bottom-left.
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(8.f, 0.f, 0.f, 34.f)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FSlateColor(SuiHud::PanelBg))
			.Padding(FMargin(8.f, 6.f))
			.Visibility(this, &SSuiFlightPanel::PanelVisibility)
			[
				SNew(SBox).WidthOverride(300.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::BoldFont(15)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).Text(this, &SSuiFlightPanel::ShipLine) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f, 0.f, 2.f)
					[ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Bad)).AutoWrapText(true)
						.Visibility(this, &SSuiFlightPanel::FlagshipVisibility)
						.Text(FText::FromString(TEXT("FLAGSHIP: if it is destroyed, you lose the battle."))) ]
					+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(TEXT("Throttle (W/S)"))) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f) [ SNew(SBox).HeightOverride(8.f) [ SNew(SProgressBar).Style(&SuiHud::BarStyle()).Percent(this, &SSuiFlightPanel::ThrottlePercent).FillColorAndOpacity(FSlateColor(SuiHud::Good)) ] ]
					+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(TEXT("Shields"))) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f) [ SNew(SBox).HeightOverride(8.f) [ SNew(SProgressBar).Style(&SuiHud::BarStyle()).Percent(this, &SSuiFlightPanel::ShieldPercent).FillColorAndOpacity(FSlateColor(SuiHud::Shield)) ] ]
					+ SVerticalBox::Slot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(TEXT("Hull"))) ]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 1.f) [ SNew(SBox).HeightOverride(8.f) [ SNew(SProgressBar).Style(&SuiHud::BarStyle()).Percent(this, &SSuiFlightPanel::HullPercent)
						.FillColorAndOpacity_Lambda([this]{ return FSlateColor(SuiHud::HullColor(HullPercent().Get(0.f))); }) ] ]
				]
			]
		]
		// Side box: right, squadron panel or weapons panel.
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
		[
			SAssignNew(SideBox, SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FSlateColor(SuiHud::PanelBg))
			.Padding(FMargin(8.f, 6.f))
			.Visibility(this, &SSuiFlightPanel::PanelVisibility)
			[
				SNew(SBox).WidthOverride(300.f) [ SAssignNew(SidePanel, SVerticalBox) ]
			]
		]
	];
}

void SSuiFlightPanel::Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, CurrentTime, DeltaTime);
	if (!ShouldShow()) return;
	const FString Sig = Signature();
	if (Sig != BuiltSignature) { BuiltSignature = Sig; RebuildSide(); }
}

bool SSuiFlightPanel::IsCursorOver() const
{
	return ShouldShow() && SideBox.IsValid() && FSlateApplication::IsInitialized()
		&& SideBox->GetTickSpaceGeometry().IsUnderLocation(FSlateApplication::Get().GetCursorPos());
}

// --- Data ---

ASuiPlayerController* SSuiFlightPanel::Controller() const { return PC.Get(); }
FSuiPilot* SSuiFlightPanel::Pilot() const { ASuiPlayerController* C = Controller(); return C ? C->GetPilot() : nullptr; }
FSimUnit* SSuiFlightPanel::Ship() const { FSuiPilot* P = Pilot(); return P ? P->GetPossessed() : nullptr; }
bool SSuiFlightPanel::IsCapital() const { FSuiPilot* P = Pilot(); return P && P->GetScheme() == ESuiPilotScheme::Capital; }

bool SSuiFlightPanel::ShouldShow() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return PlayerController && PlayerController->IsFlying() && !FSuiPointerGate::bMenuOpen && Ship() != nullptr;
}

EVisibility SSuiFlightPanel::PanelVisibility() const { return ShouldShow() ? EVisibility::Visible : EVisibility::Collapsed; }

EVisibility SSuiFlightPanel::FlagshipVisibility() const
{
	const FSimUnit* Unit = Ship();
	const FSimWorld* W = Controller() ? Controller()->GetSimWorld() : nullptr;
	return Unit && W && W->Match.FlagshipOf(Unit->FactionId) == Unit ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SSuiFlightPanel::ShipLine() const
{
	const FSimUnit* Unit = Ship();
	if (!Unit || !Unit->Definition) return FText::GetEmpty();
	return FText::FromString(FString::Printf(TEXT("%s   %.0f m/s"), *Unit->Definition->GetDisplayName(), Unit->Motor.GetCurrentSpeed()));
}

TOptional<float> SSuiFlightPanel::ThrottlePercent() const { const FSuiPilot* P = Pilot(); return P ? FMath::Clamp(P->GetThrottle(), 0.f, 1.f) : 0.f; }
TOptional<float> SSuiFlightPanel::ShieldPercent() const { const FSimUnit* S = Ship(); return S && S->GetMaxShields() > 0.f ? FMath::Clamp(S->CurrentShields / S->GetMaxShields(), 0.f, 1.f) : 0.f; }
TOptional<float> SSuiFlightPanel::HullPercent() const { const FSimUnit* S = Ship(); return S && S->GetMaxHull() > 0.f ? FMath::Clamp(S->CurrentHull / S->GetMaxHull(), 0.f, 1.f) : 0.f; }

FText SSuiFlightPanel::SquadronLine() const
{
	const FSimUnit* Unit = Ship();
	return Unit && Unit->Squadron ? FText::FromString(FString::Printf(TEXT("%s (%d)"), *Unit->Squadron->Definition.GetDisplayName(), Unit->Squadron->AliveCount())) : FText::FromString(TEXT("Flying solo"));
}

FText SSuiFlightPanel::TargetLine() const
{
	const FSuiPilot* P = Pilot();
	const FSimUnit* Lock = P ? P->GetLockedTarget() : nullptr;
	return Lock && Lock->Definition ? FText::FromString(FString::Printf(TEXT("Locked: %s"), *Lock->Definition->GetDisplayName())) : FText::FromString(TEXT("No target locked (T)"));
}

EManualTurretState SSuiFlightPanel::StateOf(int32 TurretIndex) const
{
	const FSimUnit* Unit = Ship();
	if (!Unit || !Unit->Turrets.IsValidIndex(TurretIndex) || !Unit->Turrets[TurretIndex]) return EManualTurretState::Idle;
	const FSimTurret& Turret = *Unit->Turrets[TurretIndex];
	return Turret.Hardpoint.bIsDestroyed ? EManualTurretState::Idle : Turret.GetManualState();
}

FText SSuiFlightPanel::TurretLine() const
{
	const FSimUnit* Unit = Ship();
	if (!Unit) return FText::GetEmpty();
	int32 Aimable = 0, Bearing = 0, PointDefence = 0;
	for (int32 i = 0; i < Unit->Turrets.Num(); ++i)
	{
		const EManualTurretState St = StateOf(i);
		if (St == EManualTurretState::Automatic) { ++PointDefence; continue; }
		++Aimable;
		if (St == EManualTurretState::Ready || St == EManualTurretState::Reloading) ++Bearing;
	}
	FString Line = FString::Printf(TEXT("Turrets %d/%d can fire at the crosshair"), Bearing, Aimable);
	if (PointDefence > 0) Line += FString::Printf(TEXT("  ·  %d point defence (automatic)"), PointDefence);
	return FText::FromString(Line);
}

FSlateColor SSuiFlightPanel::StanceColor(int32 Stance) const
{
	const FSuiPilot* P = Pilot();
	return P && static_cast<int32>(P->GetWingmanStance()) == Stance ? FSlateColor(SuiHud::Good) : FSlateColor(SuiHud::Text);
}

FSlateColor SSuiFlightPanel::OutlineColor() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return PlayerController && PlayerController->AreOutlinesEnabled() ? FSlateColor(SuiHud::Good) : FSlateColor(SuiHud::Text);
}

FSlateColor SSuiFlightPanel::AltHintColor() const
{
	const ASuiPlayerController* PlayerController = Controller();
	return PlayerController && PlayerController->IsCursorFree() ? FSlateColor(SuiHud::Good) : FSlateColor(SuiHud::Dim);
}

FString SSuiFlightPanel::Signature() const
{
	const FSimUnit* Unit = Ship();
	if (!Unit) return FString();
	return FString::Printf(TEXT("%d:%d:%d:%d"), IsCapital() ? 1 : 0, Unit->Id.Value, Unit->Turrets.Num(), Unit->Abilities.GetStates().Num());
}

// --- Rebuild ---

TSharedRef<SWidget> SSuiFlightPanel::MakePip(int32 TurretIndex)
{
	return SNew(SBox).WidthOverride(12.f).HeightOverride(12.f)
	[
		SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).Padding(FMargin(1.5f))
		.BorderBackgroundColor_Lambda([this, TurretIndex]{ return FSlateColor(PipLook(StateOf(TurretIndex)).Ring); })
		[
			SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([this, TurretIndex]{ return FSlateColor(PipLook(StateOf(TurretIndex)).Fill); })
		]
	];
}

void SSuiFlightPanel::RebuildSide()
{
	if (!SidePanel) return;
	SidePanel->ClearChildren();
	Pips.Reset();
	const FSimUnit* Unit = Ship();
	if (!Unit) return;

	auto AddButton = [this](const FText& Label, const TCHAR* Key, FReply(SSuiFlightPanel::*Fn)(), const TAttribute<FSlateColor>& Color = FSlateColor(SuiHud::Text))
	{
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 1.f) [ TextButton(Label, Key, FOnClicked::CreateSP(this, Fn), Color) ];
	};

	if (!IsCapital())
	{
		// Squadron panel.
		SidePanel->AddSlot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::BoldFont(15)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).AutoWrapText(true).Text(this, &SSuiFlightPanel::SquadronLine) ];
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 2.f, 0.f, 1.f) [ SNew(STextBlock).Font(SuiHud::Font(11)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(FText::FromString(TEXT("Wingmen"))) ];
		const bool bHasSquadron = Unit->Squadron != nullptr;
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 1.f) [ TextButton(FText::FromString(TEXT("Follow me")), TEXT("1"), FOnClicked::CreateSP(this, &SSuiFlightPanel::OnStance, 0), TAttribute<FSlateColor>::CreateSP(this, &SSuiFlightPanel::StanceColor, 0), bHasSquadron) ];
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 1.f) [ TextButton(FText::FromString(TEXT("Attack my target")), TEXT("2"), FOnClicked::CreateSP(this, &SSuiFlightPanel::OnStance, 1), TAttribute<FSlateColor>::CreateSP(this, &SSuiFlightPanel::StanceColor, 1), bHasSquadron) ];
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 1.f) [ TextButton(FText::FromString(TEXT("Engage at will")), TEXT("3"), FOnClicked::CreateSP(this, &SSuiFlightPanel::OnStance, 2), TAttribute<FSlateColor>::CreateSP(this, &SSuiFlightPanel::StanceColor, 2), bHasSquadron) ];
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 2.f) [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(this, &SSuiFlightPanel::TargetLine) ];
		AddButton(FText::FromString(TEXT("Lock target (again: next)")), TEXT("T"), &SSuiFlightPanel::OnLock);
		AddButton(FText::FromString(TEXT("Stop flying")), TEXT("P"), &SSuiFlightPanel::OnRelease);
		AddButton(FText::FromString(TEXT("Friend/foe outlines")), TEXT("O"), &SSuiFlightPanel::OnOutlines, TAttribute<FSlateColor>::CreateSP(this, &SSuiFlightPanel::OutlineColor));
	}
	else
	{
		// Weapons panel.
		SidePanel->AddSlot().AutoHeight() [ SNew(STextBlock).Font(SuiHud::BoldFont(15)).ColorAndOpacity(FSlateColor(SuiHud::Accent)).Text(FText::FromString(TEXT("Weapons"))) ];
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 2.f, 0.f, 2.f) [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).AutoWrapText(true).Text(this, &SSuiFlightPanel::TurretLine) ];
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 2.f) [ SAssignNew(Pips, SWrapBox).UseAllottedSize(true) ];
		for (int32 i = 0; i < Unit->Turrets.Num(); ++i) Pips->AddSlot().Padding(2.f, 2.f) [ MakePip(i) ];
		SidePanel->AddSlot().AutoHeight().Padding(0.f, 2.f) [ SNew(STextBlock).Font(SuiHud::Font(10)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).AutoWrapText(true)
			.Text(FText::FromString(TEXT("green ready · yellow reloading · blue turning · grey out of arc · orange out of range · red blocked · blue ring point defence (automatic)"))) ];

		// One ability button per row. A single row would clip the labels.
		const TArray<FSimAbilityState>& States = Unit->Abilities.GetStates();
		for (int32 i = 0; i < States.Num(); ++i)
		{
			const int32 Slot = i;
			SidePanel->AddSlot().AutoHeight().Padding(0.f, 1.f)
			[
				SNew(SButton).HAlign(HAlign_Left).OnClicked(FOnClicked::CreateSP(this, &SSuiFlightPanel::OnAbility, Slot))
				.IsEnabled_Lambda([this, Slot]{ const FSimUnit* Other = Ship(); const TArray<FSimAbilityState>* St = Other ? &Other->Abilities.GetStates() : nullptr; return St && St->IsValidIndex(Slot) && (*St)[Slot].IsReady() && !(*St)[Slot].IsActive(); })
				[
					SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Text)).AutoWrapText(true)
					.Text_Lambda([this, Slot]
					{
						const FSimUnit* Other = Ship();
						const FSuiPilot* P = Pilot();
						const TArray<FSimAbilityState>* St = Other ? &Other->Abilities.GetStates() : nullptr;
						if (!St || !St->IsValidIndex(Slot) || !(*St)[Slot].Definition) return FText::GetEmpty();
						const FSimAbilityState& A = (*St)[Slot];
						FString T = A.Definition->GetDisplayName() + (Slot < 3 ? FString::Printf(TEXT(" [%s]"), AbilityKeys[Slot]) : FString());
						if (A.IsActive()) T += FString::Printf(TEXT("  active %.0fs"), A.ActiveRemaining);
						else if (!A.IsReady()) T += FString::Printf(TEXT("  %.0fs"), A.CooldownRemaining);
						if (A.Definition->NeedsTargetUnit() && (!P || P->GetLockedTarget() == nullptr)) T += TEXT(" (lock first)");
						return FText::FromString(T);
					})
				]
			];
		}

		SidePanel->AddSlot().AutoHeight().Padding(0.f, 2.f) [ SNew(STextBlock).Font(SuiHud::Font(12)).ColorAndOpacity(FSlateColor(SuiHud::Dim)).Text(this, &SSuiFlightPanel::TargetLine) ];
		AddButton(FText::FromString(TEXT("Lock target (again: next)")), TEXT("T"), &SSuiFlightPanel::OnLock);
		AddButton(FText::FromString(TEXT("Recentre view")), TEXT("Middle mouse"), &SSuiFlightPanel::OnRecentre);
		AddButton(FText::FromString(TEXT("Stop flying")), TEXT("P"), &SSuiFlightPanel::OnRelease);
		AddButton(FText::FromString(TEXT("Friend/foe outlines")), TEXT("O"), &SSuiFlightPanel::OnOutlines, TAttribute<FSlateColor>::CreateSP(this, &SSuiFlightPanel::OutlineColor));
	}

	SidePanel->AddSlot().AutoHeight().Padding(0.f, 3.f, 0.f, 0.f) [ SNew(STextBlock).Font(SuiHud::Font(11)).AutoWrapText(true)
		.ColorAndOpacity(TAttribute<FSlateColor>::CreateSP(this, &SSuiFlightPanel::AltHintColor))
		.Text(FText::FromString(TEXT("Hold Alt to use the mouse on these buttons."))) ];
}

// --- Actions ---

FReply SSuiFlightPanel::OnStance(int32 Stance)
{
	if (FSuiPilot* P = Pilot()) P->SetWingmanStance(static_cast<EWingmanStance>(Stance));
	return FReply::Handled();
}

FReply SSuiFlightPanel::OnLock()
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->LockTargetAhead();
	return FReply::Handled();
}

FReply SSuiFlightPanel::OnRelease()
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->ReleaseUnit();
	return FReply::Handled();
}

FReply SSuiFlightPanel::OnRecentre()
{
	if (FSuiPilot* P = Pilot()) P->RecentreLook();
	return FReply::Handled();
}

FReply SSuiFlightPanel::OnAbility(int32 Slot)
{
	if (FSuiPilot* P = Pilot()) P->UseAbility(Slot);
	return FReply::Handled();
}

FReply SSuiFlightPanel::OnOutlines()
{
	if (ASuiPlayerController* PlayerController = Controller()) PlayerController->ToggleOutlines();
	return FReply::Handled();
}
