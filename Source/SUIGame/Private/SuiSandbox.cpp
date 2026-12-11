#include "SuiSandbox.h"
#include "SUIGameModule.h"
#include "SimSquadron.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SpaceFrame.h"
#include "SphereMath.h"
#include "SuiBattleView.h"
#include "SuiDefinitions.h"
#include "SuiPilot.h"
#include "SuiPlayerController.h"
#include "SuiRtsCameraRig.h"
#include "SuiSelection.h"

namespace
{
	const FName Rep(TEXT("faction.republic"));
	const FName Sep(TEXT("faction.separatist"));

	// The scenarios were laid out with x right, y up, z forward. This turns that into Unreal axes.
	FVector FromUnity(double X, double Y, double Z) { return FVector(Z, X, Y); }
	// A heading around +Y in that layout is a heading around +Z here.
	FQuat YawRotation(double YawDegrees) { return SimMath::AngleAxis(YawDegrees, FVector::ZAxisVector); }

	// How high over the body the scenarios are laid out, inside the orbit band.
	constexpr double SpotAltitude = 1800.0;

	const TArray<FString> CombatScenarios = {
		TEXT("1  Frigate duel"),
		TEXT("2  Battleship vs two frigates (arcs)"),
		TEXT("3  Bomber torpedo run (shield bypass)"),
		TEXT("4  Fire stances")
	};
	const TArray<FString> SquadronScenarios = {
		TEXT("1  Carrier vs carrier"),
		TEXT("2  Bomber strike on frigates"),
		TEXT("3  Stress: 10 vs 10 squadrons"),
		TEXT("4  Target load: 60 ships + 40 squadrons")
	};
	const TArray<FString> PossessionScenarios = {
		TEXT("1  Fighter defence (select the leader, press P)"),
		TEXT("2  Boarding (board your ship -> G launch transport -> fly into the enemy; or fly the parked transport in)"),
		TEXT("3  Planet landing (your Dreadnought over a planet: launch a craft, fly down, SPACE to land on the ground)"),
		TEXT("4  Carrier landing practice (select the X-wing, P to fly, up into a belly door, SPACE to land)"),
		TEXT("5  Planetary shield (your fleet near the enemy outpost, no enemy fleet)"),
		TEXT("6  Shield console (the generator is yours, your fleet over one enemy gun under your dome)"),
	};
	const TArray<FString> MovementScenarios = { TEXT("Formation flight (Alt+1/2/3 waypoints)") };
	const TArray<FString> VisualSwapScenarios = { TEXT("Visual swap (Tab art, Alt+1..6 focus)"), TEXT("Every carrier in a row (hangar check)"),
		TEXT("Every fighter in a row, all yours (Space flies the row out and back, sui.Fly <name> flies one)") };
	const TArray<FString> NoScenarios;
}

FSuiSandbox::FSuiSandbox(FSimWorld& InWorld, ASuiPlayerController* InPC, ASuiBattleView* InView, const FBattleMapDefinition* InMap)
	: World(InWorld), PC(InPC), View(InView), Map(InMap)
{
	DestroyedHandle = World.Events.OnUnitDestroyed.AddRaw(this, &FSuiSandbox::HandleDestroyed);
}

FSuiSandbox::~FSuiSandbox()
{
	World.Events.OnUnitDestroyed.Remove(DestroyedHandle);
}

ESuiSandbox FSuiSandbox::Parse(const FString& Name)
{
	const FString N = Name.ToLower();
	if (N == TEXT("combat")) return ESuiSandbox::Combat;
	if (N == TEXT("squadrons") || N == TEXT("squadron")) return ESuiSandbox::Squadrons;
	if (N == TEXT("possession")) return ESuiSandbox::Possession;
	if (N == TEXT("movement")) return ESuiSandbox::Movement;
	if (N == TEXT("visualswap") || N == TEXT("visual")) return ESuiSandbox::VisualSwap;
	return ESuiSandbox::None;
}

FString FSuiSandbox::ShortName(ESuiSandbox Sandbox)
{
	switch (Sandbox)
	{
	case ESuiSandbox::Combat:     return TEXT("combat");
	case ESuiSandbox::Squadrons:  return TEXT("squadrons");
	case ESuiSandbox::Possession: return TEXT("possession");
	case ESuiSandbox::Movement:   return TEXT("movement");
	case ESuiSandbox::VisualSwap: return TEXT("visualswap");
	default:                      return TEXT("none");
	}
}

uint32 FSuiSandbox::NextTick() const { return World.Clock.CurrentTick + 1; }

void FSuiSandbox::Enter(ESuiSandbox Sandbox, int32 InScenario)
{
	Current = Sandbox;
	if (View.IsValid()) View->SetVisualSet(MapVisualSet());
	bMismatchedArt = false;
	LoadScenario(InScenario);
}

void FSuiSandbox::ClearField()
{
	if (ASuiPlayerController* Controller = PC.Get())
	{
		if (Controller->IsFlying()) Controller->ReleaseUnit();
		if (FSuiSelection* Sel = Controller->GetSelection()) Sel->Clear();
	}
	Republic.Reset();
	Separatist.Reset();
	AllShips.Reset();
	CombatBombers = nullptr;
	PlayerSquadron = nullptr;
	GuardedFrigate = nullptr;
	World.ResetForScenario(/*bFlat*/ true); // frees every unit, so no FSimUnit* can be kept past here
	if (Map)
	{
		// The battle itself without its starting fleets: both sides, jump points, reinforcements, the bodies and the outpost.
		// Only nobody can win.
		World.Match.Begin(*Map, /*bStartingFleets*/ false);
		World.Match.KeepPlaying();
	}
	PlaceScenarioSpot();
	if (View.IsValid()) View->BuildEnvironment(Map);
}

