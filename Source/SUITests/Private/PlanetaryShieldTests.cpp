#include "SuiTestUtils.h"
#include "SimUnit.h"
#include "SimCommands.h"
#include "InteriorWorld.h"
#include "Math/RotationMatrix.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Planetary shields: the dome stops every shot from outside and enemy ships, so the outpost can only be taken on the
// ground. Fire from under the dome gets out. Taking the generator makes the dome the player's. The player's side lowers it at the
// generator's console.

namespace
{
	void MakeMoon(FSimWorld& World, FCelestialBody& Out)
	{
		Out = SuiTest::Planet(3000.f);
		World.BattleSpace.ConfigureShell(Out.Position, Out.Radius, 300.0, 4000.0);
		World.SpaceFrame.Configure({ Out });
	}

	FSimUnit* PlaceStructure(FSimWorld& World, const FCelestialBody& Moon, const TCHAR* DefinitionId, double LatitudeDegrees, double LongitudeDegrees, EFireStance Stance)
	{
		FSurfaceSite Site;
		Site.LatitudeDeg = LatitudeDegrees;
		Site.LongitudeDeg = LongitudeDegrees;
		FSurfaceStructure Structure;
		Structure.DefinitionId = DefinitionId;
		Structure.FactionId = Sep;
		FVector Position;
		FQuat Rotation;
		FSimWorld::SurfaceStructurePose(Moon, Site, Structure, Ship(DefinitionId), Position, Rotation);
		FSimUnit* Unit = World.SpawnUnit(Ship(DefinitionId), Sep, Position, Rotation);
		Unit->SetFireStance(Stance);
		return Unit;
	}

	// A ship hanging at Altitude, AngleDegrees around the moon from lat 0 / lon 0. No carriers: they launch squadrons.
	FSimUnit* PlaceShip(FSimWorld& World, const FCelestialBody& Moon, const TCHAR* DefinitionId, FName Faction, double AngleDegrees, double Altitude, EFireStance Stance)
	{
		const double A = FMath::DegreesToRadians(AngleDegrees);
		const FVector Up(FMath::Cos(A), FMath::Sin(A), 0.0);
		FSimUnit* Unit = World.SpawnUnit(Ship(DefinitionId), Faction, Moon.Position + Up * (Moon.Radius + Altitude), FRotationMatrix::MakeFromZX(Up, FVector::ZAxisVector).ToQuat());
		Unit->SetFireStance(Stance);
		return Unit;
	}

	float Health(const FSimUnit& U) { return U.CurrentHull + U.CurrentShields; }

