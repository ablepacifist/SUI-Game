#include "SuiTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	const FVector RepZone = U(0, 0, -3000);
	const FVector SepZone = U(0, 0, 3000);

	/** A test battle: both sides get a roster of frigates and fighter squadrons and one drop zone each. */
	struct FTestBattle
	{
		FFleetRosterDefinition Rosters[2];
		FBattleMapDefinition Map;

		explicit FTestBattle(int32 PopulationCap = 20, int32 FrigateStock = 5, int32 SquadronStock = 3)
		{
			const FShipDefinition& Frigate = Ship(TEXT("ship.frigate.lancer"));
			const FSquadronDefinition* Fighters = Content().Find<FSquadronDefinition>(TEXT("squadron.fighter.dagger"));
			const FName Factions[2] = { Rep, Sep };
			const FVector Zones[2] = { RepZone, SepZone };
			for (int32 i = 0; i < 2; ++i)
			{
				FFleetRosterEntry ShipEntry;
				ShipEntry.Ship = Frigate.Id;
				ShipEntry.ShipDefinition = &Frigate;
				ShipEntry.Count = FrigateStock;
				FFleetRosterEntry SquadronEntry;
				SquadronEntry.Squadron = Fighters->Id;
				SquadronEntry.SquadronDefinition = Fighters;
				SquadronEntry.Count = SquadronStock;
				Rosters[i].Entries = { ShipEntry, SquadronEntry };

				FBattleSide& Side = Map.Sides.AddDefaulted_GetRef();
				Side.FactionId = Factions[i];
				Side.RosterDefinition = &Rosters[i];
				Side.PopulationCap = PopulationCap;
				FJumpPoint& Point = Map.JumpPoints.AddDefaulted_GetRef();
				Point.Id = FName(*FString::Printf(TEXT("jump.%d"), i));
				Point.Center = Zones[i];
				Point.Radius = 1000.f;
				Side.HomeJumpPoint = Point.Id;
			}
			Map.ResolveBodies();
		}

		FTestBattle(const FTestBattle&) = delete;
	};

	FSimUnit* Only(FSimWorld& World, FName Faction, const TCHAR* DefinitionId)
	{
		for (FSimUnit* Unit : World.GetUnits())
		{
			if (Unit->FactionId == Faction && Unit->Definition->Id == FName(DefinitionId)) return Unit;
		}
		return nullptr;
	}

	const TCHAR* Frigate = TEXT("ship.frigate.lancer");
	const FName FighterSquadron(TEXT("squadron.fighter.dagger"));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiArrivalTest, "SUI.Reinforcements.ArrivesThroughHyperspaceThenVulnerableThenNormal", SUI_TEST_FLAGS)
bool FSuiArrivalTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FTestBattle Battle;
	World.Reinforcements.Configure(Battle.Map);
	const FCombatRulesDefinition& CombatRules = World.Rules();

	TestTrue(TEXT("accepted"), World.Reinforcements.Reinforce(Rep, Frigate, RepZone, FQuat::Identity) == EReinforceResult::Accepted);
	FSimUnit* Ship = Only(World, Rep, Frigate);
	if (!TestNotNull(TEXT("spawned"), Ship)) return false;
	TestTrue(TEXT("in hyperspace"), Ship->ArrivalPhase == EArrivalPhase::InHyperspace);
	TestFalse(TEXT("cannot be targeted"), Ship->IsTargetable());
	TestFalse(TEXT("cannot be hit"), Ship->bHitVolumeEnabled);
	TestTrue(TEXT("starts far behind the drop point"), FVector::Distance(Ship->Position, RepZone) > CombatRules.HyperspaceArrivalDistance * 0.9);

	Step(World, CombatRules.GetHyperspaceArrivalSeconds() + 0.1f);
	TestTrue(TEXT("vulnerable"), Ship->ArrivalPhase == EArrivalPhase::Vulnerable);
	TestTrue(TEXT("exactly at the drop point"), FVector::Distance(Ship->Position, RepZone) < 1.0);
	TestTrue(TEXT("targetable"), Ship->IsTargetable());
	TestTrue(TEXT("weapons offline"), Ship->WeaponsOffline());
	TestEqual(TEXT("shields down"), Ship->CurrentShields, 0.f);

	Step(World, CombatRules.ArrivalVulnerableSeconds + 0.2f);
	TestTrue(TEXT("normal"), Ship->ArrivalPhase == EArrivalPhase::None);
	TestFalse(TEXT("weapons online"), Ship->WeaponsOffline());
	Step(World, 0.5f);
	TestTrue(TEXT("shields recharge"), Ship->CurrentShields > 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiReinforceCommandTest, "SUI.Reinforcements.CommandUsesHyperspaceInABattleOnly", SUI_TEST_FLAGS)
