#include "SuiTestUtils.h"
#include "SimSquadron.h"
#include "SimTurret.h"
#include "SuiOrders.h"
#include "SuiPilot.h"
#include "SuiSelection.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Flying a ship: lock-on, wingman hop and the pilot's commands.

namespace
{
	void FlyTicks(FSimWorld& World, FSuiPilot& Pilot, float Seconds, const FSuiFlightInput& In, const FVector* Aim)
	{
		const int32 Ticks = FMath::RoundToInt(Seconds * FSimClock::TickRate);
		for (int32 i = 0; i < Ticks; ++i)
		{
			Pilot.Step(FSimClock::DeltaTime, In, Aim);
			World.Step();
		}
	}

	int32 Bearing(const FSimUnit& Ship)
	{
		int32 N = 0;
		for (const TUniquePtr<FSimTurret>& Turret : Ship.Turrets)
		{
			if (!Turret || Turret->IsPointDefence()) continue;
			const EManualTurretState St = Turret->GetManualState();
			N += St == EManualTurretState::Ready || St == EManualTurretState::Reloading || St == EManualTurretState::Slewing ? 1 : 0;
		}
		return N;
	}

	FSimSquadron& Patrol(FSimWorld& World, FName Faction, const FVector& Position, const FVector& Direction)
	{
		FSimSquadron& Squadron = *World.CreateSquadron(*Content().Find<FSquadronDefinition>(TEXT("squadron.fighter.dagger")), Faction, Position, Direction, nullptr);
		Squadron.OrderPatrol(Position);
		return Squadron;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPilotLockOnTest, "SUI.Possession.LockOnTargetsAnyShipClassIncludingCapitalShips", SUI_TEST_FLAGS)
bool FSuiPilotLockOnTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Me = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Rep, FVector::ZeroVector, FQuat::Identity);

	// Crosshair on a carrier's hull, its centre off the crosshair and over 3 km away: measured to the hull it is
	//    still the obvious target.
	FSimUnit& Carrier = *World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Sep, U(200, 0, 3500), UEuler(0, 90, 0));
	TestTrue(TEXT("A capital ship under the crosshair locks even when its centre is off-axis."), FSuiPilot::FindLockTarget(World, Me, nullptr, 3000.f, 2.f) == &Carrier);

	// Big ships lock from further away than fighters.
	Carrier.Position = U(0, 0, 6000);
	TestTrue(TEXT("A carrier 6 km ahead is lockable."), FSuiPilot::FindLockTarget(World, Me, nullptr, 3000.f, 35.f) == &Carrier);
	Carrier.Kill(FSimEntityId(9999));

	// A fighter in front of a frigate: T locks the fighter, T again cycles to the frigate, and back.
	FSimUnit& EnemyFighter = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Sep, U(0, 0, 600), FQuat::Identity);
	FSimUnit& Frigate = *World.SpawnUnit(BoxFrigate(), Sep, U(0, 0, 1500), UEuler(0, 90, 0));
	FSimUnit* First = FSuiPilot::FindLockTarget(World, Me, nullptr, 3000.f, 35.f);
	TestTrue(TEXT("The fighter first."), First == &EnemyFighter);
	TestTrue(TEXT("Pressing T again cycles to the frigate."), FSuiPilot::FindLockTarget(World, Me, First, 3000.f, 35.f) == &Frigate);
	TestTrue(TEXT("And back."), FSuiPilot::FindLockTarget(World, Me, &Frigate, 3000.f, 35.f) == &EnemyFighter);

	// Ships in hyperspace and dead ships are never locked.
	Frigate.SetArrivalPhase(EArrivalPhase::InHyperspace);
	EnemyFighter.Kill(FSimEntityId(9999));
	TestNull(TEXT("Nothing lockable."), FSuiPilot::FindLockTarget(World, Me, nullptr, 3000.f, 35.f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPilotHopTest, "SUI.Possession.PossessedCraftDiesAndThePilotHopsToALivingWingman", SUI_TEST_FLAGS)
bool FSuiPilotHopTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiPilot Pilot(World);
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit* Craft = Squadron.GetMembers()[0];
	TestTrue(TEXT("Possessed."), Pilot.Possess(Craft));
	World.Step();
	TestTrue(TEXT("The sim gave the player the craft."), Craft->bIsPlayerControlled);

	Craft->Kill(FSimEntityId(9999));
	World.Step();
	Pilot.Step(FSimClock::DeltaTime, FSuiFlightInput(), nullptr);
	FSimUnit* Next = Pilot.GetPossessed();
	TestNotNull(TEXT("Flying a wingman now."), Next);
	TestTrue(TEXT("A living one, not the dead craft."), Next && Next != Craft && Next->IsAlive());
	World.Step();
	TestTrue(TEXT("The sim gave the player the wingman."), Next && Next->bIsPlayerControlled);

	// Hopping switched off: back to the RTS view instead.
	Pilot.bHopToWingmanOnDeath = false;
	Next->Kill(FSimEntityId(9999));
	World.Step();
	Pilot.Step(FSimClock::DeltaTime, FSuiFlightInput(), nullptr);
	FVector Focus;
	TestFalse(TEXT("Not flying."), Pilot.IsFlying());
	TestTrue(TEXT("Back to the RTS view, looking where it died."), Pilot.ConsumeReturnToRts(Focus));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPilotCommandsTest, "SUI.Possession.PilotSendsOneFlightCommandPerTickAndReleases", SUI_TEST_FLAGS)
