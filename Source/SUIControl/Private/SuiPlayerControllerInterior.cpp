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
	// A close camera on the player's own trooper, for checking the gun in its hand. Registered at start-up so it's always there.
	TAutoConsoleVariable<int32> CVarSelfie(TEXT("sui.Interior.CamSelfie"), 0,
		TEXT("Third-person camera on your own trooper to check the held gun: 0 behind (normal), 1 in front, 2 from the right, 3 from the left."));
}

bool ASuiPlayerController::EnterInteriorOf(FSimUnit* Ship, const FSimUnit* BesideCraft)
{
	if (!EnsureBattle() || !Ship || Ship->Definition == nullptr || Ship->Definition->Interior == nullptr) return false;
	FSimWorld& World = Sim->GetSim();
	const bool bOwn = Ship->FactionId == PlayerFaction;
	FInteriorWorld* Existing = World.GetInterior(Ship->Id);
	// An enemy ship the player's boarding party is still fighting in: take control of one of the boarders again.
	if (!bOwn)
	{
		TArray<FInteriorUnit*> Mine = Existing ? Existing->CrewOfFaction(PlayerFaction) : TArray<FInteriorUnit*>();
		if (Mine.Num() == 0) return false; // no boarders inside
		AboardShipId = Ship->Id;
		TrooperYawDegrees = 0.0;
		TrooperPitchDegrees = 0.f;
		Orders->EndMoveDrag();
		Orders->CancelAbilityTargeting();
		World.Commands.Enqueue(MakeShared<FInteriorPossessCommand>(World.Clock.CurrentTick + 1, Ship->Id, Ship->Id, Mine[0]->Id));
		EnterFlightView();
		Status = FString::Printf(TEXT("Back with your boarding party on the %s.  WASD, mouse, left mouse fire, Tab switch, B to leave."), *Ship->Definition->GetDisplayName());
		return true;
	}
	const FSimEntityId CraftId = BesideCraft ? BesideCraft->Id : FSimEntityId::Invalid();
	World.Commands.Enqueue(MakeShared<FInteriorEnterCommand>(World.Clock.CurrentTick + 1, Ship->Id, Ship->Id, CraftId));
	AboardShipId = Ship->Id;
	TrooperYawDegrees = 0.0; // face the bow
	if (BesideCraft)
	{
		// Face the way the craft faces, as the sim does when it puts you beside it.
		const FVector Forward = Ship->InverseTransformDirection(BesideCraft->Forward());
		TrooperYawDegrees = FMath::RadiansToDegrees(FMath::Atan2(Forward.Y, Forward.X));
	}
	TrooperPitchDegrees = 0.f;
	Orders->EndMoveDrag();
	Orders->CancelAbilityTargeting();
	EnterFlightView(); // capture the cursor for mouse look
	Status = FString::Printf(TEXT("Aboard the %s.  WASD walk, mouse look, Shift run, V toggles view, B/Backspace leave."), *Ship->Definition->GetDisplayName());
	return true;
}

void ASuiPlayerController::ExitInterior()
{
	if (!IsAboard() || !Sim) return;
	FSimWorld& World = Sim->GetSim();
	FVector Focus = FVector::ZeroVector;
	if (const FSimUnit* Ship = World.FindUnit(AboardShipId)) Focus = Ship->Position;
	World.Commands.Enqueue(MakeShared<FInteriorExitCommand>(World.Clock.CurrentTick + 1, AboardShipId, AboardShipId));
	AboardShipId = FSimEntityId::Invalid();
	ExitFlightView(Focus);
	Status = TEXT("Back in command.");
}

bool ASuiPlayerController::UpdatePendingGround(float DeltaTime)
{
	if (!PendingGroundCraftId.IsValid() || Sim == nullptr) return false;
	FSimWorld& World = Sim->GetSim();
	PendingGroundSeconds += DeltaTime;
	const FSimEntityId SiteId = World.FindGroundSite(PendingGroundPoint);
	const FInteriorWorld* Ground = SiteId.IsValid() ? World.GetInterior(SiteId) : nullptr;
	if (const FInteriorUnit* Avatar = Ground ? Ground->GetPlayerAvatar() : nullptr)
	{
		AboardShipId = SiteId; // on foot on the ground
		TrooperYawDegrees = Avatar->FacingYawDegrees;
		PendingGroundCraftId = FSimEntityId::Invalid();
		return false;
	}
	if (PendingGroundSeconds > 2.f) // it never happened: back to command
	{
		PendingGroundCraftId = FSimEntityId::Invalid();
		ExitFlightView(PendingGroundPoint);
		Status = TEXT("Couldn't get out here.");
		return false;
	}
	return true;
}