	// The outpost: a generator at lat 0 / lon 0 and a tower under its dome ~105 m east. A Rebel Dreadnought in orbit
	// 1.3 km off with its guns free, it fires at whatever enemy it can.
	struct FOutpost { FSimUnit* Generator = nullptr; FSimUnit* Tower = nullptr; FSimUnit* Bomber = nullptr; int32 DomeHits = 0; };
	FOutpost MakeOutpost(FSimWorld& World, const FCelestialBody& Moon)
	{
		FOutpost O;
		O.Generator = PlaceStructure(World, Moon, TEXT("ship.structure.shield_generator"), 0.0, 0.0, EFireStance::HoldFire);
		O.Tower = PlaceStructure(World, Moon, TEXT("ship.structure.turbolaser_tower"), 0.0, 2.0, EFireStance::HoldFire);
		O.Bomber = PlaceShip(World, Moon, TEXT("ship.battleship.dreadnought"), Rep, 8.0, 1200.0, EFireStance::FireAtWill);
		return O;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldStopsBombardmentTest, "SUI.Surface.ThePlanetaryShieldStopsBombardment", SUI_TEST_FLAGS)
bool FSuiShieldStopsBombardmentTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FOutpost O = MakeOutpost(World, Moon);
	World.Events.OnPlanetaryShieldImpact.AddLambda([&O](const FPlanetaryShieldImpactEvent&) { ++O.DomeHits; });
	World.Step();
	if (!TestEqual(TEXT("the generator puts up its dome"), World.GetPlanetaryShields().Num(), 1)) return false;
	const double R = World.GetPlanetaryShields()[0].Radius;
	TestTrue(TEXT("the tower is under it"), World.IsUnderEnemyShield(Rep, O.Tower->Position));
	TestTrue(FString::Printf(TEXT("the ship is well outside it (%.0f m from its centre; it is %.0f m)"), FVector::Dist(O.Bomber->Position, World.GetPlanetaryShields()[0].Center), R),
		FVector::Dist(O.Bomber->Position, World.GetPlanetaryShields()[0].Center) > R + 300.0);
	const float Gen0 = Health(*O.Generator), Tower0 = Health(*O.Tower);
	Step(World, 30.f);
	TestTrue(FString::Printf(TEXT("the ship fired at the outpost and its shots splashed on the dome (%d)"), O.DomeHits), O.DomeHits > 0);
	TestEqual(TEXT("not one reached the generator"), Health(*O.Generator), Gen0);
	TestEqual(TEXT("or the tower"), Health(*O.Tower), Tower0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldTakenTest, "SUI.Surface.TakingTheGeneratorKeepsTheShieldUpForYou", SUI_TEST_FLAGS)
bool FSuiShieldTakenTest::RunTest(const FString& Parameters)
{
	// Taking the generator doesn't drop the shield: the dome is the player's now, and it stops every shot from outside, the player's own
	// fleet's too, until their side lowers it.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FOutpost O = MakeOutpost(World, Moon);
	Step(World, 10.f);
	const float Tower0 = Health(*O.Tower);
	TestEqual(TEXT("blocked while the Empire holds the generator"), Tower0, Ship(TEXT("ship.structure.turbolaser_tower")).BaseHull + Ship(TEXT("ship.structure.turbolaser_tower")).BaseShields);
	World.CaptureShip(*O.Generator, Rep); // taken on the ground
	Step(World, 25.f);
	TestTrue(TEXT("the dome is still up, and the Rebels' now"), World.GetPlanetaryShields().Num() == 1 && World.GetPlanetaryShields()[0].Owner == Rep);
	TestEqual(TEXT("so the Rebel bombardment still stops on it"), Health(*O.Tower), Tower0);
	O.Generator->bShieldLowered = true; // lowered at its console
	Step(World, 25.f);
	TestEqual(TEXT("lowered, the dome is gone"), World.GetPlanetaryShields().Num(), 0);
	TestTrue(FString::Printf(TEXT("and the bombardment gets through to the tower (%.0f -> %.0f)"), Tower0, Health(*O.Tower)), Health(*O.Tower) < Tower0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldFallsTest, "SUI.Surface.TheShieldFallsWithItsGenerator", SUI_TEST_FLAGS)
bool FSuiShieldFallsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FOutpost O = MakeOutpost(World, Moon);
	Step(World, 5.f);
	const float Tower0 = Health(*O.Tower);
	O.Generator->Kill(FSimEntityId());
	Step(World, 25.f);
	TestEqual(TEXT("no generator, no dome"), World.GetPlanetaryShields().Num(), 0);
	TestTrue(FString::Printf(TEXT("and the tower is open to bombardment (%.0f -> %.0f)"), Tower0, Health(*O.Tower)), Health(*O.Tower) < Tower0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldFireOutTest, "SUI.Surface.FireFromUnderTheShieldGetsOut", SUI_TEST_FLAGS)
bool FSuiShieldFireOutTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	PlaceStructure(World, Moon, TEXT("ship.structure.shield_generator"), 0.0, 0.0, EFireStance::HoldFire);
	FSimUnit* Tower = PlaceStructure(World, Moon, TEXT("ship.structure.turbolaser_tower"), 0.0, 2.0, EFireStance::FireAtWill);
	FSimUnit* Target = PlaceShip(World, Moon, TEXT("ship.battleship.dreadnought"), Rep, 8.0, 1200.0, EFireStance::HoldFire);
	const float Before = Health(*Target);
	Step(World, 25.f);
	TestTrue(TEXT("the tower stands under its own side's dome"), World.GetPlanetaryShields().Num() == 1 && Tower->IsAlive());
	TestTrue(FString::Printf(TEXT("and its fire gets out through it to the ship in orbit (%.0f -> %.0f)"), Before, Health(*Target)), Health(*Target) < Before);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldKeepsShipsOutTest, "SUI.Surface.EnemyShipsCannotFlyUnderTheShield", SUI_TEST_FLAGS)
bool FSuiShieldKeepsShipsOutTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	PlaceStructure(World, Moon, TEXT("ship.structure.shield_generator"), 0.0, 0.0, EFireStance::HoldFire);
	FSimUnit* Enemy = PlaceShip(World, Moon, TEXT("ship.corvette.cr90"), Rep, 14.0, 500.0, EFireStance::HoldFire);
	World.Step();
	const FSimWorld::FPlanetaryShield Dome = World.GetPlanetaryShields()[0];
	// Told to fly to a point right over the generator, low, well under the dome.
	const FVector Under = Dome.Center + (Dome.Center - Moon.Position).GetSafeNormal() * 150.0;
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Enemy->Id, Under));
	double EnemyClosest = TNumericLimits<double>::Max();
	for (int32 i = 0; i < 30 * 60; ++i)
	{
		World.Step();
		EnemyClosest = FMath::Min(EnemyClosest, FVector::Dist(Enemy->Position, Dome.Center));
	}
	const double Keep = Dome.Radius + Enemy->BoundingRadius();
	TestTrue(FString::Printf(TEXT("an enemy corvette sent in was held outside the dome, hull and all (closest %.0f m; dome %.0f m + its %.0f m)"), EnemyClosest, Dome.Radius, Enemy->BoundingRadius()), EnemyClosest > Keep - 1.0);

	// Two corvettes, one of each side, just outside the dome and already coasting straight in at 40 m/s.
	const FVector Up = (Dome.Center - Moon.Position).GetSafeNormal();
	const FVector East = FVector::CrossProduct(FVector::ZAxisVector, Up).GetSafeNormal();
	auto Coaster = [&](FName Faction, double Side) -> FSimUnit*
	{
		const FVector Direction = (Up + East * Side).GetSafeNormal();
		const FVector Position = Dome.Center + Direction * (Keep + 5.0);
		FSimUnit* Unit = World.SpawnUnit(Ship(TEXT("ship.corvette.cr90")), Faction, Position, FRotationMatrix::MakeFromXZ(-Direction, Up).ToQuat());
		Unit->SetFireStance(EFireStance::HoldFire);
		Unit->Motor.SetVelocity(-Direction * 40.0);
		return Unit;
	};
	FSimUnit* RebelCoaster = Coaster(Rep, 0.6);
	FSimUnit* ImperialCoaster = Coaster(Sep, -0.6);
	double RebelClosest = TNumericLimits<double>::Max(), ImperialClosest = TNumericLimits<double>::Max();
	for (int32 i = 0; i < 30 * 6; ++i)
	{
		World.Step();
		RebelClosest = FMath::Min(RebelClosest, FVector::Dist(RebelCoaster->Position, Dome.Center));
		ImperialClosest = FMath::Min(ImperialClosest, FVector::Dist(ImperialCoaster->Position, Dome.Center));
	}
	TestTrue(FString::Printf(TEXT("the enemy one stopped dead at the dome's surface (closest %.0f m; may not pass %.0f m)"), RebelClosest, Keep), RebelClosest > Keep - 1.0);
	TestTrue(FString::Printf(TEXT("the dome's own side's one coasted on in under it (closest %.0f m)"), ImperialClosest), ImperialClosest < Keep - 15.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldGroundAssaultTest, "SUI.Ground.TroopsTakeTheGeneratorAndTheShieldIsTheirs", SUI_TEST_FLAGS)
