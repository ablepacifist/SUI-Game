#include "SuiTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	const FSquadronDefinition& Squadron(const TCHAR* Id)
	{
		const FSquadronDefinition* Definition = Content().Find<FSquadronDefinition>(Id);
		check(Definition);
		return *Definition;
	}

	const FSquadronDefinition& Fighters() { return Squadron(TEXT("squadron.fighter.dagger")); }
	const FSquadronDefinition& Bombers() { return Squadron(TEXT("squadron.bomber.broadsword")); }

	FSimUnit& SpawnShip(FSimWorld& World, const TCHAR* DefinitionId, FName Faction, const FVector& Position, double Yaw = 0.0)
	{
		return *World.SpawnUnit(Ship(DefinitionId), Faction, Position, UEuler(0, Yaw, 0));
	}

	FSimSquadron& Patrol(FSimWorld& World, const FSquadronDefinition& Definition, FName Faction, const FVector& Position, const FVector& Direction)
	{
		FSimSquadron& Squadron = *World.CreateSquadron(Definition, Faction, Position, Direction, nullptr);
		Squadron.OrderPatrol(Position);
		return Squadron;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronContentTest, "SUI.Squadrons.SquadronsAndCarrierHangarAreAuthored", SUI_TEST_FLAGS)
bool FSuiSquadronContentTest::RunTest(const FString& Parameters)
{
	TestNotNull(TEXT("fighter craft"), Fighters().Craft);
	TestNotNull(TEXT("bomber craft"), Bombers().Craft);
	TestTrue(TEXT("bomber role"), Bombers().IsBomberRole());
	const FShipDefinition& Carrier = Ship(TEXT("ship.carrier.venator"));
	TestTrue(TEXT("carrier has a hangar"), Carrier.HangarCapacity > 0);
	TestTrue(TEXT("launches fighters"), Carrier.HangarSquadronIds.Contains(FName(TEXT("squadron.fighter.xwing"))));
	TestTrue(TEXT("launches bombers"), Carrier.HangarSquadronIds.Contains(FName(TEXT("squadron.bomber.ywing"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarLaunchTest, "SUI.Squadrons.HangarRespectsIntervalCapacityAndReserves", SUI_TEST_FLAGS)
bool FSuiHangarLaunchTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, FVector::ZeroVector);
	FSimHangar* Hangar = Carrier.Hangar.Get();
	if (!TestNotNull(TEXT("carrier has a hangar"), Hangar)) return false;
	const int32 StartReserves = Hangar->GetReserves();

	// The first flight is brought up to the deck a craft a tick, then takes off.
	Step(World, 1.f);
	if (!TestEqual(TEXT("first squadron launches within a second"), Hangar->GetActiveSquadrons().Num(), 1)) return false;
	FSimSquadron& First = *Hangar->GetActiveSquadrons()[0];
	TestEqual(TEXT("full squadron"), First.AliveCount(), First.Definition.SquadronSize);
	TestTrue(TEXT("knows its carrier"), First.Carrier() == &Carrier);
	for (const FSimUnit* Craft : First.GetMembers())
	{
		TestTrue(TEXT("craft start on the hangar deck"), Carrier.Definition->HangarBay.RoomContains(Carrier.InverseTransformPoint(Craft->Position), -0.6));
	}

	Step(World, 2.f);
	TestEqual(TEXT("interval not yet elapsed"), Hangar->GetActiveSquadrons().Num(), 1);
	// The next flight comes up once the deck is clear, so launches follow the deck as well as the interval.
	double Waited = 0.0;
	for (; Waited < 30.0 && Hangar->GetActiveSquadrons().Num() < 2; Waited += 1.0) Step(World, 1.f);
	TestEqual(TEXT("second launch"), Hangar->GetActiveSquadrons().Num(), 2);
	TestTrue(FString::Printf(TEXT("not before the interval (%.0f s)"), Waited + 3.0), Waited + 3.0 >= Carrier.Definition->LaunchIntervalSeconds);
	Step(World, 30.f * (Hangar->MaxActive + 2));
	TestEqual(TEXT("never more than capacity"), Hangar->GetActiveSquadrons().Num(), Hangar->MaxActive);
	if (StartReserves >= 0) TestEqual(TEXT("reserves drawn"), Hangar->GetReserves(), StartReserves - Hangar->MaxActive);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarDestroyedTest, "SUI.Squadrons.DestroyedHangarStopsLaunches", SUI_TEST_FLAGS)
bool FSuiHangarDestroyedTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, FVector::ZeroVector);
	FSimHardpoint* Hardpoint = Carrier.FindHardpoint(TEXT("hangar_main"));
	if (!TestNotNull(TEXT("hangar hardpoint"), Hardpoint)) return false;
	Carrier.DamageHardpoint(*Hardpoint, Hardpoint->MaxHealth + 1.f, FSimEntityId(9999));
	Step(World, 3.f);
	TestEqual(TEXT("nothing launched"), Carrier.Hangar->GetActiveSquadrons().Num(), 0);
	TestFalse(TEXT("not operational"), Carrier.Hangar->IsOperational());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiLaunchCommandTest, "SUI.Squadrons.LaunchCommandLaunchesTheRequestedType", SUI_TEST_FLAGS)
