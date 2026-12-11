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
	template <typename F>
	void ForEachController(UWorld* World, F&& Fn)
	{
		if (!World) return;
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (ASuiPlayerController* Controller = Cast<ASuiPlayerController>(It->Get())) Fn(*Controller);
		}
	}
	double Arg(const TArray<FString>& Args, int32 I, double Default) { return Args.IsValidIndex(I) ? FCString::Atod(*Args[I]) : Default; }

	FAutoConsoleCommandWithWorldAndArgs SelectCommand(TEXT("sui.Select"),
		TEXT("Selects your units: sui.Select all | ships | fighters | none"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugSelect(Args.Num() > 0 ? Args[0] : TEXT("ships")); });
		}));
	FAutoConsoleCommandWithWorldAndArgs MoveToCommand(TEXT("sui.Order.MoveTo"),
		TEXT("Moves the selection to a point round the planet: sui.Order.MoveTo <latitude> <longitude> <altitude m>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugMoveTo(Arg(Args, 0, 0), Arg(Args, 1, 0), Arg(Args, 2, 1500)); });
		}));
	FAutoConsoleCommandWithWorldAndArgs MoveToBodyCommand(TEXT("sui.Order.MoveToBody"),
		TEXT("Moves the selection to a point round any planet or moon: sui.Order.MoveToBody <body id> <latitude> <longitude> <altitude m>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugMoveToBody(Args.Num() > 0 ? Args[0] : FString(), Arg(Args, 1, 0), Arg(Args, 2, 0), Arg(Args, 3, 1500)); });
		}));
	FAutoConsoleCommandWithWorldAndArgs JumpOutCommand(TEXT("sui.JumpOut"),
		TEXT("The selected ships fly to the nearest jump point and leave the system (the J key)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugJumpOut(); });
		}));
	FAutoConsoleCommandWithWorldAndArgs FlyCommand(TEXT("sui.Fly"),
		TEXT("Takes the controls of one of your ships: sui.Fly fighter | frigate | carrier | any (sui.Fly off hands it back)"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugFly(Args.Num() > 0 ? Args[0] : TEXT("any")); });
		}));
	FAutoConsoleCommandWithWorldAndArgs LockCommand(TEXT("sui.Pilot.Lock"), TEXT("While flying: locks the target ahead (the T key)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugLock(); });
		}));
	FAutoConsoleCommandWithWorldAndArgs InteriorCommand(TEXT("sui.Interior.Enter"), TEXT("Go aboard a ship with an interior (the selected one, or the first owned). sui.Interior.Enter off leaves."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugEnterInterior(Args.Num() > 0 ? Args[0] : TEXT("any")); });
		}));
	FAutoConsoleCommandWithWorld InteriorExitCommand(TEXT("sui.Interior.Exit"), TEXT("Leave a ship's interior (back to the fleet view)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.ExitInterior(); });
		}));
	FAutoConsoleCommandWithWorld InteriorViewCommand(TEXT("sui.Interior.View"), TEXT("Toggle first/third person while aboard (the V key)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.ToggleTrooperView(); });
		}));
	FAutoConsoleCommandWithWorldAndArgs InteriorPossessCommand(TEXT("sui.Interior.Possess"), TEXT("Switch control to another crew member aboard (the Tab key). Optional index; no arg = the next one."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const int32 Index = Args.Num() > 0 ? FCString::Atoi(*Args[0]) : -1;
			ForEachController(World, [Index](ASuiPlayerController& PC) { PC.PossessCrew(Index); });
		}));
	FAutoConsoleCommandWithWorldAndArgs InteriorSpawnEnemiesCommand(TEXT("sui.Interior.SpawnEnemies"), TEXT("Drop a squad of enemy marines into the ship you're aboard, to start a firefight (P2). Optional count (default 6)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const int32 Count = Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 6;
			ForEachController(World, [Count](ASuiPlayerController& PC) { PC.DebugSpawnInteriorEnemies(Count); });
		}));
	FAutoConsoleCommandWithWorld BoardCommand(TEXT("sui.Board"), TEXT("While flying near an enemy ship with a hangar and an interior, breach it and deploy a boarding party (the B key)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugBoard(); });
		}));
	FAutoConsoleCommandWithWorld SabotageCommand(TEXT("sui.Interior.Sabotage"), TEXT("Instantly finish sabotaging the ship system room you're standing in (P4; hold E does it over a few seconds)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugSabotage(); });
		}));
	FAutoConsoleCommandWithWorld CaptureCommand(TEXT("sui.Interior.Capture"), TEXT("Instantly seize the enemy ship you're aboard by finishing the bridge hold (P5a; stand in the bridge first - hold E does it over a few seconds)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugCapture(); });
		}));
	FAutoConsoleCommandWithWorld EnemyBoardCommand(TEXT("sui.Board.Enemy"), TEXT("Have an enemy carrier launch a boarding party at one of your boardable ships (P5b slice A). The real battle's AI does this on its own; this is a sandbox trigger so you can watch it."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugEnemyBoard(); });
		}));
	FAutoConsoleCommandWithWorld InteriorLaunchCommand(TEXT("sui.Interior.Launch"), TEXT("Take a troop transport out of the ship's hangar and fly it (the G key in the hangar bay; this console form launches from anywhere aboard)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.LaunchFromHangar(false); });
		}));
	FAutoConsoleCommandWithWorldAndArgs AttackCommand(TEXT("sui.Order.Attack"), TEXT("Orders the selection to attack the nearest enemy ship (right-click an enemy)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugAttack(); });
		}));
	FAutoConsoleCommandWithWorldAndArgs LaunchCommand(TEXT("sui.Order.Launch"), TEXT("Selected carriers start or stop launching their fighters and bombers (the L key)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { if (PC.GetOrders()) PC.GetOrders()->ToggleLaunching(PC.CommandableSelection()); });
		}));
	FAutoConsoleCommandWithWorldAndArgs FollowCommand(TEXT("sui.Camera.Follow"), TEXT("The camera follows the first selected unit: sui.Camera.Follow [distance m] (no distance keeps the current zoom)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const double Distance = Args.Num() > 0 ? FCString::Atod(*Args[0]) : -1.0;
			ForEachController(World, [Distance](ASuiPlayerController& PC) { PC.DebugFollowSelection(Distance); });
		}));
	FAutoConsoleCommandWithWorldAndArgs GlobeCommand(TEXT("sui.Camera.Globe"), TEXT("Toggles the whole-planet view (the G key)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugToggleGlobe(); });
		}));
	FAutoConsoleCommandWithWorldAndArgs SystemCommand(TEXT("sui.Camera.System"), TEXT("Flies out to the whole-system view, or back (the M key)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugToggleSystemView(); });
		}));
	FAutoConsoleCommandWithWorldAndArgs FlyToCommand(TEXT("sui.Camera.FlyTo"),
		TEXT("Flies the camera to a planet or moon, as a double-click on it does: sui.Camera.FlyTo <body id> [latitude] [longitude]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugFlyToBody(Args.Num() > 0 ? Args[0] : FString(), Arg(Args, 1, 0), Arg(Args, 2, 0)); });
		}));
	FAutoConsoleCommandWithWorldAndArgs ViewCommand(TEXT("sui.Camera.View"),
		TEXT("Puts the camera over a point round the planet: sui.Camera.View <latitude> <longitude> <altitude m> [pitch] [distance m]"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugView(Arg(Args, 0, 0), Arg(Args, 1, 0), Arg(Args, 2, 1500), Arg(Args, 3, 35), Arg(Args, 4, 2000)); });
		}));
	FAutoConsoleCommandWithWorldAndArgs CameraBayCommand(TEXT("sui.Camera.Bay"),
		TEXT("Debug: frame a ship from ship-local coords: sui.Camera.Bay <camX camY camZ> [tgtX tgtY tgtZ] [part of a ship id, e.g. venator] (defaults frame your Dreadnought's bay)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugCameraBay(Args); });
		}));
	FAutoConsoleCommandWithWorldAndArgs InteriorGotoCommand(TEXT("sui.Interior.Goto"),
		TEXT("Debug: put your trooper in a room of the ship you're aboard: sui.Interior.Goto hangar_bay (or bridge, engine_room, ...)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const FString Room = Args.Num() > 0 ? Args[0] : FString(TEXT("hangar_bay"));
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugInteriorGoto(Room); });
		}));
	FAutoConsoleCommandWithWorldAndArgs CameraFreeCommand(TEXT("sui.Camera.Free"),
		TEXT("Debug: place the free camera at an absolute world point looking at another: sui.Camera.Free <camX camY camZ> <lookX lookY lookZ> (sim metres)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugCameraFree(Args); });
		}));
	FAutoConsoleCommandWithWorldAndArgs GroundOrderCommand(TEXT("sui.Ground.Order"),
		TEXT("Your squad's order on the ground (the G key): sui.Ground.Order 0 = guard, 1 = take the objective, 2 = follow me"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugSquadOrder(FMath::RoundToInt(Arg(Args, 0, 1))); });
		}));
	FAutoConsoleCommandWithWorldAndArgs GroundLandCommand(TEXT("sui.Ground.Land"),
		TEXT("Sets a transport of yours down on the battle's planet/moon and gets you out on foot with its squad: sui.Ground.Land <latitude> <longitude>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugGroundLand(Arg(Args, 0, 0), Arg(Args, 1, 0)); });
		}));
	FAutoConsoleCommandWithWorldAndArgs ParkInCommand(TEXT("sui.Pilot.ParkIn"),
		TEXT("Lands the craft you're flying on the hangar floor of a ship, as if you had flown in: sui.Pilot.ParkIn <part of a ship id, e.g. acclamator>"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC) { PC.DebugParkIn(Args.Num() > 0 ? Args[0] : FString()); });
		}));
	FAutoConsoleCommandWithWorld GetOutCommand(TEXT("sui.Pilot.GetOut"), TEXT("Gets out of the craft you landed, the same as F."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			ForEachController(World, [](ASuiPlayerController& PC) { PC.DebugGetOut(); });
		}));
	FAutoConsoleCommandWithWorldAndArgs ReinforceCommand(TEXT("sui.Reinforce"),
		TEXT("Calls in a reinforcement for your side: sui.Reinforce <definitionId> [latitude] [longitude] (no lat/lon drops at your drop-zone centre)"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			ForEachController(World, [&](ASuiPlayerController& PC)
			{
				PC.DebugReinforce(Args.Num() > 0 ? Args[0] : FString(), Args.Num() > 1 ? Arg(Args, 1, 0) : TNumericLimits<double>::Max(), Arg(Args, 2, 0));
			});
		}));
}