bool FSuiPilotCommandsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiPilot Pilot(World);
	FSimUnit& Frigate = *World.SpawnUnit(BoxFrigate(), Rep, FVector::ZeroVector, FQuat::Identity);
	TestTrue(TEXT("Any ship can be flown."), Pilot.Possess(&Frigate));
	TestTrue(TEXT("A frigate is flown as a capital ship."), Pilot.GetScheme() == ESuiPilotScheme::Capital);
	World.Step();

	int32 Flights = 0;
	bool bAimed = false;
	World.Commands.OnCommandDispatched.AddLambda([&](const FSimCommandRef& C)
	{
		if (const FFlightInputCommand* F = C->As<FFlightInputCommand>()) { ++Flights; bAimed |= F->bHasAimPoint; }
	});
	FSuiFlightInput In;
	In.ThrottleDelta = 1.f;
	const FVector Aim = U(0, 0, 1000);
	for (int32 Frame = 0; Frame < 3; ++Frame) Pilot.Step(1.f / 120.f, In, &Aim); // three frames within one tick
	World.Step();
	TestEqual(TEXT("One flight command per tick, however many frames."), Flights, 1);
	TestTrue(TEXT("Capital ships send the crosshair's aim point."), bAimed);
	TestTrue(TEXT("W raises the throttle."), Pilot.GetThrottle() > 0.f);

	Pilot.Release();
	World.Step();
	TestFalse(TEXT("Released."), Pilot.IsFlying());
	TestFalse(TEXT("The AI has it again."), Frigate.bIsPlayerControlled);

	// The aim point lands on a hull in the way, else at the weapons' range.
	FSimUnit& Enemy = *World.SpawnUnit(BoxFrigate(), Sep, U(0, 0, 800), UEuler(0, 90, 0));
	const FVector OnHull = FSuiPilot::ComputeAimPoint(World, U(0, 0, -100), U(0, 0, 1), Frigate);
	TestTrue(TEXT("Stops at the enemy hull."), OnHull.X > 600.0 && OnHull.X < 800.0);
	Enemy.Kill(FSimEntityId(9999));
	const FVector Free = FSuiPilot::ComputeAimPoint(World, U(0, 0, -100), U(0, 0, 1), Frigate);
	TestTrue(TEXT("Nothing in the way: out at weapon range."), Free.X > 800.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPilotLancerArcsTest, "SUI.Possession.LancerTurretsThatBearMatchTheLayout", SUI_TEST_FLAGS)
