#include "SuiPlayerController.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "UnrealClient.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "SUIControlModule.h"
#include "SimSquadron.h"
#include "SimTurret.h"
#include "SimTypes.h"
#include "SimWorld.h"
#include "SpaceFrame.h"
#include "SphereMath.h"
#include "SuiBattleView.h"
#include "SuiPointerGate.h"
#include "SuiSimSubsystem.h"
#include "SuiUnitActor.h"
#include "SuiUnits.h"

namespace
{
	constexpr double ClickSlop = 6.0; // a drag shorter than this, in pixels, is a click
	constexpr double DoubleClickSeconds = 0.35;
	constexpr double ScreenPickRadius = 14.0; // a click this close to a small craft on screen picks it
	constexpr float RadarSize = 260.f;
	constexpr float RadarMargin = 12.f;
	const FKey GroupKeys[10] = { EKeys::Zero, EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine };
	const FKey AbilityKeys[3] = { EKeys::Z, EKeys::C, EKeys::V };

	TAutoConsoleVariable<float> CVarOrbit(TEXT("sui.Mouse.Orbit"), 0.6f, TEXT("RTS camera orbit: degrees per mouse count (middle mouse drag)."));
	TAutoConsoleVariable<float> CVarHeight(TEXT("sui.Mouse.Height"), 3.f, TEXT("Move orders: how fast Shift + mouse up/down changes the height (multiplier)."));
}

ASuiPlayerController::ASuiPlayerController()
{
	bShowMouseCursor = true;
	bEnableClickEvents = false;
	bEnableMouseOverEvents = false;
	DefaultMouseCursor = EMouseCursor::Default;
	HitResultTraceDistance = 1.0e9f; // battles are kilometres across
}

const FSimWorld* ASuiPlayerController::GetSimWorld() const
{
	return Sim ? &Sim->GetSim() : nullptr;
}

const TArray<FVector>* ASuiPlayerController::GetPredictedPath(const FSimUnit& Unit)
{
	if (!Predictor || !Unit.Navigator.HasDestination()) return nullptr;
	// Recomputed a few times a second, and at once when the order changes.
	FPathCache& Cache = PathCache.FindOrAdd(Unit.Id);
	const double Now = GetWorld()->GetRealTimeSeconds();
	if (Now - Cache.Time > 0.4 || !Cache.Destination.Equals(Unit.Navigator.GetDestination(), 1.0))
	{
		Predictor->Predict(Sim->GetSim(), Unit, Cache.Points);
		Cache.Time = Now;
		Cache.Destination = Unit.Navigator.GetDestination();
	}
	return Cache.Points.Num() > 1 ? &Cache.Points : nullptr;
}

const TArray<FVector>* ASuiPlayerController::GetPreviewPath(const FSimUnit& Unit, const FVector& Destination)
{
	if (!Predictor) return nullptr;
	FPathCache& C = PreviewCache.FindOrAdd(Unit.Id);
	const double Now = GetWorld()->GetRealTimeSeconds();
	if (Now - C.Time > 0.25 || !C.Destination.Equals(Destination, 25.0))
	{
		Predictor->PredictTo(Sim->GetSim(), Unit, Destination, C.Points);
		C.Time = Now;
		C.Destination = Destination;
	}
	return C.Points.Num() > 1 ? &C.Points : nullptr;
}

float ASuiPlayerController::GetInterpolationAlpha() const
{
	return Sim ? Sim->GetInterpolationAlpha() : 1.f;
}

void ASuiPlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (IsLocalController())
	{
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		SetInputMode(Mode);
	}
	EnsureBattle();
}