void ASuiPlayerController::DebugSelect(const FString& What)
{
	if (!EnsureBattle()) return;
	if (What == TEXT("none")) { Selection->Clear(); return; }
	TArray<FSimUnit*> Units;
	for (FSimUnit* Unit : Sim->GetSim().GetUnits())
	{
		if (!Unit->IsAlive() || Unit->FactionId != PlayerFaction || !Unit->Definition) continue;
		const bool bSmall = Unit->Squadron != nullptr || SuiSim::IsSmallCraft(Unit->Definition->ShipClass);
		if (What == TEXT("all") || (What == TEXT("fighters") && bSmall) || (What == TEXT("ships") && !bSmall)) Units.Add(Unit);
	}
	Selection->SelectMany(Units, false);
	Status = FString::Printf(TEXT("Selected %d."), Units.Num());
}

void ASuiPlayerController::DebugMoveTo(double LatitudeDeg, double LongitudeDeg, double Altitude)
{
	if (!EnsureBattle()) return;
	const FSimWorld& World = Sim->GetSim();
	const FVector Target = World.SpaceFrame.HasFrameBody()
		? FSpaceFrame::SurfaceToWorld(World.SpaceFrame.GetPrimary(), LatitudeDeg, LongitudeDeg, Altitude)
		: FVector(LatitudeDeg, LongitudeDeg, Altitude);
	Orders->IssueMove(CommandableSelection(), Target, false);
	Status = FString::Printf(TEXT("Move to %.0f, %.0f."), LatitudeDeg, LongitudeDeg);
}

