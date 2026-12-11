#include "SuiTestUtils.h"
#include "SimSquadron.h"
#include "SimUnit.h"
#include "SuiSandbox.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	/** A sandbox on the battle map, headless - no player controller, no battle view: those paths self-guard. */
	struct FHeadlessSandbox
	{
		FSimWorld World;
		FSuiSandbox Sandbox;
		explicit FHeadlessSandbox() : World(Content()), Sandbox(World, nullptr, nullptr, Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"))) {}
	};

	/** Live ships of a type/side, not counting squadron craft, which carry a Squadron, craft parked in a hangar or the
	 *  outpost's buildings. */
	int32 CountShips(const FSimWorld& World, FName DefinitionId = NAME_None, FName Faction = NAME_None)
	{
		int32 N = 0;
		for (const FSimUnit* Unit : World.GetUnits())
		{
			if (!Unit->IsAlive() || Unit->Squadron || Unit->IsInHangar() || Unit->Definition->ShipClass == EShipClass::Structure) continue;
			if (!DefinitionId.IsNone() && (!Unit->Definition || Unit->Definition->Id != DefinitionId)) continue;
			if (!Faction.IsNone() && Unit->FactionId != Faction) continue;
			++N;
		}
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSandboxResetTest, "SUI.Sandbox.ResetForScenarioClearsTheField", SUI_TEST_FLAGS)
bool FSuiSandboxResetTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	World.SpawnUnit(FName(TEXT("ship.frigate.lancer")), Rep, U(0, 0, 0), FQuat::Identity);
	World.SpawnUnit(FName(TEXT("ship.frigate.lancer")), Sep, U(0, 0, 500), FQuat::Identity);
	const FSquadronDefinition* Fighters = Content().Find<FSquadronDefinition>(TEXT("squadron.fighter.dagger"));
	if (TestNotNull(TEXT("fighters exist"), Fighters)) World.CreateSquadron(*Fighters, Rep, U(0, 100, -300), FVector::ForwardVector, nullptr);
	Step(World, 1.f);
	TestTrue(TEXT("a field exists"), World.GetUnits().Num() > 0 && World.GetSquadrons().Num() > 0);

	World.ResetForScenario(true);
	TestEqual(TEXT("no units"), World.GetUnits().Num(), 0);
	TestEqual(TEXT("no squadrons"), World.GetSquadrons().Num(), 0);
	TestEqual(TEXT("no projectiles"), World.Projectiles.GetActive().Num(), 0);
	TestFalse(TEXT("match not running"), World.Match.IsRunning());
	TestFalse(TEXT("flat: no frame body"), World.SpaceFrame.HasFrameBody());
	Step(World, 0.5f); // a step on the empty world must not crash
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCombatSandboxFireTest, "SUI.Sandbox.CombatFrigateDuelFiresOnlyAfterEngage", SUI_TEST_FLAGS)
bool FSuiCombatSandboxFireTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Combat, 1);
	TestEqual(TEXT("two frigates"), CountShips(H.World, TEXT("ship.frigate.lancer")), 2);
	TestEqual(TEXT("one each side"), CountShips(H.World, NAME_None, Rep), 1);

	Step(H.World, 2.f);
	TestEqual(TEXT("holding fire: no shots"), H.World.Projectiles.GetActive().Num(), 0);

	H.Sandbox.Engage();
	int32 MaxShots = 0;
	for (int32 i = 0; i < 90; ++i) { H.World.Step(); MaxShots = FMath::Max(MaxShots, H.World.Projectiles.GetActive().Num()); }
	TestTrue(TEXT("they fire after Engage"), MaxShots > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCombatSandboxScenariosTest, "SUI.Sandbox.CombatScenariosSpawnTheRightShips", SUI_TEST_FLAGS)
bool FSuiCombatSandboxScenariosTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Combat, 2);
	TestEqual(TEXT("arcs: one battleship"), CountShips(H.World, TEXT("ship.battleship.dreadnought")), 1);
	TestEqual(TEXT("arcs: two enemy frigates"), CountShips(H.World, TEXT("ship.frigate.lancer"), Sep), 2);

	H.Sandbox.Enter(ESuiSandbox::Combat, 3);
	// A bomber squadron, so it flies proper torpedo runs, rather than loose ships. CountShips skips squadron members.
	TestEqual(TEXT("torpedo run: one bomber squadron"), H.World.GetSquadrons().Num(), 1);
	if (H.World.GetSquadrons().Num() == 1)
	{
		TestEqual(TEXT("torpedo run: a full squadron of bombers"), H.World.GetSquadrons()[0]->AliveCount(), 4);
	}
	TestEqual(TEXT("torpedo run: one frigate"), CountShips(H.World, TEXT("ship.frigate.lancer"), Sep), 1);
	TestEqual(TEXT("current scenario tracked"), H.Sandbox.CurrentScenario(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronSandboxLaunchTest, "SUI.Sandbox.SquadronCarriersLaunch", SUI_TEST_FLAGS)
bool FSuiSquadronSandboxLaunchTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Squadrons, 1);
	TestEqual(TEXT("two carriers"), CountShips(H.World, TEXT("ship.carrier.venator")), 2);
	TestEqual(TEXT("none launched yet"), H.World.GetSquadrons().Num(), 0);
	Step(H.World, 12.f);
	TestTrue(TEXT("carriers launch craft"), H.World.GetSquadrons().Num() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTargetLoadTest, "SUI.Sandbox.TargetLoadSpawnsSixtyShipsAndFortySquadrons", SUI_TEST_FLAGS)
bool FSuiTargetLoadTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Squadrons, 4);
	TestEqual(TEXT("60 ships"), CountShips(H.World), 60);
	TestEqual(TEXT("40 squadrons"), H.World.GetSquadrons().Num(), 40);
	// Carriers hold their complement, auto-launch off, so the squadron count stays fixed as the fleets close.
	Step(H.World, 3.f);
	TestEqual(TEXT("still 40 squadrons"), H.World.GetSquadrons().Num(), 40);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTargetLoadDeterminismTest, "SUI.Sandbox.TargetLoadRunsDeterministically", SUI_TEST_FLAGS)