void FSuiSandbox::PlaceScenarioSpot()
{
	SpotOrigin = FVector::ZeroVector;
	SpotRotation = FQuat::Identity;
	const TArray<FCelestialBody>& Bodies = World.SpaceFrame.GetBodies();
	if (!World.SpaceFrame.HasFrameBody() || Bodies.Num() == 0) return;
	// The sunniest place well round the curve from the outpost, so its guns can't see the scenario over the horizon.
	const FCelestialBody& Body = Bodies[0];
	const FVector TowardSun = Map ? -Map->GetSunDirection() : FVector::ZAxisVector;
	const FVector Outpost = Body.SurfaceSites.Num() > 0
		? (FSpaceFrame::SurfaceToWorld(Body, Body.SurfaceSites[0].LatitudeDeg, Body.SurfaceSites[0].LongitudeDeg, 0.0) - Body.Position).GetSafeNormal()
		: FVector::ZeroVector;
	constexpr double FarFromOutpost = 0.17; // cos 80 degrees
	double BestLatitude = 0.0, BestLongitude = 0.0, BestSun = -2.0;
	for (int32 Latitude = -30; Latitude <= 30; Latitude += 30)
	{
		for (int32 Longitude = -180; Longitude < 180; Longitude += 30)
		{
			const FVector Up = (FSpaceFrame::SurfaceToWorld(Body, Latitude, Longitude, 0.0) - Body.Position).GetSafeNormal();
			const double Sun = FVector::DotProduct(Up, TowardSun);
			if (FVector::DotProduct(Up, Outpost) > FarFromOutpost || Sun <= BestSun) continue;
			BestSun = Sun;
			BestLatitude = Latitude;
			BestLongitude = Longitude;
		}
	}
	SpotOrigin = FSpaceFrame::SurfaceToWorld(Body, BestLatitude, BestLongitude, SpotAltitude);
	SpotRotation = World.SpaceFrame.TangentFrame(SpotOrigin, Body.GetOrientation().RotateVector(FVector::ZAxisVector));
}

FQuat FSuiSandbox::FrameAt(double UnityX, double UnityZ) const
{
	const TArray<FCelestialBody>& Bodies = World.SpaceFrame.GetBodies();
	if (!World.SpaceFrame.HasFrameBody() || Bodies.Num() == 0) return SpotRotation;
	const FVector Across = SpotRotation.RotateVector(FromUnity(UnityX, 0.0, UnityZ));
	const double Length = Across.Size();
	const double Radius = FVector::Distance(SpotOrigin, Bodies[0].Position);
	if (Length < 1e-6 || Radius < 1.0) return SpotRotation;
	// Tip the frame over the curve by the angle that distance covers at the spot's height.
	const FVector Axis = FVector::CrossProduct(SpotRotation.GetUpVector(), Across / Length);
	return (FQuat(Axis, Length / Radius) * SpotRotation).GetNormalized();
}

FVector FSuiSandbox::Place(double UnityX, double UnityY, double UnityZ) const
{
	const TArray<FCelestialBody>& Bodies = World.SpaceFrame.GetBodies();
	if (!World.SpaceFrame.HasFrameBody() || Bodies.Num() == 0) return SpotOrigin + SpotRotation.RotateVector(FromUnity(UnityX, UnityY, UnityZ));
	const double Radius = FVector::Distance(SpotOrigin, Bodies[0].Position);
	return Bodies[0].Position + FrameAt(UnityX, UnityZ).GetUpVector() * (Radius + UnityY);
}

FQuat FSuiSandbox::Heading(double UnityX, double UnityZ, double YawDegrees) const
{
	return (FrameAt(UnityX, UnityZ) * YawRotation(YawDegrees)).GetNormalized();
}

FName FSuiSandbox::MapVisualSet() const
{
	return Map && !Map->DefaultVisualSet.IsNone() ? Map->DefaultVisualSet : FName(TEXT("visualset.greybox"));
}

const FSimUnit* FSuiSandbox::FindShieldGenerator() const
{
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->IsAlive() && Unit->Definition && Unit->Definition->PlanetaryShieldRadius > 0.f) return Unit;
	}
	return nullptr;
}

FSimUnit* FSuiSandbox::SpawnShip(const TCHAR* DefinitionId, FName Faction, double UnityX, double UnityY, double UnityZ, double YawDegrees)
{
	FSimUnit* Unit = World.SpawnUnit(FName(DefinitionId), Faction, Place(UnityX, UnityY, UnityZ), Heading(UnityX, UnityZ, YawDegrees));
	if (Unit == nullptr)
	{
		UE_LOG(LogSUIGame, Error, TEXT("[Sandbox] missing ship '%s'."), DefinitionId);
		return nullptr;
	}
	(Faction == Rep ? Republic : Separatist).Add(Unit);
	AllShips.Add(Unit);
	return Unit;
}

void FSuiSandbox::ParkFighters(FSimUnit& Ship, int32 Count)
{
	const FShipDefinition* Fighter = World.Content.Find<FShipDefinition>(TEXT("ship.fighter.dagger"));
	for (int32 Index = 0; Fighter && Index < Count; ++Index)
	{
		if (FSimUnit* Craft = World.ParkCraft(Ship, *Fighter)) { Republic.Add(Craft); AllShips.Add(Craft); }
	}
}

FSimSquadron* FSuiSandbox::SpawnSquadron(const TCHAR* DefinitionId, FName Faction, double UnityX, double UnityY, double UnityZ, const FVector& Direction, FSimHangar* Hangar)
{
	const FSquadronDefinition* Definition = World.Content.Find<FSquadronDefinition>(FName(DefinitionId));
	if (Definition == nullptr)
	{
		UE_LOG(LogSUIGame, Error, TEXT("[Sandbox] missing squadron '%s'."), DefinitionId);
		return nullptr;
	}
	const FVector Position = Place(UnityX, UnityY, UnityZ);
	FSimSquadron* Squadron = World.CreateSquadron(*Definition, Faction, Position, FrameAt(UnityX, UnityZ).RotateVector(Direction), Hangar);
	if (Squadron && Hangar == nullptr) Squadron->OrderPatrol(Position); // no carrier: hold this area
	return Squadron;
}

