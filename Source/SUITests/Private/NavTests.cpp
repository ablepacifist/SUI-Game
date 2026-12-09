#include "SuiTestUtils.h"
#include "SpacePlanner.h"
#include "SimUnit.h"
#include "SimCommands.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Space routing: straight when clear, around hulls when blocked.

namespace
{
	// Walk the planned legs from the mover's position. True when every leg clears the obstacles at the given clearance.
	bool EveryLegClear(const FSimWorld& World, const FSimUnit& Mover, const TArray<FVector>& Waypoints, double Clearance)
	{
		FVector From = Mover.Position;
		for (const FVector& To : Waypoints)
		{
			FSimEntityId Blocker;
			if (!FSpacePlanner::SegmentClear(World, Mover.Id, From, To, Clearance, Blocker)) return false;
			From = To;
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavStraightTest, "SUI.Nav.StraightLineWhenClear", SUI_TEST_FLAGS)
bool FSuiNavStraightTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Mover = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, FVector(0, 0, -1000), FQuat::Identity);
	const FVector Goal(0, 0, 1000); // open space between: nothing to route round
	const double Clearance = Mover.BoundingRadius() + 40.0;

	TArray<FVector> Wp;
	FSpacePlanner::PlanPath(World, Mover, Goal, Clearance, Wp);
	TestEqual(TEXT("a clear line gives a single leg"), Wp.Num(), 1);
	if (Wp.Num() == 1) TestTrue(TEXT("...straight to the goal"), Wp[0].Equals(Goal));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavRoutesAroundHullTest, "SUI.Nav.RoutesAroundHull", SUI_TEST_FLAGS)
bool FSuiNavRoutesAroundHullTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Hull = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, FVector::ZeroVector, FQuat::Identity); // 750 x 210 x 95 capital
	Hull.SetFireStance(EFireStance::HoldFire);
	FSimUnit& Mover = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, FVector(0, 0, -1200), FQuat::Identity);
	const FVector Goal(0, 0, 1200); // beyond the hull. The straight line goes through it
	const double Clearance = Mover.BoundingRadius() + 40.0;

	// Precondition: the straight line really is blocked, otherwise the test proves nothing.
	FSimEntityId Blocker;
	TestFalse(TEXT("the straight line is blocked by the hull"), FSpacePlanner::SegmentClear(World, Mover.Id, Mover.Position, Goal, Clearance, Blocker));

	TArray<FVector> Wp;
	FSpacePlanner::PlanPath(World, Mover, Goal, Clearance, Wp);
	TestTrue(FString::Printf(TEXT("routed round the hull (%d legs)"), Wp.Num()), Wp.Num() >= 2);
	TestTrue(TEXT("the route ends at the goal"), Wp.Num() > 0 && Wp.Last().Equals(Goal));
	TestTrue(TEXT("every leg clears the hull"), EveryLegClear(World, Mover, Wp, Clearance));
	return true;
}

// A capital ordered to the far side of another flies around it and arrives without ramming, through the real sim.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavCapitalRoutesTest, "SUI.Nav.CapitalShipRoutesAroundAHullInBattle", SUI_TEST_FLAGS)
bool FSuiNavCapitalRoutesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Hull = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, FVector::ZeroVector, FQuat::Identity); // 750 m capital, in the way
	Hull.SetFireStance(EFireStance::HoldFire);
	FSimUnit& Mover = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, -2500), FQuat::Identity); // another full-size capital
	Mover.SetFireStance(EFireStance::HoldFire);

	const FVector Goal = U(0, 0, 2500); // beyond the hull, so it has to go around
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Mover.Id, Goal, false));

	int32 WorstOverlap = 0;
	bool bArrived = false;
	for (int32 i = 0; i < 180 * 30; ++i)
	{
		World.Step();
		WorstOverlap = FMath::Max(WorstOverlap, World.Collision.CountOverlaps(World.GetUnits()));
		if (FVector::Distance(Mover.Position, Goal) < 400.0) { bArrived = true; break; }
	}
	TestTrue(FString::Printf(TEXT("the capital reached the far side (%.0f,%.0f,%.0f)"), Mover.Position.X, Mover.Position.Y, Mover.Position.Z), bArrived);
	TestEqual(TEXT("it never overlapped the hull"), WorstOverlap, 0);
	TestEqual(FString::Printf(TEXT("it went AROUND without ever contacting the hull (%d contacts)"), World.Collision.ContactsResolvedTotal), World.Collision.ContactsResolvedTotal, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavDeterminismTest, "SUI.Nav.PlanIsDeterministic", SUI_TEST_FLAGS)
bool FSuiNavDeterminismTest::RunTest(const FString& Parameters)
{
	auto Plan = [](TArray<FVector>& Out)
	{
		FSimWorld World(Content());
		World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, FVector::ZeroVector, FQuat::Identity);
		FSimUnit& Mover = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, FVector(0, 0, -1200), FQuat::Identity);
		FSpacePlanner::PlanPath(World, Mover, FVector(0, 0, 1200), Mover.BoundingRadius() + 40.0, Out);
	};
	TArray<FVector> A, B;
	Plan(A);
	Plan(B);
	bool bSame = A.Num() == B.Num();
	for (int32 i = 0; bSame && i < A.Num(); ++i) bSame = A[i].Equals(B[i], 0.0); // bit-for-bit, not just near
	TestTrue(FString::Printf(TEXT("two identical setups plan the same route (%d vs %d legs)"), A.Num(), B.Num()), bSame);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavReplanTest, "SUI.Nav.ReplansWhenObstacleMoves", SUI_TEST_FLAGS)
bool FSuiNavReplanTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Mover = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, FVector(0, 0, -1500), FQuat::Identity);
	Mover.SetFireStance(EFireStance::HoldFire);
	const FVector Goal(0, 0, 1500);

	// A move order over open space: the plan is a single clear leg straight to the goal.
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Mover.Id, Goal, false));
	World.Step();
	if (!TestTrue(TEXT("the ship is flying a plan"), Mover.Navigator.HasPlan())) return false;
	TestTrue(TEXT("the clear plan heads straight for the goal"), Mover.Navigator.GetDestination().Equals(Goal));

	// Drop a capital hull right across the planned line. The next tick must re-validate and route round it.
	FSimUnit& Hull = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, FVector::ZeroVector, FQuat::Identity);
	Hull.SetFireStance(EFireStance::HoldFire);
	World.Step();
	TestTrue(TEXT("still on a plan toward the same goal"), Mover.Navigator.HasPlan() && Mover.Navigator.GetPlanGoal().Equals(Goal));
	TestFalse(TEXT("but now steering to a detour waypoint, not straight at the goal"), Mover.Navigator.GetDestination().Equals(Goal));
	return true;
}

#endif