bool FSuiLaunchCommandTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, FVector::ZeroVector);
	Carrier.Hangar->bAutoLaunch = false;
	World.Commands.Enqueue(MakeShared<FLaunchCommand>(World.Clock.CurrentTick + 1, Carrier.Id, Bombers().Id));
	World.Step();
	TestEqual(TEXT("one launched"), Carrier.Hangar->GetActiveSquadrons().Num(), 1);
	TestTrue(TEXT("the bombers"), Carrier.Hangar->GetActiveSquadrons().Num() == 1 && &Carrier.Hangar->GetActiveSquadrons()[0]->Definition == &Bombers());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronFormationTest, "SUI.Squadrons.FormsUpAndHoldsFormationWhileEscorting", SUI_TEST_FLAGS)
bool FSuiSquadronFormationTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, FVector::ZeroVector);
	Carrier.Hangar->bAutoLaunch = false;
	FSimSquadron* Squadron = Carrier.Hangar->Launch(&Fighters());
	if (!TestNotNull(TEXT("launched"), Squadron)) return false;
	TestTrue(TEXT("launching"), Squadron->GetState() == ESquadronState::Launching);
	Step(World, 25.f);
	TestTrue(TEXT("escorting"), Squadron->GetState() == ESquadronState::Escort);

	const FSimUnit& Leader = *Squadron->Leader();
	double Worst = 0.0;
	for (int32 i = 1; i < Squadron->GetMembers().Num(); ++i)
	{
		const FVector Slot = Leader.TransformPoint(Fighters().Formation->GetOffset(i));
		Worst = FMath::Max(Worst, FVector::Distance(Squadron->GetMembers()[i]->Position, Slot));
	}
	TestTrue(FString::Printf(TEXT("wingmen hold their slots (worst %.0f m)"), Worst), Worst < 150.0);
	TestTrue(TEXT("stays near the carrier"), FVector::Distance(Leader.Position, Carrier.Position) < 2000.0);

	int32 Worst2 = 0;
	for (int32 i = 0; i < 20 * 30; ++i)
	{
		World.Step();
		Worst2 = FMath::Max(Worst2, World.Collision.CountOverlaps(World.GetUnits()));
	}
	TestEqual(TEXT("formation flying never overlaps"), Worst2, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFightersEngageTest, "SUI.Squadrons.FighterSquadronsAutoEngageAndDealDamage", SUI_TEST_FLAGS)