void ASuiPlayerController::DebugMoveToBody(const FString& BodyId, double LatitudeDeg, double LongitudeDeg, double Altitude)
{
	if (!EnsureBattle()) return;
	const FSimWorld& World = Sim->GetSim();
	const FCelestialBody* Body = World.SpaceFrame.GetBodies().FindByPredicate([&BodyId](const FCelestialBody& Each) { return Each.Id == FName(*BodyId); });
	if (Body == nullptr) { Status = FString::Printf(TEXT("No body called '%s' on this map."), *BodyId); return; }
	Orders->IssueMove(CommandableSelection(), FSpaceFrame::SurfaceToWorld(*Body, LatitudeDeg, LongitudeDeg, Altitude), false);
	Status = FString::Printf(TEXT("Move to %s at %.0f, %.0f."), *BodyId, LatitudeDeg, LongitudeDeg);
}

void ASuiPlayerController::DebugJumpOut()
{
	if (EnsureBattle()) Status = Orders->IssueJumpOut(CommandableSelection());
}

void ASuiPlayerController::DebugFollowSelection(double DistanceMeters)
{
	if (!EnsureBattle()) return;
	const TArray<FSimUnit*>& Units = Selection->GetUnits();
	Rig->SetFollowUnit(Units.Num() > 0 ? Units[0] : nullptr);
	if (DistanceMeters > 0.0) Rig->SetDistance(DistanceMeters); // close in on the hull
}

