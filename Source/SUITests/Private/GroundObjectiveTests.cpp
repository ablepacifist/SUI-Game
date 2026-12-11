#include "SuiTestUtils.h"
#include "SimUnit.h"
#include "InteriorWorld.h"
#include "SimCommands.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Ground objectives: every structure has a capture point. One side standing in it with none of the owner's side there
// takes it over, and the structure changes side. Structures post a few guards when a fight opens there.

namespace
{
	void MakeMoon(FSimWorld& World, FCelestialBody& Out)
	{
		Out = SuiTest::Planet(3000.f);
		World.BattleSpace.ConfigureShell(Out.Position, Out.Radius, 300.0, 4000.0);
		World.SpaceFrame.Configure({ Out });
	}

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

	// A structure of the given definition stood on the moon at - lat, lon, facing north, for the Separatists.
	FSimUnit* PlaceStructure(FSimWorld& World, const FCelestialBody& Moon, const FShipDefinition& Definition, double LatitudeDegrees, double LongitudeDegrees)
	{
		FSurfaceSite Site;
		Site.LatitudeDeg = LatitudeDegrees;
		Site.LongitudeDeg = LongitudeDegrees;
		FSurfaceStructure Structure;
		Structure.DefinitionId = Definition.Id;
		Structure.FactionId = Sep;
		FVector Position;
		FQuat Rotation;
		FSimWorld::SurfaceStructurePose(Moon, Site, Structure, Definition, Position, Rotation);
		FSimUnit* Unit = World.SpawnUnit(Definition, Sep, Position, Rotation);
		Unit->SetFireStance(EFireStance::HoldFire);
		return Unit;
	}

	const FShipDefinition& Tower() { return Ship(TEXT("ship.structure.turbolaser_tower")); }

	// Steps until the structure belongs to Faction, or the time runs out. Returns the seconds it took, or -1.
	double StepUntilTaken(FSimWorld& World, const FSimUnit& Structure, FName Faction, double MaxSeconds)
	{
		const int32 Ticks = static_cast<int32>(MaxSeconds * 30.0);
		for (int32 i = 0; i < Ticks; ++i)
		{
			if (Structure.FactionId == Faction) return i / 30.0;
			World.Step();
		}
		return Structure.FactionId == Faction ? MaxSeconds : -1.0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundStrikeTest, "SUI.Ground.ShipsOverheadLeaveTheTroopsToTheTroops", SUI_TEST_FLAGS)
bool FSuiGroundStrikeTest::RunTest(const FString& Parameters)
{
	// A Republic squad on the ground with a Separatist frigate 1.2 km overhead, guns free: ships don't fire down at troops.
	// Troops are fought by troops, the enemy lands its own.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Craft = LandTransport(World, Moon, 0.0, 0.0);
	World.Commands.Enqueue(MakeShared<FGroundDisembarkCommand>(World.Clock.CurrentTick + 1, Craft->Id, Rep, 8, /*bPossessFirst*/ false));
	World.Step();
	const FVector Overhead = FSpaceFrame::SurfaceToWorld(Moon, 0.0, 0.3, 1200.0);
	World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Sep, Overhead, World.SpaceFrame.TangentFrame(Overhead, FVector::ZAxisVector));
	Step(World, 12.f);
	float Lost = 0.f;
	int32 Troops = 0;
	for (const auto& Pair : World.GetInteriors())
	{
		for (const FInteriorUnit* Person : Pair.Value->CrewOfFaction(Rep)) { Lost += Person->Definition->MaxHealth - Person->Health; ++Troops; }
	}
	TestEqual(TEXT("the squad is on the ground"), Troops, 8);
	TestEqual(TEXT("and nobody on the ground is hurt by the ship"), Lost, 0.f, 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundTakeObjectiveTest, "SUI.Ground.TroopsTakeTheObjective", SUI_TEST_FLAGS)
bool FSuiGroundTakeObjectiveTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Craft = LandTransport(World, Moon, 0.0, 0.0);
	FSimUnit* Target = PlaceStructure(World, Moon, Tower(), 0.0, 1.0); // ~52 m east of the craft
	FInteriorWorld* Ground = World.DisembarkOnSurface(*Craft, Rep, 8, /*bPossessFirst*/ false);
	if (!TestNotNull(TEXT("the squad got out"), Ground)) return false;
	const FSimEntityId SiteId = World.FindGroundSite(Craft->Position);
	TestEqual(TEXT("the tower is an objective here"), Ground->GetCapturePoints().Num(), 1);
	TestEqual(TEXT("and its guard turned out"), Ground->CountAlive(Sep), Tower().GarrisonTroops);