void ASuiPlayerController::CycleSquadOrder()
{
	FSimWorld& World = Sim->GetSim();
	if (!World.IsGroundSite(AboardShipId)) return;
	GroundSquadOrder = static_cast<uint8>((GroundSquadOrder + 1) % 3);
	World.Commands.Enqueue(MakeShared<FGroundSquadOrderCommand>(World.Clock.CurrentTick + 1, AboardShipId, PlayerFaction, GroundSquadOrder));
	Status = FString::Printf(TEXT("Squad: %s   (G to change)"), *GetSquadOrderLabel());
}

FString ASuiPlayerController::GetSquadOrderLabel() const
{
	switch (GroundSquadOrder)
	{
	case 1: return TEXT("TAKE THE OBJECTIVE");
	case 2: return TEXT("FOLLOW ME");
	default: return TEXT("GUARD (stay where you are)");
	}
}

void ASuiPlayerController::GetBackIntoCraft()
{
	if (Sim == nullptr) return;
	FSimWorld& World = Sim->GetSim();
	const FInteriorWorld* Ground = World.GetInterior(AboardShipId);
	const FSimUnit* Anchor = World.FindUnit(AboardShipId);
	const FInteriorUnit* Avatar = Ground ? Ground->GetPlayerAvatar() : nullptr;
	if (Avatar == nullptr || Anchor == nullptr) return;
	const FVector AvWorld = Anchor->TransformPoint(Avatar->Position);
	// The player's own empty craft, landed here and within reach.
	FSimUnit* Craft = nullptr;
	double Best = FSimWorld::EmbarkReach;
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->FactionId != PlayerFaction || !Unit->IsGroundDock() || !Unit->IsDocked() || Unit->bIsPlayerControlled) continue;
		const double FromHull = FVector::Dist(Unit->Position, AvWorld) - static_cast<double>(Unit->BoundingRadius());
		if (FromHull <= Best) { Best = FromHull; Craft = Unit; }
	}
	if (Craft == nullptr) { Status = TEXT("Walk up to your landed craft to get back in (F)."); return; }

	const FSimEntityId SiteId = AboardShipId;
	World.Commands.Enqueue(MakeShared<FGroundEmbarkCommand>(World.Clock.CurrentTick + 1, Craft->Id, SiteId, Avatar->Id));
	World.Commands.Enqueue(MakeShared<FInteriorExitCommand>(World.Clock.CurrentTick + 1, SiteId, SiteId));
	AboardShipId = FSimEntityId::Invalid();
	if (PossessUnit(Craft, /*bFromHangar*/ true))
	{
		DockedShipId = FSimEntityId::Invalid();
		bDockedInBay = false;
		bDocked = true; // still docked on the ground, so SPACE takes off
		bChaseSnapped = false;
		Status = FString::Printf(TEXT("Back in the %s, on the ground.   SPACE to take off   ·   F to get out"), *Craft->Definition->GetDisplayName());
	}
}

void ASuiPlayerController::PossessCrew(int32 Index)
{
	if (!IsAboard() || Sim == nullptr) return;
	FSimWorld& World = Sim->GetSim();
	FInteriorWorld* Interior = World.GetInterior(AboardShipId);
	if (Interior == nullptr) return;
	TArray<FInteriorUnit*> Crew = Interior->CrewOfFaction(PlayerFaction); // the player's own people, even aboard an enemy ship
	if (Crew.Num() == 0) return;
	int32 Target;
	if (Index >= 0)
	{
		Target = Index % Crew.Num();
	}
	else
	{
		const FInteriorUnit* Current = Interior->GetPlayerAvatar();
		int32 CurrentIndex = INDEX_NONE;
		for (int32 i = 0; i < Crew.Num(); ++i) { if (Crew[i] == Current) { CurrentIndex = i; break; } }
		Target = (CurrentIndex + 1) % Crew.Num();
	}
	World.Commands.Enqueue(MakeShared<FInteriorPossessCommand>(World.Clock.CurrentTick + 1, AboardShipId, AboardShipId, Crew[Target]->Id));
	Status = FString::Printf(TEXT("Controlling crew %d / %d."), Target + 1, Crew.Num());
}