void ASuiPlayerController::DebugToggleGlobe()
{
	if (EnsureBattle()) Rig->ToggleGlobeView();
}

void ASuiPlayerController::DebugToggleSystemView()
{
	if (EnsureBattle()) Rig->ToggleSystemView();
}

void ASuiPlayerController::DebugFlyToBody(const FString& BodyId, double LatitudeDeg, double LongitudeDeg)
{
	if (!EnsureBattle()) return;
	const TArray<FCelestialBody>& Bodies = Sim->GetSim().SpaceFrame.GetBodies();
	const int32 Index = Bodies.IndexOfByPredicate([&](const FCelestialBody& Body) { return Body.Id.ToString().Contains(BodyId); });
	if (Index == INDEX_NONE) { Status = FString::Printf(TEXT("No body called %s."), *BodyId); return; }
	Rig->FlyToBody(Index, FSpaceFrame::SurfaceToWorld(Bodies[Index], LatitudeDeg, LongitudeDeg, 0.0));
}

void ASuiPlayerController::DebugView(double LatitudeDeg, double LongitudeDeg, double Altitude, double Pitch, double Distance)
{
	if (!EnsureBattle()) return;
	const FSimWorld& World = Sim->GetSim();
	if (!World.SpaceFrame.HasFrameBody()) return;
	const FCelestialBody& Body = World.SpaceFrame.GetPrimary();
	const FVector Pivot = FSpaceFrame::SurfaceToWorld(Body, LatitudeDeg, LongitudeDeg, Altitude);
	Rig->SetViewToward(Pivot, FSpaceFrame::SurfaceToWorld(Body, LatitudeDeg, LongitudeDeg + 30.0, Altitude), Pitch, Distance);
	ApplyCameraToPawn();
}

void ASuiPlayerController::DebugBoard()
{
	if (FSimUnit* Target = FindBreachTarget(400.0)) BreachInto(Target); // wider range for the console command
	else Status = TEXT("No boardable enemy ship nearby.");
}

void ASuiPlayerController::DebugSabotage()
{
	if (!IsAboard() || Sim == nullptr) { Status = TEXT("Go aboard a ship first (B)."); return; }
	FInteriorWorld* Interior = Sim->GetSim().GetInterior(AboardShipId);
	if (Interior == nullptr) return;
	FName Slot;
	float Progress = 0.f;
	bool bDestroyed = false;
	if (!Interior->GetSabotageStatus(Slot, Progress, bDestroyed)) { Status = TEXT("Stand in a system room (bridge / engine / shield) to sabotage."); return; }
	if (bDestroyed) { Status = FString::Printf(TEXT("The %s is already destroyed."), *Slot.ToString()); return; }
	Interior->DebugCompleteSabotage();
	Status = FString::Printf(TEXT("Charge planted - %s DESTROYED!"), *Slot.ToString());
}