bool ASuiPlayerController::EnsureBattle()
{
	if (Rig) return true;
	Sim = GetWorld() ? GetWorld()->GetSubsystem<USuiSimSubsystem>() : nullptr;
	if (!Sim) return false;
	FSimWorld& World = Sim->GetSim();
	Rig = MakeUnique<FSuiRtsCameraRig>(World.SpaceFrame, World.BattleSpace, World.Content.Find<FScaleProfileDefinition>(TEXT("scale.default")));
	Selection = MakeUnique<FSuiSelection>(World);
	Orders = MakeUnique<FSuiOrderIssuer>(World);
	Pilot = MakeUnique<FSuiPilot>(World);
	Reinforcement = MakeUnique<FSuiReinforcement>(World);
	Radar = MakeUnique<FSuiRadar>();
	Predictor = MakeUnique<FSimPathPredictor>(World.Content);
	return true;
}

void ASuiPlayerController::BeginBattle(FName InPlayerFaction, FName FrameFaction)
{
	const FName Framed = FrameFaction.IsNone() ? InPlayerFaction : FrameFaction;
	PlayerFaction = InPlayerFaction;
	if (!EnsureBattle()) return;
	Reinforcement->SetPlayerFaction(InPlayerFaction);
	for (TActorIterator<ASuiBattleView> It(GetWorld()); It; ++It) View = *It;

	// Frame the player's fleet from behind, looking toward the enemy, upright for that spot on the planet.
	const FSimWorld& World = Sim->GetSim();
	FVector Centre = FVector::ZeroVector;
	int32 Count = 0;
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->FactionId != Framed || Unit->Squadron) continue;
		Centre += Unit->Position;
		++Count;
	}
	if (Count > 0)
	{
		Centre /= Count;
		const FVector Enemy = World.Reinforcements.EnemyHomeCentre(Framed, Centre + FVector::ForwardVector * 1000.0);
		Rig->SetViewToward(Centre, Enemy, 30.0, 1800.0);
	}
	else
	{
		Rig->SetView(FVector::ZeroVector, 0.0, 35.0, 2000.0);
	}
	ApplyCameraToPawn();
}

void ASuiPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (!IsLocalController() || !EnsureBattle()) return;
	if (UpdatePendingGround(DeltaTime)) return; // getting out onto the ground: wait until our trooper is there
	if (IsAboard())
	{
		UpdateTrooper(DeltaTime);
		if (ASuiBattleView* V = View.Get()) V->SetReinforcementOverlay(false, false, FVector::ZeroVector, 0.0, false);
		return;
	}
	if (Pilot->IsFlying() || Pilot->ConsumeReturnToRts(ChaseLocation))
	{
		UpdateFlight(DeltaTime);
		if (ASuiBattleView* V = View.Get()) V->SetReinforcementOverlay(false, false, FVector::ZeroVector, 0.0, false);
		return;
	}
	UpdateRadar();
	UpdateHotkeys();
	if (Reinforcement->IsPlacing())
	{
		UpdatePlacement();
	}
	else
	{
		if (KeyPressed(EKeys::P))
		{
			for (FSimUnit* Unit : CommandableSelection())
			{
				if (PossessUnit(Unit)) return;
			}
			Status = TEXT("Select one of your ships, then press P to fly it.");
		}
		if (KeyPressed(EKeys::B)) // go aboard a selected ship, or back into a boarding fight on a selected enemy
		{
			for (FSimUnit* Unit : CommandableSelection())
			{
				if (EnterInteriorOf(Unit)) return;
			}
			// A selected enemy ship where the player's boarders are still fighting: take control of one again.
			if (Selection)
			{
				for (FSimUnit* Unit : Selection->GetUnits())
				{
					if (Unit && Unit->FactionId != PlayerFaction && EnterInteriorOf(Unit)) return;
				}
			}
			Status = TEXT("Select your Dreadnought to go aboard — or the enemy ship your party is boarding, to retake control.");
		}
		UpdateSelection();
		UpdateOrders();
	}
	UpdateCamera(DeltaTime);
	if (ASuiBattleView* V = View.Get())
	{
		V->SetHighlightedUnits(Selection->GetIds());
		// Jump point spheres and the placement marker, only when a human commands this side.
		const bool bHasMarker = Reinforcement->IsPlacing() && Reinforcement->HasMarker();
		V->SetReinforcementOverlay(bPlayerCommands, bHasMarker, Reinforcement->GetMarkerPoint(), Reinforcement->GetMarkerRadius(), Reinforcement->IsMarkerOk());
	}
}