bool FSuiShieldGroundAssaultTest::RunTest(const FString& Parameters)
{
	// The whole loop: the fleet can't touch the shielded outpost, a transport lands outside the dome and its squad takes the
	// generator. The dome stays up, now for the Republic.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Gen = PlaceStructure(World, Moon, TEXT("ship.structure.shield_generator"), 0.0, 0.0, EFireStance::HoldFire);
	FSimUnit* Tower = PlaceStructure(World, Moon, TEXT("ship.structure.turbolaser_tower"), 0.0, 4.0, EFireStance::HoldFire); // ~210 m east
	PlaceShip(World, Moon, TEXT("ship.battleship.dreadnought"), Rep, 8.0, 1200.0, EFireStance::FireAtWill);
	World.Step();
	const FSimWorld::FPlanetaryShield Dome = World.GetPlanetaryShields()[0];
	// One battlefield round the outpost, big enough for a landing outside the dome.
	const FSimEntityId SiteId = World.FindOrCreateGroundSite(Dome.Center, 700.0);

	// A transport set down ~420 m south of the generator: outside the 380 m dome.
	const FShipDefinition& Shuttle = Ship(TEXT("ship.transport.shuttle"));
	const FVector Surface = FSpaceFrame::SurfaceToWorld(Moon, -8.0, 0.0, 0.0);
	const FVector Up = (Surface - Moon.Position).GetSafeNormal();
	const FVector Seat = Surface + Up * (Shuttle.HeightMeters * 0.5);
	const FQuat Rotation = World.SpaceFrame.TangentFrame(Seat, FVector::ZAxisVector);
	FSimUnit* Craft = World.SpawnUnit(Shuttle, Rep, Seat, Rotation);
	Craft->SetFireStance(EFireStance::HoldFire);
	Craft->LoadBoardingParty();
	Craft->DockShipId = FSimEntityId();
	Craft->DockSeatLocal = Seat;
	Craft->DockSeatRotation = Rotation;
	Craft->DockPhase = FSimUnit::EDock::Docked;
	TestTrue(TEXT("the transport landed outside the dome"), FVector::Dist(Craft->Position, Dome.Center) > Dome.Radius);
	FInteriorWorld* Ground = World.DisembarkOnSurface(*Craft, Rep, 8, false);
	if (!TestTrue(TEXT("its squad is out, in the outpost's battlefield"), Ground != nullptr && World.FindGroundSite(Craft->Position) == SiteId)) return false;

	const float Tower0 = Health(*Tower);
	World.Commands.Enqueue(MakeShared<FGroundSquadOrderCommand>(World.Clock.CurrentTick + 1, SiteId, Rep, 1)); // take the objective
	double Took = -1.0;
	for (int32 i = 0; i < 30 * 200 && Took < 0.0; ++i)
	{
		World.Step();
		if (Gen->FactionId == Rep) Took = i / 30.0;
	}
	TestTrue(FString::Printf(TEXT("the squad walked in under the dome and took the generator (%.0f s)"), Took), Took >= 0.0);
	TestEqual(TEXT("not a shot got through to the tower while the Empire held it"), Health(*Tower), Tower0);
	Step(World, 25.f);
	TestTrue(TEXT("the dome is still up, and theirs"), World.GetPlanetaryShields().Num() == 1 && World.GetPlanetaryShields()[0].Owner == Rep);
	TestEqual(TEXT("so the tower is still out of the fleet's reach"), Health(*Tower), Tower0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldDeterminismTest, "SUI.Surface.ThePlanetaryShieldIsDeterministic", SUI_TEST_FLAGS)
bool FSuiShieldDeterminismTest::RunTest(const FString& Parameters)
{
	auto Run = []() -> uint32
	{
		FSimWorld World(Content());
		FCelestialBody Moon;
		MakeMoon(World, Moon);
		FOutpost O = MakeOutpost(World, Moon);
		FSimUnit* Corvette = PlaceShip(World, Moon, TEXT("ship.corvette.cr90"), Rep, 12.0, 500.0, EFireStance::FireAtWill);
		World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Corvette->Id, O.Generator->Position));
		Step(World, 15.f);
		World.CaptureShip(*O.Generator, Rep);
		Step(World, 10.f);
		return World.StateHash();
	};
	TestEqual(TEXT("two identical runs at a shielded outpost play out identically"), Run(), Run());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldConsoleTest, "SUI.Ground.TheShieldIsLoweredAndRaisedAtItsConsole", SUI_TEST_FLAGS)
