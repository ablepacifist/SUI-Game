#include "SuiHud.h"
#include "EngineUtils.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "RenderCore.h"
#include "RHI.h"
#include "SimSquadron.h"
#include "SuiBattleView.h"
#include "SuiEffects.h"
#include "SimTurret.h"
#include "SimTypes.h"
#include "SimWorld.h"
#include "InteriorWorld.h"
#include "SuiDefinitions.h"
#include "SuiBattleHud.h"
#include "SuiBattleScreens.h"
#include "SuiFlightPanel.h"
#include "SuiPlayerController.h"
#include "SuiPointerGate.h"
#include "SuiReinforcePanel.h"
#include "SuiSandboxPanel.h"
#include "SuiSelectionPanel.h"
#include "SuiTopBar.h"
#include "SuiUnits.h"

namespace
{
	const FLinearColor BoxColor(0.2f, 0.8f, 1.f, 1.f);
	const FLinearColor RingColor(0.3f, 0.85f, 1.f, 0.9f);
	const FLinearColor UpColor(0.3f, 1.f, 0.45f, 1.f);
	const FLinearColor DownColor(1.f, 0.4f, 0.3f, 1.f);
	const FLinearColor PathColor(1.f, 0.9f, 0.3f, 0.5f);
	const FLinearColor MoveLineColor(0.3f, 1.f, 0.4f, 0.75f);
	const FLinearColor AttackLineColor(1.f, 0.25f, 0.2f, 0.85f);
	const TCHAR* SmallCraftHelp = TEXT("Mouse steer  W/S throttle  A/D roll  Shift boost  left/right mouse fire  T lock (again: next)  1/2/3 wingmen follow / attack my target / engage at will  Alt free cursor  P hand back");
	const TCHAR* CapitalHelp = TEXT("W/S throttle  A/D yaw  R/F pitch  Q/E roll  Shift boost  mouse look  middle click recentre  wheel zoom  left/right mouse fire turrets at the crosshair  T lock  Z/C/V abilities  Alt free cursor  P hand back");
}

bool ASuiHud::Project(const FVector& SimPoint, FVector2D& Out) const
{
	if (!Canvas) return false;
	const FVector S = Canvas->Project(SUI::ToWorld(SimPoint), false);
	if (S.Z <= 0.0) return false; // behind the camera
	Out = FVector2D(S.X, S.Y);
	return true;
}

void ASuiHud::Line3D(const FVector& A, const FVector& B, const FLinearColor& Color, float Thickness)
{
	FVector2D SA, SB;
	if (Project(A, SA) && Project(B, SB)) DrawLine(SA.X, SA.Y, SB.X, SB.Y, Color, Thickness);
}

void ASuiHud::EnsureWidgets()
{
	if (bWidgetsAdded || !GEngine || !GEngine->GameViewport) return;
	ASuiPlayerController* Controller = Cast<ASuiPlayerController>(GetOwningPlayerController());
	if (!Controller) return;
	ReinforcePanel = SNew(SSuiReinforcePanel).PlayerController(Controller);
	SandboxPanel = SNew(SSuiSandboxPanel).Hud(this);
	TopBar = SNew(SSuiTopBar).PlayerController(Controller);
	SelectionPanel = SNew(SSuiSelectionPanel).PlayerController(Controller);
	FlightPanel = SNew(SSuiFlightPanel).PlayerController(Controller);
	StartScreen = SNew(SSuiStartScreen).Hud(this);
	ResultsScreen = SNew(SSuiResultsScreen).Hud(this);
	PauseMenu = SNew(SSuiPauseMenu).Hud(this);
	GEngine->GameViewport->AddViewportWidgetContent(ReinforcePanel.ToSharedRef(), 10);
	GEngine->GameViewport->AddViewportWidgetContent(SandboxPanel.ToSharedRef(), 10);
	GEngine->GameViewport->AddViewportWidgetContent(TopBar.ToSharedRef(), 10);
	GEngine->GameViewport->AddViewportWidgetContent(SelectionPanel.ToSharedRef(), 10);
	GEngine->GameViewport->AddViewportWidgetContent(FlightPanel.ToSharedRef(), 10);
	GEngine->GameViewport->AddViewportWidgetContent(StartScreen.ToSharedRef(), 20); // above the panels
	GEngine->GameViewport->AddViewportWidgetContent(ResultsScreen.ToSharedRef(), 20);
	GEngine->GameViewport->AddViewportWidgetContent(PauseMenu.ToSharedRef(), 20);
	bWidgetsAdded = true;
}