void ASuiPlayerController::UpdateTrooper(float DeltaTime)
{
	FSimWorld& World = Sim->GetSim();
	FSimUnit* Ship = World.FindUnit(AboardShipId);
	const bool bGround = World.IsGroundSite(AboardShipId); // on a planet, not aboard a ship
	if (Ship == nullptr || !Ship->IsAlive() || Ship->Definition == nullptr || (Ship->Definition->Interior == nullptr && !bGround))
	{
		ExitInterior(); // the ship is gone
		return;
	}
	if (KeyPressed(EKeys::B) || KeyPressed(EKeys::BackSpace)) { ExitInterior(); return; }

	FInteriorWorld* Interior = World.GetInterior(AboardShipId);
	if (Interior == nullptr) return; // the enter command hasn't run yet
	FInteriorUnit* AvatarCheck = Interior->GetPlayerAvatar();
	if (AvatarCheck == nullptr) return; // waiting for the enter command or mid-switch
	if (!AvatarCheck->bAlive)
	{
		// The player's trooper fell: take over another of their people aboard, or leave if nobody is left.
		FInteriorUnit* Next = nullptr;
		for (FInteriorUnit* Crew : Interior->CrewOfFaction(PlayerFaction))
		{
			if (Crew->bAlive && !Crew->bPlayerControlled) { Next = Crew; break; }
		}
		if (Next)
		{
			World.Commands.Enqueue(MakeShared<FInteriorPossessCommand>(World.Clock.CurrentTick + 1, AboardShipId, AboardShipId, Next->Id));
			Status = TEXT("Your crew member fell — taking over another.");
		}
		else
		{
			ExitInterior();
			Status = TEXT("Your boarding party was wiped out.");
		}
		return;
	}
	if (KeyPressed(EKeys::V)) bTrooperThirdPerson = !bTrooperThirdPerson;
	if (KeyPressed(EKeys::Tab)) PossessCrew(-1); // next crew member
	if (bGround && KeyPressed(EKeys::G)) CycleSquadOrder(); // guard / take the objective / follow me
	if (KeyPressed(EKeys::F)) { if (bGround) GetBackIntoCraft(); else LaunchFromHangar(true); return; } // F gets in a craft, the same key that gets out of one
	if (KeyPressed(EKeys::O)) ToggleOutlines();
	if (KeyPressed(EKeys::F3)) TogglePerfStats();
	// Show the player's own figure only in third person. In first person it would block the view.
	if (ASuiBattleView* V = View.Get()) V->SetInteriorAvatarHidden(!bTrooperThirdPerson);

	// Mouse look: yaw turns the trooper, pitch only tilts the camera. Mouse up looks up.
	float MouseX = 0.f, MouseY = 0.f;
	GetInputMouseDelta(MouseX, MouseY);
	constexpr float Sensitivity = 0.15f; // degrees per mouse count
	TrooperYawDegrees = FMath::UnwindDegrees(TrooperYawDegrees + MouseX * Sensitivity);
	TrooperPitchDegrees = FMath::Clamp(TrooperPitchDegrees + MouseY * Sensitivity, -80.f, 80.f);

	// WASD in the trooper's own frame.
	float Forward = 0.f, Right = 0.f;
	if (KeyDown(EKeys::W)) Forward += 1.f;
	if (KeyDown(EKeys::S)) Forward -= 1.f;
	if (KeyDown(EKeys::D)) Right += 1.f;
	if (KeyDown(EKeys::A)) Right -= 1.f;
	const bool bRun = KeyDown(EKeys::LeftShift) || KeyDown(EKeys::RightShift);
	const bool bFire = KeyDown(EKeys::LeftMouseButton); // aim-assisted
	const bool bSabotage = KeyDown(EKeys::E); // plant a charge in a system room
	World.Commands.Enqueue(MakeShared<FInteriorMoveCommand>(World.Clock.CurrentTick + 1, AboardShipId, AboardShipId, Forward, Right, bRun, TrooperYawDegrees, bFire, bSabotage));

	// Bridge capture: just stand on the bridge. Shown before the sabotage line.
	const FString ShipName = Ship->Definition ? Ship->Definition->GetDisplayName() : FString(TEXT("ship"));
	float CapProgress = 0.f;
	bool bCapContested = false, bCapOwn = false;
	FName SabotageSlot;
	float SabotageProgress = 0.f;
	bool bSabDestroyed = false;
	if (Interior->GetBridgeCaptureStatus(CapProgress, bCapContested, bCapOwn))
	{
		if (Interior->WasCaptured() && Ship->FactionId == PlayerFaction)
			Status = FString::Printf(TEXT("*** %s CAPTURED - it's yours! ***"), *ShipName);
		else if (bCapOwn)
			Status = bCapContested ? TEXT("Enemy on the bridge — defend it!") : TEXT("Your ship's bridge.");
		else if (bCapContested)
			Status = FString::Printf(TEXT("Bridge contested — clear the defenders to take the %s"), *ShipName);
		else
			Status = CapProgress > 0.f
				? FString::Printf(TEXT("Capturing the %s...  %d%%   (hold the bridge)"), *ShipName, FMath::RoundToInt(CapProgress * 100.f))
				: FString::Printf(TEXT("Stand on the bridge to capture the %s"), *ShipName);
	}
	// Sabotage prompt and progress in a system room, hold E.
	else if (Interior->GetSabotageStatus(SabotageSlot, SabotageProgress, bSabDestroyed))
	{
		if (bSabDestroyed)
			Status = FString::Printf(TEXT("*** %s DESTROYED ***  its hardpoint is down on the fleet HUD."), *SabotageSlot.ToString());
		else
			Status = SabotageProgress > 0.f
				? FString::Printf(TEXT("Sabotaging %s...  %d%%   (hold E)"), *SabotageSlot.ToString(), FMath::RoundToInt(SabotageProgress * 100.f))
				: FString::Printf(TEXT("Hold E to sabotage the %s"), *SabotageSlot.ToString());
	}
	else if (Interior->PlayerInRoom(TEXT("hangar_bay")))
	{
		Status = TEXT("In the hangar bay — walk up to a craft and press F to get in");
	}
	else if (const FInteriorWorld::FCapturePoint* Console = bGround ? Interior->ShieldConsoleInReach() : nullptr)
	{
		// At the console of a shield generator the player's side holds.
		const FSimUnit* Generator = World.FindUnit(Console->StructureId);
		const bool bLowered = Generator != nullptr && Generator->bShieldLowered;
		const float Progress = Interior->GetShieldConsoleProgress();
		Status = Progress > 0.f
			? FString::Printf(TEXT("%s the planetary shield...  %d%%   (hold E)"), bLowered ? TEXT("Raising") : TEXT("Lowering"), FMath::RoundToInt(Progress * 100.f))
			: bLowered ? TEXT("Shield generator console: the shield is LOWERED. Hold E to raise it.")
			           : TEXT("Shield generator console: hold E to lower the planetary shield, so your fleet can bombard.");
	}
	else if (bGround)
	{
		Status = TEXT("On the surface.   WASD, mouse, left mouse fire, Tab switch, F at your craft to get back in, B to command.");
	}

	// Camera: the trooper's ship-local pose carried into the world by the ship's interpolated transform.
	const float Alpha = Sim->GetInterpolationAlpha();
	const FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	const FVector AvLocal = Avatar->InterpolatedPosition(Alpha);
	const FVector ShipPosition = InterpolatedPosition(*Ship);
	const FQuat ShipRotation = FQuat::Slerp(Ship->PreviousRotation, Ship->Rotation, static_cast<double>(Alpha)).GetNormalized();

	const FVector EyeLocal = AvLocal + FVector(0.0, 0.0, 1.7); // eye height
	const double YawRadians = FMath::DegreesToRadians(TrooperYawDegrees);
	const double PitchRadians = FMath::DegreesToRadians(TrooperPitchDegrees);
	const FVector LookLocal(FMath::Cos(YawRadians) * FMath::Cos(PitchRadians), FMath::Sin(YawRadians) * FMath::Cos(PitchRadians), FMath::Sin(PitchRadians));

	FVector CameraLocal, FocusLocal;
	if (bTrooperThirdPerson)
	{
		FocusLocal = EyeLocal;
		if (const int32 Selfie = CVarSelfie.GetValueOnGameThread(); Selfie != 0)
		{
			// Level facing, ignoring look pitch, so the view stays on the chest and hands.
			const FVector Flat(FMath::Cos(YawRadians), FMath::Sin(YawRadians), 0.0);
			const FVector Beside(-Flat.Y, Flat.X, 0.0); // to the trooper's right
			if (Selfie == 1)
			{
				CameraLocal = EyeLocal + Flat * 2.5 - FVector(0.0, 0.0, 0.3); // in front, a little below the eyes
			}
			else
			{
				// Close beside the gun hand, or the other side, at hand height, a little ahead.
				FocusLocal = AvLocal + FVector(0.0, 0.0, 1.15) + Flat * 0.3;
				CameraLocal = FocusLocal + Beside * (Selfie == 2 ? 1.6 : -1.6) + Flat * 0.4 + FVector(0.0, 0.0, 0.15);
			}
		}
		else
		{
			CameraLocal = EyeLocal - LookLocal * 4.0 + FVector(0.0, 0.0, 1.2); // behind and a little above
		}
	}
	else
	{
		CameraLocal = EyeLocal;
		FocusLocal = EyeLocal + LookLocal;
	}
	const FVector CameraWorldSim = ShipPosition + ShipRotation.RotateVector(CameraLocal);
	const FVector FocusWorldSim = ShipPosition + ShipRotation.RotateVector(FocusLocal);
	const FVector UpWorld = ShipRotation.GetUpVector(); // the ship's own up
	const FQuat CameraRotation = FRotationMatrix::MakeFromXZ((FocusWorldSim - CameraWorldSim).GetSafeNormal(), UpWorld).ToQuat();
	if (APawn* P = GetPawn()) P->SetActorLocationAndRotation(SUI::ToWorld(CameraWorldSim), CameraRotation);
	SetControlRotation(CameraRotation.Rotator());
}