bool FSuiReinforceCommandTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	World.Commands.Enqueue(MakeShared<FReinforceCommand>(1, FSimEntityId::Invalid(), Frigate, Rep, FVector::ZeroVector, FQuat::Identity));
	World.Step();
	FSimUnit* Direct = Only(World, Rep, Frigate);
	if (TestNotNull(TEXT("spawned directly without a battle"), Direct)) TestTrue(TEXT("no hyperspace"), Direct->ArrivalPhase == EArrivalPhase::None);

	FTestBattle Battle;
	World.Reinforcements.Configure(Battle.Map);
	World.Commands.Enqueue(MakeShared<FReinforceCommand>(World.Clock.CurrentTick + 1, FSimEntityId::Invalid(), Frigate, Sep, SepZone, FQuat::Identity));
	World.Step();
	FSimUnit* Arriving = Only(World, Sep, Frigate);
	if (TestNotNull(TEXT("arrives in a battle"), Arriving)) TestTrue(TEXT("through hyperspace"), Arriving->ArrivalPhase == EArrivalPhase::InHyperspace);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiRefusalsTest, "SUI.Reinforcements.RefusalsZoneCapStockUnknown", SUI_TEST_FLAGS)
bool FSuiRefusalsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FTestBattle Battle(3, 1);
	FReinforcementSystem& R = World.Reinforcements;
	R.Configure(Battle.Map);
	TestTrue(TEXT("outside every jump point"), R.Reinforce(Rep, Frigate, (RepZone + SepZone) * 0.5 + FVector(0, 0, 3000), FQuat::Identity) == EReinforceResult::OutsideJumpPoint);
	TestTrue(TEXT("unknown unit"), R.Reinforce(Rep, TEXT("ship.does.not.exist"), RepZone, FQuat::Identity) == EReinforceResult::UnknownUnit);
	TestTrue(TEXT("accepted (pop 2/3)"), R.Reinforce(Rep, Frigate, RepZone, FQuat::Identity) == EReinforceResult::Accepted);
	TestTrue(TEXT("out of stock"), R.Reinforce(Rep, Frigate, RepZone, FQuat::Identity) == EReinforceResult::OutOfStock);
	TestTrue(TEXT("squadron accepted (pop 3/3)"), R.Reinforce(Rep, FighterSquadron, RepZone, FQuat::Identity) == EReinforceResult::Accepted);
	TestTrue(TEXT("population cap"), R.Reinforce(Rep, FighterSquadron, RepZone, FQuat::Identity) == EReinforceResult::PopulationCap);
	TestEqual(TEXT("population used"), R.PopulationUsed(Rep), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPopulationFreedTest, "SUI.Reinforcements.PopulationIsFreedWhenUnitsDie", SUI_TEST_FLAGS)
bool FSuiPopulationFreedTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FTestBattle Battle(2);
	FReinforcementSystem& R = World.Reinforcements;
	R.Configure(Battle.Map);
	int32 Cost;
	TestTrue(TEXT("accepted"), R.Reinforce(Rep, Frigate, RepZone, FQuat::Identity) == EReinforceResult::Accepted);
	TestEqual(TEXT("pop 2"), R.PopulationUsed(Rep), 2);
	TestTrue(TEXT("cap reached"), R.CanReinforce(Rep, Frigate, RepZone, Cost) == EReinforceResult::PopulationCap);
	Only(World, Rep, Frigate)->Kill(FSimEntityId(9999));
	TestEqual(TEXT("freed"), R.PopulationUsed(Rep), 0);
	TestTrue(TEXT("room again"), R.CanReinforce(Rep, Frigate, RepZone, Cost) == EReinforceResult::Accepted);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronReinforcementTest, "SUI.Reinforcements.SquadronArrivesTogetherAndCountsOnce", SUI_TEST_FLAGS)
bool FSuiSquadronReinforcementTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FTestBattle Battle;
	World.Reinforcements.Configure(Battle.Map);
	TestTrue(TEXT("accepted"), World.Reinforcements.Reinforce(Rep, FighterSquadron, RepZone, FQuat::Identity) == EReinforceResult::Accepted);
	TestEqual(TEXT("one squadron"), World.GetSquadrons().Num(), 1);
	if (World.GetSquadrons().Num() != 1) return false;
	FSimSquadron& Squadron = *World.GetSquadrons()[0];
	TestEqual(TEXT("full squadron"), Squadron.AliveCount(), Squadron.Definition.SquadronSize);
	for (const FSimUnit* Craft : Squadron.GetMembers()) TestTrue(TEXT("in hyperspace"), Craft->ArrivalPhase == EArrivalPhase::InHyperspace);
	TestEqual(TEXT("counts as one population entry"), World.Reinforcements.PopulationUsed(Rep), Squadron.Definition.GetPopulationCost());
	Step(World, World.Rules().GetHyperspaceArrivalSeconds() + 0.1f);
	for (const FSimUnit* Craft : Squadron.GetMembers())
	{
		TestTrue(TEXT("arrived"), Craft->ArrivalPhase != EArrivalPhase::InHyperspace);
		TestTrue(TEXT("round the drop point"), FVector::Distance(Craft->Position, RepZone) < 300.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiArrivingNoFireTest, "SUI.Reinforcements.ArrivingShipsCannotBeTargetedAndDoNotFire", SUI_TEST_FLAGS)
bool FSuiArrivingNoFireTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FTestBattle Battle;
	World.Reinforcements.Configure(Battle.Map);
	FSimUnit& Enemy = *World.SpawnUnit(Ship(Frigate), Sep, RepZone + U(0, 0, 700), UEuler(0, 180, 0));
	TestTrue(TEXT("accepted"), World.Reinforcements.Reinforce(Rep, Frigate, RepZone, FQuat::Identity) == EReinforceResult::Accepted);
	FSimUnit& Arriving = *Only(World, Rep, Frigate);
	const FCombatRulesDefinition& CombatRules = World.Rules();
	const int32 MaxTicks = FMath::CeilToInt((CombatRules.GetHyperspaceArrivalSeconds() + CombatRules.ArrivalVulnerableSeconds) * FSimClock::TickRate) + 10;
	bool bSawVulnerable = false, bLocked = false, bFiredEarly = false;
	for (int32 Ticks = 0; Arriving.ArrivalPhase != EArrivalPhase::None && Ticks < MaxTicks; ++Ticks)
	{
		World.Step();
		if (Arriving.ArrivalPhase == EArrivalPhase::InHyperspace)
		{
			for (const TUniquePtr<FSimTurret>& Turret : Enemy.Turrets) bLocked |= Turret->GetCurrentTarget() == &Arriving;
		}
		if (Arriving.ArrivalPhase == EArrivalPhase::None) break;
		bSawVulnerable |= Arriving.ArrivalPhase == EArrivalPhase::Vulnerable;
		for (const FSimProjectile& Projectile : World.Projectiles.GetActive()) bFiredEarly |= Projectile.AttackerId == Arriving.Id;
	}
	TestFalse(TEXT("enemy turrets never lock a ship in hyperspace"), bLocked);
	TestFalse(TEXT("weapons offline while arriving and vulnerable"), bFiredEarly);
	TestTrue(TEXT("passes through the vulnerable window"), bSawVulnerable);
	TestTrue(TEXT("arrival finishes"), Arriving.ArrivalPhase == EArrivalPhase::None);

	bool bFiredBack = false;
	for (int32 i = 0; i < 5 * 30 && !bFiredBack; ++i)
	{
		World.Step();
		for (const FSimProjectile& Projectile : World.Projectiles.GetActive()) bFiredBack |= Projectile.AttackerId == Arriving.Id;
	}
	TestTrue(TEXT("opens fire after the window"), bFiredBack);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlanetAvoidTest, "SUI.Reinforcements.CraftSteerAwayAndCannotEnterThePlanet", SUI_TEST_FLAGS)
bool FSuiPlanetAvoidTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	World.BattleSpace.Configure(U(0, -3000, 0), 2000.0, 0.0, 0.0); // surface 1 km below
	FSimUnit& Fighter = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Rep, U(0, 0, -1500), UEuler(30, 0, 0)); // nose down toward it
	Fighter.Navigator.SetDestination(U(0, -3000, 0)); // the planet's centre
	double Closest = TNumericLimits<double>::Max();
	for (int32 i = 0; i < 20 * 30; ++i)
	{
		World.Step();
		Closest = FMath::Min(Closest, FVector::Distance(Fighter.Position, World.BattleSpace.PlanetCenter) - World.BattleSpace.PlanetRadius);
	}
	TestTrue(FString::Printf(TEXT("never below the surface (closest %.1f m)"), Closest), Closest >= -0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiArrivalPlanetTest, "SUI.Reinforcements.ArrivalNeverStreaksThroughThePlanet", SUI_TEST_FLAGS)
bool FSuiArrivalPlanetTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	// Planet centred 2 km behind the Republic zone: a ship dropped facing away from it would streak straight through.
	const FCelestialBody Body = Planet(1500.f, U(0, 0, -1000));
	World.BattleSpace.ConfigureShell(Body.Position, Body.Radius, 300.0, 4000.0);
	World.SpaceFrame.Configure({ Body });
	FTestBattle Battle;
	World.Reinforcements.Configure(Battle.Map);
	const FQuat FacingAway = SimMath::LookRotation(U(0, 0, -1), U(0, 1, 0));

	TestTrue(TEXT("ship accepted"), World.Reinforcements.Reinforce(Rep, Frigate, RepZone, FacingAway) == EReinforceResult::Accepted);
	TestTrue(TEXT("squadron accepted"), World.Reinforcements.Reinforce(Rep, FighterSquadron, RepZone + U(300, 0, 0), FacingAway) == EReinforceResult::Accepted);
	TArray<FSimUnit*> Arriving = World.GetUnits();
	TMap<FSimUnit*, FVector> Last;
	for (FSimUnit* Unit : Arriving) Last.Add(Unit, Unit->Position);
	TestTrue(TEXT("several arrivals"), Arriving.Num() > 1);

	double Lowest = TNumericLimits<double>::Max();
	bool bThrough = false;
	const int32 Ticks = FMath::CeilToInt((World.Rules().GetHyperspaceArrivalSeconds() + 0.5f) * 30.f);
	for (int32 i = 0; i < Ticks; ++i)
	{
		World.Step();
		for (FSimUnit* Unit : Arriving)
		{
			int32 Ignored;
			bThrough |= World.SpaceFrame.SegmentHitsBody(Last[Unit], Unit->Position, 0.0, Ignored);
			Lowest = FMath::Min(Lowest, World.SpaceFrame.Altitude(Unit->Position));
			Last[Unit] = Unit->Position;
		}
	}
	TestFalse(TEXT("nothing streaks through the planet"), bThrough);
	TestTrue(TEXT("still arrives exactly at the drop point"), FVector::Distance(Only(World, Rep, Frigate)->Position, RepZone) < 1.0);
	TestTrue(TEXT("never below the surface"), Lowest > 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBoundsPullTest, "SUI.Reinforcements.BoundsPullCraftBack", SUI_TEST_FLAGS)