// --- Camera ---

void ASuiPlayerController::UpdateCamera(float DeltaTime)
{
	FVector2D Pan = FVector2D::ZeroVector;
	if (KeyDown(EKeys::W) || KeyDown(EKeys::Up)) Pan.Y += 1.0;
	if (KeyDown(EKeys::S) || KeyDown(EKeys::Down)) Pan.Y -= 1.0;
	if (KeyDown(EKeys::A) || KeyDown(EKeys::Left)) Pan.X -= 1.0;
	if (KeyDown(EKeys::D) || KeyDown(EKeys::Right)) Pan.X += 1.0;
	float Vertical = 0.f;
	if (KeyDown(EKeys::E)) Vertical += 1.f;
	if (KeyDown(EKeys::Q)) Vertical -= 1.f;

	// Middle mouse: dragging a planet turns it under the camera, dragging empty space turns the camera.
	FVector2D Orbit = FVector2D::ZeroVector;
	const bool bMiddle = KeyDown(EKeys::MiddleMouseButton);
	if (KeyPressed(EKeys::MiddleMouseButton))
	{
		FVector Spot;
		if (!BodyUnderCursor(SpinDragBody, Spot) || Rig->IsSystemView()) SpinDragBody = INDEX_NONE;
	}
	if (bMiddle)
	{
		float MouseX = 0.f, MouseY = 0.f;
		GetInputMouseDelta(MouseX, MouseY);
		const FVector2D Drag(MouseX, MouseY); // raw mouse counts, about one per pixel
		if (SpinDragBody != INDEX_NONE) Rig->SpinBody(SpinDragBody, Drag);
		else Orbit = Drag;
	}
	Rig->SetOrbitHeld(bMiddle);
	float Zoom = 0.f;
	if (KeyPressed(EKeys::MouseScrollUp)) Zoom += 6.f / FMath::Max(DeltaTime, 1e-3f) * (1.f / 60.f);
	if (KeyPressed(EKeys::MouseScrollDown)) Zoom -= 6.f / FMath::Max(DeltaTime, 1e-3f) * (1.f / 60.f);
	// The scroll wheel zooms toward whatever is under the cursor.
	FVector RayOrigin, RayDirection;
	Rig->SetZoomDirection(Zoom != 0.f && CursorRay(RayOrigin, RayDirection) ? RayDirection : FVector::ZeroVector);

	if (KeyPressed(EKeys::F))
	{
		if (Selection->Num() > 0) Rig->FocusOn(Selection->GetCenter());
	}
	if (KeyPressed(EKeys::G)) Rig->ToggleGlobeView();
	if (KeyPressed(EKeys::M)) Rig->ToggleSystemView();

	Rig->OrbitSensitivity = CVarOrbit.GetValueOnGameThread();
	Rig->ManualUpdate(DeltaTime, Pan, Vertical, Orbit, Zoom);
	ApplyCameraToPawn();
}

void ASuiPlayerController::UpdateRadar()
{
	if (!Radar || !Rig || !Sim) return;
	int32 VW = 0, VH = 0;
	GetViewportSize(VW, VH);
	if (VW <= 0 || VH <= 0) return;
	const FSimWorld& World = Sim->GetSim();
	const FVector2D Centre(VW - RadarMargin - RadarSize * 0.5f, VH - RadarMargin - RadarSize * 0.5f);
	Radar->Configure(World.SpaceFrame, World.BattleSpace, Rig->GetPivot(), Rig->GetHeadingForward(), Centre, RadarSize * 0.5f - 8.f);
}