void ASuiHud::EndPlay(const EEndPlayReason::Type Reason)
{
	if (GEngine && GEngine->GameViewport)
	{
		if (ReinforcePanel.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(ReinforcePanel.ToSharedRef());
		if (SandboxPanel.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(SandboxPanel.ToSharedRef());
		if (TopBar.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(TopBar.ToSharedRef());
		if (SelectionPanel.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(SelectionPanel.ToSharedRef());
		if (FlightPanel.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(FlightPanel.ToSharedRef());
		if (StartScreen.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(StartScreen.ToSharedRef());
		if (ResultsScreen.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(ResultsScreen.ToSharedRef());
		if (PauseMenu.IsValid()) GEngine->GameViewport->RemoveViewportWidgetContent(PauseMenu.ToSharedRef());
	}
	ReinforcePanel.Reset();
	SandboxPanel.Reset();
	TopBar.Reset();
	SelectionPanel.Reset();
	FlightPanel.Reset();
	StartScreen.Reset();
	ResultsScreen.Reset();
	PauseMenu.Reset();
	BattleHud = nullptr;
	bWidgetsAdded = false;
	FSuiPointerGate::Reset();
	Super::EndPlay(Reason);
}

void ASuiHud::DrawHUD()
{
	Super::DrawHUD();
	ASuiPlayerController* Controller = Cast<ASuiPlayerController>(GetOwningPlayerController());
	if (!Controller || !Canvas || !Controller->GetRig()) return;
	EnsureWidgets();
	// Clicks over a HUD panel never reach the world. Worked out once a frame from the panels' geometry.
	FSuiPointerGate::bPointerOverHud =
		(ReinforcePanel.IsValid() && ReinforcePanel->IsCursorOver()) ||
		(SandboxPanel.IsValid() && SandboxPanel->IsCursorOver()) ||
		(TopBar.IsValid() && TopBar->IsCursorOver()) ||
		(SelectionPanel.IsValid() && SelectionPanel->IsCursorOver()) ||
		(FlightPanel.IsValid() && FlightPanel->IsCursorOver());
	// A full-screen menu - start, results, pause - blocks world clicks and hides the panels behind it.
	FSuiPointerGate::bMenuOpen = BattleHud && (BattleHud->GetBattlePhase() != ESuiBattlePhase::Battle || BattleHud->IsPaused());
	// Title, so it's clear the game's own controls are running.
	DrawText(TEXT("SUI Game"), FLinearColor(0.7f, 0.85f, 1.f, 0.85f), 12.f, 10.f, GEngine->GetSmallFont());
	if (Controller->ArePerfStatsShown()) DrawPerf(*Controller); // in every mode, flying included
	if (Controller->IsFlying())
	{
		DrawFlight(*Controller);
		return;
	}
	if (Controller->IsAboard())
	{
		// Aboard a ship: none of the command view overlays, they'd bleed into the first-person view. Just the status line and
		// small health bars over the troops.
		DrawInteriorRoomLabels(*Controller);
		DrawInteriorTroops(*Controller);
		DrawBoardingPanel(*Controller);
		DrawStatus(*Controller);
		return;
	}
	DrawBox(*Controller);
	// Far out the bars would pile up on each planet: the system icons count the ships instead.
	if (Controller->GetRig()->IsSystemView()) DrawSystemIcons(*Controller);
	else DrawShipBars(*Controller);
	DrawOrderLines(*Controller);
	DrawMoveMarker(*Controller);
	DrawPlacementHeight(*Controller);
	DrawRadar(*Controller);
	DrawStatus(*Controller);
}

void ASuiHud::DrawPerf(ASuiPlayerController& Controller)
{
	// Keep the last half second of samples for the average and the worst.
	const double Now = FPlatformTime::Seconds();
	const FSimWorld* World = Controller.GetSimWorld();
	const float FrameMs = GetWorld() ? GetWorld()->GetDeltaSeconds() * 1000.f : 0.f;
	const float SimMs = World ? World->Clock.LastStepMilliseconds : 0.f;
	PerfSamples.Add({ Now, FrameMs, SimMs });
	while (PerfSamples.Num() > 0 && Now - PerfSamples[0].Time > 0.5) PerfSamples.RemoveAt(0);

	float FrameSum = 0.f, FrameWorst = 0.f, SimWorst = 0.f;
	for (const FPerfSample& S : PerfSamples)
	{
		FrameSum += S.FrameMs;
		FrameWorst = FMath::Max(FrameWorst, S.FrameMs);
		SimWorst = FMath::Max(SimWorst, S.SimMs);
	}
	const float FrameAvg = FrameSum / FMath::Max(1, PerfSamples.Num());
	const float SimAvg = World ? World->Clock.AverageStepMilliseconds : 0.f;

	int32 Ships = 0, Craft = 0, Shots = 0, Effects = 0;
	float ViewMs = 0.f, UnitsMs = 0.f, InteriorsMs = 0.f, FxMs = 0.f;
	if (World)
	{
		for (const FSimUnit* Unit : World->GetUnits()) { if (Unit->Squadron || Unit->IsInHangar()) ++Craft; else ++Ships; }
		Shots = World->Projectiles.GetActive().Num();
	}
	for (TActorIterator<ASuiBattleView> It(GetWorld()); It; ++It)
	{
		if (const USuiEffectsComponent* Fx = It->GetEffects()) Effects = Fx->ActiveParticles();
		ViewMs = It->PerfViewMilliseconds; UnitsMs = It->PerfUnitsMilliseconds; InteriorsMs = It->PerfInteriorsMilliseconds; FxMs = It->PerfEffectsMilliseconds;
		break;
	}
	const double MemMB = FPlatformMemory::GetStats().UsedPhysical / (1024.0 * 1024.0);

	// Top right, below the top bar.
	const float W = 340.f;
	const float X = (Canvas ? Canvas->SizeX : 1600.f) - W - 6.f;
	const float Y = 52.f;
	DrawRect(FLinearColor(0.01f, 0.02f, 0.04f, 0.88f), X - 2.f, Y - 2.f, W, 118.f);
	UFont* Font = GEngine->GetSmallFont();
	const FLinearColor C(0.84f, 0.9f, 0.96f, 1.f), Accent(0.43f, 0.75f, 1.f, 1.f);
	auto Line = [&](int32 Row, const FString& S, const FLinearColor& Col) { DrawText(S, Col, X + 4.f, Y + 2.f + Row * 15.f, Font); };
	Line(0, TEXT("Performance  [F3]"), Accent);
	Line(1, FString::Printf(TEXT("Frame    avg %.1f ms (%.0f fps)  worst %.1f ms"), FrameAvg, 1000.f / FMath::Max(0.01f, FrameAvg), FrameWorst), C);
	Line(2, FString::Printf(TEXT("Sim tick avg %.2f ms  worst %.2f ms"), SimAvg, SimWorst), C);
	Line(3, FString::Printf(TEXT("Field    ships %d  craft %d  shots %d  fx %d"), Ships, Craft, Shots, Effects), C);
	Line(4, FString::Printf(TEXT("Memory   %.0f MB (working set)"), MemMB), C);
	// Where a frame goes: game, render and GPU time, and our own presentation update.
	const float GameMs = FPlatformTime::ToMilliseconds(GGameThreadTime);
	const float RenderMs = FPlatformTime::ToMilliseconds(GRenderThreadTime);
	const float GpuMs = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles());
	Line(5, FString::Printf(TEXT("Threads  game %.1f  render %.1f  GPU %.1f ms"), GameMs, RenderMs, GpuMs), C);
	Line(6, FString::Printf(TEXT("View     %.1f ms (ships %.1f, aboard/ground %.1f, effects %.1f)"), ViewMs, UnitsMs, InteriorsMs, FxMs), C);
}

void ASuiHud::DrawCircle(const FVector2D& Centre, float Radius, const FLinearColor& Color, float Thickness, int32 Segments)
{
	if (Radius < 0.5f) return;
	FVector2D PreviousPoint(Centre.X + Radius, Centre.Y);
	for (int32 i = 1; i <= Segments; ++i)
	{
		const float A = UE_TWO_PI * i / Segments;
		const FVector2D Current(Centre.X + FMath::Cos(A) * Radius, Centre.Y + FMath::Sin(A) * Radius);
		DrawLine(PreviousPoint.X, PreviousPoint.Y, Current.X, Current.Y, Color, Thickness);
		PreviousPoint = Current;
	}
}

void ASuiHud::DrawRadar(ASuiPlayerController& Controller)
{
	if (!Controller.PlayerCommands()) return;
	const FSuiRadar* Radar = Controller.GetRadar();
	const FSimWorld* World = Controller.GetSimWorld();
	if (!Radar || !World) return;
	const FVector2D C = Radar->GetCentrePx();
	const float R = Radar->GetRadiusPx();
	const double Alpha = Controller.GetInterpolationAlpha();

	// Box background and the planet rings.
	DrawRect(FLinearColor(0.01f, 0.02f, 0.04f, 0.88f), C.X - R - 8.f, C.Y - R - 20.f, (R + 8.f) * 2.f, (R + 8.f) * 2.f + 20.f);
	DrawText(TEXT("Radar  (click to move the camera)"), FLinearColor(0.43f, 0.75f, 1.f, 0.9f), C.X - R - 2.f, C.Y - R - 18.f, GEngine->GetSmallFont());
	DrawCircle(C, R, FLinearColor(0.35f, 0.6f, 0.95f, 0.5f), 1.5f, 40);
	if (Radar->IsRound()) DrawCircle(C, R * 0.5f, FLinearColor(0.4f, 0.55f, 0.85f, 0.5f), 1.2f, 32); // the horizon

	// Jump points, shared by both sides.
	const FName Mine = Controller.GetPlayerFaction();
	const FLinearColor JumpPointColor(0.4f, 0.7f, 1.f, 0.6f);
	for (int32 i = 0; i < World->Reinforcements.NumJumpPoints(); ++i)
	{
		const FVector Centre = World->Reinforcements.JumpPointCenter(i);
		const FVector2D ZP = Radar->WorldToRadar(Centre);
		if (FVector2D::Distance(ZP, C) <= R) DrawCircle(ZP, static_cast<float>(Radar->SphereRadiusPx(Centre, World->Reinforcements.JumpPointRadius(i))), JumpPointColor, 1.f, 20);
	}

	// Units: the player's blue, the enemy's red, bigger when higher, the far side dimmed, a white ring on the selection.
	const double Band = FMath::Max(1.0, World->BattleSpace.MapRadius - Radar->GetPlanetRadius());
	const FLinearColor Friendly(0.35f, 0.75f, 1.f), Enemy(1.f, 0.35f, 0.3f);
	for (const FSimUnit* Unit : World->GetUnits())
	{
		if (!Unit->IsAlive() || !Unit->Definition || Unit->IsInHangar()) continue; // craft parked in a hangar are part of their ship
		const FVector Position = FMath::Lerp(Unit->PreviousPosition, Unit->Position, Alpha);
		const FVector2D Point = Radar->WorldToRadar(Position);
		if (FVector2D::Distance(Point, C) > R) continue; // off the radar
		const bool bSmall = SuiSim::IsSmallCraft(Unit->Definition->ShipClass);
		float Size = bSmall ? 1.6f : 3.f;
		FLinearColor Col = Unit->FactionId == Mine ? Friendly : Enemy;
		if (Unit->ArrivalPhase == EArrivalPhase::InHyperspace) Col.A = 0.4f;
		if (Radar->IsRound())
		{
			const float High = FMath::Clamp(static_cast<float>(World->SpaceFrame.Altitude(Position) / Band), 0.f, 1.f);
			Size = (bSmall ? 1.4f : 3.5f) * (0.8f + 0.6f * High);
			if (Radar->AngleFromCamera(Position) > 90.0) Col.A *= 0.55f;
		}
		if (!bSmall && Controller.GetSelection()->Contains(Unit)) DrawCircle(Point, Size + 3.f, FLinearColor::White, 1.2f, 12);
		DrawRect(Col, Point.X - Size, Point.Y - Size, Size * 2.f, Size * 2.f);
	}

	// The camera: a dot at the pivot and a short line the way it faces.
	const FVector2D Pivot = Radar->WorldToRadar(Controller.GetRig()->GetPivot());
	DrawLine(Pivot.X, Pivot.Y + 12.f, Pivot.X, Pivot.Y - 6.f, FLinearColor(1.f, 1.f, 1.f, 0.8f), 1.5f);
	DrawCircle(Pivot, 4.f, FLinearColor(1.f, 1.f, 1.f, 0.8f), 1.2f, 12);
}

void ASuiHud::DrawPlacementHeight(ASuiPlayerController& Controller)
{
	// While placing a reinforcement, show the drop height at the marker.
	const FSuiReinforcement* R = Controller.GetReinforcement();
	if (!R || !R->IsPlacing() || !R->HasMarker()) return;
	FVector2D S;
	if (!Project(R->GetMarkerPoint(), S)) return;
	const double Off = R->GetAltitudeOffset();
	const FString Label = FMath::Abs(Off) < 1.0 ? FString(TEXT("hold Shift to raise/lower")) : FString::Printf(TEXT("%+.0f m"), Off);
	DrawText(Label, R->IsMarkerOk() ? FLinearColor(0.4f, 1.f, 0.5f) : FLinearColor(1.f, 0.4f, 0.35f), S.X + 14.f, S.Y - 8.f, GEngine->GetSmallFont());
}

void ASuiHud::DrawBox(ASuiPlayerController& Controller)
{
	FVector2D A, B;
	if (!Controller.IsBoxSelecting(A, B)) return;
	const FVector2D Min(FMath::Min(A.X, B.X), FMath::Min(A.Y, B.Y));
	const FVector2D Size(FMath::Abs(A.X - B.X), FMath::Abs(A.Y - B.Y));
	DrawRect(FLinearColor(0.2f, 0.8f, 1.f, 0.12f), Min.X, Min.Y, Size.X, Size.Y);
	DrawLine(Min.X, Min.Y, Min.X + Size.X, Min.Y, BoxColor);
	DrawLine(Min.X, Min.Y + Size.Y, Min.X + Size.X, Min.Y + Size.Y, BoxColor);
	DrawLine(Min.X, Min.Y, Min.X, Min.Y + Size.Y, BoxColor);
	DrawLine(Min.X + Size.X, Min.Y, Min.X + Size.X, Min.Y + Size.Y, BoxColor);
}

void ASuiHud::DrawMoveMarker(ASuiPlayerController& Controller)
{
	const FSuiOrderIssuer* Orders = Controller.GetOrders();
	if (!Orders || !Orders->IsDragging()) return;
	const FVector Plane = Orders->GetDragPlanePoint();
	const FVector Target = Orders->GetDragTarget();
	const double Altitude = Orders->GetAltitudeOffset();

	// A ring at the reference point and a smaller one at the target. The stem between shows the height above, green, or
	// below, red.
	FVector X, Y;
	Orders->GetDragUp().FindBestAxisVectors(X, Y);
	const double Radius = FMath::Max(20.0, FVector::Distance(Controller.GetRig()->GetCameraLocation(), Plane) * 0.025);
	const FLinearColor StemColor = Altitude >= 0.0 ? UpColor : DownColor;
	auto Ring = [&](const FVector& C, double R, const FLinearColor& Color)
	{
		constexpr int32 Segments = 32;
		for (int32 i = 0; i < Segments; ++i)
		{
			const double A0 = UE_TWO_PI * i / Segments, A1 = UE_TWO_PI * (i + 1) / Segments;
			Line3D(C + (X * FMath::Cos(A0) + Y * FMath::Sin(A0)) * R, C + (X * FMath::Cos(A1) + Y * FMath::Sin(A1)) * R, Color, 2.f);
		}
	};
	Ring(Plane, Radius, RingColor);
	Line3D(Plane, Target, StemColor, 2.f);
	Ring(Target, Radius * 0.4, StemColor);
	if (const FSimWorld* World = Controller.GetSimWorld())
	{
		for (const FSimUnit* Unit : Controller.CommandableSelection())
		{
			if (const TArray<FVector>* Path = Controller.GetPreviewPath(*Unit, Target)) DrawPath(*World, Controller, *Path, PathColor, 1.f);
		}
	}

	FVector2D S;
	if (Project(Target, S))
	{
		const FString Label = FMath::Abs(Altitude) < 1.0 ? FString(TEXT("same height (hold Shift to raise or lower)")) : FString::Printf(TEXT("%+.0f m"), Altitude);
		DrawText(Label, StemColor, S.X + 12.f, S.Y - 8.f, GEngine->GetSmallFont());
	}
}

void ASuiHud::DrawStatus(ASuiPlayerController& Controller)
{
	// A short status line under the title, the last order or refusal.
	if (!Controller.GetStatus().IsEmpty()) DrawText(Controller.GetStatus(), FLinearColor(0.85f, 0.95f, 1.f, 0.9f), 12.f, 28.f, GEngine->GetSmallFont());
}

void ASuiHud::DrawInteriorTroops(ASuiPlayerController& Controller)
{
	const FSimWorld* World = Controller.GetSimWorld();
	if (World == nullptr) return;
	const FInteriorWorld* Interior = nullptr;
	for (const auto& Pair : World->GetInteriors()) { if (Pair.Value->GetPlayerAvatar()) { Interior = Pair.Value.Get(); break; } }
	if (Interior == nullptr) return;
	const FSimUnit* Ship = World->FindUnit(Interior->GetShipId());
	if (Ship == nullptr) return;

	const double Alpha = Controller.GetInterpolationAlpha();
	const FVector ShipPosition = FMath::Lerp(Ship->PreviousPosition, Ship->Position, Alpha);
	const FQuat ShipRotation = FQuat::Slerp(Ship->PreviousRotation, Ship->Rotation, Alpha);
	const FInteriorUnit* Me = Interior->GetPlayerAvatar();
	const FVector MeLocal = Me ? Me->InterpolatedPosition(Alpha) : FVector::ZeroVector;
	const FName LocalFaction = Controller.GetPlayerFaction();

	for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits())
	{
		if (!Person->bAlive || Person.Get() == Me) continue;
		const FVector Local = Person->InterpolatedPosition(Alpha);
		if (FVector::DistSquared(Local, MeLocal) > 45.0 * 45.0) continue; // only nearby troops, to keep it readable
		FVector2D S;
		if (!Project(ShipPosition + ShipRotation.RotateVector(Local + FVector(0.0, 0.0, 2.1)), S)) continue;

		const float MaxH = (Person->Definition && Person->Definition->MaxHealth > 0.f) ? Person->Definition->MaxHealth : 100.f;
		const float Frac = FMath::Clamp(Person->Health / MaxH, 0.f, 1.f);
		const bool bFriend = Person->FactionId == LocalFaction;
		const float W = 34.f, H = 4.f, X = S.X - W * 0.5f, Y = S.Y;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 1.f, Y - 1.f, W + 2.f, H + 2.f);
		DrawRect(FLinearColor(0.1f, 0.1f, 0.12f, 0.9f), X, Y, W, H);
		DrawRect(bFriend ? FLinearColor(0.3f, 0.9f, 0.4f) : FLinearColor(0.95f, 0.3f, 0.3f), X, Y, W * Frac, H);
	}
}

void ASuiHud::DrawInteriorRoomLabels(ASuiPlayerController& Controller)
{
	// Signs over the rooms that matter: the systems to sabotage and the hangar to launch from. They show from
	// anywhere on the deck, with how far away they are, so they are always easy to find.
	const FSimWorld* World = Controller.GetSimWorld();
	if (World == nullptr) return;
	const FInteriorWorld* Interior = nullptr;
	for (const auto& Pair : World->GetInteriors()) { if (Pair.Value->GetPlayerAvatar()) { Interior = Pair.Value.Get(); break; } }
	if (Interior == nullptr) return;
	const FSimUnit* Ship = World->FindUnit(Interior->GetShipId());
	if (Ship == nullptr) return;

	const double Alpha = Controller.GetInterpolationAlpha();
	const FVector ShipPosition = FMath::Lerp(Ship->PreviousPosition, Ship->Position, Alpha);
	const FQuat ShipRotation = FQuat::Slerp(Ship->PreviousRotation, Ship->Rotation, Alpha);
	const FInteriorUnit* Me = Interior->GetPlayerAvatar();
	const FVector MeLocal = Me ? Me->InterpolatedPosition(Alpha) : FVector::ZeroVector;

	// "shield_room_port" to "SHIELD ROOM PORT".
	auto Prettify = [](FName RoomId)
	{
		FString S = RoomId.ToString().Replace(TEXT("_"), TEXT(" ")).ToUpper();
		return S;
	};

	UFont* Font = GEngine->GetSmallFont();
	const TArray<FInteriorRoom>& Rooms = Interior->GetLayout().Rooms;
	TSet<FName> Signed; // rooms cut around a hangar come in pieces: one sign each
	TArray<FBox2D> Placed; // signs already drawn, so ones in the same direction stack instead of overlapping
	for (int32 i = 0; i < Rooms.Num(); ++i)
	{
		const FInteriorRoom& Room = Rooms[i];
		bool bAlreadySigned = false;
		Signed.Add(Room.RoomId, &bAlreadySigned);
		if (bAlreadySigned) continue;
		const bool bSystem = !Room.SystemSlotId.IsNone();
		const bool bHangar = Room.RoomId == FName(TEXT("hangar_bay"));
		const bool bBridge = Room.SystemSlotId == FName(TEXT("bridge"));
		if (!bSystem && !bHangar) continue;


		// Hang the sign near the ceiling in the middle of the room.
		const FVector SignLocal = Room.Center + FVector(0.0, 0.0, FMath::Max(Room.Extent.Z - 0.3, 0.5));
		FVector2D S;
		if (!Project(ShipPosition + ShipRotation.RotateVector(SignLocal), S)) continue;

		const bool bDestroyed = Interior->IsRoomDestroyed(i);
		FString Label = Prettify(Room.RoomId);
		FLinearColor Col;
		if (bDestroyed)      { Label += TEXT("  -  DESTROYED"); Col = FLinearColor(1.f, 0.35f, 0.3f); }
		else if (bHangar)    { Label += TEXT("   (F: fly a craft)"); Col = FLinearColor(0.4f, 0.85f, 1.f); }
		else if (bBridge)    { Label += TEXT("   (stand to capture)"); Col = FLinearColor(0.5f, 1.f, 0.6f); }
		else                 { Label += TEXT("   (hold E)");    Col = FLinearColor(1.f, 0.82f, 0.35f); }

		const double Distance = FMath::Sqrt(FVector::DistSquared(Room.Center, MeLocal));
		const FString Text = FString::Printf(TEXT("%s   %.0f m"), *Label, Distance);
		const float TextW = Text.Len() * 7.f; // the small font is about 7 px per character
		const float X = S.X - TextW * 0.5f;
		float Y = S.Y;
		auto Overlaps = [&]() { return Placed.ContainsByPredicate([&](const FBox2D& Box) { return Box.Intersect(FBox2D(FVector2D(X - 3.f, Y - 2.f), FVector2D(X + TextW + 3.f, Y + 14.f))); }); };
		while (Overlaps()) Y += 18.f;
		Placed.Add(FBox2D(FVector2D(X - 3.f, Y - 2.f), FVector2D(X + TextW + 3.f, Y + 14.f)));
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.5f), X - 3.f, Y - 2.f, TextW + 6.f, 16.f);
		DrawText(Text, Col, X, Y, Font);
	}
}

void ASuiHud::DrawBoardingPanel(ASuiPlayerController& Controller)
{
	// Top-centre readout aboard a ship: whose ship it is, the player's party against the crew, the systems, the bridge, and the player's
	// objective on an enemy ship.
	const FSimWorld* World = Controller.GetSimWorld();
	if (World == nullptr || Canvas == nullptr) return;
	const FInteriorWorld* Interior = nullptr;
	for (const auto& Pair : World->GetInteriors()) { if (Pair.Value->GetPlayerAvatar()) { Interior = Pair.Value.Get(); break; } }
	if (Interior == nullptr) return;
	const FSimUnit* Ship = World->FindUnit(Interior->GetShipId());
	if (Ship == nullptr || Ship->Definition == nullptr) return;

	const FName PlayerFaction = Controller.GetPlayerFaction();
	const FName HullOwner = Interior->GetOwnerFaction();
	const bool bEnemyShip = !HullOwner.IsNone() && HullOwner != PlayerFaction; // aboard a ship the player doesn't own yet

	// The player's side against everyone else still fighting aboard.
	int32 Yours = 0, Theirs = 0;
	for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits())
	{
		if (!Person->bAlive) continue;
		if (Person->FactionId == PlayerFaction) ++Yours; else ++Theirs;
	}

	// On a planet there's no ship, bridge or systems: just the location and the troop count.
	if (Interior->IsGround())
	{
		UFont* GFont = GEngine->GetSmallFont();
		const FInteriorUnit* Me = Interior->GetPlayerAvatar();
		auto NameOf = [World](FSimEntityId Id) -> FString
		{
			const FSimUnit* Unit = World->FindUnit(Id);
			return (Unit && Unit->Definition) ? Unit->Definition->GetDisplayName() : FString(TEXT("objective"));
		};
		// A marker over each capture point - red for the enemy's, green for the player's - with its distance.
		const FInteriorWorld::FCapturePoint* Next = nullptr;
		double NextDistance = TNumericLimits<double>::Max();
		int32 Held = 0;
		const TArray<FInteriorWorld::FCapturePoint>& Points = Interior->GetCapturePoints();
		for (const FInteriorWorld::FCapturePoint& Point : Points)
		{
			const bool bOurs = Point.Owner == PlayerFaction;
			const double Distance = Me ? FVector2D(Point.Center.X - Me->Position.X, Point.Center.Y - Me->Position.Y).Size() : 0.0;
			if (bOurs) ++Held;
			else if (Distance < NextDistance) { NextDistance = Distance; Next = &Point; }
			FVector2D Unit;
			const FVector Mark = Ship->TransformPoint(FVector(Point.Center.X, Point.Center.Y, Interior->FloorAt(Point.Center.X, Point.Center.Y) + 2.5));
			if (!Project(Mark, Unit)) continue;
			const FLinearColor C = bOurs ? FLinearColor(0.4f, 1.f, 0.5f) : FLinearColor(1.f, 0.4f, 0.35f);
			FString Label = FString::Printf(TEXT("[ %s ]  %.0f m"), bOurs ? TEXT("HELD") : TEXT("CAPTURE"), Distance);
			if (!bOurs && Point.Holder == PlayerFaction) Label += FString::Printf(TEXT("  %d%%"), FMath::RoundToInt(Point.Progress * 100.f));
			if (Point.bContested) Label += TEXT("  CONTESTED");
			DrawText(Label, C, Unit.X - 40.f, Unit.Y, GFont);
			DrawText(NameOf(Point.StructureId), C, Unit.X - 40.f, Unit.Y + 14.f, GFont);
		}

		struct FLine { FString Text; FLinearColor Color; };
		TArray<FLine> Lines;
		Lines.Add({ FString::Printf(TEXT("ON THE GROUND  —  %s"), *Ship->Definition->GetDisplayName()), FLinearColor(0.6f, 1.f, 0.6f) });
		Lines.Add({ FString::Printf(TEXT("Your troops: %d      Enemy troops: %d"), Yours, Theirs), FLinearColor(0.9f, 0.95f, 1.f) });
		Lines.Add({ FString::Printf(TEXT("Squad (G): %s"), *Controller.GetSquadOrderLabel()), FLinearColor(0.85f, 0.9f, 1.f) });
		// The planetary shield over this site, up or lowered.
		const double SiteR = Interior->GetLayout().Rooms.Num() > 0 ? Interior->GetLayout().Rooms[0].Extent.X : 0.0;
		for (const FSimUnit* Generator : World->GetUnits())
		{
			if (!Generator->IsAlive() || !Generator->Definition || Generator->Definition->PlanetaryShieldRadius <= 0.f || FVector::Dist(Ship->Position, Generator->Position) > SiteR) continue;
			if (Generator->FactionId != PlayerFaction)
				Lines.Add({ TEXT("Planetary shield: UP — nothing gets in from orbit. Take the Planetary Shield Generator to make it yours."), FLinearColor(1.f, 0.6f, 0.2f) });
			else if (Generator->bShieldLowered)
				Lines.Add({ TEXT("Planetary shield: YOURS, LOWERED — your fleet can bombard. Hold E at the generator's console to raise it."), FLinearColor(1.f, 0.85f, 0.4f) });
			else
				Lines.Add({ TEXT("Planetary shield: YOURS, UP — it guards the outpost. Hold E at the generator's console to lower it."), FLinearColor(0.4f, 1.f, 0.5f) });
			break;
		}
		if (Points.Num() > 0)
		{
			if (Next) Lines.Add({ FString::Printf(TEXT("Objectives held: %d / %d      Next: %s, %.0f m"), Held, Points.Num(), *NameOf(Next->StructureId), NextDistance), FLinearColor(1.f, 0.85f, 0.5f) });
			else Lines.Add({ FString::Printf(TEXT("All %d objectives here are yours."), Points.Num()), FLinearColor(0.4f, 1.f, 0.5f) });
		}
		if (const FInteriorWorld::FCapturePoint* Here = Me ? Interior->CapturePointAt(Me->Position) : nullptr)
		{
			const FString Name = NameOf(Here->StructureId);
			if (Here->Owner == PlayerFaction) Lines.Add({ FString::Printf(TEXT("%s is yours."), *Name), FLinearColor(0.4f, 1.f, 0.5f) });
			else if (Here->bContested) Lines.Add({ TEXT("CONTESTED — clear the enemy off the point to take it"), FLinearColor(1.f, 0.6f, 0.2f) });
			else Lines.Add({ FString::Printf(TEXT("TAKING %s:  %d%%"), *Name, FMath::RoundToInt(Here->Progress * 100.f)), FLinearColor(1.f, 0.95f, 0.4f) });
		}
		const float GW = 420.f, GX = Canvas->SizeX * 0.5f - GW * 0.5f, GY = 42.f;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), GX, GY, GW, 8.f + 16.f * Lines.Num());
		for (int32 i = 0; i < Lines.Num(); ++i) DrawText(Lines[i].Text, Lines[i].Color, GX + 8.f, GY + 5.f + 16.f * i, GFont);
		return;
	}

	// System status, from the rooms.
	int32 ShieldRooms = 0, ShieldDown = 0; bool bEngine = false, bEngineDown = false; int32 BridgeRoom = INDEX_NONE;
	const TArray<FInteriorRoom>& Rooms = Interior->GetLayout().Rooms;
	for (int32 i = 0; i < Rooms.Num(); ++i)
	{
		if (Interior->IsBridgeRoom(i)) { BridgeRoom = i; continue; }
		const FName Slot = Rooms[i].SystemSlotId;
		if (Slot.IsNone()) continue;
		const FString Unit = Slot.ToString();
		const bool bDown = Interior->IsRoomDestroyed(i);
		if (Unit.Contains(TEXT("shield"))) { ++ShieldRooms; if (bDown) ++ShieldDown; }
		else if (Unit.Contains(TEXT("engine"))) { bEngine = true; if (bDown) bEngineDown = true; }
	}
	float CapProgress = 0.f; bool bContestedBridge = false, bOwnBridge = false;
	Interior->GetBridgeCaptureStatus(CapProgress, bContestedBridge, bOwnBridge); // only valid while the trooper is on the bridge

	// An enemy of the owner standing on the bridge, wherever the player is. Drives the "UNDER ATTACK" line on the player's own
	// ship.
	bool bBridgeThreat = false;
	if (BridgeRoom != INDEX_NONE)
	{
		for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits())
		{
			if (Person->bAlive && !Person->FactionId.IsNone() && Person->FactionId != HullOwner && Interior->RoomIndexAt(Person->Position) == BridgeRoom) { bBridgeThreat = true; break; }
		}
	}

	// Layout: a dark panel at top-centre, below the title line.
	const float W = 372.f, X = Canvas->SizeX * 0.5f - W * 0.5f;
	const float Y = 42.f;
	UFont* Font = GEngine->GetSmallFont();
	DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X, Y, W, bEnemyShip ? 76.f : 58.f);

	const FString Name = Ship->Definition->GetDisplayName();
	DrawText(bEnemyShip ? FString::Printf(TEXT("BOARDING  —  %s"), *Name) : FString::Printf(TEXT("YOUR SHIP  —  %s"), *Name),
		bEnemyShip ? FLinearColor(1.f, 0.6f, 0.4f) : FLinearColor(0.5f, 0.85f, 1.f), X + 8.f, Y + 5.f, Font);

	DrawText(bEnemyShip ? FString::Printf(TEXT("Your party: %d      Enemy crew: %d"), Yours, Theirs)
	                    : FString::Printf(TEXT("Your crew: %d      Boarders: %d"), Yours, Theirs),
		FLinearColor(0.9f, 0.95f, 1.f), X + 8.f, Y + 21.f, Font);

	// SHIELDS / ENGINE / BRIDGE, green when fine.
	auto Sys = [&](const FString& Lbl, bool bPresent, bool bDown, float Px)
	{
		if (!bPresent) return;
		DrawText(bDown ? Lbl + TEXT(":DOWN") : Lbl + TEXT(":UP"),
			bDown ? FLinearColor(1.f, 0.35f, 0.3f) : FLinearColor(0.4f, 0.9f, 0.5f), X + 8.f + Px, Y + 37.f, Font);
	};
	Sys(TEXT("SHIELDS"), ShieldRooms > 0, ShieldRooms > 0 && ShieldDown >= ShieldRooms, 0.f);
	Sys(TEXT("ENGINE"), bEngine, bEngineDown, 118.f);

	FString BridgeTxt; FLinearColor BridgeCol;
	if (bEnemyShip)
	{
		if (bContestedBridge)       { BridgeTxt = TEXT("BRIDGE:CONTESTED"); BridgeCol = FLinearColor(1.f, 0.82f, 0.35f); }
		else if (CapProgress > 0.f) { BridgeTxt = FString::Printf(TEXT("BRIDGE:%.0f%%"), CapProgress * 100.f); BridgeCol = FLinearColor(0.5f, 1.f, 0.6f); }
		else                        { BridgeTxt = TEXT("BRIDGE:HELD");  BridgeCol = FLinearColor(0.95f, 0.5f, 0.5f); }
	}
	else
	{
		BridgeTxt = bBridgeThreat ? TEXT("BRIDGE:UNDER ATTACK") : TEXT("BRIDGE:SECURE");
		BridgeCol = bBridgeThreat ? FLinearColor(1.f, 0.4f, 0.35f) : FLinearColor(0.4f, 0.9f, 0.5f);
	}
	DrawText(BridgeTxt, BridgeCol, X + 8.f + 210.f, Y + 37.f, Font);

	if (bEnemyShip)
	{
		DrawText(TEXT("OBJECTIVE: reach the bridge and hold it to capture the ship"),
			FLinearColor(0.8f, 0.85f, 0.95f), X + 8.f, Y + 55.f, Font);
	}
}

