#include "SuiPlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "SUIControlModule.h"
#include "SimSquadron.h"
#include "SimTurret.h"
#include "SimTypes.h"
#include "SimWorld.h"
#include "SpaceFrame.h"
#include "SuiBattleView.h"
#include "SuiPointerGate.h"
#include "SuiSimSubsystem.h"
#include "SuiUnitActor.h"
#include "SuiUnits.h"
#include "UnrealClient.h"

namespace
{
	const FKey AbilityKeys[3] = { EKeys::Z, EKeys::C, EKeys::V };
	TAutoConsoleVariable<float> CVarStick(TEXT("sui.Mouse.Stick"), 100.f, TEXT("Flying a fighter: mouse counts to push the virtual stick to full deflection. Lower = more sensitive."));
	TAutoConsoleVariable<float> CVarStickReturn(TEXT("sui.Mouse.StickReturn"), 1.5f, TEXT("Flying a fighter: how fast the virtual stick drifts back to centre (0 = never)."));
	TAutoConsoleVariable<float> CVarLook(TEXT("sui.Mouse.Look"), 0.4f, TEXT("Flying a capital ship: look degrees per mouse count."));
}

bool ASuiPlayerController::PossessUnit(FSimUnit* Unit, bool bFromHangar)
{
	if (!EnsureBattle() || !Unit || Unit->FactionId != PlayerFaction) return false;
	// A craft parked in a hangar can only be flown by walking up to it, F in the bay, not from the command view.
	if (Unit->IsDockingOrDocked() && !bFromHangar)
	{
		Status = TEXT("That craft is in a hangar — go aboard its ship (B) and press F in the bay to fly it.");
		return false;
	}
	if (!Pilot->Possess(Unit)) return false;
	Orders->EndMoveDrag();
	Orders->CancelAbilityTargeting();
	EnterFlightView();
	Status = FString::Printf(TEXT("Flying the %s. P hands it back."), *Unit->Definition->GetDisplayName());
	return true;
}

void ASuiPlayerController::ReleaseUnit()
{
	if (!Pilot || !Pilot->IsFlying()) return;
	bDocked = false;
	const FVector Focus = Pilot->GetPossessed()->Position;
	Pilot->Release();
	ExitFlightView(Focus);
}

FSimUnit* ASuiPlayerController::FindBreachTarget(double RangeMeters) const
{
	if (!Pilot || !Pilot->IsFlying() || Sim == nullptr) return nullptr;
	const FSimUnit* Craft = Pilot->GetPossessed();
	if (Craft == nullptr) return nullptr;
	FSimUnit* Best = nullptr;
	double BestDistanceSquared = RangeMeters * RangeMeters;
	for (FSimUnit* Unit : Sim->GetSim().GetUnits())
	{
		if (Unit == nullptr || Unit == Craft || !Unit->IsAlive() || Unit->FactionId == PlayerFaction) continue;
		if (Unit->Definition == nullptr || Unit->Definition->Interior == nullptr || !Unit->IsHangarFunctional()) continue;
		FVector Dock = Unit->Position;
		for (const FSimHardpoint& Hardpoint : Unit->Hardpoints) { if (Hardpoint.Type == EHardpointType::Hangar && !Hardpoint.bIsDestroyed) { Dock = Unit->GetHardpointWorldPosition(Hardpoint); break; } }
		const double DSquared = FVector::DistSquared(Craft->Position, Dock);
		if (DSquared < BestDistanceSquared) { BestDistanceSquared = DSquared; Best = Unit; }
	}
	return Best;
}