void ASuiPlayerController::DebugCapture()
{
	if (!IsAboard() || Sim == nullptr) { Status = TEXT("Go aboard an enemy ship first (B)."); return; }
	FSimWorld& World = Sim->GetSim();
	FInteriorWorld* Interior = World.GetInterior(AboardShipId);
	const FSimUnit* Ship = World.FindUnit(AboardShipId);
	if (Interior == nullptr || Ship == nullptr) return;
	if (Ship->FactionId == PlayerFaction) { Status = TEXT("That's already your ship."); return; }
	if (!Interior->IsBridgeRoom(Interior->RoomIndexAt(Interior->GetPlayerAvatar() ? Interior->GetPlayerAvatar()->Position : FVector::ZeroVector)))
	{
		Status = TEXT("Stand on the bridge to capture the ship.");
		return;
	}
	Interior->DebugCaptureBridge();
}

void ASuiPlayerController::DebugEnemyBoard()
{
	if (Sim == nullptr) { Status = TEXT("No battle running."); return; }
	FSimWorld& World = Sim->GetSim();
	FSimUnit* Target = nullptr; // one of the player's ships that can be boarded
	FSimUnit* Carrier = nullptr; // an enemy carrier with a working hangar
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->Definition == nullptr) continue;
		if (Unit->FactionId == PlayerFaction) { if (Target == nullptr && FSimWorld::IsBoardable(*Unit)) Target = Unit; }
		else if (Carrier == nullptr && Unit->Hangar != nullptr && Unit->Hangar->IsOperational()) Carrier = Unit;
	}
	if (Carrier == nullptr) { Status = TEXT("No enemy carrier with a hangar to launch boarders from."); return; }
	if (Target == nullptr) { Status = TEXT("You have no boardable ship (one with an interior + hangar) for them to board."); return; }
	Status = World.LaunchBoardingCraft(*Carrier, *Target) != nullptr
		? FString::Printf(TEXT("Enemy boarding shuttle inbound to the %s — defend it!"), *Target->Definition->GetDisplayName())
		: TEXT("Couldn't launch the enemy boarding craft.");
}

void ASuiPlayerController::DebugParkIn(const FString& ShipName)
{
	if (!Pilot || !Pilot->IsFlying() || Sim == nullptr) { Status = TEXT("Fly a craft first (select it, P)."); return; }
	FSimUnit* Craft = Pilot->GetPossessed();
	FSimUnit* Ship = nullptr;
	for (FSimUnit* Unit : Sim->GetSim().GetUnits())
	{
		if (Unit == Craft || !Unit->IsAlive() || Unit->Definition == nullptr || !Unit->Definition->HangarBay.IsSet()) continue;
		if (!ShipName.IsEmpty() && !Unit->Definition->Id.ToString().Contains(ShipName)) continue;
		Ship = Unit;
		break;
	}
	if (Ship == nullptr || Craft->Definition == nullptr) { Status = FString::Printf(TEXT("No ship with a hangar matches '%s'."), *ShipName); return; }

	// Try spots along the bay until one is clear floor, a belly door is a hole in the middle of some bays.
	const FHangarBay& Bay = Ship->Definition->HangarBay;
	const double Floor = Bay.Center.Z - Bay.HalfExtent.Z;
	for (const double Along : { 0.0, 0.5, -0.5, 0.8, -0.8 })
	{
		const FVector Local(Bay.Center.X + Along * Bay.HalfExtent.X, Bay.Center.Y, Floor + Craft->Definition->HeightMeters * 0.5 + 2.0);
		Craft->Position = Ship->TransformPoint(Local);
		Craft->Rotation = Ship->Rotation;
		Craft->Motor.SetVelocity(Ship->GetVelocity());
		FSimUnit* Below = nullptr;
		FVector Seat;
		FQuat SeatRotation;
		bool bInBay = false;
		if (ComputeLandingSpot(*Craft, 30.0, Below, Seat, SeatRotation, bInBay) && Below == Ship && bInBay)
		{
			TryLand();
			return;
		}
	}
	Status = FString::Printf(TEXT("Couldn't find clear floor in the %s's hangar."), *Ship->Definition->GetDisplayName());
}

