#include "SuiTestUtils.h"
#include "SimCommands.h"
#include "SuiOrders.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Flying between the bodies of a system, gravity wells and jump points, on the planet02 map: the moon we fight over and
// the big planet it orbits.

namespace
{
	const FBattleMapDefinition* SystemMap() { return Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02")); }

	const FCelestialBody* FindBody(const FSimWorld& World, const TCHAR* Id)
	{
		return World.SpaceFrame.GetBodies().FindByPredicate([Id](const FCelestialBody& Body) { return Body.Id == FName(Id); });
	}

	/** The map's world without its fleets: bodies, orbits, bounds, jump points. */
	bool StageSystem(FSimWorld& World)
	{
		const FBattleMapDefinition* Map = SystemMap();
		if (Map == nullptr) return false;
		World.Match.Begin(*Map, /*bStartingFleets*/ false);
		World.Match.KeepPlaying();
		return FindBody(World, TEXT("bigplanet")) != nullptr;
	}

	/** A point Altitude above a body, on the side facing Toward. */
	FVector Above(const FCelestialBody& Body, const FVector& Toward, double Altitude)
	{
		return Body.Position + (Toward - Body.Position).GetSafeNormal() * (Body.Radius + Altitude);
	}

	int32 JumpPointIndex(const FSimWorld& World, const TCHAR* Id)
	{
		for (int32 i = 0; i < World.Reinforcements.NumJumpPoints(); ++i)
		{
			if (World.Reinforcements.JumpPointId(i) == FName(Id)) return i;
		}
		return INDEX_NONE;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSystemUpTest, "SUI.System.UpPointsAwayFromTheNearestPlanet", SUI_TEST_FLAGS)
bool FSuiSystemUpTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	if (!TestTrue(TEXT("planet02 with its big planet"), StageSystem(World))) return false;
	const FCelestialBody& Moon = World.SpaceFrame.GetPrimary();
	const FCelestialBody& Big = *FindBody(World, TEXT("bigplanet"));

	const FVector OverBig = Above(Big, Moon.Position, 1500.0);
	TestTrue(TEXT("over the big planet, up points away from it"), FVector::DotProduct(World.SpaceFrame.LocalUp(OverBig), (OverBig - Big.Position).GetSafeNormal()) > 0.999);
	TestEqual(TEXT("altitude is over the big planet"), World.SpaceFrame.Altitude(OverBig), 1500.0, 1.0);
	const FVector OverMoon = Above(Moon, Big.Position, 1500.0);
	TestTrue(TEXT("over the moon, up points away from the moon"), FVector::DotProduct(World.SpaceFrame.LocalUp(OverMoon), (OverMoon - Moon.Position).GetSafeNormal()) > 0.999);
	// Halfway across, up is a smooth blend, never zero or NaN.
	const FVector Middle = (Moon.Position + Big.Position) * 0.5;
	const FVector MiddleUp = World.SpaceFrame.LocalUp(Middle);
	TestTrue(TEXT("halfway up is a unit vector"), FMath::IsNearlyEqual(MiddleUp.Size(), 1.0, 1e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSystemPickTest, "SUI.System.RightClickOnAnotherPlanetPicksAPointAboveIt", SUI_TEST_FLAGS)
bool FSuiSystemPickTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	if (!TestTrue(TEXT("planet02 with its big planet"), StageSystem(World))) return false;
	const FCelestialBody& Moon = World.SpaceFrame.GetPrimary();
	const FCelestialBody& Big = *FindBody(World, TEXT("bigplanet"));

	// A fleet 1500 m over the moon. The camera hangs above it and looks out at the big planet.
	FSuiOrderIssuer Orders(World);
	const FVector Fleet = Above(Moon, FVector(4500, 0, 0), 1500.0);
	Orders.SetReference(Fleet);
	const FVector Camera = Fleet + World.SpaceFrame.LocalUp(Fleet) * 3000.0;
	FVector Picked;
	TestTrue(TEXT("a ray at the big planet picks a point"), Orders.PickOnReference(Camera, (Big.Position - Camera).GetSafeNormal(), Picked));
	TestEqual(TEXT("the point is on the big planet's side"), World.SpaceFrame.FrameBodyAt(Picked), 1);
	TestEqual(TEXT("at the fleet's height over it"), FVector::Distance(Picked, Big.Position) - Big.Radius, 1500.0, 5.0);

	// Looking down at the moon still picks the moon.
	TestTrue(TEXT("a ray at the moon picks a point"), Orders.PickOnReference(Camera, (Moon.Position - Camera).GetSafeNormal(), Picked));
	TestEqual(TEXT("over the moon"), World.SpaceFrame.FrameBodyAt(Picked), 0);
	TestEqual(TEXT("at the fleet's height over the moon"), FVector::Distance(Picked, Moon.Position) - Moon.Radius, 1500.0, 5.0);

	// Out into empty space, away from both: still a point, inside the system.
	const FVector Away = (Fleet - Big.Position).GetSafeNormal();
	TestTrue(TEXT("a ray into open space still picks a point"), Orders.PickOnReference(Camera, (Away + World.SpaceFrame.LocalUp(Fleet) * 0.3).GetSafeNormal(), Picked));
	TestTrue(TEXT("and it is inside the system"), World.BattleSpace.ClampInside(Picked).Equals(Picked, 1e-3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSystemTravelTest, "SUI.System.MoveOrderFliesToAnotherPlanet", SUI_TEST_FLAGS)
bool FSuiSystemTravelTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	if (!TestTrue(TEXT("planet02 with its big planet"), StageSystem(World))) return false;
	const FCelestialBody& Moon = World.SpaceFrame.GetPrimary();
	const FCelestialBody& Big = *FindBody(World, TEXT("bigplanet"));

	const FVector Start = Above(Moon, Big.Position + FVector(20000, 0, 0), 1500.0);
	FSimUnit* Frigate = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, Start, World.SpaceFrame.TangentFrame(Start, FVector::ForwardVector));
	if (!TestNotNull(TEXT("frigate"), Frigate)) return false;
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Frigate->Id, Above(Big, Moon.Position, 1500.0)));