bool ASuiPlayerController::ComputeLandingSpot(const FSimUnit& Craft, double RangeMeters, FSimUnit*& OutShip, FVector& OutSeatWorld, FQuat& OutSeatRotationWorld, bool& bOutBay) const
{
	// Land anywhere straight below the craft: it keeps its position and heading and drops onto whatever is beneath it,
	// a deck, a hangar floor or the ground. bOutBay means the whole craft will sit inside a hangar room, which is the only
	// place to get aboard from.
	bOutBay = false;
	OutShip = nullptr;
	if (Sim == nullptr || Craft.Definition == nullptr) return false;
	FSimWorld& World = Sim->GetSim();
	const double CraftHalfH = Craft.Definition->HeightMeters * 0.5;
	bool bFound = false;
	double BestDrop = RangeMeters; // distance down to the chosen surface. Nearest wins

	// Any ship with a deck or bay floor straight below the craft.
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (Unit == nullptr || Unit == &Craft || !Unit->IsAlive() || Unit->Definition == nullptr) continue;
		if (Unit->Squadron != nullptr || !Unit->IsCapitalShip()) continue;
		const FVector Local = Unit->InverseTransformPoint(Craft.Position); // the craft in this ship's frame
		double FloorZ = -TNumericLimits<double>::Max();
		Unit->Definition->ForEachPart(
			[&Local](const FVector& GMin, const FVector& GMax) { return Local.X >= GMin.X && Local.X <= GMax.X && Local.Y >= GMin.Y && Local.Y <= GMax.Y; },
			[&](const FVector& BoxC, const FVector& BoxH)
			{
				if (FMath::Abs(Local.X - BoxC.X) > BoxH.X || FMath::Abs(Local.Y - BoxC.Y) > BoxH.Y) return true; // not below the craft
				const double Top = BoxC.Z + BoxH.Z;
				if (Top <= Local.Z + 0.5 && Top > FloorZ) FloorZ = Top; // a surface below the craft
				return true;
			});
		if (FloorZ <= -TNumericLimits<double>::Max() * 0.5) continue; // nothing under the craft on this ship
		const double Drop = Local.Z - (FloorZ + CraftHalfH);
		if (Drop < -1.0 || Drop > BestDrop) continue;
		BestDrop = FMath::Max(0.0, Drop);
		bFound = true;
		OutShip = Unit;
		const FVector ShipUp = Unit->Up();
		const FVector SeatLocal(Local.X, Local.Y, FloorZ + CraftHalfH);
		OutSeatWorld = Unit->TransformPoint(SeatLocal);
		const FVector Flat = FVector::VectorPlaneProject(Craft.Forward(), ShipUp).GetSafeNormal();
		OutSeatRotationWorld = FRotationMatrix::MakeFromXZ(Flat.IsNearlyZero() ? Unit->Forward() : Flat, ShipUp).ToQuat();
		// In the bay means every corner of the craft, as it will sit, is inside the bay room.
		bOutBay = false;
		const FHangarBay& Bay = Unit->Definition->HangarBay;
		if (Bay.IsSet() && Craft.Definition != nullptr)
		{
			const FQuat SeatRotationLocal = (Unit->Rotation.Inverse() * OutSeatRotationWorld).GetNormalized();
			const FVector Half(Craft.Definition->LengthMeters * 0.5, Craft.Definition->WidthMeters * 0.5, CraftHalfH);
			bool bAllIn = true;
			for (int32 c = 0; c < 8 && bAllIn; ++c)
			{
				const FVector Corner(((c & 1) ? 1.0 : -1.0) * Half.X, ((c & 2) ? 1.0 : -1.0) * Half.Y, ((c & 4) ? 1.0 : -1.0) * Half.Z);
				bAllIn = Bay.RoomContains(SeatLocal + SeatRotationLocal.RotateVector(Corner), -0.5);
			}
			bOutBay = bAllIn;
		}
	}

	// The ground straight below, round maps.
	if (World.SpaceFrame.HasFrameBody())
	{
		const double Altitude = World.SpaceFrame.Altitude(Craft.Position);
		const double Drop = Altitude - CraftHalfH;
		if (Altitude >= 0.0 && Drop <= BestDrop)
		{
			bFound = true;
			OutShip = nullptr;
			bOutBay = false;
			const FVector Up = World.SpaceFrame.LocalUp(Craft.Position);
			const FVector Surface = Craft.Position - Up * Altitude;
			OutSeatWorld = Surface + World.SpaceFrame.LocalUp(Surface) * CraftHalfH;
			OutSeatRotationWorld = World.SpaceFrame.TangentFrame(Surface, Craft.Forward());
		}
	}
	return bFound;
}