void ASuiPlayerController::DebugGetOut()
{
	const FSimUnit* Craft = Pilot ? Pilot->GetPossessed() : nullptr;
	if (bDocked && Craft && Craft->IsDocked()) Disembark();
}

void ASuiPlayerController::DebugGroundLand(double LatitudeDeg, double LongitudeDeg)
{
	if (!EnsureBattle() || Sim == nullptr) return;
	FSimWorld& World = Sim->GetSim();
	if (!World.SpaceFrame.HasFrameBody()) { Status = TEXT("No planet in this battle to land on."); return; }
	const FShipDefinition* Definition = World.Content.Find<FShipDefinition>(TEXT("ship.transport.shuttle"));
	if (Definition == nullptr) return;
	if (IsAboard()) ExitInterior();
	if (Pilot && Pilot->IsFlying()) ReleaseUnit();
	// A transport landed there with its squad, as if the player had flown it down and pressed SPACE...
	const FCelestialBody& Body = World.SpaceFrame.GetPrimary();
	const FVector Surface = FSpaceFrame::SurfaceToWorld(Body, LatitudeDeg, LongitudeDeg, 0.0);
	const FVector Up = (Surface - Body.Position).GetSafeNormal();
	const FVector Seat = Surface + Up * (Definition->HeightMeters * 0.5);
	const FQuat Rotation = World.SpaceFrame.TangentFrame(Seat, Body.GetOrientation().RotateVector(FVector::ZAxisVector));
	FSimUnit* Craft = World.SpawnUnit(*Definition, PlayerFaction, Seat, Rotation);
	if (Craft == nullptr) return;
	Craft->SetFireStance(EFireStance::HoldFire);
	Craft->LoadBoardingParty();
	Craft->DockShipId = FSimEntityId();
	Craft->DockSeatLocal = Seat;
	Craft->DockSeatRotation = Rotation;
	Craft->DockPhase = FSimUnit::EDock::Docked;
	// ...then F: everyone out, the player first.
	World.Commands.Enqueue(MakeShared<FGroundDisembarkCommand>(World.Clock.CurrentTick + 1, Craft->Id, PlayerFaction, FMath::Max(1, Definition->BoardingPartySize), /*bPossessFirst*/ true));
	PendingGroundCraftId = Craft->Id;
	PendingGroundPoint = Seat;
	PendingGroundSeconds = 0.f;
	TrooperPitchDegrees = 0.f;
	bTrooperThirdPerson = false;
	EnterFlightView();
	Status = TEXT("Out on the surface!   WASD, mouse, left mouse fire, Tab switch, F at your craft to get back in, B to command.");
}

void ASuiPlayerController::DebugSquadOrder(int32 Order)
{
	if (!Sim) return;
	GroundSquadOrder = static_cast<uint8>((FMath::Clamp(Order, 0, 2) + 2) % 3); // CycleSquadOrder moves it on by one
	CycleSquadOrder();
}

void ASuiPlayerController::DebugEnterInterior(const FString& What)
{
	if (What.Equals(TEXT("off"), ESearchCase::IgnoreCase)) { ExitInterior(); return; }
	if (!EnsureBattle()) return;
	for (FSimUnit* Unit : CommandableSelection()) { if (EnterInteriorOf(Unit)) return; }
	for (FSimUnit* Unit : Sim->GetSim().GetUnits())
	{
		if (Unit->FactionId == PlayerFaction && Unit->Squadron == nullptr && Unit->Definition && Unit->Definition->Interior && EnterInteriorOf(Unit)) return;
	}
	Status = TEXT("No ship with an interior to board.");
}

void ASuiPlayerController::DebugSpawnInteriorEnemies(int32 Count)
{
	if (!IsAboard() || Sim == nullptr) { Status = TEXT("Go aboard a ship first (B)."); return; }
	const int32 N = Sim->GetSim().SpawnInteriorEnemies(AboardShipId, FMath::Clamp(Count, 1, 24));
	Status = FString::Printf(TEXT("%d enemy marines boarded!"), N);
}

