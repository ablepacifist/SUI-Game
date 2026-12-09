#include "SuiTestUtils.h"
#include "SimUnit.h"
#include "InteriorWorld.h"
#include "Math/RotationMatrix.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Landing troops: a craft set down on a planet puts its squad out on the ground. They stand and walk on the curved
// surface and nobody walks into the craft or a structure.

namespace
{
	// The planet02-sized moon at the origin, with the 300..4000 m orbit band.
	void MakeMoon(FSimWorld& World, FCelestialBody& Out)
	{
		Out = SuiTest::Planet(3000.f);
		World.BattleSpace.ConfigureShell(Out.Position, Out.Radius, 300.0, 4000.0);
		World.SpaceFrame.Configure({ Out });
	}

	double AltitudeOf(const FCelestialBody& Body, const FVector& P) { return FVector::Dist(P, Body.Position) - Body.Radius; }

	// A transport, loaded with its squad, set down on the surface at - lat, lon, the way the player's SPACE does it.
	FSimUnit* LandTransport(FSimWorld& World, const FCelestialBody& Moon, double LatitudeDegrees, double LongitudeDegrees)
	{
		const FShipDefinition& Definition = Ship(TEXT("ship.transport.shuttle"));
		const FVector Above = FSpaceFrame::SurfaceToWorld(Moon, LatitudeDegrees, LongitudeDegrees, 40.0);
		const FVector Up = (Above - Moon.Position).GetSafeNormal();
		FSimUnit* Craft = World.SpawnUnit(Definition, Rep, Above, World.SpaceFrame.TangentFrame(Above, FVector::ZAxisVector));
		Craft->SetFireStance(EFireStance::HoldFire);
		Craft->LoadBoardingParty();
		const FVector Surface = Moon.Position + Up * Moon.Radius;
		Craft->DockShipId = FSimEntityId();
		Craft->DockSeatLocal = Surface + Up * (Definition.HeightMeters * 0.5);
		Craft->DockSeatRotation = World.SpaceFrame.TangentFrame(Surface, Craft->Forward());
		Craft->DockStartPosition = Craft->Position;
		Craft->DockStartRotation = Craft->Rotation;
		Craft->DockLandProgress = 0.f;
		Craft->bDockVia = false;
		Craft->DockPhase = FSimUnit::EDock::Landing;
		Step(World, 3.f);
		return Craft;
	}

	FSimUnit* PlaceTower(FSimWorld& World, const FCelestialBody& Moon, double LatitudeDegrees, double LongitudeDegrees)
	{
		FSurfaceSite Site;
		Site.LatitudeDeg = LatitudeDegrees;
		Site.LongitudeDeg = LongitudeDegrees;
		FSurfaceStructure Structure;
		Structure.DefinitionId = TEXT("ship.structure.turbolaser_tower");
		Structure.FactionId = Sep;
		FVector Position;
		FQuat Rotation;
		FSimWorld::SurfaceStructurePose(Moon, Site, Structure, Ship(TEXT("ship.structure.turbolaser_tower")), Position, Rotation);
		FSimUnit* Tower = World.SpawnUnit(Ship(TEXT("ship.structure.turbolaser_tower")), Sep, Position, Rotation);
		Tower->SetFireStance(EFireStance::HoldFire);
		return Tower;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundDisembarkTest, "SUI.Ground.TransportLandsAndDisembarks", SUI_TEST_FLAGS)
bool FSuiGroundDisembarkTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Craft = LandTransport(World, Moon, 10.0, 30.0);
	if (!TestTrue(TEXT("the transport set down on the moon"), Craft->IsDocked() && Craft->IsGroundDock())) return false;

	FInteriorWorld* Ground = World.DisembarkOnSurface(*Craft, Rep, 8, /*bPossessFirst*/ false);
	if (!TestNotNull(TEXT("its squad got out onto the ground"), Ground)) return false;
	const FSimEntityId SiteId = World.FindGroundSite(Craft->Position);
	TestTrue(TEXT("into a ground site at the landing spot"), World.IsGroundSite(SiteId) && World.GetInterior(SiteId) == Ground);
	TestEqual(TEXT("all eight of them"), Ground->CountAlive(Rep), 8);
	const FSimUnit* Anchor = World.FindUnit(SiteId);
	if (!TestNotNull(TEXT("the site has its frame"), Anchor)) return false;
	TestFalse(TEXT("the site's frame is invisible to the battle (not a unit anyone can see, hit or count)"), World.GetUnits().Contains(Anchor));

	for (const TUniquePtr<FInteriorUnit>& Target : Ground->GetUnits())
	{
		const FVector W = Anchor->TransformPoint(Target->Position);
		const double Altitude = AltitudeOf(Moon, W);
		TestTrue(FString::Printf(TEXT("a trooper stands on the moon's surface (feet %.3f m from it)"), Altitude), FMath::Abs(Altitude) < 0.05);
		TestTrue(FString::Printf(TEXT("beside the craft (%.0f m from it)"), FVector::Dist(W, Craft->Position)), FVector::Dist(W, Craft->Position) < 40.0);
		TestFalse(TEXT("not inside the craft"), Ground->InObstacle(Target->Position, 0.0));
	}
	TestTrue(TEXT("the craft is a footprint nobody may stand in"), Ground->GetObstacles().Num() >= 1);

	// Getting out again: the squad is already out, so only the pilot comes out this time, no endless troops.
	World.DisembarkOnSurface(*Craft, Rep, 8, false);
	TestEqual(TEXT("landing again puts out only the pilot"), Ground->CountAlive(Rep), 9);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundStandTest, "SUI.Ground.TroopsStandOnTheSurface", SUI_TEST_FLAGS)