void ASuiPlayerController::TryLand()
{
	if (!Pilot || !Pilot->IsFlying()) return;
	FSimUnit* Craft = Pilot->GetPossessed();
	if (Craft == nullptr) return;
	FSimUnit* Ship = nullptr;
	FVector SeatW;
	FQuat SeatRotationWorld;
	bool bBay = false;
	if (!ComputeLandingSpot(*Craft, 30.0, Ship, SeatW, SeatRotationWorld, bBay)) return;
	bDockedInBay = bBay;

	// Start the landing from here. FSimWorld::StepDocking does the rest.
	Craft->DockStartPosition = Craft->Position;
	Craft->DockStartRotation = Craft->Rotation;
	Craft->DockLandProgress = 0.f;
	if (Ship != nullptr)
	{
		Craft->DockShipId = Ship->Id;
		Craft->DockSeatLocal = Ship->InverseTransformPoint(SeatW);
		Craft->DockSeatRotation = (Ship->Rotation.Inverse() * SeatRotationWorld).GetNormalized();
		DockedShipId = Ship->Id;
	}
	else // on the ground: the seat is in world space
	{
		Craft->DockShipId = FSimEntityId();
		Craft->DockSeatLocal = SeatW;
		Craft->DockSeatRotation = SeatRotationWorld;
		DockedShipId = FSimEntityId();
	}
	Craft->bDockVia = false; // straight down onto what's below
	Craft->DockPhase = FSimUnit::EDock::Landing;
	bDocked = true;
	bChaseSnapped = false;
}

void ASuiPlayerController::BreachInto(FSimUnit* Target)
{
	if (Target == nullptr || Target->Definition == nullptr || !Pilot || !Pilot->IsFlying()) return;
	FSimUnit* Craft = Pilot->GetPossessed();
	if (Craft == nullptr) return;
	FSimWorld& World = Sim->GetSim();
	const int32 PartySize = (Craft->Definition && Craft->Definition->BoardingPartySize > 0) ? Craft->Definition->BoardingPartySize : 1;
	World.Commands.Enqueue(MakeShared<FBoardCommand>(World.Clock.CurrentTick + 1, Craft->Id, Target->Id, PlayerFaction, PartySize, /*bKeepCraft*/ false, /*bPossessFirstBoarder*/ true));
	Pilot->Release(); // the board command docks the craft next tick
	bDocked = false;
	AboardShipId = Target->Id;
	TrooperYawDegrees = 0.0;
	TrooperPitchDegrees = 0.f;
	bTrooperThirdPerson = false;
	EnterFlightView(); // keep the cursor captured for mouse look
	Status = FString::Printf(TEXT("Breaching the %s!  WASD, mouse look, left mouse fire, Tab switch, B/Backspace leave."), *Target->Definition->GetDisplayName());
}