void FSuiSandbox::LoadScenario(int32 OneBased)
{
	const int32 Count = FMath::Max(1, ScenarioNames().Num());
	Scenario = FMath::Clamp(OneBased, 1, Count);
	ClearField();

	switch (Current)
	{
	case ESuiSandbox::Combat:
		switch (Scenario)
		{
		case 1:
			SpawnShip(TEXT("ship.frigate.lancer"), Rep, 0, 0, -350, 90);
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, 0, 0, 350, 90);
			Frame(0, 0, 0, 90, 30, 1300);
			break;
		case 2:
			SpawnShip(TEXT("ship.battleship.dreadnought"), Rep, -600, 0, 0, 90);
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, 500, 0, -300, -90);
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, 500, 80, 300, -90);
			Frame(0, 0, 0, 0, 30, 1800);
			break;
		case 3:
		{
			// A bomber squadron rather than loose ships, so it flies proper torpedo runs. It holds until Space sends it in.
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, 0, 0, 0, -90);
			const FVector Approach = FromUnity(1800, -40, 0).GetSafeNormal(); // from the bombers toward the frigate
			CombatBombers = SpawnSquadron(TEXT("squadron.bomber.broadsword"), Rep, -1800, 40, 0, Approach, nullptr);
			if (CombatBombers) CombatBombers->OrderEscort(); // hold until Space orders the run
			Frame(-700, 0, 0, 0, 30, 2600);
			break;
		}
		case 4:
			SpawnShip(TEXT("ship.frigate.lancer"), Rep, 0, 0, -350, 90);
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, 0, 0, 350, 90);
			Frame(0, 0, 0, 90, 30, 1300);
			break;
		}
		// Everyone holds fire at first so there is time to look around - scenario 4: return fire.
		SetStance(Republic, Scenario == 4 ? EFireStance::ReturnFire : EFireStance::HoldFire);
		SetStance(Separatist, EFireStance::HoldFire);
		SelectRepublic();
		if (Scenario == 3 && CombatBombers && CombatBombers->Leader()) // select the bomber leader
		{
			if (ASuiPlayerController* Controller = PC.Get())
			{
				if (FSuiSelection* Sel = Controller->GetSelection()) Sel->Select(CombatBombers->Leader());
			}
		}
		break;

	case ESuiSandbox::Squadrons:
		switch (Scenario)
		{
		case 1:
			SpawnShip(TEXT("ship.carrier.venator"), Rep, 0, 0, -2500, 0);
			SpawnShip(TEXT("ship.corvette.crusader"), Rep, 400, 50, -2100, 0);
			SpawnShip(TEXT("ship.carrier.venator"), Sep, 0, 0, 2500, 180);
			SpawnShip(TEXT("ship.corvette.crusader"), Sep, -400, 50, 2100, 180);
			Focus(0, 0, 0, 5000);
			break;
		case 2:
		{
			FSimUnit* Carrier = SpawnShip(TEXT("ship.carrier.venator"), Rep, 0, 0, -3500, 0);
			FSimHangar* Hangar = Carrier ? Carrier->Hangar.Get() : nullptr;
			if (Hangar) Hangar->bAutoLaunch = false; // a scripted strike instead of a steady launch
			SpawnSquadron(TEXT("squadron.bomber.broadsword"), Rep, -150, 100, -2900, FVector::ForwardVector, Hangar);
			SpawnSquadron(TEXT("squadron.bomber.broadsword"), Rep, 150, 100, -2900, FVector::ForwardVector, Hangar);
			SpawnSquadron(TEXT("squadron.fighter.dagger"), Rep, 0, 200, -2800, FVector::ForwardVector, Hangar);
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, -300, 0, 1200, 180);
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, 300, 0, 1300, 180);
			SpawnShip(TEXT("ship.corvette.crusader"), Sep, 0, 60, 900, 180);
			Focus(0, 0, -800, 4500);
			break;
		}
		case 3:
			for (int32 i = 0; i < 10; ++i)
			{
				const TCHAR* Type = i < 7 ? TEXT("squadron.fighter.dagger") : TEXT("squadron.bomber.broadsword");
				const double X = (i - 4.5) * 300.0;
				SpawnSquadron(Type, Rep, X, (i % 3) * 120.0, -1300, FVector::ForwardVector, nullptr);
				SpawnSquadron(Type, Sep, -X, (i % 3) * 120.0, 1300, -FVector::ForwardVector, nullptr);
			}
			SpawnShip(TEXT("ship.frigate.lancer"), Rep, -600, -150, -2200, 0);
			SpawnShip(TEXT("ship.frigate.lancer"), Rep, 600, -150, -2200, 0);
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, -600, -150, 2200, 180);
			SpawnShip(TEXT("ship.frigate.lancer"), Sep, 600, -150, 2200, 180);
			Focus(0, 0, 0, 4500);
			break;
		case 4:
			SpawnTargetLoad(Rep, -1.0);
			SpawnTargetLoad(Sep, 1.0);
			Focus(0, 0, 0, 9000);
			break;
		}
		break;

	case ESuiSandbox::Possession:
		BombersKilled = 0;
		FlownCraftIds.Reset();
		if (Scenario == 2)
		{
			// Boarding: the player's Dreadnought with craft parked in its hangar - go aboard, walk to the hangar, fly one out - and an
			// enemy Dreadnought to board.
			FSimUnit* PlayerDread = SpawnShip(TEXT("ship.battleship.dreadnought"), Rep, 0, 0, -400, 0);
			SpawnShip(TEXT("ship.battleship.dreadnought"), Sep, 0, 0, 400, 180);
			// An enemy carrier that sends a boarding party at the player with sui.Board.Enemy. Auto-launch is off so it doesn't flood
			// this quiet scene with fighters.
			if (FSimUnit* EnemyCarrier = SpawnShip(TEXT("ship.carrier.venator"), Sep, 700, 0, 1000, 180))
			{
				if (EnemyCarrier->Hangar) EnemyCarrier->Hangar->bAutoLaunch = false;
			}
			FSimUnit* Transport = nullptr;
			if (PlayerDread)
			{
				// Its own transport, as every ship with a hangar and an interior has, and two fighters beside it.
				Transport = World.EnsureDeckTransport(*PlayerDread);
				ParkFighters(*PlayerDread, 2);

				// Nobody shoots at first. The fight starts when the player flies over.
				SetStance(Republic, EFireStance::HoldFire);
				SetStance(Separatist, EFireStance::HoldFire);

				// Frame the hangar door from the port side, looking in with a little aft angle.
				const FVector HangarWorld = PlayerDread->Position + PlayerDread->Rotation.RotateVector(PlayerDread->Definition->HangarBay.MouthCenterLocal());
				const FVector LookIntoBay = PlayerDread->Rotation.RotateVector(FVector(0.35, 1, 0).GetSafeNormal());
				if (ASuiPlayerController* Controller = PC.Get())
				{
					if (FSuiSelection* Sel = Controller->GetSelection()) { Sel->Clear(); if (Transport) Sel->Select(Transport); }
					if (FSuiRtsCameraRig* Rig = Controller->GetRig()) Rig->SetViewToward(HangarWorld, LookIntoBay, 6.0, 95.0);
				}
			}
			break;
		}
		if (Scenario == 3)
		{
			// Planet landing: the player's Dreadnought low over the battle's moon. Go aboard, fly a craft out, descend and press SPACE
			// to land on the ground.
			if (!World.SpaceFrame.HasFrameBody())
			{
				UE_LOG(LogSUIGame, Warning, TEXT("[Sandbox] planet landing needs a map with a planet."));
				break;
			}
			const FVector DreadPosition = SpotOrigin - SpotRotation.GetUpVector() * (SpotAltitude - 700.0); // 700 m up
			const FQuat DreadRotation = SpotRotation; // level with the surface
			FSimUnit* PlayerDread = World.SpawnUnit(TEXT("ship.battleship.dreadnought"), Rep, DreadPosition, DreadRotation);
			if (PlayerDread)
			{
				Republic.Add(PlayerDread); AllShips.Add(PlayerDread);
				FSimUnit* Transport = World.EnsureDeckTransport(*PlayerDread);
				ParkFighters(*PlayerDread, 2);
				SetStance(Republic, EFireStance::HoldFire);

				if (ASuiPlayerController* Controller = PC.Get())
				{
					if (FSuiSelection* Sel = Controller->GetSelection()) { Sel->Clear(); if (Transport) Sel->Select(Transport); }
					if (FSuiRtsCameraRig* Rig = Controller->GetRig())
						Rig->SetViewToward(DreadPosition, -SpotRotation.GetUpVector(), 18.0, 1600.0);
				}
			}
			break;
		}
		if (Scenario == 4)
		{
			// Carrier landing practice: an enemy Acclamator and the player's Venator standing still, nobody shooting or launching, and
			// the player's X-wing below them. Fly up into either belly door and land. In the Republic Venator F goes aboard.
			FSimUnit* Enemy = SpawnShip(TEXT("ship.frigate.acclamator"), Sep, 0, 0, 700, 180);
			FSimUnit* Own = SpawnShip(TEXT("ship.carrier.venator"), Rep, 0, 0, -800, 0);
			for (FSimUnit* Carrier : { Enemy, Own })
			{
				if (Carrier && Carrier->Hangar) Carrier->Hangar->bAutoLaunch = false;
			}
			FSimUnit* XWing = SpawnShip(TEXT("ship.fighter.xwing"), Rep, 0, -160, 0, 180);
			SetStance(Republic, EFireStance::HoldFire);
			SetStance(Separatist, EFireStance::HoldFire);
			if (ASuiPlayerController* Controller = PC.Get())
			{
				if (FSuiSelection* Sel = Controller->GetSelection()) { Sel->Clear(); if (XWing) Sel->Select(XWing); }
				// Behind the X-wing, looking at the enemy Acclamator. The Venator is behind the camera.
				FSuiRtsCameraRig* Rig = Controller->GetRig();
				if (Rig && XWing && Enemy) Rig->SetViewToward(XWing->Position, Enemy->Position - XWing->Position, 15.0, 500.0);
			}
			break;
		}
		if (Scenario == 5)
		{
			// The planetary shield: the player's fleet in orbit south of the enemy outpost, behind the curve of the moon where its guns
			// can't see it, and no enemy fleet. sui.Sandbox.Wave brings an enemy ship to shell the outpost.
			const TArray<FCelestialBody>& Bodies = World.SpaceFrame.GetBodies();
			if (!World.SpaceFrame.HasFrameBody() || Bodies.Num() == 0 || Bodies[0].SurfaceSites.Num() == 0)
			{
				UE_LOG(LogSUIGame, Warning, TEXT("[Sandbox] the planetary shield needs a map with an outpost."));
				break;
			}
			const FCelestialBody& Body = Bodies[0];
			const FSurfaceSite& Outpost = Body.SurfaceSites[0];
			const FVector Centre = FSpaceFrame::SurfaceToWorld(Body, Outpost.LatitudeDeg - 55.0, Outpost.LongitudeDeg, 1500.0);
			const FVector TowardOutpost = FSpaceFrame::SurfaceToWorld(Body, Outpost.LatitudeDeg, Outpost.LongitudeDeg, 1500.0) - Centre;
			const FQuat Facing = World.SpaceFrame.TangentFrame(Centre, TowardOutpost);
			const TCHAR* Fleet[] = { TEXT("ship.carrier.venator"), TEXT("ship.frigate.nebulon_b"), TEXT("ship.frigate.mc40a") };
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Fleet); ++Index)
			{
				const FVector Position = Centre + Facing.GetRightVector() * ((Index - 1) * 450.0);
				if (FSimUnit* Ship = World.SpawnUnit(FName(Fleet[Index]), Rep, Position, Facing))
				{
					if (Ship->Hangar) Ship->Hangar->bAutoLaunch = false;
					Republic.Add(Ship);
					AllShips.Add(Ship);
				}
			}
			SelectRepublic();
			if (ASuiPlayerController* Controller = PC.Get())
			{
				if (FSuiRtsCameraRig* Rig = Controller->GetRig()) Rig->SetViewToward(Centre, TowardOutpost, 25.0, 2500.0);
			}
			break;
		}
		if (Scenario == 6)
		{
			// The shield console, calm: the generator and the outpost's guns are already yours, the guns hold fire, and one
			// enemy AA battery is left under your dome. Your fleet is ordered onto it from outside the dome, and holds its
			// fire until the shield is lowered at the generator's console.
			const TArray<FCelestialBody>& Bodies = World.SpaceFrame.GetBodies();
			if (!World.SpaceFrame.HasFrameBody() || Bodies.Num() == 0 || Bodies[0].SurfaceSites.Num() == 0)
			{
				UE_LOG(LogSUIGame, Warning, TEXT("[Sandbox] the shield console needs a map with an outpost."));
				break;
			}
			FSimUnit* Battery = nullptr;
			for (FSimUnit* Unit : World.GetUnits())
			{
				if (!Unit->IsAlive() || !Unit->IsStructure()) continue;
				if (Battery == nullptr && Unit->Definition->Id == FName(TEXT("ship.structure.aa_battery"))) { Battery = Unit; continue; }
				Unit->SetFaction(Rep);
				Unit->SetFireStance(EFireStance::HoldFire);
			}
			const FCelestialBody& Body = Bodies[0];
			const FSurfaceSite& Outpost = Body.SurfaceSites[0];
			// A little south of the outpost, so the guns on top of the hulls can bear on it.
			const FVector Centre = FSpaceFrame::SurfaceToWorld(Body, Outpost.LatitudeDeg - 8.0, Outpost.LongitudeDeg, 1200.0);
			const FVector North = FSpaceFrame::SurfaceToWorld(Body, Outpost.LatitudeDeg + 2.0, Outpost.LongitudeDeg, 1200.0) - Centre;
			const FQuat Facing = World.SpaceFrame.TangentFrame(Centre, North);
			const TCHAR* Fleet[] = { TEXT("ship.carrier.venator"), TEXT("ship.frigate.nebulon_b"), TEXT("ship.frigate.mc40a") };
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Fleet); ++Index)
			{
				const FVector Position = Centre + Facing.GetRightVector() * ((Index - 1) * 450.0);
				if (FSimUnit* Ship = World.SpawnUnit(FName(Fleet[Index]), Rep, Position, Facing))
				{
					if (Ship->Hangar) Ship->Hangar->bAutoLaunch = false;
					Republic.Add(Ship);
					AllShips.Add(Ship);
				}
			}
			OrderAttack(Republic, Battery);
			SelectRepublic();
			if (ASuiPlayerController* Controller = PC.Get())
			{
				if (FSuiRtsCameraRig* Rig = Controller->GetRig())
				{
					Rig->SetViewToward(FSpaceFrame::SurfaceToWorld(Body, Outpost.LatitudeDeg, Outpost.LongitudeDeg, 300.0), North, 30.0, 2200.0);
				}
			}
			break;
		}
		GuardedFrigate = SpawnShip(TEXT("ship.frigate.lancer"), Rep, 0, 0, 0, 0);
		SetFrigateGuns(false); // the player is the defence
		PlayerSquadron = SpawnSquadron(TEXT("squadron.fighter.dagger"), Rep, 0, 150, -600, FVector::ForwardVector, nullptr);
		SendWave();
		Focus(0, 100, -300, 1800);
		if (ASuiPlayerController* Controller = PC.Get(); Controller && PlayerSquadron && PlayerSquadron->Leader())
		{
			if (FSuiSelection* Sel = Controller->GetSelection()) Sel->Select(PlayerSquadron->Leader());
		}
		break;

	case ESuiSandbox::Movement:
	{
		FSimUnit* Leader = SpawnShip(TEXT("ship.battleship.dreadnought"), Rep, 0, 0, 0, 0);
		const double EscortX[4] = { -140, 140, -280, 280 };
		for (int32 i = 0; i < 4; ++i) SpawnShip(TEXT("ship.frigate.lancer"), Rep, EscortX[i], 0, -150 - (i / 2) * 150, 0);
		SpawnShip(TEXT("ship.fighter.dagger"), Rep, 0, 100, 60, 0); // select it and press P to fly
		Focus(0, 0, 0, 2500);
		if (ASuiPlayerController* Controller = PC.Get(); Controller && Leader)
		{
			if (FSuiSelection* Sel = Controller->GetSelection())
			{
				Sel->Clear();
				for (int32 i = 0; i < 5 && i < AllShips.Num(); ++i) Sel->Select(AllShips[i], i > 0); // leader and four escorts
			}
		}
		break;
	}

	case ESuiSandbox::VisualSwap:
	{
		if (Scenario == 3)
		{
			// Every small craft side by side, all pointing forward: a model that faces the wrong way shows at once.
			// All of them are yours, so each can be flown, and Space flies the whole row forward and back.
			const TCHAR* Craft[] = { TEXT("ship.fighter.xwing"), TEXT("ship.interceptor.awing"), TEXT("ship.bomber.ywing"), TEXT("ship.bomber.bwing"),
				TEXT("ship.transport.shuttle"), TEXT("ship.fighter.tie"), TEXT("ship.interceptor.tie_interceptor"), TEXT("ship.bomber.tie_bomber") };
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Craft); ++Index)
			{
				if (FSimUnit* Ship = SpawnShip(Craft[Index], Rep, (Index - 3.5) * 40.0, 0, 0, 0)) Ship->SetFireStance(EFireStance::HoldFire);
			}
			bRowFlownOut = false;
			Frame(0, 10, 0, 180, 15, 260); // in front of the row, looking back at their noses
			break;
		}
		if (Scenario == 2)
		{
			// Every ship with a hangar side by side, so each bay door can be checked against its model, console command sui.Camera.Bay.
			struct FRow { const TCHAR* Id; FName Side; double Width; };
			const FRow Rows[] = {
				{ TEXT("ship.carrier.venator"), Rep, 290 }, { TEXT("ship.battleship.mc90"), Rep, 360 }, { TEXT("ship.cruiser.mc80b"), Rep, 235 },
				{ TEXT("ship.frigate.mc40a"), Rep, 175 }, { TEXT("ship.frigate.nebulon_b"), Rep, 65 }, { TEXT("ship.battleship.dreadnought"), Rep, 140 },
				{ TEXT("ship.frigate.acclamator"), Sep, 200 }, { TEXT("ship.battleship.isd"), Sep, 530 }, { TEXT("ship.battleship.isd2"), Sep, 510 },
				{ TEXT("ship.frigate.victory"), Sep, 235 }, { TEXT("ship.cruiser.interdictor"), Sep, 340 } };
			double X = 0.0, PreviousHalf = 0.0;
			for (const FRow& Row : Rows)
			{
				X += PreviousHalf + Row.Width * 0.5 + 250.0;
				PreviousHalf = Row.Width * 0.5;
				SpawnShip(Row.Id, Row.Side, X, 0, 0, 0);
			}
			for (FSimUnit* Ship : AllShips)
			{
				if (!Ship) continue;
				Ship->SetFireStance(EFireStance::HoldFire);
				if (Ship->Hangar) Ship->Hangar->bAutoLaunch = false;
			}
			Focus(X * 0.5, 0, 0, 6000);
			break;
		}
		// One of each ship type. Three a side so both team colours and both outline colours show at once.
		SpawnShip(TEXT("ship.fighter.dagger"), Rep, -900, 0, 0, 0);
		SpawnShip(TEXT("ship.corvette.crusader"), Rep, -400, 0, 0, 0);
		SpawnShip(TEXT("ship.frigate.lancer"), Rep, 100, 0, 0, 0);
		SpawnShip(TEXT("ship.bomber.broadsword"), Sep, 500, 0, 0, 180);
		SpawnShip(TEXT("ship.carrier.venator"), Sep, 1100, 0, 0, 180);
		SpawnShip(TEXT("ship.battleship.dreadnought"), Sep, 2000, 0, 0, 180);
		// A static art-inspection scene: nobody shoots, and the carrier holds its squadrons.
		for (FSimUnit* Ship : AllShips)
		{
			if (!Ship) continue;
			Ship->SetFireStance(EFireStance::HoldFire);
			if (Ship->Hangar) Ship->Hangar->bAutoLaunch = false;
		}
		Focus(400, 0, 0, 4000);
		break;
	}

	default:
		break;
	}

	UE_LOG(LogSUIGame, Log, TEXT("[Sandbox] %s loaded scenario %d."), *ShortName(Current), Scenario);
}