	// The squad order, key G: take the objective.
	World.Commands.Enqueue(MakeShared<FGroundSquadOrderCommand>(World.Clock.CurrentTick + 1, SiteId, Rep, 1));
	const double Took = StepUntilTaken(World, *Target, Rep, 120.0);
	TestTrue(FString::Printf(TEXT("the squad took the tower (in %.1f s)"), Took), Took >= 0.0);
	TestEqual(TEXT("its guard is down"), Ground->CountAlive(Sep), 0);
	World.Step();
	TestTrue(TEXT("the point is theirs now"), Ground->GetCapturePoints().Num() == 1 && Ground->GetCapturePoints()[0].Owner == Rep);
	TestTrue(TEXT("and it is a sim-wide change: the tower fights for them"), Target->IsAlive() && Target->FactionId == Rep);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundContestedTest, "SUI.Ground.ADefendedObjectiveIsNotTaken", SUI_TEST_FLAGS)
bool FSuiGroundContestedTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Target = PlaceStructure(World, Moon, Tower(), 5.0, 40.0);
	const FSimEntityId SiteId = World.FindOrCreateGroundSite(Target->Position, 300.0);
	FInteriorWorld* Ground = World.GetInterior(SiteId);
	if (!TestNotNull(TEXT("a ground site round the tower"), Ground)) return false;
	World.Step(); // its guard turns out
	if (!TestEqual(TEXT("one capture point"), Ground->GetCapturePoints().Num(), 1)) return false;
	const FVector2D C = Ground->GetCapturePoints()[0].Center;

	// One of ours on the point, and its defenders still on it too: nobody can die, we only test who holds the point.
	const FTroopDefinition* Marine = Content().Find<FTroopDefinition>(TEXT("troop.marine"));
	FInteriorUnit* Ours = Ground->SpawnTroop(World.Entities.Allocate(), *Marine, Rep, FVector(C.X + 1.0, C.Y, 0.0), EInteriorBehaviour::Idle);
	for (const TUniquePtr<FInteriorUnit>& Person : Ground->GetUnits()) Person->Health = 1e9f;
	bool bEverProgress = false, bContested = false;
	for (int32 i = 0; i < 30 * 20; ++i)
	{
		World.Step();
		bEverProgress |= Ground->GetCapturePoints()[0].Progress > 0.f;
		bContested = Ground->GetCapturePoints()[0].bContested;
	}
	TestTrue(TEXT("the point shows as contested"), bContested);
	TestFalse(TEXT("no progress while a defender stands on it"), bEverProgress);
	TestTrue(TEXT("the tower is still theirs"), Target->FactionId == Sep);

	// The defenders fall: now holding the point takes it, 8 s.
	for (const TUniquePtr<FInteriorUnit>& Person : Ground->GetUnits())
	{
		if (Person->FactionId == Sep) { Person->bAlive = false; Person->DeathTimer = 0.f; }
	}
	TestTrue(TEXT("our trooper is still on the point"), Ground->CapturePointAt(Ours->Position) != nullptr);
	const double Took = StepUntilTaken(World, *Target, Rep, 20.0);
	TestTrue(FString::Printf(TEXT("then it is taken, after holding it ~%.0f s (%.1f s)"), FInteriorWorld::GroundCaptureSeconds, Took),
		Took >= FInteriorWorld::GroundCaptureSeconds - 0.5 && Took <= FInteriorWorld::GroundCaptureSeconds + 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundPathAroundTest, "SUI.Ground.TroopsWalkRoundAStructureToTheObjective", SUI_TEST_FLAGS)
bool FSuiGroundPathAroundTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FShipDefinition Unguarded = Tower(); // no guard: only the walk round is under test
	Unguarded.GarrisonTroops = 0;
	FSimUnit* Target = PlaceStructure(World, Moon, Unguarded, -10.0, 70.0);
	const FSimEntityId SiteId = World.FindOrCreateGroundSite(Target->Position, 300.0);
	FInteriorWorld* Ground = World.GetInterior(SiteId);
	const FSimUnit* Anchor = World.FindUnit(SiteId);
	if (!TestNotNull(TEXT("a ground site"), Ground) || !TestNotNull(TEXT("its frame"), Anchor)) return false;
	World.Step();
	if (!TestEqual(TEXT("one capture point"), Ground->GetCapturePoints().Num(), 1)) return false;

	// The point is off the tower's front, north. Start a trooper straight behind it, south, so the beeline is blocked.
	const FVector T = Anchor->InverseTransformPoint(Target->Position);
	const FVector2D C = Ground->GetCapturePoints()[0].Center;
	const FVector2D Start(T.X + (T.X - C.X), T.Y + (T.Y - C.Y)); // the point mirrored through the tower's centre
	TestFalse(TEXT("the straight line from behind the tower to its point runs through it"), Ground->GroundSegmentClear(Start, C, 0.65));
	TArray<FVector> Path;
	Ground->PlanGroundPath(Start, C, Path);
	TestTrue(FString::Printf(TEXT("the planned way goes round a corner (%d legs)"), Path.Num()), Path.Num() >= 2);
	FVector2D PreviousPoint = Start;
	bool bLegsClear = true;
	for (const FVector& W : Path) { bLegsClear &= Ground->GroundSegmentClear(PreviousPoint, FVector2D(W.X, W.Y), 0.65); PreviousPoint = FVector2D(W.X, W.Y); }
	TestTrue(TEXT("and every leg of it is clear of the tower"), bLegsClear);

	const FTroopDefinition* Marine = Content().Find<FTroopDefinition>(TEXT("troop.marine"));
	FInteriorUnit* Walker = Ground->SpawnTroop(World.Entities.Allocate(), *Marine, Rep, FVector(Start.X, Start.Y, 0.0), EInteriorBehaviour::Assault);
	double Arrived = -1.0;
	bool bEverInside = false;
	for (int32 i = 0; i < 30 * 40 && Arrived < 0.0; ++i)
	{
		World.Step();
		bEverInside |= Ground->InObstacle(Walker->Position, 0.0);
		if (Ground->CapturePointAt(Walker->Position)) Arrived = i / 30.0;
	}
	TestTrue(FString::Printf(TEXT("the trooper walked round to the point (%.1f s)"), Arrived), Arrived >= 0.0 && Arrived < 25.0);
	TestFalse(TEXT("without ever walking into the tower"), bEverInside);
	const double Took = StepUntilTaken(World, *Target, Rep, FInteriorWorld::GroundCaptureSeconds + 3.0);
	TestTrue(TEXT("and, alone on it, took it"), Took >= 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundGarrisonTest, "SUI.Ground.AGarrisonGuardsItsStructure", SUI_TEST_FLAGS)
bool FSuiGroundGarrisonTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	const FShipDefinition& Generator = Ship(TEXT("ship.structure.shield_generator"));
	PlaceStructure(World, Moon, Generator, 30.0, -20.0);
	PlaceStructure(World, Moon, Tower(), 30.0, -18.5); // ~68 m east of it
	const FSimEntityId SiteId = World.FindOrCreateGroundSite(FSpaceFrame::SurfaceToWorld(Moon, 30.0, -19.3, 0.0), 300.0);
	FInteriorWorld* Ground = World.GetInterior(SiteId);
	if (!TestNotNull(TEXT("a ground site"), Ground)) return false;
	World.Step();
	const int32 Expected = Generator.GarrisonTroops + Tower().GarrisonTroops;
	TestTrue(TEXT("the structures have guards in the data"), Expected > 0);
	TestEqual(TEXT("both structures' guards turned out"), Ground->CountAlive(Sep), Expected);
	TestEqual(TEXT("two objectives"), Ground->GetCapturePoints().Num(), 2);
	Step(World, 10.f);
	TestEqual(TEXT("once only (no endless guards)"), Ground->CountAlive(Sep), Expected);
	for (const TUniquePtr<FInteriorUnit>& Person : Ground->GetUnits())
	{
		double Nearest = TNumericLimits<double>::Max();
		for (const FInteriorWorld::FCapturePoint& Point : Ground->GetCapturePoints()) Nearest = FMath::Min(Nearest, FVector2D(Person->Position.X - Point.Center.X, Person->Position.Y - Point.Center.Y).Size() - Point.Radius);
		TestTrue(FString::Printf(TEXT("a guard stays on its structure's point (%.1f m outside it)"), FMath::Max(0.0, Nearest)), Nearest < 4.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundOutpostSiteTest, "SUI.Ground.ALandingNearAnOutpostJoinsItsBattlefield", SUI_TEST_FLAGS)
bool FSuiGroundOutpostSiteTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon = SuiTest::Planet(3000.f);
	FSurfaceSite Outpost;
	Outpost.Id = TEXT("site.test_outpost");
	Outpost.LatitudeDeg = 20.f;
	Outpost.LongitudeDeg = 110.f;
	Outpost.Radius = 400.f;
	FSurfaceStructure Structure;
	Structure.DefinitionId = TEXT("ship.structure.turbolaser_tower");
	Structure.FactionId = Sep;
	Outpost.Structures.Add(Structure);
	Moon.SurfaceSites.Add(Outpost);
	World.BattleSpace.ConfigureShell(Moon.Position, Moon.Radius, 300.0, 4000.0);
	World.SpaceFrame.Configure({ Moon });
	TestEqual(TEXT("the outpost's tower stands"), World.SpawnSurfaceStructures(), 1);

	FSimUnit* Craft = LandTransport(World, Moon, 9.0, 110.0); // ~576 m south: outside the outpost's own 400 m, within its approach
	FInteriorWorld* Ground = World.DisembarkOnSurface(*Craft, Rep, 8, false);
	const FSimEntityId SiteId = World.FindGroundSite(Craft->Position);
	const FSimUnit* Anchor = World.FindUnit(SiteId);
	if (!TestNotNull(TEXT("out on the ground"), Ground) || !TestNotNull(TEXT("in a site"), Anchor)) return false;
	const double FromOutpost = FVector::Dist(Anchor->Position, FSpaceFrame::SurfaceToWorld(Moon, 20.0, 110.0, 0.0));
	TestTrue(FString::Printf(TEXT("the site is centred on the outpost (%.1f m off)"), FromOutpost), FromOutpost < 1.0);
	TestEqual(TEXT("so its tower is an objective in the same fight"), Ground->GetCapturePoints().Num(), 1);

	// Far from any outpost, a landing makes its own little site.
	FSimUnit* Other = LandTransport(World, Moon, -40.0, 0.0);
	World.DisembarkOnSurface(*Other, Rep, 2, false);
	const FSimEntityId OtherSite = World.FindGroundSite(Other->Position);
	TestTrue(TEXT("a landing far away is a different site"), OtherSite.IsValid() && OtherSite != SiteId);
	TestEqual(TEXT("with no objectives"), World.GetInterior(OtherSite) ? World.GetInterior(OtherSite)->GetCapturePoints().Num() : -1, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundNoOverlapTest, "SUI.Ground.TroopersNeverStandInsideEachOther", SUI_TEST_FLAGS)
bool FSuiGroundNoOverlapTest::RunTest(const FString& Parameters)
{
	// The no-phasing rule holds for people too: ten troopers all made on one spot and all sent to the same point
	// part at once and stay a body-width apart the whole way, crowding on the point.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FShipDefinition Unguarded = Tower();
	Unguarded.GarrisonTroops = 0;
	FSimUnit* Target = PlaceStructure(World, Moon, Unguarded, 25.0, 150.0);
	const FSimEntityId SiteId = World.FindOrCreateGroundSite(Target->Position, 300.0);
	FInteriorWorld* Ground = World.GetInterior(SiteId);
	const FSimUnit* Anchor = World.FindUnit(SiteId);
	if (!TestNotNull(TEXT("a ground site"), Ground) || !TestNotNull(TEXT("its frame"), Anchor)) return false;
	const FVector T = Anchor->InverseTransformPoint(Target->Position);
	const FTroopDefinition* Marine = Content().Find<FTroopDefinition>(TEXT("troop.marine"));
	for (int32 i = 0; i < 10; ++i) Ground->SpawnTroop(World.Entities.Allocate(), *Marine, Rep, FVector(T.X - 40.0, T.Y, 0.0), EInteriorBehaviour::Assault);
	auto Closest = [Ground]()
	{
		double Min = TNumericLimits<double>::Max();
		const TArray<TUniquePtr<FInteriorUnit>>& U = Ground->GetUnits();
		for (int32 i = 0; i < U.Num(); ++i)
			for (int32 j = i + 1; j < U.Num(); ++j)
				Min = FMath::Min(Min, FVector2D(U[i]->Position.X - U[j]->Position.X, U[i]->Position.Y - U[j]->Position.Y).Size());
		return Min;
	};
	const double Body = FInteriorWorld::CapsuleRadius * 2.0;
	Step(World, 1.f);
	const double Parted = Closest();
	TestTrue(FString::Printf(TEXT("ten made on one spot have parted within a second (closest %.2f m apart; a body is %.2f m across)"), Parted, Body), Parted > Body * 0.85);
	double Worst = TNumericLimits<double>::Max();
	for (int32 i = 0; i < 30 * 30; ++i)
	{
		World.Step();
		Worst = FMath::Min(Worst, Closest());
	}
	TestTrue(FString::Printf(TEXT("and from then on nobody stood inside anybody, crowding onto the point (closest %.2f m apart)"), Worst), Worst > Body * 0.85);
	TestTrue(TEXT("and they still took the point together"), Target->FactionId == Rep);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundObjectiveDeterminismTest, "SUI.Ground.TakingTheObjectiveIsDeterministic", SUI_TEST_FLAGS)
bool FSuiGroundObjectiveDeterminismTest::RunTest(const FString& Parameters)
{
	auto Run = []() -> uint32
	{
		FSimWorld World(Content());
		FCelestialBody Moon;
		MakeMoon(World, Moon);
		FSimUnit* Craft = LandTransport(World, Moon, 12.0, 200.0);
		PlaceStructure(World, Moon, Tower(), 12.0, 201.0);
		World.DisembarkOnSurface(*Craft, Rep, 8, false);
		World.Commands.Enqueue(MakeShared<FGroundSquadOrderCommand>(World.Clock.CurrentTick + 1, World.FindGroundSite(Craft->Position), Rep, 1));
		Step(World, 40.f);
		return World.StateHash();
	};
	TestEqual(TEXT("two identical assaults play out identically"), Run(), Run());
	return true;
}

namespace
{
	// A Republic squad out on the moon at lat 0, lon 0, their transport flown away, so only the troopers are there.
	FInteriorWorld* SquadOnTheGround(FSimWorld& World, const FCelestialBody& Moon, FSimEntityId& OutSiteId)
	{
		FSimUnit* Craft = LandTransport(World, Moon, 0.0, 0.0);
		FInteriorWorld* Ground = World.DisembarkOnSurface(*Craft, Rep, 8, /*bPossessFirst*/ false);
		OutSiteId = World.FindGroundSite(Craft->Position);
		World.DespawnUnit(*Craft);
		return Ground;
	}

	float TroopDamage(const FInteriorWorld& Ground, FName Faction)
	{
		float Lost = 0.f;
		for (const TUniquePtr<FInteriorUnit>& Person : Ground.GetUnits())
		{
			if (Person->FactionId == Faction) Lost += Person->Definition->MaxHealth - Person->Health;
		}
		return Lost;
	}

	FSimSquadron& TiesOverhead(FSimWorld& World, const FCelestialBody& Moon, double Altitude)
	{
		const FVector Overhead = FSpaceFrame::SurfaceToWorld(Moon, 0.0, 6.0, Altitude);
		FSimSquadron& Ties = *World.CreateSquadron(*Content().Find<FSquadronDefinition>(TEXT("squadron.fighter.tie")), Sep, Overhead, FVector::ZAxisVector, nullptr);
		Ties.OrderPatrol(Overhead);
		return Ties;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundStrafeTest, "SUI.Ground.FightersStrafeTroopsInRunsAndNeverHitTheGround", SUI_TEST_FLAGS)
bool FSuiGroundStrafeTest::RunTest(const FString& Parameters)
{
	// TIE fighters with nothing in space to fight strafe the Republic squad: dive, pull up low, climb away, come round
	// again. They don't circle overhead doing nothing, and none flies into the ground.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimEntityId SiteId;
	FInteriorWorld* Ground = SquadOnTheGround(World, Moon, SiteId);
	if (!TestNotNull(TEXT("the squad is on the ground"), Ground)) return false;
	FSimSquadron& Ties = TiesOverhead(World, Moon, 600.0);
	const int32 Craft = Ties.GetMembers().Num();
	FSimUnit* Leader = Ties.GetMembers()[0];

	double Lowest = TNumericLimits<double>::Max();
	int32 Runs = 0;
	bool bLow = false, bStrafed = false;
	int32 StandingAtOneMinute = 0;
	for (int32 Tick = 0; Tick < 120 * 30; ++Tick)
	{
		World.Step();
		bStrafed |= Ties.IsStrafingTroops();
		if (Tick == 60 * 30)
		{
			for (const TUniquePtr<FInteriorUnit>& Person : Ground->GetUnits()) StandingAtOneMinute += Person->bAlive && Person->FactionId == Rep ? 1 : 0;
		}
		for (const FSimUnit* Tie : Ties.GetMembers()) Lowest = FMath::Min(Lowest, World.SpaceFrame.Altitude(Tie->Position));
		if (Leader->IsAlive())
		{
			const double Altitude = World.SpaceFrame.Altitude(Leader->Position);
			if (!bLow && Altitude < 150.0) { bLow = true; ++Runs; }
			if (bLow && Altitude > 250.0) bLow = false;
		}
	}
	TestTrue(TEXT("they went after the troopers"), bStrafed);
	int32 Standing = 0;
	for (const TUniquePtr<FInteriorUnit>& Person : Ground->GetUnits()) Standing += Person->bAlive && Person->FactionId == Rep ? 1 : 0;
	TestTrue(FString::Printf(TEXT("the troopers were hit (%d of 8 still standing, %.0f health lost)"), Standing, TroopDamage(*Ground, Rep)), Standing < 8 || TroopDamage(*Ground, Rep) > 0.f);
	TestTrue(FString::Printf(TEXT("but small targets are hard to hit: not all gone in a minute (%d left)"), StandingAtOneMinute), StandingAtOneMinute > 0);
	TestTrue(FString::Printf(TEXT("in separate runs, pulling up and climbing in between (%d runs)"), Runs), Runs >= 3);
	TestTrue(FString::Printf(TEXT("no fighter flew into the ground (lowest %.0f m)"), Lowest), Lowest > 10.0);
	int32 Alive = 0;
	for (const FSimUnit* Tie : Ties.GetMembers()) Alive += Tie->IsAlive() ? 1 : 0;
	TestEqual(TEXT("none crashed"), Alive, Craft);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundSpaceFirstTest, "SUI.Ground.FightersFightShipsInSpaceBeforeTroops", SUI_TEST_FLAGS)
bool FSuiGroundSpaceFirstTest::RunTest(const FString& Parameters)
{
	// The same squad and fighters, with a Republic frigate up in space nearby: the fighters go for the frigate and leave
	// the troopers alone while it is there.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimEntityId SiteId;
	FInteriorWorld* Ground = SquadOnTheGround(World, Moon, SiteId);
	if (!TestNotNull(TEXT("the squad is on the ground"), Ground)) return false;
	const FVector Up = FSpaceFrame::SurfaceToWorld(Moon, 0.0, 10.0, 900.0);
	FSimUnit* Frigate = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, Up, World.SpaceFrame.TangentFrame(Up, FVector::ZAxisVector));
	Frigate->SetFireStance(EFireStance::HoldFire);
	FSimSquadron& Ties = TiesOverhead(World, Moon, 600.0);
	bool bStrafed = false;
	Step(World, 20.f);
	for (int32 i = 0; i < 20 * 30; ++i) { World.Step(); bStrafed |= Ties.IsStrafingTroops(); }
	TestTrue(TEXT("they are fighting the frigate"), Ties.GetTarget() == Frigate);
	TestFalse(TEXT("never strafing while it is there"), bStrafed);
	TestEqual(TEXT("the troopers are unhurt"), TroopDamage(*Ground, Rep), 0.f, 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundShieldedTroopsTest, "SUI.Ground.FightersLeaveTroopsUnderAnEnemyShieldAlone", SUI_TEST_FLAGS)
bool FSuiGroundShieldedTroopsTest::RunTest(const FString& Parameters)
{
	// The squad stands under a Republic planetary shield: the TIE fighters can't get in or shoot in, so they don't try,
	// and they don't hang around over the dome.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimEntityId SiteId;
	FInteriorWorld* Ground = SquadOnTheGround(World, Moon, SiteId);
	if (!TestNotNull(TEXT("the squad is on the ground"), Ground)) return false;
	FSimUnit* Generator = PlaceStructure(World, Moon, Ship(TEXT("ship.structure.shield_generator")), 0.0, 1.5);
	Generator->SetFaction(Rep);
	FSimSquadron& Ties = TiesOverhead(World, Moon, 600.0);
	bool bStrafed = false;
	for (int32 i = 0; i < 40 * 30; ++i) { World.Step(); bStrafed |= Ties.IsStrafingTroops(); }
	TestFalse(TEXT("no strafing under an enemy shield"), bStrafed);
	TestEqual(TEXT("the troopers are unhurt"), TroopDamage(*Ground, Rep), 0.f, 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundOwnShieldTest, "SUI.Surface.NobodyShootsIntoTheirOwnShield", SUI_TEST_FLAGS)
bool FSuiGroundOwnShieldTest::RunTest(const FString& Parameters)
{
	// The Republic took a tower under the Separatist shield. A Separatist warship overhead would only hit its own dome,
	// so it holds its fire at the tower until the dome is lowered.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Generator = PlaceStructure(World, Moon, Ship(TEXT("ship.structure.shield_generator")), 0.0, 0.0);
	Generator->SetFireStance(EFireStance::HoldFire);
	FSimUnit* Taken = PlaceStructure(World, Moon, Tower(), 0.0, 2.0); // about 100 m away, under the dome
	Taken->SetFaction(Rep);
	Taken->SetFireStance(EFireStance::HoldFire);
	const FVector Overhead = FSpaceFrame::SurfaceToWorld(Moon, 0.0, 8.0, 1200.0);
	FSimUnit* Warship = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, Overhead, World.SpaceFrame.TangentFrame(Overhead, FVector::ZAxisVector));
	Warship->SetFireStance(EFireStance::FireAtWill);
	int32 DomeHits = 0;
	World.Events.OnPlanetaryShieldImpact.AddLambda([&DomeHits](const FPlanetaryShieldImpactEvent&) { ++DomeHits; });
	Step(World, 30.f);
	TestEqual(TEXT("the warship never fires into its own dome"), DomeHits, 0);
	TestEqual(TEXT("so the tower is untouched"), Taken->CurrentHull, Taken->GetMaxHull(), 0.01f);

	Generator->bShieldLowered = true; // lowered at its console
	Step(World, 30.f);
	TestTrue(FString::Printf(TEXT("with the dome down it opens fire on the tower (%.0f / %.0f)"), Taken->CurrentHull, Taken->GetMaxHull()),
		!Taken->IsAlive() || Taken->CurrentHull < Taken->GetMaxHull());
	return true;
}

#endif