void ASuiPlayerController::ApplyCameraToPawn()
{
	if (!Rig) return;
	const FVector Location = SUI::ToWorld(Rig->GetCameraLocation());
	const FRotator Rotation = Rig->GetCameraRotation().Rotator();
	if (APawn* P = GetPawn()) P->SetActorLocationAndRotation(Location, Rig->GetCameraRotation());
	SetControlRotation(Rotation);
}

// --- Picking ---

FVector ASuiPlayerController::InterpolatedPosition(const FSimUnit& Unit) const
{
	return FMath::Lerp(Unit.PreviousPosition, Unit.Position, static_cast<double>(Sim->GetInterpolationAlpha()));
}

bool ASuiPlayerController::CursorRay(FVector& OutOrigin, FVector& OutDirection) const
{
	FVector Loc, Direction;
	if (!DeprojectMousePositionToWorld(Loc, Direction)) return false;
	OutOrigin = SUI::ToSim(Loc);
	OutDirection = Direction.GetSafeNormal();
	return true;
}

bool ASuiPlayerController::BodyUnderCursor(int32& OutBodyIndex, FVector& OutPoint) const
{
	OutBodyIndex = INDEX_NONE;
	if (!Sim) return false;
	const TArray<FCelestialBody>& Bodies = Sim->GetSim().SpaceFrame.GetBodies();
	FVector Origin, Direction;
	if (!CursorRay(Origin, Direction)) return false;
	double Nearest = TNumericLimits<double>::Max();
	for (int32 Index = 0; Index < Bodies.Num(); ++Index)
	{
		double TNear, TFar;
		if (!SphereMath::RayHitSphere(Origin, Direction, Bodies[Index].Position, Bodies[Index].Radius, TNear, TFar)) continue;
		const double T = TNear > 0.0 ? TNear : TFar; // from inside a body, the far wall
		if (T > 0.0 && T < Nearest)
		{
			Nearest = T;
			OutBodyIndex = Index;
			OutPoint = Origin + Direction * T;
		}
	}
	if (OutBodyIndex != INDEX_NONE) return true;
	// Far out a body is only a few pixels: one whose centre is near the cursor on screen counts.
	float Mx, My;
	if (!GetMousePosition(Mx, My)) return false;
	double Best = 24.0;
	for (int32 Index = 0; Index < Bodies.Num(); ++Index)
	{
		FVector2D S;
		if (!ProjectWorldLocationToScreen(SUI::ToWorld(Bodies[Index].Position), S, false)) continue;
		const double Gap = FVector2D::Distance(S, FVector2D(Mx, My));
		if (Gap < Best)
		{
			Best = Gap;
			OutBodyIndex = Index;
			OutPoint = Bodies[Index].Position + (Origin - Bodies[Index].Position).GetSafeNormal() * Bodies[Index].Radius;
		}
	}
	return OutBodyIndex != INDEX_NONE;
}

bool ASuiPlayerController::ProjectUnit(const FSimUnit& Unit, FVector2D& OutScreen) const
{
	return ProjectWorldLocationToScreen(SUI::ToWorld(InterpolatedPosition(Unit)), OutScreen, false);
}