void FSuiSandbox::SpawnTargetLoad(FName Faction, double Side)
{
	// One side of the big load test: 30 ships 5 km out, all ordered to the middle, and 20 squadrons.
	const double Yaw = Side < 0.0 ? 0.0 : 180.0;
	const FVector Forward = Side < 0.0 ? FVector::ForwardVector : -FVector::ForwardVector;
	for (int32 i = 0; i < 30; ++i)
	{
		const TCHAR* Type = i < 2 ? TEXT("ship.battleship.dreadnought") : i < 5 ? TEXT("ship.carrier.venator") : i < 15 ? TEXT("ship.frigate.lancer") : TEXT("ship.corvette.crusader");
		const int32 Row = i / 10, Col = i % 10;
		const double X = (Col - 4.5) * 900.0, Y = (Row - 1) * 250.0, Z = Side * (5000.0 + Row * 900.0);
		FSimUnit* Ship = SpawnShip(Type, Faction, X, Y, Z, Yaw);
		if (Ship == nullptr) continue;
		if (Ship->Hangar) Ship->Hangar->bAutoLaunch = false;
		World.Commands.Enqueue(MakeShared<FMoveCommand>(NextTick(), Ship->Id, Place(X * 0.5, Y, Side * 600.0)));
	}
	for (int32 i = 0; i < 20; ++i)
	{
		const TCHAR* Type = i < 16 ? TEXT("squadron.fighter.dagger") : TEXT("squadron.bomber.broadsword");
		const double X = (i % 10 - 4.5) * 700.0, Y = (i / 10) * 300.0 + 200.0, Z = Side * 3500.0;
		if (FSimSquadron* Squadron = SpawnSquadron(Type, Faction, X, Y, Z, Forward, nullptr)) Squadron->OrderPatrol(Place(X * 0.5, Y, 0.0));
	}
}

