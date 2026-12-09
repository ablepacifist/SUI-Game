#include "SuiTestUtils.h"
#include "SimUnit.h"
#include "CraftCollision.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Gravity from every body, and hulls resting on the ground on their real shape.

namespace
{
	// A world with a round planet, radius 3000, at the origin, a 300..4000 m orbit band, up defined by the planet.
	void MakePlanetWorld(FSimWorld& World, FCelestialBody& OutPlanet)
	{
		OutPlanet = SuiTest::Planet(3000.f); // bDefinesLocalFrame = true
		World.BattleSpace.ConfigureShell(OutPlanet.Position, OutPlanet.Radius, 300.0, 4000.0);
		World.SpaceFrame.Configure({ OutPlanet });
	}
	// A point at the given altitude above the planet surface, straight out along +X.
	FVector AtAltitude(const FCelestialBody& P, double Altitude) { return P.Position + FVector(1, 0, 0) * (P.Radius + Altitude); }

	// How far, metres, the deepest point of the unit's hull is inside the body's surface, 0 or less when it is not in the ground.
	double HullDepthInGround(const FSimUnit& Unit, const FCelestialBody& Body)
	{
		FVector Point, Normal;
		double Depth = 0.0;
		return FCraftCollision::DeepestGroundContact(Unit, Body.Position, Body.Radius, Point, Normal, Depth) ? Depth : 0.0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGravityWellTest, "SUI.Ground.GravityWellRampsInBelowOrbit", SUI_TEST_FLAGS)
bool FSuiGravityWellTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Body;
	MakePlanetWorld(World, Body);

	// The well of a 3000 m body tops out 300 m up, a tenth of its radius, = the orbit floor: no gravity where fleets fight.
	TestTrue(TEXT("the well tops out at the orbit floor"), FMath::IsNearlyEqual(World.GravityWellTopOf(Body), 300.0, 0.5));
	TestTrue(TEXT("no gravity at orbit altitude"), World.GravityAt(AtAltitude(Body, 400)).IsNearlyZero());
	TestTrue(TEXT("no gravity right at the orbit floor"), World.GravityAt(AtAltitude(Body, 300)).IsNearlyZero());

	// Inside the well: pulls toward the planet centre, -X here, growing on the way down.
	const FVector G100 = World.GravityAt(AtAltitude(Body, 100));
	const FVector G200 = World.GravityAt(AtAltitude(Body, 200));
	TestTrue(TEXT("gravity points toward the planet centre"), FVector::DotProduct(G100.GetSafeNormal(), FVector(-1, 0, 0)) > 0.99);
	TestTrue(FString::Printf(TEXT("gravity grows as you descend (%.2f at 200 m, %.2f at 100 m)"), G200.Size(), G100.Size()), G100.Size() > G200.Size() && G200.Size() > 0.5);

	// At the surface: the reference body's full pull, 0.6 x 9.8.
	const double Surface = World.GravityAt(AtAltitude(Body, 0)).Size();
	TestTrue(FString::Printf(TEXT("full pull at the surface (%.2f)"), Surface), FMath::IsNearlyEqual(Surface, 5.88, 0.05));

	// Deep space, no bodies: no gravity at all.
	FSimWorld Flat(Content());
	TestTrue(TEXT("no gravity without a body"), Flat.GravityAt(FVector(0, 0, 1000)).IsNearlyZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGravityBySizeTest, "SUI.Ground.GravityScalesWithBodySize", SUI_TEST_FLAGS)
bool FSuiGravityBySizeTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FCelestialBody Small = SuiTest::Planet(1500.f);
	const FCelestialBody Medium = SuiTest::Planet(3000.f);
	const FCelestialBody Big = SuiTest::Planet(6000.f);
	FCelestialBody Giant = SuiTest::Planet(600000.f);
	FCelestialBody Authored = SuiTest::Planet(3000.f);
	Authored.SurfaceGravity = 2.5f;
	Authored.GravityWellAltitude = 900.f;