bool FSuiBoundsPullTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	World.BattleSpace.Configure(FVector::ZeroVector, 0.0, 3000.0, 0.0);
	FSimUnit& Fighter = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Rep, U(0, 0, 2000), FQuat::Identity);
	FControlIntent Out;
	Out.Throttle = 0.8f;
	Fighter.Motor.SetIntent(Out); // flying straight out, no navigator
	double Farthest = 0.0;
	for (int32 i = 0; i < 40 * 30; ++i)
	{
		World.Step();
		Farthest = FMath::Max(Farthest, FVector(Fighter.Position.X, Fighter.Position.Y, 0.0).Size());
	}
	TestTrue(FString::Printf(TEXT("turns back near the edge (farthest %.0f m)"), Farthest), Farthest < 3000.0 * 1.3);
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FSuiAuthoredMapTest, "SUI.Reinforcements.AuthoredBattleMapIsValid", SUI_TEST_FLAGS)
void FSuiAuthoredMapTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Id : { TEXT("map.orbit.planet01"), TEXT("map.orbit.planet02") })
	{
		OutBeautifiedNames.Add(Id);
		OutTestCommands.Add(Id);
	}
}
bool FSuiAuthoredMapTest::RunTest(const FString& Parameters)
{
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(*Parameters);
	if (!TestNotNull(TEXT("map"), Map)) return false;
	TestEqual(TEXT("two sides"), Map->Sides.Num(), 2);
	TestTrue(TEXT("has a planet"), Map->PlanetRadius > 0.f);
	const bool bRound = Map->BoundsMode == EBattleBoundsMode::PlanetShell;
	FCelestialBody Body;
	if (bRound)
	{
		if (!TestTrue(TEXT("a round map needs its planet"), Map->GetBodies().Num() > 0)) return false;
		Body = Map->GetBodies()[0];
		TestTrue(TEXT("the planet defines up"), Body.bDefinesLocalFrame);
		TestTrue(TEXT("shell band"), Map->OrbitMinAltitude < Map->OrbitMaxAltitude);
	}
	else
	{
		const double SurfaceBelow = -(Map->PlanetPosition.Z + Map->PlanetRadius);
		TestTrue(TEXT("the altitude bound reaches past the planet's surface"), Map->MaxAltitude * 0.9 > SurfaceBelow);
	}
	auto AltitudeOf = [&Body](const FVector& P) { return FVector::Distance(P, Body.Position) - Body.Radius; };
	TestTrue(TEXT("jump points"), Map->JumpPoints.Num() > 0);
	for (const FJumpPoint& Point : Map->JumpPoints)
	{
		FVector Centre = Point.Center;
		for (const FCelestialBody& Other : Map->GetBodies()) { if (Other.Id == Point.BodyId) Centre += Other.Position; }
		if (bRound)
		{
			// The centre is above every body's lowest orbit, so ships arrive in open space, not inside a planet.
			for (const FCelestialBody& Other : Map->GetBodies())
			{
				TestTrue(FString::Printf(TEXT("%s clear of %s"), *Point.Id.ToString(), *Other.Id.ToString()),
					FVector::Distance(Centre, Other.Position) - Other.Radius >= Map->OrbitMinAltitude);
			}
		}
		else
		{
			TestTrue(TEXT("jump point inside the map"), FVector(Centre.X, Centre.Y, 0.0).Size() + Point.Radius < Map->MapRadius);
		}
	}
	for (const FBattleSide& Side : Map->Sides)
	{
		if (!TestNotNull(TEXT("roster"), Side.RosterDefinition)) continue;
		TestTrue(TEXT("roster entries"), Side.RosterDefinition->Entries.Num() > 0);
		TestTrue(TEXT("names a home jump point"), Map->JumpPoints.ContainsByPredicate([&Side](const FJumpPoint& Point) { return Point.Id == Side.HomeJumpPoint; }));
		int32 StartPop = 0;
		for (const FStartingUnit& Start : Side.StartingFleet)
		{
			if (bRound)
			{
				const double Altitude = AltitudeOf(Start.Position);
				TestTrue(FString::Printf(TEXT("%s starts in the orbit shell"), *Start.DefinitionId.ToString()), Altitude >= Map->OrbitMinAltitude && Altitude <= Map->OrbitMaxAltitude);
			}
			const FShipDefinition* Definition = Content().Find<FShipDefinition>(Start.DefinitionId);
			TestTrue(TEXT("known starting unit"), Definition != nullptr || Content().Find<FSquadronDefinition>(Start.DefinitionId) != nullptr);
			if (Definition) StartPop += Definition->GetPopulationCost();
		}
		TestTrue(TEXT("the starting fleet leaves room for reinforcements"), StartPop < Side.PopulationCap);
	}
	return true;
}

#endif