void FSuiSandbox::Engage()
{
	if (Current != ESuiSandbox::Combat) return;
	SetStance(Republic, EFireStance::FireAtWill);
	if (Scenario != 4) SetStance(Separatist, EFireStance::FireAtWill);
	if (Scenario == 3 && CombatBombers && Separatist.Num() > 0) CombatBombers->OrderAttack(Separatist[0]);
}

void FSuiSandbox::FlyTheRow()
{
	// Each craft keeps its own lane, 1.5 km straight ahead and back again, so every one is seen flying nose first.
	if (Current != ESuiSandbox::VisualSwap || Scenario != 3) return;
	bRowFlownOut = !bRowFlownOut;
	const uint32 Tick = NextTick();
	for (int32 Index = 0; Index < AllShips.Num(); ++Index)
	{
		const FSimUnit* Craft = AllShips[Index];
		if (!Craft || !Craft->IsAlive()) continue;
		const FVector Goal = Place((Index - 3.5) * 40.0, 0, bRowFlownOut ? 1500.0 : 0.0);
		World.Commands.Enqueue(MakeShared<FMoveCommand>(Tick, Craft->Id, Goal));
	}
}

void FSuiSandbox::SetStance(const TArray<FSimUnit*>& Units, EFireStance Stance)
{
	// Set directly rather than by command, so the ships hold fire from their very first tick.
	for (FSimUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive()) Unit->SetFireStance(Stance);
	}
}