FSimUnit* ASuiPlayerController::UnitUnderCursor(FVector* OutHitPoint, bool bNearbyOnlySmallCraft) const
{
	FSimWorld& World = Sim->GetSim();
	FHitResult Hit;
	if (GetHitResultUnderCursor(ECC_GameTraceChannel1, false, Hit)) // hulls only
	{
		if (const ASuiUnitActor* Actor = Cast<ASuiUnitActor>(Hit.GetActor()))
		{
			FSimUnit* Unit = World.FindUnit(Actor->UnitId);
			// Craft parked inside a bay can't be clicked from outside the hull.
			if (Unit && Unit->IsAlive() && !(Unit->IsDocked() && Unit->DockShipId.IsValid()))
			{
				if (OutHitPoint) *OutHitPoint = SUI::ToSim(Hit.ImpactPoint);
				return Unit;
			}
		}
	}
	// Nothing hit: the unit whose centre is nearest the cursor on screen, if close enough, since distant fighters are only
	// a few pixels.
	float Mx, My;
	if (!GetMousePosition(Mx, My)) return nullptr;
	const FVector2D Mouse(Mx, My);
	FSimUnit* Best = nullptr;
	double BestDistance = ScreenPickRadius;
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (!Unit->IsAlive() || (Unit->IsDocked() && Unit->DockShipId.IsValid())) continue; // parked in a bay
		// For an order only fighters and bombers are picked by being near the cursor. A ship has to be clicked on its hull,
		// so a move order beside an enemy ship stays a move.
		if (bNearbyOnlySmallCraft && Unit->Squadron == nullptr && !SuiSim::IsSmallCraft(Unit->Definition ? Unit->Definition->ShipClass : EShipClass::Frigate)) continue;
		FVector2D S;
		if (!ProjectUnit(*Unit, S)) continue;
		const double Gap = FVector2D::Distance(S, Mouse);
		if (Gap < BestDistance) { BestDistance = Gap; Best = Unit; }
	}
	if (Best && OutHitPoint) *OutHitPoint = Best->Position;
	return Best;
}

bool ASuiPlayerController::ShiftDown() const { return KeyDown(EKeys::LeftShift) || KeyDown(EKeys::RightShift); }
bool ASuiPlayerController::CtrlDown() const { return KeyDown(EKeys::LeftControl) || KeyDown(EKeys::RightControl); }

TArray<FSimUnit*> ASuiPlayerController::CommandableSelection() const
{
	TArray<FSimUnit*> Units;
	for (FSimUnit* Unit : Selection->GetUnits())
	{
		if (Unit->FactionId == PlayerFaction && !Unit->bIsPlayerControlled) Units.Add(Unit);
	}
	return Units;
}

// --- Selection ---

bool ASuiPlayerController::IsBoxSelecting(FVector2D& OutStart, FVector2D& OutEnd) const
{
	float Mx, My;
	if (!bBoxPending || !GetMousePosition(Mx, My)) return false;
	OutStart = BoxStart;
	OutEnd = FVector2D(Mx, My);
	return FVector2D::Distance(OutStart, OutEnd) >= ClickSlop;
}