void ASuiPlayerController::Disembark()
{
	bDocked = false;
	if (Sim == nullptr) return;
	FSimWorld& World = Sim->GetSim();
	FSimUnit* Craft = Pilot ? Pilot->GetPossessed() : nullptr;

	// Landed on a planet: get out on the ground with whoever rides along, a transport's squad or just the pilot of a
	// fighter. The sim puts them on the ground next tick.
	if (Craft && Craft->IsGroundDock())
	{
		const int32 Party = FMath::Max(1, Craft->Definition->BoardingPartySize); // the squad gets out once, after that only the pilot
		World.Commands.Enqueue(MakeShared<FGroundDisembarkCommand>(World.Clock.CurrentTick + 1, Craft->Id, PlayerFaction, Party, /*bPossessFirst*/ true));
		PendingGroundCraftId = Craft->Id;
		PendingGroundPoint = Craft->Position;
		PendingGroundSeconds = 0.f;
		if (Pilot) Pilot->Release();
		TrooperPitchDegrees = 0.f;
		bTrooperThirdPerson = false;
		EnterFlightView(); // capture the cursor for mouse look
		Status = TEXT("Out on the surface!   WASD, mouse, left mouse fire, Tab switch, F at your craft to get back in, B to command.");
		return;
	}

	FSimUnit* Ship = World.FindUnit(DockedShipId);
	if (Ship == nullptr || Ship->Definition == nullptr) { if (Pilot) Pilot->Release(); return; }

	// A ship can only be boarded from inside its hangar bay, never from its hull, whether it's the player's or the enemy's.
	if (!bDockedInBay)
	{
		bDocked = true; // stay in the craft
		Status = FString::Printf(TEXT("You're on the %s's hull — land IN its hangar bay to get aboard. SPACE to take off."), *Ship->Definition->GetDisplayName());
		return;
	}

	// A ship with no walkable interior yet: stay in the craft and say so.
	if (Ship->Definition->Interior == nullptr)
	{
		bDocked = true;
		Status = FString::Printf(TEXT("Landed in the %s's hangar bay. It has no walkable interior yet, so there's nowhere to go on foot. SPACE to take off."), *Ship->Definition->GetDisplayName());
		return;
	}

	if (Ship->FactionId == PlayerFaction)
	{
		// The player's own ship: step out beside the craft, which stays parked in the bay.
		if (Pilot) Pilot->Release();
		EnterInteriorOf(Ship, Craft);
		return;
	}

	// Enemy ship: the boarding party gets out and the craft stays parked.
	const int32 PartySize = (Craft && Craft->Definition && Craft->Definition->BoardingPartySize > 0) ? Craft->Definition->BoardingPartySize : 1;
	const FSimEntityId CraftId = Craft ? Craft->Id : FSimEntityId::Invalid();
	World.Commands.Enqueue(MakeShared<FBoardCommand>(World.Clock.CurrentTick + 1, CraftId, DockedShipId, PlayerFaction, PartySize, /*bKeepCraft*/ true, /*bPossessFirstBoarder*/ true));
	if (Pilot) Pilot->Release();
	AboardShipId = DockedShipId;
	TrooperYawDegrees = 0.0;
	TrooperPitchDegrees = 0.f;
	bTrooperThirdPerson = false;
	EnterFlightView(); // capture the cursor for mouse look
	Status = FString::Printf(TEXT("Boarding the %s!   WASD, mouse, left mouse fire, Tab switch, B to leave."), *Ship->Definition->GetDisplayName());
}

void ASuiPlayerController::LaunchFromHangar(bool bRequireHangarRoom)
{
	if (!IsAboard() || Sim == nullptr) { Status = TEXT("Go aboard a ship first (B)."); return; }
	FSimWorld& World = Sim->GetSim();
	FSimUnit* Ship = World.FindUnit(AboardShipId);
	FInteriorWorld* Interior = World.GetInterior(AboardShipId);
	if (Ship == nullptr || Ship->Definition == nullptr || Interior == nullptr) return;

	if (bRequireHangarRoom && !Interior->PlayerInRoom(TEXT("hangar_bay")))
	{
		Status = TEXT("Go to the hangar bay, walk up to a parked craft, and press F to get in.");
		return;
	}

	// The parked craft in this ship nearest the trooper.
	const FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	const FVector AvWorld = Avatar ? Ship->TransformPoint(Avatar->Position) : Ship->Position;
	FSimUnit* Craft = nullptr;
	double BestSquared = 45.0 * 45.0; // within about 45 m
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->FactionId != PlayerFaction) continue;
		if (!Unit->IsDocked() || Unit->DockShipId != Ship->Id || Unit->Definition == nullptr) continue;
		if (Unit->bIsPlayerControlled) continue; // someone is already in it
		const double DSquared = FVector::DistSquared(Unit->Position, AvWorld);
		if (DSquared < BestSquared) { BestSquared = DSquared; Craft = Unit; }
	}
	if (Craft == nullptr) { Status = TEXT("Walk up to an empty parked craft in the hangar bay to fly it out."); return; }

	// Get into the parked craft. It stays docked; SPACE launches it.
	World.Commands.Enqueue(MakeShared<FInteriorExitCommand>(World.Clock.CurrentTick + 1, AboardShipId, AboardShipId));
	AboardShipId = FSimEntityId::Invalid();
	if (PossessUnit(Craft, /*bFromHangar*/ true))
	{
		DockedShipId = Ship->Id;
		bDockedInBay = true; // F gets back out onto the hangar deck
		bDocked = true; // still docked, so SPACE launches it
		bChaseSnapped = false;
		Status = FString::Printf(TEXT("In the %s, parked in the bay.   SPACE to launch   ·   F to get out"), *Craft->Definition->GetDisplayName());
	}
}