void FSuiSandbox::OrderAttack(const TArray<FSimUnit*>& Attackers, const FSimUnit* Target)
{
	if (Target == nullptr) return;
	const uint32 Tick = NextTick();
	for (FSimUnit* Unit : Attackers)
	{
		if (Unit && Unit->IsAlive()) World.Commands.Enqueue(MakeShared<FAttackCommand>(Tick, Unit->Id, Target->Id));
	}
}

void FSuiSandbox::SelectRepublic()
{
	ASuiPlayerController* Controller = PC.Get();
	if (!Controller) return;
	FSuiSelection* Sel = Controller->GetSelection();
	if (!Sel) return;
	Sel->Clear();
	for (int32 i = 0; i < Republic.Num(); ++i) Sel->Select(Republic[i], i > 0);
}

void FSuiSandbox::Frame(double PX, double PY, double PZ, double YawDegrees, double PitchDegrees, double Distance)
{
	if (ASuiPlayerController* Controller = PC.Get())
	{
		if (FSuiRtsCameraRig* Rig = Controller->GetRig())
		{
			Rig->SetViewToward(Place(PX, PY, PZ), FrameAt(PX, PZ).RotateVector(FRotator(0.0, YawDegrees, 0.0).Vector()), PitchDegrees, Distance);
		}
	}
}