	// Through the moon's well, across open space at cruise speed, into the big planet's well. Base speed alone would take
	// far longer than the time allowed.
	double TopSpeed = 0.0, LowestAltitude = TNumericLimits<double>::Max();
	const int32 MaxTicks = 12 * 60 * FSimClock::TickRate;
	int32 Tick = 0;
	for (; Tick < MaxTicks; ++Tick)
	{
		World.Step();
		TopSpeed = FMath::Max(TopSpeed, static_cast<double>(Frigate->Motor.GetCurrentSpeed()));
		LowestAltitude = FMath::Min(LowestAltitude, World.SpaceFrame.Altitude(Frigate->Position));
		if (Tick > 30 && !Frigate->Navigator.HasDestination() && !Frigate->Navigator.IsAligning()) break;
	}
	const double AltitudeOverBig = FVector::Distance(Frigate->Position, Big.Position) - Big.Radius;
	AddInfo(FString::Printf(TEXT("arrived after %.0f s, top speed %.0f m/s, %.0f m over the big planet"), Tick / static_cast<double>(FSimClock::TickRate), TopSpeed, AltitudeOverBig));
	TestTrue(TEXT("it arrived"), Tick < MaxTicks);
	TestTrue(TEXT("the trip takes about two minutes, not four"), Tick < 150 * FSimClock::TickRate);
	TestTrue(FString::Printf(TEXT("it is over the big planet (%.0f m up)"), AltitudeOverBig), AltitudeOverBig > 500.0 && AltitudeOverBig < 2600.0);
	TestTrue(TEXT("it cruised faster than its normal top speed on the way"), TopSpeed > Frigate->Definition->MaxSpeed * 3.0);
	TestTrue(FString::Printf(TEXT("it never went into a planet (lowest %.0f m)"), LowestAltitude), LowestAltitude > 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSystemRideAlongTest, "SUI.System.ShipsInAPlanetsGravityWellMoveWithIt", SUI_TEST_FLAGS)
bool FSuiSystemRideAlongTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	if (!TestTrue(TEXT("planet02 with its big planet"), StageSystem(World))) return false;
	const FCelestialBody& Moon = World.SpaceFrame.GetPrimary();
	const FCelestialBody& Big = *FindBody(World, TEXT("bigplanet"));
	TestTrue(TEXT("the big planet orbits"), Big.bOrbiting);