void ASuiPlayerController::EnterFlightView()
{
	Stick = FVector2D::ZeroVector;
	bChaseSnapped = false;
	bHasAimPoint = false;
	SetCursorFree(false);
}

void ASuiPlayerController::ExitFlightView(const FVector& Focus)
{
	bHasAimPoint = false;
	Rig->FocusOn(Focus);
	SetCursorFree(true);
	ApplyCameraToPawn();
}

void ASuiPlayerController::SetCursorFree(bool bFree)
{
	bCursorFree = bFree;
	bShowMouseCursor = bFree;
	if (bFree)
	{
		FInputModeGameAndUI Mode;
		Mode.SetHideCursorDuringCapture(false);
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		SetInputMode(Mode);
	}
	else
	{
		FInputModeGameOnly Mode;
		Mode.SetConsumeCaptureMouseDown(false);
		SetInputMode(Mode);
	}
	// Flying: keep the mouse captured all the time so it steers without holding a button.
	if (ULocalPlayer* LP = GetLocalPlayer())
	{
		if (UGameViewportClient* VC = LP->ViewportClient)
		{
			VC->SetMouseCaptureMode(bFree ? EMouseCaptureMode::CaptureDuringMouseDown : EMouseCaptureMode::CapturePermanently);
			VC->SetMouseLockMode(bFree ? EMouseLockMode::DoNotLock : EMouseLockMode::LockAlways);
			VC->SetHideCursorDuringCapture(!bFree);
			if (FViewport* V = VC->Viewport)
			{
				V->CaptureMouse(!bFree);
				V->LockMouseToViewport(!bFree);
				V->ShowCursor(bFree);
			}
		}
	}
}