void FSuiSandbox::Focus(double PX, double PY, double PZ, double Distance)
{
	if (ASuiPlayerController* Controller = PC.Get())
	{
		if (FSuiRtsCameraRig* Rig = Controller->GetRig()) Rig->SetViewToward(Place(PX, PY, PZ), FrameAt(PX, PZ).GetForwardVector(), 35.0, Distance);
	}
}

void FSuiSandbox::SwapVisualSet()
{
	if (!View.IsValid()) return;
	bMismatchedArt = !bMismatchedArt;
	View->SetVisualSet(bMismatchedArt ? FName(TEXT("visualset.test_mismatched")) : MapVisualSet());
}

void FSuiSandbox::FocusShip(int32 OneBased)
{
	const int32 Index = OneBased - 1;
	if (!AllShips.IsValidIndex(Index)) return;
	const FSimUnit* Ship = AllShips[Index];
	if (!Ship || !Ship->Definition) return;
	if (ASuiPlayerController* Controller = PC.Get())
	{
		if (FSuiRtsCameraRig* Rig = Controller->GetRig())
		{
			Rig->FocusOn(Ship->Position);
			Rig->SetDistance(FMath::Max(400.0, Ship->Definition->LengthMeters * 4.0));
		}
	}
}

void FSuiSandbox::SendWaypoint(int32 OneBased)
{
	if (Current != ESuiSandbox::Movement) return;
	TArray<FSimEntityId> Members;
	for (int32 i = 0; i < 5 && i < AllShips.Num(); ++i)
	{
		if (AllShips[i] && AllShips[i]->IsAlive()) Members.Add(AllShips[i]->Id); // leader and escorts
	}
	if (Members.Num() > 0) World.Commands.Enqueue(MakeShared<FFormationMoveCommand>(NextTick(), Members, WaypointPosition(OneBased)));
}

FVector FSuiSandbox::WaypointPosition(int32 OneBased) const
{
	switch (OneBased)
	{
	case 1:  return Place(1200, 350, 1800);
	case 2:  return Place(-1200, -250, 1200);
	default: return Place(0, 0, 0);
	}
}

void FSuiSandbox::SendWave()
{
	if (Current == ESuiSandbox::Possession && Scenario == 5)
	{
		// An enemy destroyer comes over the horizon north of the outpost and shells the shield generator.
		const FSimUnit* Generator = FindShieldGenerator();
		const TArray<FCelestialBody>& Bodies = World.SpaceFrame.GetBodies();
		if (Generator == nullptr || Bodies.Num() == 0 || Bodies[0].SurfaceSites.Num() == 0) return;
		const FSurfaceSite& Outpost = Bodies[0].SurfaceSites[0];
		const FVector Position = FSpaceFrame::SurfaceToWorld(Bodies[0], Outpost.LatitudeDeg + 50.0, Outpost.LongitudeDeg, 1500.0);
		if (FSimUnit* Destroyer = World.SpawnUnit(TEXT("ship.frigate.victory"), Sep, Position, World.SpaceFrame.TangentFrame(Position, Generator->Position - Position)))
		{
			if (Destroyer->Hangar) Destroyer->Hangar->bAutoLaunch = false;
			Separatist.Add(Destroyer);
			AllShips.Add(Destroyer);
			World.Commands.Enqueue(MakeShared<FAttackCommand>(NextTick(), Destroyer->Id, Generator->Id));
		}
		// And a TIE flight that patrols low over the landing ground south of the dome, where troops come down.
		const FVector Ground = FSpaceFrame::SurfaceToWorld(Bodies[0], Outpost.LatitudeDeg - 11.0, Outpost.LongitudeDeg, 600.0);
		const FVector Start = FSpaceFrame::SurfaceToWorld(Bodies[0], Outpost.LatitudeDeg + 10.0, Outpost.LongitudeDeg, 900.0);
		if (const FSquadronDefinition* Ties = World.Content.Find<FSquadronDefinition>(TEXT("squadron.fighter.tie")))
		{
			if (FSimSquadron* Flight = World.CreateSquadron(*Ties, Sep, Start, (Ground - Start).GetSafeNormal(), nullptr)) Flight->OrderPatrol(Ground);
		}
		return;
	}
	SpawnSquadron(TEXT("squadron.bomber.broadsword"), Sep, -300, 100, 3500, -FVector::ForwardVector, nullptr);
	SpawnSquadron(TEXT("squadron.bomber.broadsword"), Sep, 300, 140, 3600, -FVector::ForwardVector, nullptr);
	SpawnSquadron(TEXT("squadron.fighter.dagger"), Sep, 0, 220, 3300, -FVector::ForwardVector, nullptr);
}

void FSuiSandbox::SetHopToWingman(bool bHop)
{
	if (ASuiPlayerController* Controller = PC.Get())
	{
		if (FSuiPilot* Pilot = Controller->GetPilot()) Pilot->bHopToWingmanOnDeath = bHop;
	}
}

void FSuiSandbox::SetFrigateGuns(bool bOn)
{
	bFrigateGuns = bOn;
	if (GuardedFrigate && GuardedFrigate->IsAlive()) GuardedFrigate->SetFireStance(bOn ? EFireStance::FireAtWill : EFireStance::HoldFire);
}