void ASuiHud::DrawSystemIcons(ASuiPlayerController& Controller)
{
	const FSimWorld* World = Controller.GetSimWorld();
	if (!World) return;
	const TArray<FCelestialBody>& Bodies = World->SpaceFrame.GetBodies();
	if (Bodies.Num() == 0) return;
	// Ships counted at the body they are nearest, one count per side.
	TArray<TMap<FName, int32>> Fleets;
	Fleets.SetNum(Bodies.Num());
	for (const FSimUnit* Unit : World->GetUnits())
	{
		if (!Unit->IsAlive() || !Unit->Definition || Unit->IsStructure() || Unit->Squadron || Unit->IsInHangar()) continue;
		if (SuiSim::IsSmallCraft(Unit->Definition->ShipClass)) continue;
		double Altitude = 0.0;
		const int32 Near = World->SpaceFrame.NearestBody(Unit->Position, Altitude);
		if (Fleets.IsValidIndex(Near)) Fleets[Near].FindOrAdd(Unit->FactionId)++;
	}
	const FVector CameraRight = Controller.GetRig()->GetCameraRotation().GetRightVector();
	const FName Mine = Controller.GetPlayerFaction();
	for (int32 Index = 0; Index < Bodies.Num(); ++Index)
	{
		const FCelestialBody& Body = Bodies[Index];
		FVector2D Centre, Edge;
		if (!Project(Body.Position, Centre) || !Project(Body.Position + CameraRight * Body.Radius, Edge)) continue;
		const float Ring = FMath::Max(10.f, static_cast<float>(FVector2D::Distance(Centre, Edge)) + 4.f);
		const FLinearColor BodyRingColor(0.6f, 0.8f, 1.f, 0.85f);
		constexpr int32 Segments = 40;
		for (int32 i = 0; i < Segments; ++i)
		{
			const float A0 = 2.f * PI * i / Segments, A1 = 2.f * PI * (i + 1) / Segments;
			DrawLine(Centre.X + Ring * FMath::Cos(A0), Centre.Y + Ring * FMath::Sin(A0), Centre.X + Ring * FMath::Cos(A1), Centre.Y + Ring * FMath::Sin(A1), BodyRingColor, 1.5f);
		}
		DrawText(Body.Id.ToString(), BodyRingColor, Centre.X - 20.f, Centre.Y + Ring + 4.f, GEngine->GetSmallFont());
		// Your ships to the right of the ring in green, everyone else's to the left in red.
		float EnemyY = Centre.Y - 8.f;
		for (const TPair<FName, int32>& Side : Fleets[Index])
		{
			const bool bMine = Side.Key == Mine;
			const FLinearColor Color = bMine ? FLinearColor(0.35f, 0.95f, 0.45f) : FLinearColor(1.f, 0.35f, 0.3f);
			const float X = bMine ? Centre.X + Ring + 6.f : Centre.X - Ring - 40.f;
			const float Y = bMine ? Centre.Y - 8.f : EnemyY;
			if (!bMine) EnemyY += 16.f;
			DrawRect(Color, X, Y + 3.f, 9.f, 9.f);
			DrawText(FString::Printf(TEXT("%d"), Side.Value), Color, X + 12.f, Y, GEngine->GetSmallFont());
		}
	}
}