void ASuiPlayerController::UpdateSelection()
{
	float Mx, My;
	const bool bHasMouse = GetMousePosition(Mx, My);
	// A press that starts over the HUD belongs to the panel.
	if (KeyPressed(EKeys::LeftMouseButton) && bHasMouse && FSuiPointerGate::WorldInputAllowed())
	{
		// Clicking the radar moves the camera there.
		if (Radar && Radar->ContainsPx(FVector2D(Mx, My)))
		{
			const double R = Radar->IsRound() ? FVector::Distance(Rig->GetPivot(), Radar->GetPlanetCentre()) : 0.0;
			Rig->FocusOn(Radar->RadarToWorld(FVector2D(Mx, My), R));
			return;
		}
		BoxStart = FVector2D(Mx, My);
		bBoxPending = true;
	}
	if (!bBoxPending || !WasInputKeyJustReleased(EKeys::LeftMouseButton)) return;
	bBoxPending = false;
	if (!bHasMouse) return;
	const FVector2D End(Mx, My);
	const bool bShift = ShiftDown();

	if (FVector2D::Distance(BoxStart, End) < ClickSlop)
	{
		// Click: the unit under the cursor - double-click: every ship of that type on its side.
		FSimUnit* Unit = UnitUnderCursor();
		if (!Unit)
		{
			if (!bShift) Selection->Clear();
			// Double-click a planet or moon: the camera flies there.
			int32 BodyIndex;
			FVector Spot;
			const double When = GetWorld()->GetRealTimeSeconds();
			if (BodyUnderCursor(BodyIndex, Spot))
			{
				if (BodyIndex == LastClickedBody && When - LastBodyClickTime < DoubleClickSeconds)
				{
					Rig->FlyToBody(BodyIndex, Spot);
					LastClickedBody = INDEX_NONE;
					return;
				}
				LastClickedBody = BodyIndex;
				LastBodyClickTime = When;
			}
			else
			{
				LastClickedBody = INDEX_NONE;
			}
			return;
		}
		const double Now = GetWorld()->GetRealTimeSeconds();
		if (Unit == LastClicked && Now - LastClickTime < DoubleClickSeconds)
		{
			Selection->SelectSameType(Unit->Definition, Unit->FactionId);
			LastClicked = nullptr;
			return;
		}
		LastClicked = Unit;
		LastClickTime = Now;
		if (bShift)
		{
			if (Selection->Contains(Unit)) Selection->Deselect(Unit);
			else Selection->Select(Unit, true);
		}
		else
		{
			Selection->Select(Unit, false);
		}
		return;
	}

	// Box: the player's units whose centre is inside it.
	const FBox2D Box(FVector2D(FMath::Min(BoxStart.X, End.X), FMath::Min(BoxStart.Y, End.Y)), FVector2D(FMath::Max(BoxStart.X, End.X), FMath::Max(BoxStart.Y, End.Y)));
	TArray<FSimUnit*> Inside;
	for (FSimUnit* Other : Sim->GetSim().GetUnits())
	{
		if (!Other->IsAlive() || Other->FactionId != PlayerFaction) continue;
		if (Other->IsDocked() && Other->DockShipId.IsValid()) continue; // parked in a hangar
		FVector2D S;
		if (ProjectUnit(*Other, S) && Box.IsInside(S)) Inside.Add(Other);
	}
	Selection->SelectMany(Inside, bShift);
}

// --- Orders ---