bool FSuiShieldConsoleTest::RunTest(const FString& Parameters)
{
	// The player's trooper at the console of a generator their side holds, its capture point: holding E lowers the dome. Let go and
	// hold again and it comes back up. Holding on doesn't flick it back and forth.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Gen = PlaceStructure(World, Moon, TEXT("ship.structure.shield_generator"), 0.0, 0.0, EFireStance::HoldFire);
	World.CaptureShip(*Gen, Rep);
	World.Step();
	const FSimWorld::FPlanetaryShield Dome = World.GetPlanetaryShields()[0];
	const FSimEntityId SiteId = World.FindOrCreateGroundSite(Dome.Center, 700.0);
	const FShipDefinition& Shuttle = Ship(TEXT("ship.transport.shuttle"));
	const FVector Surface = FSpaceFrame::SurfaceToWorld(Moon, -8.0, 0.0, 0.0);
	const FVector Seat = Surface + (Surface - Moon.Position).GetSafeNormal() * (Shuttle.HeightMeters * 0.5);
	const FQuat Rotation = World.SpaceFrame.TangentFrame(Seat, FVector::ZAxisVector);
	FSimUnit* Craft = World.SpawnUnit(Shuttle, Rep, Seat, Rotation);
	Craft->SetFireStance(EFireStance::HoldFire);
	Craft->DockShipId = FSimEntityId();
	Craft->DockSeatLocal = Seat;
	Craft->DockSeatRotation = Rotation;
	Craft->DockPhase = FSimUnit::EDock::Docked;
	FInteriorWorld* Ground = World.DisembarkOnSurface(*Craft, Rep, 1, /*bPossessFirst*/ true);
	if (!TestTrue(TEXT("you're on the ground at the outpost"), Ground != nullptr && World.FindGroundSite(Craft->Position) == SiteId && Ground->GetPlayerAvatar() != nullptr)) return false;
	World.Step();
	const FInteriorWorld::FCapturePoint* Console = nullptr;
	for (const FInteriorWorld::FCapturePoint& Point : Ground->GetCapturePoints()) { if (Point.StructureId == Gen->Id) Console = &Point; }
	if (!TestNotNull(TEXT("the generator has its console"), Console)) return false;
	TestTrue(TEXT("it is the shield's console"), Console->bShieldConsole);
	// Walk up to it.
	FInteriorUnit* You = Ground->GetPlayerAvatar();
	const FVector2D At = Console->Center;
	You->Position = You->PreviousPosition = FVector(At.X, At.Y, Ground->FloorAt(At.X, At.Y));
	World.Step();
	TestTrue(TEXT("standing at it, it's in reach"), Ground->ShieldConsoleInReach() != nullptr);

	auto Hold = [&](bool bE, float Seconds)
	{
		for (int32 i = 0; i < FMath::RoundToInt(Seconds * 30.f); ++i)
		{
			Ground->SetPlayerIntent(0.f, 0.f, false, 0.0, false, bE);
			World.Step();
		}
	};
	Hold(true, 1.5f);
	TestEqual(TEXT("half way: the dome is still up"), World.GetPlanetaryShields().Num(), 1);
	Hold(true, 2.f);
	TestTrue(TEXT("held for three seconds: the shield is lowered"), Gen->bShieldLowered && World.GetPlanetaryShields().Num() == 0);
	Hold(true, 4.f);
	TestTrue(TEXT("still holding: it stays lowered"), Gen->bShieldLowered);
	Hold(false, 0.5f);
	Hold(true, 3.5f);
	TestTrue(TEXT("let go and held again: it's back up"), !Gen->bShieldLowered && World.GetPlanetaryShields().Num() == 1);
	return true;
}

#endif