bool FSuiTargetLoadDeterminismTest::RunTest(const FString& Parameters)
{
	auto RunHash = []()
	{
		FHeadlessSandbox H;
		H.Sandbox.Enter(ESuiSandbox::Squadrons, 4);
		Step(H.World, 10.f);
		return H.World.StateHash();
	};
	TestEqual(TEXT("two runs match"), RunHash(), RunHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPossessionSandboxSetupTest, "SUI.Sandbox.PossessionSetsUpTheDefence", SUI_TEST_FLAGS)
bool FSuiPossessionSandboxSetupTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Possession, 1);
	TestEqual(TEXT("the guarded frigate"), CountShips(H.World, TEXT("ship.frigate.lancer"), Rep), 1);
	// One player fighter squadron plus three enemy squadrons - two bomber, one fighter.
	TestEqual(TEXT("four squadrons"), H.World.GetSquadrons().Num(), 4);
	int32 RepSquared = 0, SepSquared = 0;
	for (const FSimSquadron* Squadron : H.World.GetSquadrons()) (Squadron->FactionId == Rep ? RepSquared : SepSquared)++;
	TestEqual(TEXT("one player squadron"), RepSquared, 1);
	TestEqual(TEXT("three enemy squadrons"), SepSquared, 3);
	TestEqual(TEXT("kill counter starts at zero"), H.Sandbox.ExtraLine(), FString(TEXT("Bombers you shot down: 0")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiMovementSandboxTest, "SUI.Sandbox.MovementFormationFliesToTheWaypoint", SUI_TEST_FLAGS)
bool FSuiMovementSandboxTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Movement, 1);
	// A battleship leader, four frigate escorts and a demo fighter.
	TestEqual(TEXT("leader"), CountShips(H.World, TEXT("ship.battleship.dreadnought")), 1);
	TestEqual(TEXT("four escorts"), CountShips(H.World, TEXT("ship.frigate.lancer")), 4);
	TestEqual(TEXT("a demo fighter"), CountShips(H.World, TEXT("ship.fighter.dagger")), 1);

	const FVector Waypoint = H.Sandbox.WaypointPosition(1);
	auto GroupCentre = [&]()
	{
		FVector Sum = FVector::ZeroVector; int32 N = 0;
		for (const FSimUnit* Unit : H.World.GetUnits())
		{
			if (Unit->Definition->ShipClass != EShipClass::Fighter && Unit->Definition->ShipClass != EShipClass::Structure) { Sum += Unit->Position; ++N; }
		}
		return N > 0 ? Sum / N : FVector::ZeroVector;
	};
	const double Before = FVector::Distance(GroupCentre(), Waypoint);
	H.Sandbox.SendWaypoint(1);
	Step(H.World, 40.f); // capital ships are slow and turn first. Give the group time to close
	const double After = FVector::Distance(GroupCentre(), Waypoint);
	TestTrue(FString::Printf(TEXT("the fleet flies toward the waypoint (%.0f -> %.0f m)"), Before, After), After < Before - 100.0);
	// Still a group, not scattered: every ship within a few spacings of the centre.
	double Spread = 0.0;
	const FVector Centre = GroupCentre();
	for (const FSimUnit* Unit : H.World.GetUnits())
	{
		if (Unit->Definition->ShipClass != EShipClass::Fighter && Unit->Definition->ShipClass != EShipClass::Structure) Spread = FMath::Max(Spread, FVector::Distance(Unit->Position, Centre));
	}
	TestTrue(FString::Printf(TEXT("they stay in formation (spread %.0f m)"), Spread), Spread < 2500.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiVisualSwapSandboxTest, "SUI.Sandbox.VisualSwapShowsEveryShipType", SUI_TEST_FLAGS)
bool FSuiVisualSwapSandboxTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::VisualSwap, 1);
	TestEqual(TEXT("six ships"), CountShips(H.World), 6);
	TestEqual(TEXT("three Republic"), CountShips(H.World, NAME_None, Rep), 3);
	TestEqual(TEXT("three Separatist"), CountShips(H.World, NAME_None, Sep), 3);
	for (const TCHAR* Id : { TEXT("ship.fighter.dagger"), TEXT("ship.corvette.crusader"), TEXT("ship.frigate.lancer"),
							 TEXT("ship.bomber.broadsword"), TEXT("ship.carrier.venator"), TEXT("ship.battleship.dreadnought") })
	{
		TestEqual(FString::Printf(TEXT("one %s"), Id), CountShips(H.World, FName(Id)), 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFighterRowTest, "SUI.Sandbox.FighterRowIsYoursAndFliesNoseFirst", SUI_TEST_FLAGS)
bool FSuiFighterRowTest::RunTest(const FString& Parameters)
{
	// The facing check: every small craft in a row, each one flyable, and Space sends them all straight ahead and back.
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::VisualSwap, 3);
	Step(H.World, 0.2f);
	TArray<FSimUnit*> Row;
	for (FSimUnit* Unit : H.World.GetUnits())
	{
		if (Unit->IsAlive() && Unit->Definition->ShipClass != EShipClass::Structure) Row.Add(Unit);
	}
	TestEqual(TEXT("eight craft in the row"), Row.Num(), 8);
	TMap<FSimUnit*, FVector> Start;
	for (FSimUnit* Craft : Row)
	{
		TestEqual(Craft->Definition->Id.ToString() + TEXT(" is yours"), Craft->FactionId, Rep);
		TestTrue(Craft->Definition->Id.ToString() + TEXT(" can be flown"), Craft->CanBePossessed());
		Start.Add(Craft, Craft->Position);
	}

	H.Sandbox.FlyTheRow();
	int32 Sideways = 0;
	for (int32 Tick = 0; Tick < 20 * FSimClock::TickRate; ++Tick)
	{
		H.World.Step();
		for (const FSimUnit* Craft : Row)
		{
			// Once under way a craft moves the way its nose points.
			if (Craft->GetVelocity().Size() > 20.0 && FVector::DotProduct(Craft->GetVelocity().GetSafeNormal(), Craft->Rotation.GetForwardVector()) < 0.9) ++Sideways;
		}
	}
	for (const FSimUnit* Craft : Row)
	{
		TestTrue(FString::Printf(TEXT("%s flew out (%.0f m)"), *Craft->Definition->Id.ToString(), FVector::Distance(Craft->Position, Start[Craft])),
			FVector::Distance(Craft->Position, Start[Craft]) > 600.0);
	}
	TestEqual(TEXT("ticks a craft flew sideways or backwards"), Sideways, 0);

	H.Sandbox.FlyTheRow();
	Step(H.World, 40.f);
	for (const FSimUnit* Craft : Row)
	{
		TestTrue(FString::Printf(TEXT("%s came back (%.0f m off)"), *Craft->Definition->Id.ToString(), FVector::Distance(Craft->Position, Start[Craft])),
			FVector::Distance(Craft->Position, Start[Craft]) < 150.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSandboxOnTheBattleMapTest, "SUI.Sandbox.SandboxesPlayOnTheBattleMap", SUI_TEST_FLAGS)
bool FSuiSandboxOnTheBattleMapTest::RunTest(const FString& Parameters)
{
	// Every sandbox has the battle's moon, its outpost and its planetary shield, and lays its ships out in the orbit band.
	FHeadlessSandbox H;
	for (const ESuiSandbox Which : { ESuiSandbox::Combat, ESuiSandbox::Squadrons, ESuiSandbox::Possession, ESuiSandbox::Movement, ESuiSandbox::VisualSwap })
	{
		const int32 Scenarios = FMath::Max(1, [&] { H.Sandbox.Enter(Which, 1); return H.Sandbox.ScenarioNames().Num(); }());
		for (int32 Scenario = 1; Scenario <= Scenarios; ++Scenario)
		{
			H.Sandbox.Enter(Which, Scenario);
			Step(H.World, 0.2f);
			const FString Name = FString::Printf(TEXT("%s %d"), *FSuiSandbox::ShortName(Which), Scenario);
			TestTrue(Name + TEXT(": the moon is there"), H.World.SpaceFrame.HasFrameBody());
			int32 Structures = 0, OutOfBand = 0;
			for (const FSimUnit* Unit : H.World.GetUnits())
			{
				if (Unit->Definition->ShipClass == EShipClass::Structure) { ++Structures; continue; }
				if (Unit->IsDockingOrDocked()) continue;
				const double Altitude = H.World.SpaceFrame.Altitude(Unit->Position);
				if (Altitude < 100.0 || Altitude > 4500.0) ++OutOfBand;
			}
			TestEqual(Name + TEXT(": the outpost's seven buildings"), Structures, 7);
			TestEqual(Name + TEXT(": ships outside the orbit band"), OutOfBand, 0);
			TestEqual(Name + TEXT(": the outpost's shield is up"), H.World.GetPlanetaryShields().Num(), 1);
			TestTrue(Name + TEXT(": the battle is running"), H.World.Match.IsRunning());
			TestFalse(Name + TEXT(": but nobody can win a sandbox"), H.World.Match.CanEnd());
			TestEqual(Name + TEXT(": both sides are in it"), H.World.Match.GetFactions().Num(), 2);
			TestTrue(Name + TEXT(": your side is in the battle"), H.World.Reinforcements.GetSide(Rep) != nullptr);
			TestTrue(Name + TEXT(": the jump points are there to call reinforcements into"), H.World.Reinforcements.NumJumpPoints() > 1);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlanetaryShieldSandboxTest, "SUI.Sandbox.PlanetaryShieldSceneIsCalm", SUI_TEST_FLAGS)
bool FSuiPlanetaryShieldSandboxTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Possession, 5);
	TestEqual(TEXT("your three ships"), CountShips(H.World, NAME_None, Rep), 3);
	TestEqual(TEXT("no enemy fleet"), CountShips(H.World, NAME_None, Sep), 0);
	// Behind the curve of the moon the outpost's guns can't reach the fleet.
	Step(H.World, 10.f);
	bool bUntouched = true;
	for (const FSimUnit* Unit : H.World.GetUnits())
	{
		if (Unit->FactionId == Rep) bUntouched &= Unit->CurrentHull >= Unit->GetMaxHull() && Unit->CurrentShields >= Unit->GetMaxShields();
	}
	TestTrue(TEXT("nobody shoots at the fleet while it waits"), bUntouched);
	// The wave is one enemy ship that comes to shell the outpost.
	H.Sandbox.SendWave();
	H.World.Step();
	TestEqual(TEXT("an enemy destroyer arrives"), CountShips(H.World, TEXT("ship.frigate.victory"), Sep), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldConsoleSandboxTest, "SUI.Sandbox.ShieldConsoleSceneHoldsFireUntilTheShieldIsLowered", SUI_TEST_FLAGS)
bool FSuiShieldConsoleSandboxTest::RunTest(const FString& Parameters)
{
	// Scenario 6: the generator is yours, one enemy AA battery sits under your dome and your fleet hangs over it.
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Possession, 6);
	FSimUnit* Generator = nullptr;
	FSimUnit* Battery = nullptr;
	for (FSimUnit* Unit : H.World.GetUnits())
	{
		if (!Unit->IsStructure()) continue;
		if (Unit->Definition->PlanetaryShieldRadius > 0.f) Generator = Unit;
		if (Unit->FactionId == Sep) { TestNull(TEXT("only one enemy building"), Battery); Battery = Unit; }
	}
	if (!TestNotNull(TEXT("the generator"), Generator) || !TestNotNull(TEXT("the enemy AA battery"), Battery)) return false;
	TestEqual(TEXT("the generator is yours"), Generator->FactionId, Rep);
	TestEqual(TEXT("your three ships"), CountShips(H.World, NAME_None, Rep), 3);

	Step(H.World, 20.f);
	TestEqual(TEXT("the dome is yours"), H.World.GetPlanetaryShields().Num() > 0 ? H.World.GetPlanetaryShields()[0].Owner : NAME_None, Rep);
	TestEqual(TEXT("your fleet holds fire into your own dome"), Battery->CurrentHull, Battery->GetMaxHull(), 0.01f);
	TestEqual(TEXT("and your own buildings are untouched"), Generator->CurrentHull, Generator->GetMaxHull(), 0.01f);

	Generator->bShieldLowered = true;
	Step(H.World, 30.f);
	TestTrue(FString::Printf(TEXT("lowered, the fleet hits the battery (%.0f / %.0f)"), Battery->CurrentHull, Battery->GetMaxHull()),
		!Battery->IsAlive() || Battery->CurrentHull < Battery->GetMaxHull());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSandboxSwitchTest, "SUI.Sandbox.SwitchingLeavesOnlyTheNewScenario", SUI_TEST_FLAGS)
bool FSuiSandboxSwitchTest::RunTest(const FString& Parameters)
{
	FHeadlessSandbox H;
	H.Sandbox.Enter(ESuiSandbox::Combat, 1);
	Step(H.World, 1.f);
	H.Sandbox.Enter(ESuiSandbox::Squadrons, 4); // the big one
	Step(H.World, 1.f);
	H.Sandbox.Enter(ESuiSandbox::Combat, 1);    // back to the small one
	TestEqual(TEXT("exactly the duel's two frigates"), CountShips(H.World), 2);
	TestEqual(TEXT("no leftover squadrons"), H.World.GetSquadrons().Num(), 0);
	return true;
}

#endif