void ASuiPlayerController::UpdateOrders()
{
	TArray<FSimUnit*> Units = CommandableSelection();
	if (Units.Num() == 0)
	{
		Orders->EndMoveDrag();
		Orders->CancelAbilityTargeting();
		return;
	}
	const bool bShift = ShiftDown();

	for (int32 Slot = 0; Slot < 3; ++Slot)
	{
		if (!KeyPressed(AbilityKeys[Slot])) continue;
		Orders->BeginAbility(Units, Slot);
		const TArray<FSimAbilityState>& States = Units[0]->Abilities.GetStates();
		if (!Orders->GetPendingAbility().IsNone()) Status = TEXT("Right-click a target (Esc cancels).");
		else if (States.IsValidIndex(Slot) && States[Slot].Definition) Status = States[Slot].Definition->GetDisplayName() + TEXT(".");
		return;
	}

	// Ability targeting: right-click a unit to fire, Esc cancels.
	if (!Orders->GetPendingAbility().IsNone())
	{
		if (KeyPressed(EKeys::Escape)) { Orders->CancelAbilityTargeting(); Status = TEXT("Cancelled."); return; }
		if (KeyPressed(EKeys::RightMouseButton) && FSuiPointerGate::WorldInputAllowed())
		{
			if (FSimUnit* Target = UnitUnderCursor()) Orders->IssueAbility(Units, Orders->GetPendingAbility(), Target);
			Orders->CancelAbilityTargeting(); // one shot per attempt. A missed click cancels
			return;
		}
	}

	if (KeyPressed(EKeys::X)) { Orders->IssueStop(Units); Status = TEXT("Stop."); return; }
	if (KeyPressed(EKeys::H))
	{
		const EFireStance Next = FSuiOrderIssuer::NextStance(Units[0]->FireStance);
		Orders->IssueFireStance(Units, Next);
		Status = Next == EFireStance::FireAtWill ? TEXT("Fire at will.") : Next == EFireStance::ReturnFire ? TEXT("Return fire.") : TEXT("Hold fire.");
		return;
	}
	if (KeyPressed(EKeys::J))
	{
		Status = Orders->IssueJumpOut(Units);
		return;
	}
	if (KeyPressed(EKeys::L))
	{
		bool bHasHangar = false;
		for (const FSimUnit* Unit : Units) bHasHangar |= Unit->Hangar.IsValid();
		if (!bHasHangar) { Status = TEXT("No hangar in the selection."); return; }
		Status = Orders->ToggleLaunching(Units) ? TEXT("Launching fighters and bombers until the hangar is empty (L stops).") : TEXT("Launching stopped; squadrons out stay out.");
		return;
	}

	FVector Origin, Direction;
	const bool bRay = CursorRay(Origin, Direction);

	if (KeyPressed(EKeys::RightMouseButton) && bRay && FSuiPointerGate::WorldInputAllowed())
	{
		// An enemy under the cursor: attack it, or the hardpoint near the click. A click that only lands near an enemy ship
		// stays a move.
		FVector HitPoint;
		if (FSimUnit* Target = UnitUnderCursor(&HitPoint, /*bNearbyOnlySmallCraft*/ true))
		{
			if (Target->FactionId != PlayerFaction)
			{
				const FName Hardpoint = Orders->PickHardpoint(*Target, HitPoint);
				Orders->IssueAttack(Units, Target->Id, Hardpoint, bShift);
				Status = Hardpoint.IsNone() ? TEXT("Attack.") : FString::Printf(TEXT("Attack the %s."), *Hardpoint.ToString());
				return;
			}
		}
		// Otherwise start a move to the point under the cursor at the selection's altitude.
		Orders->SetReference(Selection->GetCenter());
		FVector Picked;
		if (Orders->PickOnReference(Origin, Direction, Picked)) Orders->BeginMoveDrag(Picked);
	}

	if (Orders->IsDragging() && KeyDown(EKeys::RightMouseButton))
	{
		if (bShift)
		{
			// Metres per pixel grow with distance, so a few hundred pixels cover the battle's height at any zoom.
			float MouseX = 0.f, MouseY = 0.f;
			GetInputMouseDelta(MouseX, MouseY);
			const double MetresPerPixel = FMath::Max(2.5, FVector::Distance(Rig->GetCameraLocation(), Orders->GetDragPlanePoint()) * 0.003);
			Orders->AddAltitude(MouseY * MetresPerPixel * CVarHeight.GetValueOnGameThread());
		}
		else if (bRay)
		{
			FVector Picked;
			if (Orders->PickOnReference(Origin, Direction, Picked)) Orders->UpdateDragPoint(Picked);
		}
	}

	if (Orders->IsDragging() && WasInputKeyJustReleased(EKeys::RightMouseButton))
	{
		Orders->IssueMove(Units, Orders->GetDragTarget(), bShift);
		Status = bShift ? TEXT("Move (queued).") : TEXT("Move.");
		Orders->EndMoveDrag();
	}
}

// --- Reinforcements ---