	const FVector Parked = Above(Big, Moon.Position, 2000.0);
	FSimUnit* Frigate = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, Parked, World.SpaceFrame.TangentFrame(Parked, FVector::ForwardVector));
	const FVector BigStart = Big.Position;
	const FVector OffsetStart = Frigate->Position - Big.Position;
	const int32 JumpPoint = JumpPointIndex(World, TEXT("jump.big_planet"));
	const FVector JumpOffsetStart = World.Reinforcements.JumpPointCenter(JumpPoint) - Big.Position;
	Step(World, 60.f);

	const double PlanetMoved = FVector::Distance(Big.Position, BigStart);
	const double Drift = FVector::Distance(Frigate->Position - Big.Position, OffsetStart);
	AddInfo(FString::Printf(TEXT("the planet moved %.0f m, the parked ship drifted %.1f m from its spot over it"), PlanetMoved, Drift));
	TestTrue(TEXT("the planet moved, slower than the ships fly"), PlanetMoved > 300.0 && PlanetMoved / 60.0 < Frigate->Definition->MaxSpeed);
	TestTrue(TEXT("the parked ship stayed over the same spot"), Drift < 20.0);
	TestTrue(TEXT("the planet's jump point moved with it"), JumpPoint != INDEX_NONE && (World.Reinforcements.JumpPointCenter(JumpPoint) - Big.Position).Equals(JumpOffsetStart, 1e-3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSystemCruiseTest, "SUI.System.ShipsCruiseFasterFarFromGravityWells", SUI_TEST_FLAGS)
bool FSuiSystemCruiseTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	if (!TestTrue(TEXT("planet02 with its big planet"), StageSystem(World))) return false;
	const FCelestialBody& Moon = World.SpaceFrame.GetPrimary();
	const double Cruise = World.Rules().CruiseSpeedMultiplier;

	TestEqual(TEXT("normal speed where the fleets fight round the moon"), World.CruiseMultiplierAt(FVector(4500, 0, 0)), 1.0, 1e-6);
	const FVector Deep = World.Reinforcements.JumpPointCenter(JumpPointIndex(World, TEXT("jump.deep_space")));
	TestEqual(TEXT("full cruise in open space"), World.CruiseMultiplierAt(Deep), Cruise, 1e-6);
	const FVector Edge = Moon.Position + FVector(1, 0, 0) * (World.GravityWellRadiusOf(Moon) * (1.0 + World.Rules().CruiseRampFraction * 0.5));
	const double Ramp = World.CruiseMultiplierAt(Edge);
	TestTrue(TEXT("just past the moon's well it is part way"), Ramp > 1.0 && Ramp < Cruise);

	// An Interdictor carries its own gravity well: ships near it slow to normal speed even in open space.
	FSimUnit* Interdictor = World.SpawnUnit(Ship(TEXT("ship.cruiser.interdictor")), Sep, Deep, FQuat::Identity);
	if (!TestNotNull(TEXT("interdictor"), Interdictor)) return false;
	TestTrue(TEXT("it projects a gravity well"), Interdictor->Definition->GravityWellRadius > 0.f);
	World.Step();
	TestEqual(TEXT("normal speed inside its well"), World.CruiseMultiplierAt(Deep + FVector(0, 1000, 0)), 1.0, 1e-6);

	// A frigate let loose in open space, away from the Interdictor, really does fly faster.
	const FVector Open = Deep + FVector(0, 0, 9000);
	FSimUnit* Frigate = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, Open, FQuat::Identity);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Frigate->Id, Open + FVector(0, 30000, 0)));
	Step(World, 20.f);
	TestTrue(FString::Printf(TEXT("cruising at %.0f m/s, top speed %.0f"), Frigate->Motor.GetCurrentSpeed(), Frigate->Definition->MaxSpeed),
		Frigate->Motor.GetCurrentSpeed() > Frigate->Definition->MaxSpeed * 3.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSystemSharedJumpPointsTest, "SUI.System.AnySideCanCallShipsInAtAnyJumpPoint", SUI_TEST_FLAGS)
bool FSuiSystemSharedJumpPointsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	if (!TestTrue(TEXT("planet02 with its big planet"), StageSystem(World))) return false;
	FReinforcementSystem& R = World.Reinforcements;
	TestTrue(TEXT("several jump points"), R.NumJumpPoints() >= 3);
	int32 Cost = 0;
	for (int32 i = 0; i < R.NumJumpPoints(); ++i)
	{
		TestTrue(FString::Printf(TEXT("the Republic can drop at %s"), *R.JumpPointId(i).ToString()), R.CanReinforce(Rep, TEXT("ship.frigate.lancer"), R.JumpPointCenter(i), Cost) == EReinforceResult::Accepted);
		TestTrue(FString::Printf(TEXT("so can the enemy at %s"), *R.JumpPointId(i).ToString()), R.CanReinforce(Sep, TEXT("ship.frigate.victory"), R.JumpPointCenter(i), Cost) == EReinforceResult::Accepted);
	}
	TestTrue(TEXT("but not outside them"), R.CanReinforce(Rep, TEXT("ship.frigate.lancer"), FVector(0, 0, 20000), Cost) == EReinforceResult::OutsideJumpPoint);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSystemJumpOutTest, "SUI.System.JumpingOutReturnsTheShipToTheReserve", SUI_TEST_FLAGS)
bool FSuiSystemJumpOutTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FBattleMapDefinition* Map = SystemMap();
	if (!TestNotNull(TEXT("planet02"), Map)) return false;
	World.Match.Begin(*Map);

	// A Republic ship that isn't the flagship and is on the roster.
	FSimUnit* Leaving = nullptr;
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->FactionId == Rep && !Unit->Squadron && !Unit->IsStructure() && World.Match.FlagshipOf(Rep) != Unit
			&& World.Reinforcements.StockRemaining(Rep, Unit->Definition->Id) >= 0 && World.Reinforcements.GetSide(Rep)->RosterDefinition->Find(Unit->Definition->Id))
		{
			Leaving = Unit;
			break;
		}
	}
	if (!TestNotNull(TEXT("a Republic ship to send out"), Leaving)) return false;
	const FSimEntityId Id = Leaving->Id;
	const FName DefinitionId = Leaving->Definition->Id;
	const int32 StockBefore = World.Reinforcements.StockRemaining(Rep, DefinitionId);
	const int32 PopulationBefore = World.Reinforcements.PopulationUsed(Rep);
	bool bStreakedOut = false;
	World.Events.OnHyperspaceArrival.AddLambda([&](const FHyperspaceArrivalEvent& E) { if (E.EntityId == Id && E.bLeaving) bStreakedOut = true; });

	// The flagship can't leave.
	TestTrue(TEXT("the flagship stays"), World.Reinforcements.OrderJumpOut(*World.Match.FlagshipOf(Rep)) == EJumpOutResult::Flagship);

	World.Commands.Enqueue(MakeShared<FJumpOutCommand>(World.Clock.CurrentTick + 1, Id));
	int32 Tick = 0;
	for (; Tick < 180 * FSimClock::TickRate && World.FindUnit(Id) != nullptr; ++Tick) World.Step();
	AddInfo(FString::Printf(TEXT("left after %.0f s"), Tick / static_cast<double>(FSimClock::TickRate)));
	TestNull(TEXT("the ship has left the battle"), World.FindUnit(Id));
	TestTrue(TEXT("it streaked out through hyperspace"), bStreakedOut);
	TestEqual(TEXT("it is back in the reserve"), World.Reinforcements.StockRemaining(Rep, DefinitionId), StockBefore + 1);
	TestEqual(TEXT("counted as jumped out"), World.Reinforcements.ShipsJumpedOut(Rep), 1);
	TestTrue(TEXT("its population is free again"), World.Reinforcements.PopulationUsed(Rep) < PopulationBefore);
	TestTrue(TEXT("the battle goes on"), World.Match.IsRunning());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSystemJumpOutFlightTest, "SUI.System.JumpOutFliesToTheNearestJumpPointAndANewOrderCancelsIt", SUI_TEST_FLAGS)
bool FSuiSystemJumpOutFlightTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	if (!TestTrue(TEXT("planet02 with its big planet"), StageSystem(World))) return false;
	const FCelestialBody& Moon = World.SpaceFrame.GetPrimary();
	const TCHAR* Lancer = TEXT("ship.frigate.lancer");

	// Two frigates on the moon's far side, well away from every jump point.
	const FVector Start = Above(Moon, FVector(0, -4500, 0), 1500.0);
	FSimUnit* Leaving = World.SpawnUnit(Ship(Lancer), Rep, Start, World.SpaceFrame.TangentFrame(Start, FVector::ForwardVector));
	FSimUnit* Staying = World.SpawnUnit(Ship(Lancer), Rep, Start + FVector(0, 0, 600), World.SpaceFrame.TangentFrame(Start, FVector::ForwardVector));
	if (!TestNotNull(TEXT("frigates"), Leaving) || !TestNotNull(TEXT("frigates"), Staying)) return false;
	TestEqual(TEXT("not in a jump point yet"), World.Reinforcements.JumpPointAt(Start), INDEX_NONE);
	const FSimEntityId LeavingId = Leaving->Id, StayingId = Staying->Id;
	const int32 StockBefore = World.Reinforcements.StockRemaining(Rep, FName(Lancer));

	World.Commands.Enqueue(MakeShared<FJumpOutCommand>(World.Clock.CurrentTick + 1, LeavingId));
	World.Commands.Enqueue(MakeShared<FJumpOutCommand>(World.Clock.CurrentTick + 1, StayingId));
	Step(World, 2.f);
	TestTrue(TEXT("both are on their way out"), World.Reinforcements.IsJumpingOut(LeavingId) && World.Reinforcements.IsJumpingOut(StayingId));
	TestTrue(TEXT("still flying, not yet in hyperspace"), Leaving->ArrivalPhase == EArrivalPhase::None);
	const int32 Nearest = World.Reinforcements.NearestJumpPoint(Start);
	TestTrue(TEXT("heading for the nearest jump point"), Leaving->Navigator.HasDestination()
		&& FVector::Distance(Leaving->Navigator.GetPlanGoal(), World.Reinforcements.JumpPointCenter(Nearest)) < 1.0);

	// A move order replaces the jump.
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, StayingId, Start + FVector(0, 0, 600)));
	Step(World, 1.f);
	TestFalse(TEXT("a new order cancels the jump"), World.Reinforcements.IsJumpingOut(StayingId));

	int32 Tick = 0;
	for (; Tick < 240 * FSimClock::TickRate && World.FindUnit(LeavingId) != nullptr; ++Tick) World.Step();
	AddInfo(FString::Printf(TEXT("flew to the jump point and left after %.0f s"), Tick / static_cast<double>(FSimClock::TickRate) + 3.0));
	TestNull(TEXT("the first frigate left"), World.FindUnit(LeavingId));
	TestEqual(TEXT("and went back into the reserve"), World.Reinforcements.StockRemaining(Rep, FName(Lancer)), StockBefore + 1);
	TestNotNull(TEXT("the second one is still here"), World.FindUnit(StayingId));
	return true;
}

#endif