bool FSuiFightersEngageTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& RepSquared = Patrol(World, Fighters(), Rep, U(0, 0, -800), U(0, 0, 1));
	FSimSquadron& SepSquared = Patrol(World, Fighters(), Sep, U(0, 0, 800), U(0, 0, -1));
	TSet<FSimEntityId> SepIds;
	for (const FSimUnit* Member : SepSquared.GetMembers()) SepIds.Add(Member->Id);
	int32 Hits = 0;
	World.Events.OnUnitDamaged.AddLambda([&](const FUnitDamagedEvent& E) { if (SepIds.Contains(E.TargetId)) ++Hits; });
	bool bEngaged = false;
	for (int32 i = 0; i < 30 * 30; ++i)
	{
		World.Step();
		bEngaged |= RepSquared.GetState() == ESquadronState::Engage;
		if (bEngaged && Hits > 5) break;
	}
	TestTrue(TEXT("engages on its own"), bEngaged);
	TestTrue(FString::Printf(TEXT("lands hits (%d)"), Hits), Hits > 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBomberRunTest, "SUI.Squadrons.BomberSquadronRunsAttackPhasesAndHitsCapital", SUI_TEST_FLAGS)
bool FSuiBomberRunTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Target = SpawnShip(World, TEXT("ship.frigate.lancer"), Sep, FVector::ZeroVector, 90.0);
	Target.SetFireStance(EFireStance::HoldFire);
	FSimSquadron& Squadron = Patrol(World, Bombers(), Rep, U(0, 100, -3000), U(0, 0, 1));
	TSet<ESquadronState> Seen;
	for (int32 i = 0; i < 90 * 30 && Squadron.GetRunsCompleted() < 1; ++i)
	{
		World.Step();
		Seen.Add(Squadron.GetState());
	}
	TestTrue(TEXT("approach phase"), Seen.Contains(ESquadronState::AttackApproach));
	TestTrue(TEXT("release phase"), Seen.Contains(ESquadronState::AttackRelease));
	TestTrue(TEXT("completes a run"), Squadron.GetRunsCompleted() >= 1);
	TestTrue(TEXT("torpedoes reach the hull"), Target.CurrentHull < Target.Definition->BaseHull);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBomberDockTest, "SUI.Squadrons.BombersReturnAndDockRefillingReserves", SUI_TEST_FLAGS)
bool FSuiBomberDockTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, U(0, 0, -3000));
	Carrier.Hangar->bAutoLaunch = false;
	const int32 Reserves = Carrier.Hangar->GetReserves();
	FSimUnit& Target = SpawnShip(World, TEXT("ship.carrier.venator"), Sep, FVector::ZeroVector, 180.0); // tough: survives the sortie
	Target.Hangar->bAutoLaunch = false;
	Target.SetFireStance(EFireStance::HoldFire);

	FSimSquadron* Squadron = Carrier.Hangar->Launch(&Bombers());
	if (!TestNotNull(TEXT("launched"), Squadron)) return false;
	if (Reserves >= 0) TestEqual(TEXT("one reserve used"), Carrier.Hangar->GetReserves(), Reserves - 1);
	bool bReturned = false;
	for (int32 i = 0; i < 240 * 30 && !Squadron->IsWipedOut(); ++i)
	{
		World.Step();
		bReturned |= Squadron->GetState() == ESquadronState::ReturnToHangar;
	}
	TestTrue(FString::Printf(TEXT("heads home to rearm (runs %d)"), Squadron->GetRunsCompleted()), bReturned);
	TestTrue(TEXT("completed a run"), Squadron->GetRunsCompleted() >= 1);
	TestTrue(FString::Printf(TEXT("all craft docked (%d left)"), Squadron->AliveCount()), Squadron->IsWipedOut());
	TestEqual(TEXT("hangar slot free"), Carrier.Hangar->GetActiveSquadrons().Num(), 0);
	if (Reserves >= 0) TestEqual(TEXT("returned to the reserve"), Carrier.Hangar->GetReserves(), Reserves);
	TestFalse(TEXT("no longer listed"), World.GetSquadrons().Contains(Squadron));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronWipedOutTest, "SUI.Squadrons.WipedOutSquadronFreesItsHangarSlot", SUI_TEST_FLAGS)
bool FSuiSquadronWipedOutTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, FVector::ZeroVector);
	Carrier.Hangar->bAutoLaunch = false;
	FSimSquadron* Squadron = Carrier.Hangar->Launch(&Fighters());
	for (FSimUnit* Craft : TArray<FSimUnit*>(Squadron->GetMembers())) Craft->Kill(FSimEntityId(9999));
	World.Step();
	World.Step();
	TestTrue(TEXT("wiped out"), Squadron->IsWipedOut());
	TestFalse(TEXT("removed"), World.GetSquadrons().Contains(Squadron));
	TestEqual(TEXT("hangar slot free"), Carrier.Hangar->GetActiveSquadrons().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronAttackOrderTest, "SUI.Squadrons.AttackOrderOnOneCraftRetargetsTheSquadron", SUI_TEST_FLAGS)
bool FSuiSquadronAttackOrderTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Fighters(), Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit& Far = SpawnShip(World, TEXT("ship.frigate.lancer"), Sep, U(0, 0, 9000)); // outside engage range
	Step(World, 0.5f);
	TestFalse(TEXT("too far to engage on its own"), Squadron.GetState() == ESquadronState::Engage);
	World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Squadron.GetMembers()[2]->Id, Far.Id));
	World.Step();
	World.Step();
	TestTrue(TEXT("ordered target"), Squadron.GetOrderedTarget() == &Far);
	TestTrue(TEXT("engaging"), Squadron.GetState() == ESquadronState::Engage);
	for (const FSimUnit* Craft : Squadron.GetMembers())
	{
		for (const TUniquePtr<FSimTurret>& Turret : Craft->Turrets) TestTrue(TEXT("every gun ordered"), Turret->GetOrderedTarget() == &Far);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronStopTest, "SUI.Squadrons.StopOrderSendsTheSquadronHomeToDockAndRefillsTheReserve", SUI_TEST_FLAGS)
bool FSuiSquadronStopTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, U(0, 0, -2500));
	Carrier.Hangar->bAutoLaunch = false;
	FSimUnit& Enemy = SpawnShip(World, TEXT("ship.frigate.lancer"), Sep, FVector::ZeroVector, 90.0);
	Enemy.SetFireStance(EFireStance::HoldFire);
	const int32 ReserveBefore = Carrier.Hangar->GetReserves();
	FSimSquadron& Squadron = *Carrier.Hangar->Launch(&Fighters());
	TestEqual(TEXT("launching takes one from the reserve"), Carrier.Hangar->GetReserves(), ReserveBefore - 1);
	Step(World, 3.f);
	World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Squadron.Leader()->Id, Enemy.Id));
	for (int32 i = 0; i < 40 * 30 && FVector::Distance(Squadron.Leader()->Position, Enemy.Position) > 600.0; ++i) World.Step();
	TestTrue(TEXT("fighting before the stop"), Squadron.GetState() == ESquadronState::Engage);

	// X on any craft: the whole squadron breaks off, flies home and docks. The reserve goes back up.
	World.Commands.Enqueue(MakeShared<FStopCommand>(World.Clock.CurrentTick + 1, Squadron.GetMembers()[1]->Id));
	World.Step();
	World.Step();
	TestTrue(TEXT("heading home"), Squadron.GetState() == ESquadronState::ReturnToHangar);
	bool bDocked = false;
	for (int32 i = 0; i < 120 * 30 && !bDocked; ++i)
	{
		World.Step();
		bDocked = !Carrier.Hangar->GetActiveSquadrons().Contains(&Squadron);
	}
	TestTrue(TEXT("the squadron docked in the hangar"), bDocked);
	TestEqual(TEXT("and is back in the reserve"), Carrier.Hangar->GetReserves(), ReserveBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarAutoLaunchTest, "SUI.Squadrons.LLaunchesTheComplementContinuouslyUntilEmptyOrStopped", SUI_TEST_FLAGS)
bool FSuiHangarAutoLaunchTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	World.ManualLaunchFactions.Add(Rep); // the player's carriers hold their squadrons until L
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, FVector::ZeroVector);
	TestFalse(TEXT("holding at the start"), Carrier.Hangar->bAutoLaunch);
	Step(World, 10.f);
	TestEqual(TEXT("nothing launched while holding"), Carrier.Hangar->GetActiveSquadrons().Num(), 0);

	World.Commands.Enqueue(MakeShared<FAutoLaunchCommand>(World.Clock.CurrentTick + 1, Carrier.Id, true));
	Step(World, 60.f);
	TestEqual(TEXT("L: launches until the hangar's limit is out"), Carrier.Hangar->GetActiveSquadrons().Num(), Carrier.Hangar->MaxActive);
	bool bFighter = false, bBomber = false;
	for (const FSimSquadron* Squadron : Carrier.Hangar->GetActiveSquadrons())
	{
		bFighter |= Squadron->Definition.Id == FName(TEXT("squadron.fighter.xwing"));
		bBomber |= Squadron->Definition.Id == FName(TEXT("squadron.bomber.ywing"));
	}
	TestTrue(TEXT("fighters and bombers in turn"), bFighter && bBomber);

	World.Commands.Enqueue(MakeShared<FAutoLaunchCommand>(World.Clock.CurrentTick + 1, Carrier.Id, false));
	World.Step();
	TestFalse(TEXT("L again stops launching"), Carrier.Hangar->bAutoLaunch);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronMoveOrderTest, "SUI.Squadrons.MoveOrderIgnoresEnemiesOnTheWay", SUI_TEST_FLAGS)
bool FSuiSquadronMoveOrderTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Fighters(), Rep, U(0, 0, -3000), U(0, 0, 1));
	Step(World, 1.f);
	FSimUnit& OnTheWay = SpawnShip(World, TEXT("ship.frigate.lancer"), Sep, U(400, 0, 0), 90.0);
	OnTheWay.SetFireStance(EFireStance::HoldFire);
	const FVector Destination = U(0, 0, 3000);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Squadron.Leader()->Id, Destination));
	World.Step();
	World.Step();
	TestTrue(TEXT("travelling"), Squadron.IsTravelling());

	double ClosestToEnemy = TNumericLimits<double>::Max();
	bool bDistracted = false;
	for (int32 Ticks = 0; Squadron.IsTravelling() && Ticks < 60 * 30; ++Ticks)
	{
		World.Step();
		if (!Squadron.IsTravelling()) break;
		bDistracted |= Squadron.GetTarget() != nullptr;
		ClosestToEnemy = FMath::Min(ClosestToEnemy, FVector::Distance(Squadron.Leader()->Position, OnTheWay.Position));
	}
	TestFalse(TEXT("enemies on the way do not pull it off"), bDistracted);
	TestFalse(TEXT("arrives"), Squadron.IsTravelling());
	TestTrue(TEXT("the route passed within engage range (the test proves something)"), ClosestToEnemy < World.Scale().ToWorldDistance(Fighters().EngageRangeMeters));
	TestTrue(TEXT("at the ordered point"), FVector::Distance(Squadron.Leader()->Position, Destination) < 1000.0);

	FSimUnit& AtThePoint = SpawnShip(World, TEXT("ship.frigate.lancer"), Sep, Destination + U(300, 0, 300), 90.0);
	AtThePoint.SetFireStance(EFireStance::HoldFire);
	Step(World, 3.f);
	TestNotNull(TEXT("engages near its patrol point after arriving"), Squadron.GetTarget());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronLodTest, "SUI.Squadrons.DistantSquadronsDecideLessOften", SUI_TEST_FLAGS)
bool FSuiSquadronLodTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FCombatRulesDefinition& CombatRules = World.Rules();
	FSimSquadron& Squadron = Patrol(World, Fighters(), Rep, FVector::ZeroVector, U(0, 0, 1));
	Step(World, 1.f);
	TestEqual(TEXT("no enemies: low-frequency decisions"), Squadron.GetCurrentDecisionInterval(), CombatRules.GetSquadronDecisionIntervalTicks() * CombatRules.GetSquadronLodIntervalMultiplier());
	Patrol(World, Fighters(), Sep, U(0, 0, 1500), U(0, 0, -1));
	Step(World, 2.f);
	TestEqual(TEXT("enemies close: full rate"), Squadron.GetCurrentDecisionInterval(), CombatRules.GetSquadronDecisionIntervalTicks());
	return true;
}

#endif