void ASuiPlayerController::UpdatePlacement()
{
	// Right-click cancels. Esc does too, but in the editor Esc also stops play.
	if (KeyPressed(EKeys::RightMouseButton) || KeyPressed(EKeys::Escape))
	{
		Reinforcement->CancelPlacement();
		Reinforcement->SetLastMessage(TEXT("Drop cancelled."));
		Status = TEXT("Drop cancelled.");
		bPlacementMouseValid = false;
		return;
	}
	// A new placement resets the mouse tracking.
	if (PlacementActiveId != Reinforcement->GetPlacingId())
	{
		PlacementActiveId = Reinforcement->GetPlacingId();
		bPlacementMouseValid = false;
	}
	float Mx, My;
	if (!GetMousePosition(Mx, My)) return;
	const FVector2D Mouse(Mx, My);

	// Shift plus mouse up/down raises or lowers the drop point off the zone's plane. The cursor isn't captured here, so
	// use the change in screen position rather than GetInputMouseDelta.
	if (ShiftDown() && bPlacementMouseValid)
	{
		const double MetresPerPixel = FMath::Max(2.5, FVector::Distance(Rig->GetCameraLocation(), PlacementPlanePoint) * 0.003);
		Reinforcement->AddAltitude((PlacementLastMouse.Y - Mouse.Y) * MetresPerPixel * CVarHeight.GetValueOnGameThread());
	}
	else
	{
		FVector Origin, Direction, PlanePoint;
		if (CursorRay(Origin, Direction) && PickDropPoint(Origin, Direction, PlanePoint)) PlacementPlanePoint = PlanePoint;
	}
	PlacementLastMouse = Mouse;
	bPlacementMouseValid = true;

	const FVector Point = PlacementPlanePoint + Sim->GetSim().SpaceFrame.LocalUp(PlacementPlanePoint) * Reinforcement->GetAltitudeOffset();
	Reinforcement->UpdateMarker(Point);
	if (KeyPressed(EKeys::LeftMouseButton) && FSuiPointerGate::WorldInputAllowed())
	{
		if (Reinforcement->RequestDrop(Reinforcement->GetPlacingId(), Point) == EReinforceResult::Accepted)
		{
			Reinforcement->CancelPlacement();
			bPlacementMouseValid = false;
		}
		Status = Reinforcement->GetLastMessage();
	}
}

bool ASuiPlayerController::PickDropPoint(const FVector& Origin, const FVector& Direction, FVector& OutPoint) const
{
	// The jump point the cursor passes closest to, measured in its own radii, then the point on the ray nearest its centre.
	const FReinforcementSystem& Reinforcements = Sim->GetSim().Reinforcements;
	double BestScore = TNumericLimits<double>::Max();
	for (int32 i = 0; i < Reinforcements.NumJumpPoints(); ++i)
	{
		const FVector Center = Reinforcements.JumpPointCenter(i);
		const double Along = FVector::DotProduct(Center - Origin, Direction);
		if (Along <= 0.0) continue; // behind the camera
		const FVector Nearest = Origin + Direction * Along;
		const double Score = FVector::Distance(Nearest, Center) / FMath::Max(1.0, Reinforcements.JumpPointRadius(i));
		if (Score < BestScore)
		{
			BestScore = Score;
			OutPoint = Nearest;
		}
	}
	return BestScore < TNumericLimits<double>::Max();
}

// --- Hotkeys ---

void ASuiPlayerController::UpdateHotkeys()
{
	for (int32 i = 0; i < 10; ++i)
	{
		if (!KeyPressed(GroupKeys[i])) continue;
		if (CtrlDown())
		{
			Selection->AssignControlGroup(i);
			Status = FString::Printf(TEXT("Group %d: %d ships."), i, Selection->ControlGroupSize(i));
		}
		else if (Selection->SelectControlGroup(i))
		{
			Status = FString::Printf(TEXT("Group %d."), i);
		}
		break;
	}
	if (KeyPressed(EKeys::O)) ToggleOutlines();
	if (KeyPressed(EKeys::F3)) TogglePerfStats();
}

bool ASuiPlayerController::AreOutlinesEnabled() const
{
	const ASuiBattleView* V = View.Get();
	return V && V->AreOutlinesEnabled();
}

void ASuiPlayerController::ToggleOutlines()
{
	if (ASuiBattleView* V = View.Get())
	{
		V->SetOutlinesEnabled(!V->AreOutlinesEnabled());
		Status = V->AreOutlinesEnabled() ? TEXT("Outlines on.") : TEXT("Outlines off.");
	}
}