bool FSuiGroundStandTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Craft = LandTransport(World, Moon, 0.0, 0.0);
	FSimUnit* Tower = PlaceTower(World, Moon, 0.0, 1.0); // ~52 m east of the craft
	const FSimEntityId SiteId = World.FindOrCreateGroundSite(Craft->Position, 300.0);
	FInteriorWorld* Ground = World.GetInterior(SiteId);
	const FSimUnit* Anchor = World.FindUnit(SiteId);
	if (!TestNotNull(TEXT("a ground site"), Ground) || !TestNotNull(TEXT("its frame"), Anchor)) return false;
	const FTroopDefinition* Marine = Content().Find<FTroopDefinition>(TEXT("troop.marine"));
	if (!TestNotNull(TEXT("marines"), Marine)) return false;

	// Troops all over the site, out to near its edge where the moon's curve has dropped the ground ~10 m below the
	// site's centre plane: they wander about.
	const FVector Posts[] = { FVector(0, 30, 0), FVector(150, 0, 0), FVector(230, 120, 0), FVector(-200, -150, 0), FVector(-60, 220, 0) };
	for (const FVector& P : Posts) Ground->SpawnTroop(World.Entities.Allocate(), *Marine, Rep, P, EInteriorBehaviour::Patrol);
	// And one driven straight at the tower by hand.
	const FVector TowerL = Anchor->InverseTransformPoint(Tower->Position);
	FInteriorUnit* Walker = Ground->SpawnTroop(World.Entities.Allocate(), *Marine, Rep, FVector(TowerL.X, TowerL.Y - 40.0, 0.0), EInteriorBehaviour::Idle);
	Ground->SetUnitPlayerControlled(Walker->Id, true);
	Walker->Health = 1e9f; // the tower's guard shoots at it. Only the walk is under test

	double WorstAlt = 0.0;
	bool bEverInside = false;
	for (int32 i = 0; i < 30 * 30; ++i)
	{
		const FVector WL = Walker->Position;
		Ground->SetPlayerIntent(1.f, 0.f, true, FMath::RadiansToDegrees(FMath::Atan2(TowerL.Y - WL.Y, TowerL.X - WL.X)), false, false);
		World.Step();
		for (const TUniquePtr<FInteriorUnit>& Target : Ground->GetUnits())
		{
			WorstAlt = FMath::Max(WorstAlt, FMath::Abs(AltitudeOf(Moon, Anchor->TransformPoint(Target->Position))));
			bEverInside |= Ground->InObstacle(Target->Position, 0.0);
		}
	}
	TestTrue(FString::Printf(TEXT("everyone stayed on the curved surface the whole time (worst %.3f m off it)"), WorstAlt), WorstAlt < 0.05);
	TestTrue(TEXT("the craft and the tower are footprints on the ground"), Ground->GetObstacles().Num() >= 2);
	TestFalse(TEXT("nobody ever walked into the craft or the tower"), bEverInside);
	const double ToTower = FVector2D(Walker->Position.X - TowerL.X, Walker->Position.Y - TowerL.Y).Size();
	TestTrue(FString::Printf(TEXT("the trooper sent at the tower was stopped at its wall (%.1f m from its centre; it is 12 m half-wide)"), ToTower), ToTower > 11.9 && ToTower < 16.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundEmbarkTest, "SUI.Ground.ATrooperGetsBackIntoTheCraftOnlyFromBesideIt", SUI_TEST_FLAGS)
bool FSuiGroundEmbarkTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Craft = LandTransport(World, Moon, -5.0, 60.0);
	FInteriorWorld* Ground = World.DisembarkOnSurface(*Craft, Rep, 2, false);
	if (!TestNotNull(TEXT("out on the ground"), Ground)) return false;
	const FSimEntityId SiteId = World.FindGroundSite(Craft->Position);
	FInteriorUnit* Near = Ground->GetUnits()[0].Get();
	FInteriorUnit* Far = Ground->GetUnits()[1].Get();
	const FSimEntityId NearId = Near->Id, FarId = Far->Id;
	Far->Position = FVector(Far->Position.X + 120.0, Far->Position.Y, Ground->FloorAt(Far->Position.X + 120.0, Far->Position.Y)); // wandered off
	TestFalse(TEXT("a trooper 120 m away can't climb in"), World.EmbarkFromSurface(SiteId, FarId, *Craft));
	TestTrue(TEXT("one standing beside the craft can"), World.EmbarkFromSurface(SiteId, NearId, *Craft));
	TestNull(TEXT("and is no longer on the ground"), Ground->FindAvatar(NearId));
	TestNotNull(TEXT("the other is still out there"), Ground->FindAvatar(FarId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundDeterminismTest, "SUI.Ground.LandingTroopsIsDeterministic", SUI_TEST_FLAGS)
bool FSuiGroundDeterminismTest::RunTest(const FString& Parameters)
{
	auto Run = [this]() -> uint32
	{
		FSimWorld World(Content());
		FCelestialBody Moon;
		MakeMoon(World, Moon);
		FSimUnit* Craft = LandTransport(World, Moon, 20.0, 110.0);
		PlaceTower(World, Moon, 20.0, 110.6);
		if (FInteriorWorld* Ground = World.DisembarkOnSurface(*Craft, Rep, 8, false))
		{
			for (const TUniquePtr<FInteriorUnit>& Target : Ground->GetUnits()) Target->Behaviour = EInteriorBehaviour::Patrol;
		}
		Step(World, 20.f);
		return World.StateHash();
	};
	TestEqual(TEXT("two identical landings play out identically"), Run(), Run());
	return true;
}

#endif