void ASuiHud::DrawShipBars(ASuiPlayerController& Controller)
{
	// Hull and shield bars over every capital ship and the selection.
	if (!Controller.PlayerCommands()) return; // not while watching the AI
	const FSimWorld* World = Controller.GetSimWorld();
	if (!World) return;
	const FVector CameraUp = Controller.GetRig()->GetCameraRotation().GetUpVector();
	const double Alpha = Controller.GetInterpolationAlpha();
	TSet<const FSimUnit*> Shown;
	auto DrawFor = [&](const FSimUnit* Unit)
	{
		if (!Unit || !Unit->IsAlive() || !Unit->Definition) return;
		bool bAlready = false;
		Shown.Add(Unit, &bAlready);
		if (bAlready) return;
		const FVector Position = FMath::Lerp(Unit->PreviousPosition, Unit->Position, Alpha);
		FVector2D S;
		if (!Project(Position + CameraUp * (Unit->Definition->HeightMeters * 0.8 + 12.0), S)) return;
		const float W = 46.f, BarH = 4.f, X = S.X - W * 0.5f, Y = S.Y;
		if (Unit->IsIonDisabled()) // knocked out by an ion blast
		{
			DrawText(FString::Printf(TEXT("ION — DISABLED %.0fs"), FMath::CeilToFloat(Unit->IonDisabledSeconds)), FLinearColor(0.45f, 0.85f, 1.f), X - 18.f, Y - 15.f, GEngine->GetSmallFont());
		}
		const float Hull = Unit->GetMaxHull() > 0.f ? FMath::Clamp(Unit->CurrentHull / Unit->GetMaxHull(), 0.f, 1.f) : 0.f;
		const float Shield = Unit->GetMaxShields() > 0.f ? FMath::Clamp(Unit->CurrentShields / Unit->GetMaxShields(), 0.f, 1.f) : 0.f;
		DrawRect(FLinearColor(0.f, 0.f, 0.f, 0.55f), X - 1.f, Y - 1.f, W + 2.f, BarH * 2.f + 3.f);
		DrawRect(FLinearColor(0.08f, 0.09f, 0.11f, 0.95f), X, Y, W, BarH);
		if (Shield > 0.f) DrawRect(FLinearColor(0.35f, 0.75f, 1.f), X, Y, W * Shield, BarH);
		DrawRect(FLinearColor(0.08f, 0.09f, 0.11f, 0.95f), X, Y + BarH + 1.f, W, BarH);
		const FLinearColor HullColor = Hull > 0.5f ? FLinearColor(0.4f, 0.9f, 0.45f) : Hull > 0.25f ? FLinearColor(0.95f, 0.8f, 0.3f) : FLinearColor(0.95f, 0.35f, 0.3f);
		DrawRect(HullColor, X, Y + BarH + 1.f, W * Hull, BarH);
	};
	for (const FSimUnit* Unit : World->GetUnits())
	{
		if (Unit->Definition && !SuiSim::IsSmallCraft(Unit->Definition->ShipClass)) DrawFor(Unit);
	}
	for (const FSimUnit* Unit : Controller.GetSelection()->GetUnits()) DrawFor(Unit);
}