void ASuiPlayerController::DebugFly(const FString& What)
{
	if (!EnsureBattle()) return;
	if (What == TEXT("off")) { ReleaseUnit(); return; }
	for (FSimUnit* Unit : Sim->GetSim().GetUnits())
	{
		if (!Unit->IsAlive() || Unit->FactionId != PlayerFaction || !Unit->Definition || !Unit->CanBePossessed()) continue;
		if (Unit->IsDockingOrDocked()) continue; // parked in a hangar: fly it from inside
		const FString Id = Unit->Definition->Id.ToString();
		const bool bMatch = What == TEXT("any") || (What == TEXT("fighter") && (Unit->Squadron || SuiSim::IsSmallCraft(Unit->Definition->ShipClass)))
			|| (What != TEXT("fighter") && Id.Contains(What));
		if (bMatch && PossessUnit(Unit)) return;
	}
	Status = FString::Printf(TEXT("No %s to fly."), *What);
}

void ASuiPlayerController::DebugInteriorGoto(const FString& RoomId)
{
	if (!Sim || !IsAboard()) { Status = TEXT("Not aboard a ship."); return; }
	FInteriorWorld* Interior = Sim->GetSim().GetInterior(AboardShipId);
	FInteriorUnit* Me = Interior ? Interior->GetPlayerAvatar() : nullptr;
	const FInteriorRoom* Room = Interior ? Interior->GetLayout().FindRoom(FName(*RoomId)) : nullptr;
	if (Me == nullptr || Room == nullptr) { Status = FString::Printf(TEXT("No room '%s' here."), *RoomId); return; }
	// The middle of the room, or the nearest walkable spot, a belly hangar's middle is its door.
	FVector P(Room->Center.X, Room->Center.Y, Room->FloorZ());
	for (int32 Try = 1; Try <= 60 && !Interior->IsWalkable(P); ++Try)
	{
		const double Step = (Try + 1) / 2 * 2.0 * ((Try % 2) ? 1.0 : -1.0);
		P = FVector(Room->Center.X + Step, Room->Center.Y, Room->FloorZ());
	}
	Me->Position = Me->PreviousPosition = FVector(P.X, P.Y, Interior->FloorAt(P.X, P.Y));
	Status = FString::Printf(TEXT("Moved to %s."), *RoomId);
}

void ASuiPlayerController::DebugCameraFree(const TArray<FString>& Args)
{
	if (!EnsureBattle()) return;
	FSuiRtsCameraRig* RigPtr = GetRig();
	if (RigPtr == nullptr) return;
	auto A = [&](int32 i) { return Args.IsValidIndex(i) ? FCString::Atod(*Args[i]) : 0.0; };
	const FVector CameraWorld(A(0), A(1), A(2));
	const FVector TargetWorld(A(3), A(4), A(5));
	RigPtr->SetCameraWorld(CameraWorld, TargetWorld);
	Status = FString::Printf(TEXT("Cam free: at (%.0f,%.0f,%.0f)"), CameraWorld.X, CameraWorld.Y, CameraWorld.Z);
}