bool FSuiPilotLancerArcsTest::RunTest(const FString& Parameters)
{
	// The test frigate: one turret forward on top, one aft on top and one on each side.
	FSimWorld World(Content());
	FSuiPilot Pilot(World);
	FSimUnit& Frigate = *World.SpawnUnit(BoxFrigate(), Rep, FVector::ZeroVector, FQuat::Identity);
	Pilot.Possess(&Frigate);
	World.Step();
	const FSuiFlightInput Idle;
	const FVector Ahead = U(0, 0, 900);
	FlyTicks(World, Pilot, 3.f, Idle, &Ahead);
	AddInfo(FString::Printf(TEXT("Target dead ahead: %d of 4 bear."), Bearing(Frigate)));
	TestEqual(TEXT("Dead ahead only the forward turret reaches."), Bearing(Frigate), 1);
	const FVector Broadside = U(900, 0, 0);
	FlyTicks(World, Pilot, 3.f, Idle, &Broadside);
	AddInfo(FString::Printf(TEXT("Target broadside: %d of 4 bear."), Bearing(Frigate)));
	TestEqual(TEXT("Broadside three of four bear (both top turrets and that side's)."), Bearing(Frigate), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPilotReleaseNearPlanetTest, "SUI.Possession.ReleasedNearThePlanetTheShipKeepsItsHeadingAndHeight", SUI_TEST_FLAGS)
bool FSuiPilotReleaseNearPlanetTest::RunTest(const FString& Parameters)
{
	// A capital ship flown a quarter of the way around the planet, low and level, mustn't turn back to its old heading and
	// dive into the planet when handed back.
	FSimWorld World(Content());
	FCelestialBody Body = Planet(3000.f);
	World.BattleSpace.ConfigureShell(Body.Position, Body.Radius, 300.0, 4000.0);
	World.SpaceFrame.Configure({ Body });
	FSuiPilot Pilot(World);
	FSuiOrderIssuer Orders(World);

	const FVector Start = FSpaceFrame::SurfaceToWorld(Body, 0, 0, 600);
	const FVector Toward = FSpaceFrame::SurfaceToWorld(Body, 0, 30, 600);
	FSimUnit& A = *World.SpawnUnit(BoxFrigate(), Rep, Start, World.SpaceFrame.TangentFrame(Start, World.SpaceFrame.TangentToward(Start, Toward)));
	FSimUnit& B = *World.SpawnUnit(BoxFrigate(), Rep, FSpaceFrame::SurfaceToWorld(Body, 2, 0, 600), A.Rotation);
	Orders.IssueMove({ &A, &B }, Toward, false); // in a formation group first, as when the player had ordered it
	World.Step();

	// Fly it a quarter of the way round, low and level: put it there as if flown, upright for that spot.
	Pilot.Possess(&A);
	World.Step();
	const FVector Far = FSpaceFrame::SurfaceToWorld(Body, 0, 90, 450);
	A.Position = A.PreviousPosition = Far;
	A.Rotation = A.PreviousRotation = World.SpaceFrame.TangentFrame(Far, World.SpaceFrame.TangentToward(Far, FSpaceFrame::SurfaceToWorld(Body, 0, 120, 450)));
	FSuiFlightInput Cruise;
	FlyTicks(World, Pilot, 1.f, Cruise, nullptr);
	const FQuat Before = A.Rotation;

	Pilot.Release();
	double MinAltitude = 1e9, MaxTurn = 0.0;
	for (int32 i = 0; i < FMath::RoundToInt(30.f * FSimClock::TickRate); ++i)
	{
		World.Step();
		MinAltitude = FMath::Min(MinAltitude, World.SpaceFrame.Altitude(A.Position));
		MaxTurn = FMath::Max(MaxTurn, FMath::RadiansToDegrees(Before.AngularDistance(A.Rotation)));
	}
	AddInfo(FString::Printf(TEXT("After release: turned at most %.1f deg, lowest %.0f m above the surface."), MaxTurn, MinAltitude));
	TestTrue(TEXT("It doesn't swing back to its old heading."), MaxTurn < 20.0);
	TestTrue(TEXT("It never goes into the planet."), MinAltitude > 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiStanceSelectedOnlyTest, "SUI.Orders.FireStanceChangesOnlyTheSelectedShips", SUI_TEST_FLAGS)
bool FSuiStanceSelectedOnlyTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiSelection Sel(World);
	FSuiOrderIssuer Orders(World);
	FSimUnit* A = World.SpawnUnit(BoxFrigate(), Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit* B = World.SpawnUnit(BoxFrigate(), Rep, U(400, 0, 0), FQuat::Identity);
	FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.corvette.crusader")), Rep, U(-400, 0, 0), FQuat::Identity);
	Sel.Select(A);
	Orders.IssueFireStance(Sel.GetUnits(), EFireStance::HoldFire);
	World.Step();
	TestTrue(TEXT("The selected ship holds fire."), A->FireStance == EFireStance::HoldFire);
	TestTrue(TEXT("The others don't change."), B->FireStance == EFireStance::FireAtWill && Craft->FireStance == EFireStance::FireAtWill);
	return true;
}

#endif