void ASuiHud::DrawFlight(ASuiPlayerController& Controller)
{
	const FSuiPilot* Pilot = Controller.GetPilot();
	const FSimUnit* Ship = Pilot ? Pilot->GetPossessed() : nullptr;
	if (!Ship) return;
	UFont* Font = GEngine->GetSmallFont();
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const FVector2D C(W * 0.5f, H * 0.5f);
	const bool bCapital = Pilot->GetScheme() == ESuiPilotScheme::Capital;
	const FLinearColor Hud(0.55f, 0.9f, 1.f, 0.9f);

	// Crosshair - small craft: where the nose points. Capital ships: where the turrets aim.
	DrawLine(C.X - 14.f, C.Y, C.X - 5.f, C.Y, Hud, 1.5f);
	DrawLine(C.X + 5.f, C.Y, C.X + 14.f, C.Y, Hud, 1.5f);
	DrawLine(C.X, C.Y - 14.f, C.X, C.Y - 5.f, Hud, 1.5f);
	DrawLine(C.X, C.Y + 5.f, C.X, C.Y + 14.f, Hud, 1.5f);
	if (!bCapital)
	{
		// The green reticle where the guns point.
		const FLinearColor Reticle(0.3f, 1.f, 0.4f, 0.9f);
		for (int32 i = 0; i < 32; ++i)
		{
			const float A0 = UE_TWO_PI * i / 32.f, A1 = UE_TWO_PI * (i + 1) / 32.f;
			DrawLine(C.X + FMath::Cos(A0) * 22.f, C.Y + FMath::Sin(A0) * 22.f, C.X + FMath::Cos(A1) * 22.f, C.Y + FMath::Sin(A1) * 22.f, Reticle, 1.5f);
		}
		// A dot showing how hard the ship is turning.
		const FVector2D S = Controller.GetStick();
		DrawRect(Hud, C.X + S.X * 60.f - 2.f, C.Y - S.Y * 60.f - 2.f, 4.f, 4.f);
	}
	else
	{
		// Capital ships: the bow diamond. The turret count is in the Slate weapons panel.
		FVector2D Bow;
		if (Project(Ship->Position + Ship->Forward() * (Ship->Definition ? Ship->Definition->LengthMeters * 4.0 : 400.0), Bow))
		{
			DrawLine(Bow.X - 8.f, Bow.Y - 8.f, Bow.X + 8.f, Bow.Y + 8.f, FLinearColor(1.f, 0.8f, 0.3f, 0.8f));
			DrawLine(Bow.X - 8.f, Bow.Y + 8.f, Bow.X + 8.f, Bow.Y - 8.f, FLinearColor(1.f, 0.8f, 0.3f, 0.8f));
		}
	}

	// The locked target: a red box with name, distance, hull and shields, and an amber lead marker. Keep the crosshair
	// near the marker and the guns bend onto it. Torpedoes fired with a lock home on it.
	if (const FSimUnit* Lock = Pilot->GetLockedTarget())
	{
		FVector2D S;
		if (Project(Lock->Position, S))
		{
			const double Distance = FVector::Distance(Lock->Position, Ship->Position);
			const float Half = FMath::Clamp(static_cast<float>(4000.0 / FMath::Max(Distance, 1.0) * (Lock->Definition ? Lock->Definition->LengthMeters : 20.f) * 0.2f), 10.f, 160.f);
			const FLinearColor LockColor(1.f, 0.25f, 0.2f, 1.f);
			DrawLine(S.X - Half, S.Y - Half, S.X + Half, S.Y - Half, LockColor, 2.f);
			DrawLine(S.X - Half, S.Y + Half, S.X + Half, S.Y + Half, LockColor, 2.f);
			DrawLine(S.X - Half, S.Y - Half, S.X - Half, S.Y + Half, LockColor, 2.f);
			DrawLine(S.X + Half, S.Y - Half, S.X + Half, S.Y + Half, LockColor, 2.f);
			DrawText(FString::Printf(TEXT("%s  %.0f m"), *Lock->Definition->GetDisplayName(), Distance), LockColor, S.X + Half + 6.f, S.Y - Half, Font);
			DrawText(FString::Printf(TEXT("Hull %.0f  Shields %.0f"), Lock->CurrentHull, Lock->CurrentShields), LockColor, S.X + Half + 6.f, S.Y - Half + 14.f, Font);
		}
		if (!bCapital)
		{
			for (const TUniquePtr<FSimTurret>& Turret : Ship->Turrets)
			{
				if (!Turret || Turret->IsSecondaryWeapon() || Turret->GetCurrentTarget() != Lock) continue;
				FVector2D L;
				if (Project(Turret->ComputeLeadTargetPosition(), L))
				{
					const FLinearColor Amber(1.f, 0.7f, 0.15f, 1.f);
					DrawLine(L.X, L.Y - 7.f, L.X + 7.f, L.Y, Amber, 2.f);
					DrawLine(L.X + 7.f, L.Y, L.X, L.Y + 7.f, Amber, 2.f);
					DrawLine(L.X, L.Y + 7.f, L.X - 7.f, L.Y, Amber, 2.f);
					DrawLine(L.X - 7.f, L.Y, L.X, L.Y - 7.f, Amber, 2.f);
				}
				break;
			}
		}
	}

	// Collision warning, flashing over the crosshair.
	const double RealTime = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	if (Ship->bProximityWarning && FMath::Fmod(RealTime, 0.5) < 0.35)
	{
		DrawText(TEXT("!! COLLISION WARNING !!"), FLinearColor(1.f, 0.3f, 0.25f), C.X - 92.f, C.Y - 64.f, Font);
	}

	// The last order or refusal under the title.
	if (!Controller.GetStatus().IsEmpty()) DrawText(Controller.GetStatus(), FLinearColor(0.85f, 0.95f, 1.f, 0.9f), 12.f, 28.f, Font);
	DrawText(bCapital ? CapitalHelp : SmallCraftHelp, FLinearColor(0.6f, 0.7f, 0.8f, 0.9f), 12.f, H - 20.f, Font);
}

