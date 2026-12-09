#include "SuiTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	bool Near(const FVector& A, const FVector& B, double Tolerance = 1e-3) { return FVector::Distance(A, B) < Tolerance; }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSpaceFrameFlatTest, "SUI.SpaceFrame.UnconfiguredBehavesLikeTheFlatWorld", SUI_TEST_FLAGS)
bool FSuiSpaceFrameFlatTest::RunTest(const FString& Parameters)
{
	FSpaceFrame Frame;
	const FVector P = U(120, 345, -60);
	TestEqual(TEXT("up is +Z"), Frame.LocalUp(P), FVector::UpVector);
	TestEqual(TEXT("altitude is Z"), Frame.Altitude(P), 345.0, 1e-4);
	const FVector T = Frame.TangentToward(P, U(1120, 900, -60));
	TestEqual(TEXT("tangent is horizontal"), T.Z, 0.0, 1e-5);
	TestEqual(TEXT("tangent points right (+Y)"), T.Y, 1.0, 1e-4);
	TestFalse(TEXT("nothing occludes"), Frame.IsOccluded(FVector::ZeroVector, U(0, 0, 1000)));
	TestEqual(TEXT("waypoint is the target"), Frame.NextWaypoint(FVector::ZeroVector, U(500, 0, 0), 100.0), U(500, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSpaceFrameUpTest, "SUI.SpaceFrame.LocalUpPointsAwayFromThePlanet", SUI_TEST_FLAGS)
bool FSuiSpaceFrameUpTest::RunTest(const FString& Parameters)
{
	FSpaceFrame Frame;
	Frame.Configure({ Planet(3000.f) });
	TestTrue(TEXT("above: up"), Near(U(0, 1, 0), Frame.LocalUp(U(0, 4000, 0))));
	TestTrue(TEXT("side: right"), Near(U(1, 0, 0), Frame.LocalUp(U(4000, 0, 0))));
	TestTrue(TEXT("far side's up points the other way"), Near(U(0, -1, 0), Frame.LocalUp(U(0, -4000, 0))));
	TestEqual(TEXT("altitude above the surface"), Frame.Altitude(U(0, 0, -4000)), 1000.0, 1e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSpaceFrameTangentTest, "SUI.SpaceFrame.TangentFrameIsOrthonormalEvenWithAVerticalHint", SUI_TEST_FLAGS)
bool FSuiSpaceFrameTangentTest::RunTest(const FString& Parameters)
{
	FSpaceFrame Frame;
	Frame.Configure({ Planet(3000.f) });
	for (const FVector& P : { U(0, 4000, 0), U(0, -4000, 0), U(2000, 2000, 2000) })
	{
		for (const FVector& Hint : { U(0, 1, 0), U(0, -1, 0), U(0, 0, 1), P })
		{
			const FQuat F = Frame.TangentFrame(P, Hint);
			if (F.ContainsNaN())
			{
				AddError(FString::Printf(TEXT("NaN frame at %s hint %s"), *P.ToString(), *Hint.ToString()));
				continue;
			}
			TestTrue(TEXT("frame up = local up"), FVector::DotProduct(F.GetUpVector(), Frame.LocalUp(P)) > 0.999);
			TestEqual(TEXT("forward lies in the tangent plane"), FVector::DotProduct(F.GetUpVector(), F.GetForwardVector()), 0.0, 1e-4);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSpaceFrameMoveAlongTest, "SUI.SpaceFrame.MoveAlongKeepsAltitude", SUI_TEST_FLAGS)
bool FSuiSpaceFrameMoveAlongTest::RunTest(const FString& Parameters)
{
	FSpaceFrame Frame;
	Frame.Configure({ Planet(3000.f) });
	const FVector End = Frame.MoveAlong(U(0, 4000, 0), U(0, 0, 1), 4000.0 * UE_DOUBLE_PI * 0.5); // a quarter of the way round
	TestEqual(TEXT("same altitude"), End.Size(), 4000.0, 0.5);
	TestTrue(FString::Printf(TEXT("a quarter turn lands on the forward side (%s)"), *End.ToString()), Near(U(0, 0, 4000), End, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSpaceFrameSurfaceTest, "SUI.SpaceFrame.SurfaceCoordinatesRoundTrip", SUI_TEST_FLAGS)
bool FSuiSpaceFrameSurfaceTest::RunTest(const FString& Parameters)
{
	FCelestialBody Body = Planet(3000.f, U(100, -200, 50));
	Body.Orientation = UEuler(10, 20, 30);
	const double Cases[][3] = { { 0, 0, 0 }, { 45, 90, 500 }, { -60, -135, 1500 }, { 89, 10, 10 } };
	for (const auto& C : Cases)
	{
		const FVector W = FSpaceFrame::SurfaceToWorld(Body, C[0], C[1], C[2]);
		double Latitude, Longitude, Altitude;
		FSpaceFrame::WorldToSurface(Body, W, Latitude, Longitude, Altitude);
		TestEqual(TEXT("latitude"), Latitude, C[0], 0.01);
		if (FMath::Abs(C[0]) < 89.5) TestEqual(TEXT("longitude"), Longitude, C[1], 0.01);
		TestEqual(TEXT("altitude"), Altitude, C[2], 0.05);
	}
	// Grid convention: latitude 90 is the body's up, longitude 0 its forward, longitude 90 its right.
	const FCelestialBody Plain = Planet(1000.f);
	TestTrue(TEXT("lat 90 = +Z"), Near(FSpaceFrame::SurfaceToWorld(Plain, 90, 0, 0), FVector(0, 0, 1000)));
	TestTrue(TEXT("lon 0 = +X"), Near(FSpaceFrame::SurfaceToWorld(Plain, 0, 0, 0), FVector(1000, 0, 0)));
	TestTrue(TEXT("lon 90 = +Y"), Near(FSpaceFrame::SurfaceToWorld(Plain, 0, 90, 0), FVector(0, 1000, 0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSpaceFrameRouteTest, "SUI.SpaceFrame.RouteToTheFarSideGoesAroundDeterministically", SUI_TEST_FLAGS)
bool FSuiSpaceFrameRouteTest::RunTest(const FString& Parameters)
{
	FSpaceFrame Frame;
	Frame.Configure({ Planet(3000.f) });
	constexpr double Clearance = 400.0;
	const FVector From = U(0, 0, -4500);
	const FVector To = U(0, 0, 4500); // exactly opposite: the straight line goes through the centre
	TestTrue(TEXT("blocked"), Frame.IsOccluded(From, To));
	TestFalse(TEXT("first waypoint goes round"), Frame.NextWaypoint(From, To, Clearance).Equals(To));

	TArray<FVector> Route;
	Frame.BuildRoute(From, To, Clearance, Route);
	TestTrue(TEXT("reaches the destination"), Route.Num() < 32);
	TestEqual(TEXT("ends at the destination"), Route.Last(), To);
	FVector P = From;
	for (const FVector& Next : Route)
	{
		if (SphereMath::SegmentIntersectsSphere(P, Next, FVector::ZeroVector, 3000.0 + Clearance * 0.5))
		{
			AddError(FString::Printf(TEXT("Leg %s -> %s cuts into the planet"), *P.ToString(), *Next.ToString()));
		}
		P = Next;
	}
	TArray<FVector> Again;
	Frame.BuildRoute(From, To, Clearance, Again);
	TestTrue(TEXT("same route every time"), Route == Again);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSpaceFrameSightTest, "SUI.SpaceFrame.SightLinesBlockedOnlyWhenThePlanetIsInTheWay", SUI_TEST_FLAGS)
bool FSuiSpaceFrameSightTest::RunTest(const FString& Parameters)
{
	FSpaceFrame Frame;
	Frame.Configure({ Planet(3000.f) });
	TestTrue(TEXT("through the planet: blocked"), Frame.IsOccluded(U(0, 0, -4000), U(0, 0, 4000)));
	TestFalse(TEXT("above it: clear"), Frame.IsOccluded(U(-1000, 4000, 0), U(1000, 4000, 0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBattleSpaceShellTest, "SUI.SpaceFrame.ShellPullsCraftIntoTheAltitudeBand", SUI_TEST_FLAGS)
bool FSuiBattleSpaceShellTest::RunTest(const FString& Parameters)
{
	FSpaceFrame Frame;
	FBattleSpace Space(Frame);
	Space.ConfigureShell(FVector::ZeroVector, 3000.0, 300.0, 4000.0);
	const FVector Low = U(3100, 0, 0), High = U(0, 6990, 0), Middle = U(0, 0, -5000);
	TestTrue(TEXT("too low: pushed away from the planet"), FVector::DotProduct(Space.InwardPull(Low), Low.GetSafeNormal()) > 0.0);
	TestTrue(TEXT("too high: pulled back down"), FVector::DotProduct(Space.InwardPull(High), High.GetSafeNormal()) < 0.0);
	TestEqual(TEXT("inside the band: no pull"), Space.InwardPull(Middle), FVector::ZeroVector);
	TestEqual(TEXT("clamped up to the floor"), Space.ClampToShell(U(0, 0, 100)).Size(), 3300.0, 0.01);
	TestEqual(TEXT("clamped down to the ceiling"), Space.ClampToShell(U(0, 0, 9000)).Size(), 7000.0, 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShipStopsAtThePlanetTest, "SUI.SpaceFrame.AShipFlownIntoThePlanetIsStoppedAndTakesDamage", SUI_TEST_FLAGS)
bool FSuiShipStopsAtThePlanetTest::RunTest(const FString& Parameters)
{
	// The planet is solid: a craft driven straight at it is stopped at the surface and takes ram damage.
	FSimWorld World(Content());
	const double Radius = 3000.0;
	World.SpaceFrame.Configure({ Planet(static_cast<float>(Radius)) });            // local up / altitude
	World.BattleSpace.ConfigureShell(FVector::ZeroVector, Radius, 100.0, 4000.0);  // the solid planet + altitude band

	// A fighter 300 m above the surface, nose pointed straight down at the planet centre, flown by the player so the
	// AI's avoidance does not steer it away - a player gets only the collision warning, then the hard stop.
	const FVector Start = FVector(0, 0, Radius + 300.0);
	FSimUnit* Unit = World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Rep, Start, FQuat::FindBetweenNormals(FVector(1, 0, 0), FVector(0, 0, -1)));
	if (!TestNotNull(TEXT("fighter spawns"), Unit)) return false;
	Unit->bIsPlayerControlled = true;
	Unit->Navigator.Stop();
	const float StartHealth = Unit->CurrentHull + Unit->CurrentShields;

	FControlIntent Dive;
	Dive.Throttle = 1.f; // full speed, straight down
	double LowestAltitude = TNumericLimits<double>::Max();
	for (int32 i = 0; i < 30 * 8; ++i)
	{
		Unit->Motor.SetIntent(Dive);
		World.Step();
		LowestAltitude = FMath::Min(LowestAltitude, World.SpaceFrame.Altitude(Unit->Position));
	}

	TestTrue(FString::Printf(TEXT("it never sinks into the planet (lowest altitude %.1f m)"), LowestAltitude), LowestAltitude > -5.0);
	const float EndHealth = Unit->CurrentHull + Unit->CurrentShields;
	TestTrue(FString::Printf(TEXT("it takes ram damage at the surface (%.0f -> %.0f)"), StartHealth, EndHealth), EndHealth < StartHealth);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlanetStopsShotsTest, "SUI.SpaceFrame.ProjectilesStopAtThePlanet", SUI_TEST_FLAGS)
bool FSuiPlanetStopsShotsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	World.SpaceFrame.Configure({ Planet(300.f) });
	FSimUnit& Target = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Sep, U(0, 0, 800), FQuat::Identity);
	FSimUnit& Shooter = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, U(0, 0, -800), FQuat::Identity);
	Shooter.SetFireStance(EFireStance::HoldFire);
	Target.SetFireStance(EFireStance::HoldFire);
	int32 Impacts = 0;
	World.Events.OnProjectileBodyImpact.AddLambda([&Impacts](const FProjectileBodyImpactEvent&) { ++Impacts; });
	World.Projectiles.Spawn(*Content().Find<FProjectileDefinition>(TEXT("projectile.laser.blue")), nullptr, Shooter.Id, U(0, 0, -600), U(0, 0, 800), &Target);
	Step(World, 3.f);
	TestEqual(TEXT("the shot hits the planet"), Impacts, 1);
	TestEqual(TEXT("nothing reaches the hull behind it"), Target.CurrentHull, Target.GetMaxHull());
	TestEqual(TEXT("or the shields"), Target.CurrentShields, Target.GetMaxShields());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNoFireThroughPlanetTest, "SUI.SpaceFrame.TurretsDoNotEngageThroughThePlanet", SUI_TEST_FLAGS)
bool FSuiNoFireThroughPlanetTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& A = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, U(0, 0, -1000), UEuler(0, 90, 0));
	FSimUnit& B = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Sep, U(0, 0, 1000), UEuler(0, 90, 0));
	World.SpaceFrame.Configure({ Planet(400.f) });
	Step(World, 8.f);
	TestEqual(TEXT("no shots through the planet (A)"), A.CurrentHull + A.CurrentShields, A.GetMaxHull() + A.GetMaxShields(), 0.01f);
	TestEqual(TEXT("no shots through the planet (B)"), B.CurrentHull + B.CurrentShields, B.GetMaxHull() + B.GetMaxShields(), 0.01f);
	// Control: without the planet the same two ships do fight.
	World.SpaceFrame.Reset();
	Step(World, 8.f);
	TestTrue(TEXT("with a clear line they exchange fire"), A.CurrentHull + A.CurrentShields < A.GetMaxHull() + A.GetMaxShields());
	return true;
}

#endif