void ASuiPlayerController::DebugCameraBay(const TArray<FString>& Args)
{
	if (!EnsureBattle()) return;
	FSuiRtsCameraRig* RigPtr = GetRig();
	if (RigPtr == nullptr) return;
	// A 7th argument names the ship, part of its id: "sui.Camera.Bay -60 -260 10 25 -80 -35 venator". Without it, the player's
	// first ship with an interior.
	FSimUnit* Ship = nullptr;
	const FString NameFilter = Args.IsValidIndex(6) ? Args[6] : FString();
	if (NameFilter == TEXT("ground"))
	{
		// "ground" frames the first ground site, with Z up off the planet.
		for (const auto& Pair : Sim->GetSim().GetInteriors())
		{
			if (Pair.Value->IsGround()) { Ship = Sim->GetSim().FindUnit(Pair.Key); break; }
		}
	}
	else for (FSimUnit* Unit : Sim->GetSim().GetUnits())
	{
		if (!Unit->IsAlive() || !Unit->Definition) continue;
		const bool bMatch = NameFilter.IsEmpty() ? (Unit->FactionId == PlayerFaction && Unit->Definition->Interior != nullptr) : Unit->Definition->Id.ToString().Contains(NameFilter);
		if (bMatch) { Ship = Unit; break; }
	}
	if (Ship == nullptr) { Status = TEXT("No such ship to frame."); return; }
	auto Argument = [&](int32 i, double Fallback) { return Args.IsValidIndex(i) ? FCString::Atod(*Args[i]) : Fallback; };
	const FVector CameraOffset(Argument(0, -40), Argument(1, -300), Argument(2, 70)); // default: off the port side, above and aft
	const FVector TargetOffset(Argument(3, 48), Argument(4, -60), Argument(5, 7)); // default: the hangar
	const FVector CameraWorld = Ship->Position + Ship->Rotation.RotateVector(CameraOffset);
	const FVector TargetWorld = Ship->Position + Ship->Rotation.RotateVector(TargetOffset);
	// Yaw and pitch are measured in the camera rig's frame, which near a planet is levelled to the ground, so settle the
	// rig on the target first.
	RigPtr->SetView(TargetWorld, 0.0, 0.0, FVector::Dist(TargetWorld, CameraWorld));
	const FVector Direction = RigPtr->GetFrame().UnrotateVector((TargetWorld - CameraWorld).GetSafeNormal());
	const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X));
	const double Pitch = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(-Direction.Z, -1.0, 1.0)));
	RigPtr->SetView(TargetWorld, Yaw, Pitch, FVector::Dist(TargetWorld, CameraWorld));
	Status = FString::Printf(TEXT("Cam bay: yaw %.0f pitch %.0f dist %.0f"), Yaw, Pitch, FVector::Dist(TargetWorld, CameraWorld));
}

void ASuiPlayerController::DebugLock() { LockTargetAhead(); }

void ASuiPlayerController::DebugAttack()
{
	if (!EnsureBattle()) return;
	FSimWorld& World = Sim->GetSim();
	const FVector Centre = Selection->Num() > 0 ? Selection->GetCenter() : FVector::ZeroVector;
	FSimUnit* Best = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (!Unit->IsAlive() || Unit->FactionId == PlayerFaction || Unit->Squadron) continue;
		const double DistanceSquared = FVector::DistSquared(Unit->Position, Centre);
		if (DistanceSquared < BestDistance) { BestDistance = DistanceSquared; Best = Unit; }
	}
	if (Best)
	{
		Orders->IssueAttack(CommandableSelection(), Best->Id, NAME_None, false);
		Status = FString::Printf(TEXT("Attack %s."), *Best->Definition->GetDisplayName());
	}
	else
	{
		Status = TEXT("No enemy to attack.");
	}
}

void ASuiPlayerController::DebugReinforce(const FString& DefinitionId, double LatitudeDeg, double LongitudeDeg)
{
	if (!EnsureBattle() || DefinitionId.IsEmpty()) { Status = TEXT("sui.Reinforce <definitionId> [latitude] [longitude]"); return; }
	Reinforcement->SetPlayerFaction(PlayerFaction);
	const FSimWorld& World = Sim->GetSim();
	const int32 Home = World.Reinforcements.HomeJumpPoint(PlayerFaction);
	if (Home == INDEX_NONE) { Status = TEXT("This map has no jump points."); return; }
	const FVector Center = World.Reinforcements.JumpPointCenter(Home);
	FVector Target = Center;
	if (LatitudeDeg != TNumericLimits<double>::Max() && World.SpaceFrame.HasFrameBody())
	{
		const FCelestialBody& Body = World.SpaceFrame.GetPrimary();
		const double Altitude = FVector::Distance(Center, Body.Position) - Body.Radius;
		Target = FSpaceFrame::SurfaceToWorld(Body, LatitudeDeg, LongitudeDeg, Altitude);
	}
	Reinforcement->RequestDrop(FName(*DefinitionId), Target);
	Status = Reinforcement->GetLastMessage();
}