void ASuiHud::DrawPath(const FSimWorld& World, const ASuiPlayerController& Controller, const TArray<FVector>& Path, const FLinearColor& Color, float Thickness)
{
	// The predicted flight path. Parts hidden behind the planet are darker.
	const FVector CameraPosition = Controller.GetRig() ? Controller.GetRig()->GetCameraLocation() : FVector::ZeroVector;
	const bool bBodies = World.SpaceFrame.HasBodies();
	const FLinearColor Dim(Color.R * 0.22f, Color.G * 0.22f, Color.B * 0.22f, 1.f); // canvas lines ignore alpha
	for (int32 i = 1; i < Path.Num(); ++i)
	{
		const bool bBehindPlanet = bBodies && World.SpaceFrame.IsOccluded(CameraPosition, (Path[i - 1] + Path[i]) * 0.5);
		Line3D(Path[i - 1], Path[i], bBehindPlanet ? Dim : Color, Thickness);
	}
}

void ASuiHud::DrawOrderLines(ASuiPlayerController& Controller)
{
	const FSimWorld* World = Controller.GetSimWorld();
	if (!World) return;
	const double Alpha = Controller.GetInterpolationAlpha();
	for (const FSimUnit* Unit : Controller.GetSelection()->GetUnits())
	{
		if (Unit->FactionId != Controller.GetPlayerFaction()) continue;
		const FVector Position = FMath::Lerp(Unit->PreviousPosition, Unit->Position, Alpha);
		if (const FSimUnit* Target = Unit->GetOrderedTarget())
		{
			Line3D(Position, FMath::Lerp(Target->PreviousPosition, Target->Position, Alpha), AttackLineColor, 1.5f);
		}
		else if (const TArray<FVector>* Path = Controller.GetPredictedPath(*Unit))
		{
			DrawPath(*World, Controller, *Path, MoveLineColor, 1.5f);
		}
	}
}