	TestTrue(TEXT("half the size = half the pull"), FMath::IsNearlyEqual(World.SurfaceGravityOf(Small), World.SurfaceGravityOf(Medium) * 0.5, 0.01));
	TestTrue(TEXT("twice the size = twice the pull"), FMath::IsNearlyEqual(World.SurfaceGravityOf(Big), World.SurfaceGravityOf(Medium) * 2.0, 0.01));
	TestTrue(TEXT("a huge body is capped so it stays flyable"), World.SurfaceGravityOf(Giant) <= World.Rules().GravityMaxSurfaceAccel + 0.01);
	TestTrue(TEXT("a bigger body's well reaches higher"), World.GravityWellTopOf(Big) > World.GravityWellTopOf(Medium));
	TestTrue(TEXT("a body can author its own gravity"), FMath::IsNearlyEqual(World.SurfaceGravityOf(Authored), 2.5, 0.001));
	TestTrue(TEXT("a body can author its own well height"), FMath::IsNearlyEqual(World.GravityWellTopOf(Authored), 900.0, 0.001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGravityManyBodiesTest, "SUI.Ground.GravityFromManyBodiesAddsUp", SUI_TEST_FLAGS)
bool FSuiGravityManyBodiesTest::RunTest(const FString& Parameters)
{
	// A planet and a close moon whose gravity wells overlap: a ship between them feels BOTH pulls at once.
	const FCelestialBody Planet = SuiTest::Planet(3000.f);
	FCelestialBody Moon = SuiTest::Planet(1000.f, FVector(4150, 0, 0));
	Moon.bDefinesLocalFrame = false;
	const FVector Between(3100, 0, 0); // 100 m above the planet, 50 m above the moon

	FSimWorld Both(Content());
	Both.SpaceFrame.Configure({ Planet, Moon });
	FSimWorld OnlyPlanet(Content());
	OnlyPlanet.SpaceFrame.Configure({ Planet });
	FSimWorld OnlyMoon(Content());
	OnlyMoon.SpaceFrame.Configure({ Moon });

	const FVector GP = OnlyPlanet.GravityAt(Between);
	const FVector GM = OnlyMoon.GravityAt(Between);
	const FVector GBoth = Both.GravityAt(Between);
	TestTrue(TEXT("the planet pulls one way"), GP.X < -0.5);
	TestTrue(TEXT("the moon pulls the other way"), GM.X > 0.1);
	TestTrue(FString::Printf(TEXT("together they add up (%.2f + %.2f = %.2f)"), GP.X, GM.X, GBoth.X), GBoth.Equals(GP + GM, 1e-6));

	// And the moon is solid ground too: a craft set down on it rests on ITS surface, not just the main planet's.
	const FVector MoonTop = Moon.Position + FVector(0, 0, 1) * (Moon.Radius + 5.0);
	FSimUnit& Craft = *Both.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, MoonTop, FQuat::Identity);
	Craft.SetFireStance(EFireStance::HoldFire);
	Craft.SetPlayerControlled(true);
	Step(Both, 15.f);
	const double MoonAlt = FVector::Distance(Craft.Position, Moon.Position) - Moon.Radius;
	TestTrue(FString::Printf(TEXT("the craft rests on the moon (%.1f m above it)"), MoonAlt), MoonAlt > 0.0 && MoonAlt < 30.0);
	TestTrue(FString::Printf(TEXT("no part of it is in the moon (%.2f m)"), HullDepthInGround(Craft, Moon)), HullDepthInGround(Craft, Moon) < 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiMapWellsTest, "SUI.Ground.BattleMapsFightAboveTheGravityWell", SUI_TEST_FLAGS)
bool FSuiMapWellsTest::RunTest(const FString& Parameters)
{
	// The orbital battle must stay gravity-free: on a round map the orbit floor sits at or above the planet's well top.
	FSimWorld World(Content());
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
	if (!TestNotNull(TEXT("planet02 loads"), Map)) return false;
	TestTrue(TEXT("planet02 is a round map with a planet"), Map->BoundsMode == EBattleBoundsMode::PlanetShell && Map->GetBodies().Num() > 0);
	if (Map->GetBodies().Num() > 0)
	{
		const double Top = World.GravityWellTopOf(Map->GetBodies()[0]);
		TestTrue(FString::Printf(TEXT("orbit floor %.0f m is at/above the well top %.0f m"), Map->OrbitMinAltitude, Top), Map->OrbitMinAltitude >= Top - 0.5);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiRestOnSurfaceTest, "SUI.Ground.ShipRestsOnTheSurface", SUI_TEST_FLAGS)
bool FSuiRestOnSurfaceTest::RunTest(const FString& Parameters)
{
	// A craft set down gently should sit there: held up by the ground, not sinking, not floating off and not damaged by
	// resting. It starts at the surface with no speed.
	FSimWorld World(Content());
	FCelestialBody Body;
	MakePlanetWorld(World, Body);

	const FQuat Level = World.SpaceFrame.TangentFrame(AtAltitude(Body, 5), FVector(0, 1, 0)); // belly toward the ground
	FSimUnit& Craft = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, AtAltitude(Body, 5), Level);
	Craft.SetFireStance(EFireStance::HoldFire);
	Craft.SetPlayerControlled(true); // avoidance off + no input

	Step(World, 10.f);
	const double Altitude = World.SpaceFrame.Altitude(Craft.Position);
	const double HalfHeight = Craft.Definition->HeightMeters * 0.5;
	TestTrue(FString::Printf(TEXT("it rests ON the surface, on its belly (centre %.2f m up, half-height %.2f m)"), Altitude, HalfHeight), Altitude > HalfHeight - 0.5 && Altitude < HalfHeight + 1.0);
	TestTrue(FString::Printf(TEXT("no part of the hull is in the ground (%.2f m)"), HullDepthInGround(Craft, Body)), HullDepthInGround(Craft, Body) < 0.5);
	TestTrue(FString::Printf(TEXT("it has come to rest (%.2f m/s)"), Craft.GetVelocity().Size()), Craft.GetVelocity().Size() < 1.0);
	TestTrue(TEXT("resting on the ground does no damage"), Craft.IsAlive() && Craft.CurrentHull >= Craft.GetMaxHull() - 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBigShipRestsOnHullTest, "SUI.Ground.BigShipNeverSinksIntoTheGroundAndLiesDown", SUI_TEST_FLAGS)
bool FSuiBigShipRestsOnHullTest::RunTest(const FString& Parameters)
{
	// A Dreadnought set down nose first at 45 degrees with no thrust: the nose stops at the surface and the hull topples
	// over and lies on the ground, with no part ever inside the planet.
	FSimWorld World(Content());
	FCelestialBody Body;
	MakePlanetWorld(World, Body);

	const FVector Start = AtAltitude(Body, 270); // the nose, 265 m below the centre at this angle, is just above the ground
	const FVector NoseDown = FVector(-1, 1, 0).GetSafeNormal(); // 45 degrees down
	const FQuat Tilted = FRotationMatrix::MakeFromXZ(NoseDown, FVector(1, 1, 0)).ToQuat();
	FSimUnit& Dread = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, Start, Tilted);
	Dread.SetFireStance(EFireStance::HoldFire);
	Dread.SetPlayerControlled(true); // no input: it just falls and settles

	double WorstDepth = 0.0;
	double TouchedAt = -1.0, SettledAt = -1.0;
	const float HealthBefore = Dread.CurrentHull + Dread.CurrentShields;
	float MinHealth = HealthBefore;
	for (int32 i = 0; i < 240 * 30 && Dread.IsAlive(); ++i)
	{
		World.Step();
		const double Depth = HullDepthInGround(Dread, Body);
		WorstDepth = FMath::Max(WorstDepth, Depth);
		MinHealth = FMath::Min(MinHealth, Dread.CurrentHull + Dread.CurrentShields);
		const double Seconds = (i + 1) / 30.0;
		if (TouchedAt < 0.0 && Depth > 0.0) TouchedAt = Seconds;
		const bool bStill = Dread.GetVelocity().Size() < 1.0 && Dread.Motor.GetSpin().Size() < 0.02
			&& FMath::Abs(FVector::DotProduct(Dread.Forward(), World.SpaceFrame.LocalUp(Dread.Position))) < 0.15;
		if (bStill && TouchedAt >= 0.0) { if (SettledAt < 0.0) SettledAt = Seconds; }
		else SettledAt = -1.0;
	}
	const FVector Up = World.SpaceFrame.LocalUp(Dread.Position);
	const double Altitude = World.SpaceFrame.Altitude(Dread.Position);
	const double NoseTilt = FMath::Abs(FVector::DotProduct(Dread.Forward(), Up)); // 0 = lying level, 1 = standing on end
	UE_LOG(LogTemp, Display, TEXT("SUIGROUND dreadnought: touched %.1fs, settled %.1fs, worst depth %.3f m, final centre alt %.1f m, nose tilt %.3f, up-alignment %.3f, speed %.3f, spin %.4f, health %.0f -> min %.0f"),
		TouchedAt, SettledAt, WorstDepth, Altitude, NoseTilt, FVector::DotProduct(Dread.Up(), Up), Dread.GetVelocity().Size(), Dread.Motor.GetSpin().Size(), HealthBefore, MinHealth);
	TestTrue(FString::Printf(TEXT("no part of the hull was ever inside the planet (worst %.2f m)"), WorstDepth), WorstDepth < 1.0);
	TestTrue(FString::Printf(TEXT("it toppled and lies down, not standing on its nose (tilt %.2f)"), NoseTilt), NoseTilt < 0.15);
	TestTrue(FString::Printf(TEXT("its hull sits ON the ground, not hovering (centre %.0f m up)"), Altitude), Altitude > 40.0 && Altitude < 120.0);
	TestTrue(FString::Printf(TEXT("it has come to rest (%.2f m/s, spin %.3f rad/s)"), Dread.GetVelocity().Size(), Dread.Motor.GetSpin().Size()),
		Dread.GetVelocity().Size() < 1.0 && Dread.Motor.GetSpin().Size() < 0.02);
	TestTrue(TEXT("it survived settling"), Dread.IsAlive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCrashHurtsTest, "SUI.Ground.FreeFallingIntoTheSurfaceCrashes", SUI_TEST_FLAGS)
bool FSuiCrashHurtsTest::RunTest(const FString& Parameters)
{
	// A craft let go high up with no thrust falls, speeds up and crashes into the ground.
	FSimWorld World(Content());
	FCelestialBody Body;
	MakePlanetWorld(World, Body);

	FSimUnit& Craft = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, AtAltitude(Body, 250), FQuat::Identity);
	Craft.SetFireStance(EFireStance::HoldFire);
	Craft.SetPlayerControlled(true); // no input: it free-falls under gravity, starts inside the 300 m gravity well

	const float HealthBefore = Craft.CurrentHull + Craft.CurrentShields;
	float MinHealth = HealthBefore; // shields regenerate while it rests, so track the lowest point
	double WorstDepth = 0.0;
	for (int32 i = 0; i < 90 * 30; ++i)
	{
		World.Step();
		MinHealth = FMath::Min(MinHealth, Craft.CurrentHull + Craft.CurrentShields);
		if (!Craft.IsAlive()) break;
		WorstDepth = FMath::Max(WorstDepth, HullDepthInGround(Craft, Body));
	}
	TestTrue(FString::Printf(TEXT("the craft fell and crashed (alt %.0f)"), World.SpaceFrame.Altitude(Craft.Position)), World.SpaceFrame.Altitude(Craft.Position) < 50.0);
	TestTrue(FString::Printf(TEXT("a hard free-fall into the surface damages the craft (health dipped %.0f -> %.0f)"), HealthBefore, MinHealth), MinHealth < HealthBefore - 1.0f);
	TestTrue(FString::Printf(TEXT("even crashing, it never went into the ground (worst %.2f m)"), WorstDepth), WorstDepth < 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDescentDeterminismTest, "SUI.Ground.DescentIsDeterministic", SUI_TEST_FLAGS)
bool FSuiDescentDeterminismTest::RunTest(const FString& Parameters)
{
	auto RunHash = []()
	{
		FSimWorld World(Content());
		FCelestialBody Body;
		MakePlanetWorld(World, Body);
		FSimUnit& Craft = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, Body.Position + FVector(0, 0, 1) * (Body.Radius + 60.0), FQuat::Identity);
		Craft.SetPlayerControlled(true);
		// A big hull toppling on the ground exercises the turning/tumble side of the contact as well.
		const FQuat Tilted = FRotationMatrix::MakeFromXZ(FVector(-1, 1, 0).GetSafeNormal(), FVector(1, 1, 0)).ToQuat();
		FSimUnit& Dread = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, AtAltitude(Body, 270), Tilted);
		Dread.SetPlayerControlled(true);
		Step(World, 40.f);
		return World.StateHash();
	};
	TestEqual(TEXT("two identical descents hash-match"), RunHash(), RunHash());
	return true;
}

#endif