void FSuiSandbox::HandleDestroyed(const FUnitDestroyedEvent& Event)
{
	if (Current != ESuiSandbox::Possession) return;
	if (!FlownCraftIds.Contains(Event.KillerId.Value)) return;
	const FSimUnit* Victim = World.FindUnit(Event.EntityId);
	if (Victim && Victim->Definition && Victim->Definition->ShipClass == EShipClass::Bomber) ++BombersKilled;
}

void FSuiSandbox::PollInput(ASuiPlayerController& Controller, bool bFlying)
{
	// R resets the scenario, but only when not flying, R pitches a capital ship.
	if (!bFlying && Controller.WasInputKeyJustPressed(EKeys::R)) { Reset(); return; }

	// Track every craft the player flies, so kills count after a death-hop.
	if (Current == ESuiSandbox::Possession)
	{
		if (const FSuiPilot* Pilot = Controller.GetPilot())
		{
			if (const FSimUnit* Flown = Pilot->GetPossessed()) FlownCraftIds.Add(Flown->Id.Value);
		}
	}
	if (bFlying) return; // the rest are RTS-view keys

	const bool bAlt = Controller.IsInputKeyDown(EKeys::LeftAlt) || Controller.IsInputKeyDown(EKeys::RightAlt);

	if (Current == ESuiSandbox::Combat || Current == ESuiSandbox::Squadrons)
	{
		if (bAlt)
		{
			if (Controller.WasInputKeyJustPressed(EKeys::One)) LoadScenario(1);
			else if (Controller.WasInputKeyJustPressed(EKeys::Two)) LoadScenario(2);
			else if (Controller.WasInputKeyJustPressed(EKeys::Three)) LoadScenario(3);
			else if (Controller.WasInputKeyJustPressed(EKeys::Four)) LoadScenario(4);
		}
		if (Current == ESuiSandbox::Combat && Controller.WasInputKeyJustPressed(EKeys::SpaceBar)) Engage();
	}
	else if (Current == ESuiSandbox::Movement)
	{
		if (bAlt)
		{
			if (Controller.WasInputKeyJustPressed(EKeys::One)) SendWaypoint(1);
			else if (Controller.WasInputKeyJustPressed(EKeys::Two)) SendWaypoint(2);
			else if (Controller.WasInputKeyJustPressed(EKeys::Three)) SendWaypoint(3);
		}
	}
	else if (Current == ESuiSandbox::VisualSwap)
	{
		if (Controller.WasInputKeyJustPressed(EKeys::Tab) || Controller.WasInputKeyJustPressed(EKeys::F1)) SwapVisualSet();
		if (Scenario == 3 && Controller.WasInputKeyJustPressed(EKeys::SpaceBar)) FlyTheRow();
		if (bAlt)
		{
			const FKey Digits[6] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six };
			for (int32 i = 0; i < 6; ++i) if (Controller.WasInputKeyJustPressed(Digits[i])) { FocusShip(i + 1); break; }
		}
	}
}

void FSuiSandbox::Tick(float DeltaSeconds)
{
	const float FrameMs = FMath::Clamp(DeltaSeconds, 0.0001f, 1.f) * 1000.f;
	SmoothedFrameMs = FMath::Lerp(SmoothedFrameMs, FrameMs, 0.05f);
}

FString FSuiSandbox::Title() const
{
	switch (Current)
	{
	case ESuiSandbox::Combat:     return TEXT("Sandbox: Combat");
	case ESuiSandbox::Squadrons:  return TEXT("Sandbox: Squadrons");
	case ESuiSandbox::Possession: return TEXT("Sandbox: Possession");
	case ESuiSandbox::Movement:   return TEXT("Sandbox: Movement");
	case ESuiSandbox::VisualSwap: return TEXT("Sandbox: Visual Swap");
	default:                      return TEXT("Sandbox");
	}
}

FString FSuiSandbox::Hint() const
{
	switch (Current)
	{
	case ESuiSandbox::Combat:     return TEXT("Alt+1..4 scenarios  ·  Space engage  ·  R reset");
	case ESuiSandbox::Squadrons:  return TEXT("Alt+1..4 scenarios  ·  R reset");
	case ESuiSandbox::Possession: return TEXT("select the leader + P to fly  ·  R reset");
	case ESuiSandbox::Movement:   return TEXT("Alt+1/2/3 waypoints  ·  select the fighter + P to fly  ·  R reset");
	case ESuiSandbox::VisualSwap: return TEXT("Tab/F1 swap art  ·  Alt+1..6 focus a ship  ·  R reset");
	default:                      return FString();
	}
}

const TArray<FString>& FSuiSandbox::ScenarioNames() const
{
	switch (Current)
	{
	case ESuiSandbox::Combat:     return CombatScenarios;
	case ESuiSandbox::Squadrons:  return SquadronScenarios;
	case ESuiSandbox::Possession: return PossessionScenarios;
	case ESuiSandbox::Movement:   return MovementScenarios;
	case ESuiSandbox::VisualSwap: return VisualSwapScenarios;
	default:                      return NoScenarios;
	}
}

FString FSuiSandbox::StatsLine() const
{
	int32 Craft = 0;
	for (const FSimSquadron* Squadron : World.GetSquadrons()) Craft += Squadron->AliveCount();
	const float Fps = 1000.f / FMath::Max(0.1f, SmoothedFrameMs);
	return FString::Printf(TEXT("Frame %.1f ms (%.0f fps)   Sim tick %.2f ms   Ships %d   Squadrons %d (%d craft)   Shots %d"),
		SmoothedFrameMs, Fps, World.Clock.AverageStepMilliseconds, World.GetUnits().Num(), World.GetSquadrons().Num(), Craft, World.Projectiles.GetActive().Num());
}

FString FSuiSandbox::ExtraLine() const
{
	if (Current == ESuiSandbox::Possession) return FString::Printf(TEXT("Bombers you shot down: %d"), BombersKilled);
	return FString();
}