void ASuiPlayerController::UpdateFlight(float DeltaTime)
{
	// Died with nobody to take over: back to the command view, looking at where it happened.
	if (!Pilot->IsFlying())
	{
		ExitFlightView(ChaseLocation);
		Status = TEXT("Your ship was destroyed.");
		return;
	}
	if (KeyPressed(EKeys::P) || KeyPressed(EKeys::BackSpace))
	{
		ReleaseUnit();
		Status = TEXT("Back in command.");
		return;
	}
	if (KeyPressed(EKeys::O)) ToggleOutlines(); // UpdateHotkeys doesn't run while flying
	if (KeyPressed(EKeys::F3)) TogglePerfStats();

	// Fly over or into any ship and press SPACE to land on it. On a landed craft F gets out, boarding an enemy or joining
	// the player's own crew, and SPACE takes off. Landing only works once clear of the ship the craft launched from.
	FSimUnit* FlownCraft = Pilot->GetPossessed();
	if (bDocked)
	{
		const FSimWorld* W = GetSimWorld();
		const bool bGround = FlownCraft && FlownCraft->IsGroundDock();
		const FSimUnit* DockShip = (W && DockedShipId.IsValid()) ? W->FindUnit(DockedShipId) : nullptr;
		if (!bGround && (DockShip == nullptr || !DockShip->IsAlive() || DockShip->Definition == nullptr)) { bDocked = false; }
		else
		{
			const bool bSettled = FlownCraft && FlownCraft->IsDocked();
			const FString Where = bGround ? FString(TEXT("the surface")) : FString::Printf(TEXT("the %s"), *DockShip->Definition->GetDisplayName());
			Status = bSettled
				? FString::Printf(TEXT("Docked on %s.   SPACE to launch   ·   F to disembark"), *Where)
				: FString::Printf(TEXT("Landing on %s..."), *Where);
			if (bSettled && KeyPressed(EKeys::F)) { Disembark(); return; }
			if (bSettled && KeyPressed(EKeys::SpaceBar)) // take off with a little lift
			{
				if (FlownCraft && W)
				{
					const FVector Lift = bGround ? W->SpaceFrame.LocalUp(FlownCraft->Position) * 28.0 // up off the ground
					                             : FlownCraft->Forward() * 28.0; // nose out of the bay
					FlownCraft->Motor.SetVelocity(Lift);
					FlownCraft->DockPhase = FSimUnit::EDock::Launching;
					FlownCraft->LoadBoardingParty(); // a transport flies out with its squad
				}
				bDocked = false;
				bChaseSnapped = false; // snap the chase camera back onto the ship
			}
		}
	}
	else if (FlownCraft && (FlownCraft->DockPhase == FSimUnit::EDock::None || FlownCraft->DockPhase == FSimUnit::EDock::Launching)) // flying or just launched: can land again
	{
		FSimUnit* Ship = nullptr;
		FVector SeatW;
		FQuat SeatRotationWorld;
		bool bBay = false;
		if (ComputeLandingSpot(*FlownCraft, 30.0, Ship, SeatW, SeatRotationWorld, bBay))
		{
			Status = bBay ? FString::Printf(TEXT("Over the %s's hangar — SPACE to fly in and land"), *Ship->Definition->GetDisplayName())
			       : Ship  ? FString::Printf(TEXT("Over the %s — SPACE to land on its hull"), *Ship->Definition->GetDisplayName())
			               : FString(TEXT("Over the surface — SPACE to land"));
			if (KeyPressed(EKeys::SpaceBar)) TryLand();
		}
	}

	const bool bCapital = Pilot->GetScheme() == ESuiPilotScheme::Capital;
	const bool bFree = KeyDown(EKeys::LeftAlt) || KeyDown(EKeys::RightAlt);
	if (bFree != bCursorFree) SetCursorFree(bFree);

	float MouseX = 0.f, MouseY = 0.f;
	if (!bFree && !bDocked) GetInputMouseDelta(MouseX, MouseY);
	FSuiFlightInput In;
	if (bDocked)
	{
		if (FSimUnit* Parked = Pilot->GetPossessed()) Parked->Motor.Stop(); // parked: no flight input
	}
	else
	{
		In.ThrottleDelta = (KeyDown(EKeys::W) ? 1.f : 0.f) - (KeyDown(EKeys::S) ? 1.f : 0.f);
		In.bBoost = KeyDown(EKeys::LeftShift);
		In.bPrimaryFire = !bFree && KeyDown(EKeys::LeftMouseButton);
		In.bSecondaryFire = !bFree && KeyDown(EKeys::RightMouseButton);
		if (bCapital)
		{
			// Keys steer. The mouse looks around the ship and aims the turrets.
			const float LookSensitivity = CVarLook.GetValueOnGameThread();
			Pilot->Look(MouseX * LookSensitivity, -MouseY * LookSensitivity); // mouse up looks up
			if (KeyPressed(EKeys::MiddleMouseButton)) Pilot->RecentreLook();
			if (KeyPressed(EKeys::MouseScrollUp)) Pilot->ZoomLook(0.85f);
			if (KeyPressed(EKeys::MouseScrollDown)) Pilot->ZoomLook(1.18f);
			In.Yaw = (KeyDown(EKeys::D) ? 1.f : 0.f) - (KeyDown(EKeys::A) ? 1.f : 0.f);
			In.Pitch = (KeyDown(EKeys::R) ? 1.f : 0.f) - (KeyDown(EKeys::F) ? 1.f : 0.f);
			In.Roll = (KeyDown(EKeys::E) ? 1.f : 0.f) - (KeyDown(EKeys::Q) ? 1.f : 0.f);
			for (int32 Slot = 0; Slot < 3; ++Slot)
			{
				if (KeyPressed(AbilityKeys[Slot]) && !Pilot->UseAbility(Slot)) Status = TEXT("Lock a target first (T).");
			}
		}
		else
		{
			// The mouse pushes a virtual stick clamped to the unit circle, which drifts back to the centre by a fraction of its
			// deflection each tick. A steady mouse settles at a steady deflection, so slow movements still turn the craft.
			// StickReturn 0 makes it hold instead.
			const float CountsToFull = FMath::Max(1.f, CVarStick.GetValueOnGameThread());
			Stick += FVector2D(MouseX, MouseY) / CountsToFull;
			if (Stick.Size() > 1.0) Stick.Normalize();
			const float Return = CVarStickReturn.GetValueOnGameThread();
			if (Return > 0.f) Stick *= FMath::Max(0.f, 1.f - Return * DeltaTime);
			In.Yaw = Stick.X;
			In.Pitch = Stick.Y;
			In.Roll = (KeyDown(EKeys::D) ? 1.f : 0.f) - (KeyDown(EKeys::A) ? 1.f : 0.f);
			if (KeyPressed(EKeys::One)) { Pilot->SetWingmanStance(EWingmanStance::FollowMe); Status = TEXT("Wingmen: follow me."); }
			if (KeyPressed(EKeys::Two)) { Pilot->SetWingmanStance(EWingmanStance::AttackMyTarget); Status = TEXT("Wingmen: attack my target."); }
			if (KeyPressed(EKeys::Three)) { Pilot->SetWingmanStance(EWingmanStance::EngageAtWill); Status = TEXT("Wingmen: engage at will."); }
		}
	}

	// Chase camera, smoothed. Firmer for capital ships so the crosshair stays put.
	FSimUnit* Ship = Pilot->GetPossessed();
	const float Alpha = Sim->GetInterpolationAlpha();
	const FVector ShipPosition = FMath::Lerp(Ship->PreviousPosition, Ship->Position, static_cast<double>(Alpha));
	const FQuat ShipRotation = FQuat::Slerp(Ship->PreviousRotation, Ship->Rotation, Alpha);

	// Landed: a free orbit camera around the parked craft. Taking off snaps the chase camera back onto the ship.
	if (bDocked && Ship->IsDocked())
	{
		// Orbit in the craft's own frame, so it works whatever the surface's up.
		const FVector DeckUp = ShipRotation.GetUpVector();
		const FVector DeckForward = ShipRotation.GetForwardVector();
		const FVector DeckRight = ShipRotation.GetRightVector();
		if (!bLandedCameraReady) // start from where the landing left the camera, so there's no jump
		{
			const FVector Back = (ChaseLocation - ShipPosition).GetSafeNormal();
			const FVector Flat = (Back - DeckUp * FVector::DotProduct(Back, DeckUp)).GetSafeNormal();
			LandedCameraYawDegrees = FMath::RadiansToDegrees(FMath::Atan2(FVector::DotProduct(Flat, DeckRight), FVector::DotProduct(Flat, DeckForward)));
			LandedCameraPitchDegrees = 18.f;
			bLandedCameraReady = true;
		}
		float MouseDeltaX = 0.f, MouseDeltaY = 0.f;
		if (!bCursorFree) GetInputMouseDelta(MouseDeltaX, MouseDeltaY);
		LandedCameraYawDegrees += MouseDeltaX * 0.25f;
		LandedCameraPitchDegrees = FMath::Clamp(LandedCameraPitchDegrees - MouseDeltaY * 0.2f, -75.f, 80.f);
		const double Distance = Ship->BoundingRadius() * 2.6 + 14.0;
		const double Yaw = FMath::DegreesToRadians(LandedCameraYawDegrees), Pitch = FMath::DegreesToRadians(LandedCameraPitchDegrees);
		const FVector Horizontal = DeckForward * FMath::Cos(Yaw) + DeckRight * FMath::Sin(Yaw);
		const FVector Direction = (Horizontal * FMath::Cos(Pitch) + DeckUp * FMath::Sin(Pitch)).GetSafeNormal();
		ChaseLocation = ClearOfHulls(ShipPosition, ShipPosition + Direction * Distance, Ship);
		ChaseRotation = FRotationMatrix::MakeFromXZ((ShipPosition - ChaseLocation).GetSafeNormal(), DeckUp).ToQuat();
		bChaseSnapped = false; // re-snap onto the ship on launch
		if (APawn* P = GetPawn()) P->SetActorLocationAndRotation(SUI::ToWorld(ChaseLocation), ChaseRotation);
		SetControlRotation(ChaseRotation.Rotator());
		Pilot->Step(DeltaTime, FSuiFlightInput{}, nullptr); // parked: no input, but keep the pilot ticking
		return;
	}
	bLandedCameraReady = false;

	FVector WantPosition;
	FQuat WantRotation;
	Pilot->ChasePoseAt(ShipPosition, ShipRotation, WantPosition, WantRotation);
	if (!bChaseSnapped)
	{
		ChaseLocation = WantPosition;
		ChaseRotation = WantRotation;
		bChaseSnapped = true;
	}
	else
	{
		ChaseLocation = FMath::Lerp(ChaseLocation, WantPosition, 1.0 - FMath::Exp(-(bCapital ? 40.0 : 25.0) * DeltaTime));
		ChaseRotation = FQuat::Slerp(ChaseRotation, WantRotation, 1.f - FMath::Exp(-(bCapital ? 20.f : 12.f) * DeltaTime));
	}
	// Keep the chase camera above the planet's surface, so flying low never shows the planet from inside.
	if (const FSimWorld* W = GetSimWorld())
	{
		const FBattleSpace& Space = W->BattleSpace;
		if (Space.bHasPlanet)
		{
			const FVector FromCenter = ChaseLocation - Space.PlanetCenter;
			const double Gap = FromCenter.Size();
			const double MinimumCameraRadius = Space.PlanetRadius + 30.0; // a little above the surface
			if (Gap > 1e-3 && Gap < MinimumCameraRadius) ChaseLocation = Space.PlanetCenter + FromCenter / Gap * MinimumCameraRadius;
		}
	}
	// ...and out of every hull, so launching from a bay or flying past a capital ship never shows it from inside.
	ChaseLocation = ClearOfHulls(ShipPosition, ChaseLocation, Ship);
	if (APawn* P = GetPawn()) P->SetActorLocationAndRotation(SUI::ToWorld(ChaseLocation), ChaseRotation);
	SetControlRotation(ChaseRotation.Rotator());

	if (KeyPressed(EKeys::T)) LockTargetAhead();

	// Capital ships: turrets aim at the point under the crosshair.
	bHasAimPoint = bCapital;
	if (bCapital) AimPoint = FSuiPilot::ComputeAimPoint(Sim->GetSim(), ChaseLocation, ChaseRotation.GetForwardVector(), *Ship);
	Pilot->Step(DeltaTime, In, bHasAimPoint ? &AimPoint : nullptr);
}

FVector ASuiPlayerController::ClearOfHulls(const FVector& Pivot, const FVector& Want, const FSimUnit* Self) const
{
	const FSimWorld* W = GetSimWorld();
	if (W == nullptr) return Want;
	const FVector Boom = Want - Pivot;
	const double Length = Boom.Size();
	if (Length < 0.5) return Want;
	const FVector Direction = Boom / Length;
	// Ships whose bounding sphere reaches the boom.
	TArray<const FSimUnit*, TInlineAllocator<8>> Near;
	for (const FSimUnit* Unit : W->GetUnits())
	{
		if (Unit == nullptr || Unit == Self || !Unit->IsAlive() || Unit->Definition == nullptr || !Unit->bHitVolumeEnabled || Unit->Squadron != nullptr) continue;
		const double Along = FMath::Clamp(FVector::DotProduct(Unit->Position - Pivot, Direction), 0.0, Length);
		if (FVector::DistSquared(Pivot + Direction * Along, Unit->Position) <= FMath::Square(static_cast<double>(Unit->BoundingRadius()))) Near.Add(Unit);
	}
	if (Near.Num() == 0) return Want;
	constexpr double StepMeters = 1.0, Margin = 1.5;
	for (double Distance = StepMeters; Distance <= Length; Distance += StepMeters)
	{
		const FVector Point = Pivot + Direction * Distance;
		for (const FSimUnit* Unit : Near)
		{
			if (Unit->Definition->PointInAnyPart(Unit->InverseTransformPoint(Point)))
			{
				return Pivot + Direction * FMath::Max(0.5, Distance - StepMeters - Margin); // just short of the hull
			}
		}
	}
	return Want;
}

void ASuiPlayerController::LockTargetAhead()
{
	if (!IsFlying()) return;
	const FSimUnit* Locked = Pilot->LockBestTargetAhead(ChaseLocation, ChaseRotation.GetForwardVector());
	Status = Locked ? FString::Printf(TEXT("Locked: %s."), *Locked->Definition->GetDisplayName()) : FString(TEXT("Nothing to lock ahead."));
}
