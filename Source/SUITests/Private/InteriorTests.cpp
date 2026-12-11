#include "SuiTestUtils.h"
#include "InteriorWorld.h"
#include "SimUnit.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	const TCHAR* TemplateInterior = TEXT("interior.greybox.capital");

	// Every ship with a walkable interior, all the ships with a hangar.
	TArray<FString> BoardableShipIds()
	{
		TArray<FString> Ids;
		for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
		{
			if (Definition->Interior != nullptr) Ids.Add(Definition->Id.ToString());
		}
		return Ids;
	}

	const FInteriorLayoutDefinition& Layout()
	{
		const FInteriorLayoutDefinition* Deck = Content().Find<FInteriorLayoutDefinition>(TemplateInterior);
		check(Deck);
		return *Deck;
	}

	void StepInterior(FInteriorWorld& World, float Seconds)
	{
		const int32 Ticks = FMath::RoundToInt(Seconds * FSimClock::TickRate);
		for (int32 i = 0; i < Ticks; ++i) World.Step(FSimClock::DeltaTime);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorLayoutTest, "SUI.Interior.LayoutLoadsAndTheShipResolvesIt", SUI_TEST_FLAGS)
bool FSuiInteriorLayoutTest::RunTest(const FString& Parameters)
{
	const FInteriorLayoutDefinition& Deck = Layout();
	TestTrue(TEXT("a rich multi-room layout"), Deck.Rooms.Num() >= 8);
	TestTrue(TEXT("spawn points for a crew"), Deck.SpawnPoints.Num() >= 4);
	TestTrue(TEXT("windows"), Deck.Windows.Num() > 0);
	TestNotNull(TEXT("the bridge room"), Deck.FindRoom(TEXT("bridge")));
	TestNotNull(TEXT("the engine room"), Deck.FindRoom(TEXT("engine_room")));
	TestNotNull(TEXT("a hangar bay"), Deck.FindRoom(TEXT("hangar_bay")));
	TestNotNull(TEXT("a shield room"), Deck.FindRoom(TEXT("shield_room_port")));

	// The Dreadnought resolves its interiorKey to its own copy of the layout, fitted to its real bay. Other ships have none.
	const FShipDefinition& Dreadnought = Ship(TEXT("ship.battleship.dreadnought"));
	TestTrue(TEXT("the dreadnought's interior is linked (its own copy, with its bridge, engine room and hangar)"), Dreadnought.Interior != nullptr
		&& Dreadnought.Interior->FindRoom(TEXT("bridge")) && Dreadnought.Interior->FindRoom(TEXT("engine_room")) && Dreadnought.Interior->FindRoom(TEXT("hangar_bay")));
	TestNull(TEXT("the lancer has no interior"), Ship(TEXT("ship.frigate.lancer")).Interior);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorWalkableTest, "SUI.Interior.WalkingIntoWallsStaysInside", SUI_TEST_FLAGS)
bool FSuiInteriorWalkableTest::RunTest(const FString& Parameters)
{
	// Push hard in each cardinal direction for far longer than the interior is big. The avatar must never leave it.
	const double Dirs[4] = { 0.0, 90.0, 180.0, 270.0 };
	for (double Yaw : Dirs)
	{
		FInteriorWorld World(Layout(), FSimEntityId(1));
		FInteriorUnit* Avatar = World.SpawnAvatar(FSimEntityId(100), true);
		if (!TestNotNull(TEXT("avatar"), Avatar)) return false;
		TestTrue(TEXT("spawns on walkable ground"), World.IsWalkable(Avatar->Position));
		World.SetPlayerIntent(1.f, 0.f, true, Yaw, false, false);
		bool bStayedInside = true;
		for (int32 i = 0; i < 20 * 30; ++i)
		{
			World.Step(FSimClock::DeltaTime);
			if (!World.IsWalkable(Avatar->Position)) { bStayedInside = false; break; }
		}
		TestTrue(FString::Printf(TEXT("stays inside heading %.0f (ended at %.1f,%.1f)"), Yaw, Avatar->Position.X, Avatar->Position.Y), bStayedInside);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorMovesTest, "SUI.Interior.TheAvatarWalksWhereItIsPointed", SUI_TEST_FLAGS)
bool FSuiInteriorMovesTest::RunTest(const FString& Parameters)
{
	FInteriorWorld World(Layout(), FSimEntityId(1));
	FInteriorUnit* Avatar = World.SpawnAvatar(FSimEntityId(100), true);
	const FVector Start = Avatar->Position;
	World.SetPlayerIntent(1.f, 0.f, false, 0.0, false, false); // walk toward the bow +X
	StepInterior(World, 2.f);
	TestTrue(TEXT("moved toward the bow"), Avatar->Position.X > Start.X + 3.0);
	TestTrue(TEXT("stayed on the corridor centre-line"), FMath::IsNearlyEqual(Avatar->Position.Y, Start.Y, 0.01));
	TestTrue(TEXT("still walkable"), World.IsWalkable(Avatar->Position));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorDeterminismTest, "SUI.Interior.SameInputGivesTheSamePath", SUI_TEST_FLAGS)
bool FSuiInteriorDeterminismTest::RunTest(const FString& Parameters)
{
	auto RunHash = [](double Yaw)
	{
		FInteriorWorld World(Layout(), FSimEntityId(7));
		World.SpawnAvatar(FSimEntityId(100), true);
		World.SetPlayerIntent(1.f, 0.3f, true, Yaw, false, false);
		StepInterior(World, 5.f);
		return World.StateHash();
	};
	TestEqual(TEXT("two runs match"), RunHash(35.0), RunHash(35.0));
	TestNotEqual(TEXT("a different heading differs"), RunHash(35.0), RunHash(120.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorEnterExitTest, "SUI.Interior.EnterCreatesAndExitRetiresTheWorld", SUI_TEST_FLAGS)
bool FSuiInteriorEnterExitTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	if (!TestNotNull(TEXT("ship"), Dread)) return false;

	TestNull(TEXT("no interior before boarding"), World.GetInterior(Dread->Id));
	FInteriorWorld* Interior = World.EnterInterior(Dread->Id);
	if (!TestNotNull(TEXT("entering creates the interior"), Interior)) return false;
	TestNotNull(TEXT("with a controlled avatar"), Interior->GetPlayerAvatar());
	TestEqual(TEXT("one occupied ship"), World.GetInteriors().Num(), 1);

	// A ship without an interior can't be boarded.
	FSimUnit* Lancer = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, U(500, 0, 0), FQuat::Identity);
	TestNull(TEXT("the lancer has no interior to enter"), World.EnterInterior(Lancer->Id));

	World.ExitInterior(Dread->Id);
	TestNull(TEXT("exiting retires the empty interior"), World.GetInterior(Dread->Id));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorRidesShipTest, "SUI.Interior.InteriorIsInertialFreeAsTheShipFlies", SUI_TEST_FLAGS)
bool FSuiInteriorRidesShipTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	World.EnterInterior(Dread->Id);
	FInteriorWorld* Interior = World.GetInterior(Dread->Id);
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	const FVector LocalBefore = Avatar->Position;
	const FVector ShipBefore = Dread->Position;

	// The avatar stands still, no intent. The ship flies a long way.
	Interior->SetPlayerIntent(0.f, 0.f, false, Avatar->FacingYawDegrees, false, false);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Dread->Id, U(0, 0, 3000)));
	Step(World, 4.f);

	TestTrue(TEXT("the ship moved in the world"), FVector::Distance(Dread->Position, ShipBefore) > 50.0);
	TestEqual(TEXT("the avatar's ship-local position is unchanged by the ship's motion"), Avatar->Position, LocalBefore);
	return true;
}

// --- Troops ---

namespace
{
	int32 ControlledCount(const FInteriorWorld& Site)
	{
		int32 N = 0;
		for (const TUniquePtr<FInteriorUnit>& Person : Site.GetUnits()) { if (Person->bPlayerControlled) ++N; }
		return N;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTroopComplementTest, "SUI.Interior.ShipCarriesItsTroopComplement", SUI_TEST_FLAGS)
bool FSuiTroopComplementTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	if (!TestNotNull(TEXT("ship"), Dread)) return false;
	World.EnterInterior(Dread->Id);
	FInteriorWorld* Interior = World.GetInterior(Dread->Id);
	if (!TestNotNull(TEXT("interior"), Interior)) return false;

	TestEqual(TEXT("the full crew is aboard"), Interior->GetUnits().Num(), 28); // the Dreadnought's complement
	TestEqual(TEXT("exactly one is player-controlled"), ControlledCount(*Interior), 1);
	bool bAllOurs = true;
	for (const TUniquePtr<FInteriorUnit>& CrewMember : Interior->GetUnits()) { if (CrewMember->FactionId != Rep) bAllOurs = false; }
	TestTrue(TEXT("the crew are the ship's faction"), bAllOurs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTroopNavTest, "SUI.Interior.TroopNavFindsAPathBetweenRooms", SUI_TEST_FLAGS)
bool FSuiTroopNavTest::RunTest(const FString& Parameters)
{
	FInteriorWorld W(Layout(), FSimEntityId(1));
	const int32 Count = W.GetLayout().Rooms.Num();
	TArray<FVector> Waypoints;
	bool bAllReachable = true;
	for (int32 R = 1; R < Count; ++R) { if (!W.FindPath(0, R, Waypoints)) { bAllReachable = false; break; } }
	TestTrue(TEXT("every room is reachable from the first (a connected layout)"), bAllReachable);

	const int32 Bridge = W.RoomIndexAt(FVector(102, 0, 0));
	const int32 Engine = W.RoomIndexAt(FVector(-104, 0, 0));
	if (TestTrue(TEXT("bridge and engine rooms found"), Bridge != INDEX_NONE && Engine != INDEX_NONE))
	{
		TestTrue(TEXT("bridge -> engine is a path across the ship"), W.FindPath(Bridge, Engine, Waypoints));
		TestTrue(TEXT("crossing several doorways"), Waypoints.Num() >= 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCrewDeterminismTest, "SUI.Interior.CrewActOnTheirOwnDeterministically", SUI_TEST_FLAGS)
bool FSuiCrewDeterminismTest::RunTest(const FString& Parameters)
{
	auto RunHash = []()
	{
		FSimWorld World(Content());
		FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
		World.EnterInterior(Dread->Id);
		FInteriorWorld* Interior = World.GetInterior(Dread->Id);
		if (FInteriorUnit* Avatar = Interior->GetPlayerAvatar()) Interior->SetUnitPlayerControlled(Avatar->Id, false); // all crew on AI
		Step(World, 6.f);
		return Interior->StateHash();
	};
	TestEqual(TEXT("two identical runs hash-match"), RunHash(), RunHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCrewWalkableTest, "SUI.Interior.CrewStayWalkableWhileActing", SUI_TEST_FLAGS)
bool FSuiCrewWalkableTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	World.EnterInterior(Dread->Id);
	FInteriorWorld* Interior = World.GetInterior(Dread->Id);
	if (FInteriorUnit* Avatar = Interior->GetPlayerAvatar()) Interior->SetUnitPlayerControlled(Avatar->Id, false); // all crew on AI
	Step(World, 12.f);
	bool bAllInside = true;
	for (const TUniquePtr<FInteriorUnit>& CrewMember : Interior->GetUnits()) { if (!Interior->IsWalkable(CrewMember->Position)) { bAllInside = false; break; } }
	TestTrue(TEXT("every crew member stays inside the walkable interior"), bAllInside);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPossessCrewTest, "SUI.Interior.PossessACrewMemberThenSwitch", SUI_TEST_FLAGS)
bool FSuiPossessCrewTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	World.EnterInterior(Dread->Id);
	FInteriorWorld* Interior = World.GetInterior(Dread->Id);
	FInteriorUnit* First = Interior->GetPlayerAvatar();
	if (!TestNotNull(TEXT("a crew member is controlled on entering"), First)) return false;
	TestEqual(TEXT("exactly one controlled"), ControlledCount(*Interior), 1);

	FInteriorUnit* Other = nullptr;
	for (FInteriorUnit* CrewMember : Interior->CrewOfFaction(Rep)) { if (CrewMember != First) { Other = CrewMember; break; } }
	if (!TestNotNull(TEXT("another crew member to switch to"), Other)) return false;

	World.Commands.Enqueue(MakeShared<FInteriorPossessCommand>(World.Clock.CurrentTick + 1, Dread->Id, Dread->Id, Other->Id));
	Step(World, 0.2f); // let the command land
	TestFalse(TEXT("the first is handed back to its AI"), First->bPlayerControlled);
	TestTrue(TEXT("the other is now controlled"), Other->bPlayerControlled);
	TestEqual(TEXT("still exactly one controlled"), ControlledCount(*Interior), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiLoneAvatarTest, "SUI.Interior.LoneAvatarFallbackStillWorks", SUI_TEST_FLAGS)
bool FSuiLoneAvatarTest::RunTest(const FString& Parameters)
{
	// A ship with an interior but no crew gives a single controllable avatar.
	FInteriorWorld Site(Layout(), FSimEntityId(1));
	FInteriorUnit* Avatar = Site.SpawnAvatar(FSimEntityId(100), true);
	if (!TestNotNull(TEXT("a lone avatar spawns"), Avatar)) return false;
	TestTrue(TEXT("it is player-controlled"), Avatar->bPlayerControlled);
	TestTrue(TEXT("on walkable ground"), Site.IsWalkable(Avatar->Position));
	return true;
}

// --- Combat ---

namespace
{
	const FTroopDefinition& CrewDefinition() { const FTroopDefinition* TroopDefinition = Content().Find<FTroopDefinition>(TEXT("crew.standard")); check(TroopDefinition); return *TroopDefinition; }
	const FTroopDefinition& MarineDefinition() { const FTroopDefinition* TroopDefinition = Content().Find<FTroopDefinition>(TEXT("troop.marine")); check(TroopDefinition); return *TroopDefinition; }

	float FactionHealth(const FInteriorWorld& Site, FName Faction)
	{
		float H = 0.f;
		for (const TUniquePtr<FInteriorUnit>& Person : Site.GetUnits()) { if (Person->FactionId == Faction) H += Person->Health; }
		return H;
	}
	int32 AliveOfFaction(const FInteriorWorld& Interior, FName Faction)
	{
		int32 N = 0;
		for (const TUniquePtr<FInteriorUnit>& Person : Interior.GetUnits()) { if (Person->bAlive && Person->FactionId == Faction) ++N; }
		return N;
	}
	bool ContainsUnit(const FInteriorWorld& Interior, FSimEntityId Id)
	{
		for (const TUniquePtr<FInteriorUnit>& Person : Interior.GetUnits()) { if (Person->Id == Id) return true; }
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTroopFireTest, "SUI.Interior.TroopsOpenFireOnEnemiesInSight", SUI_TEST_FLAGS)
bool FSuiTroopFireTest::RunTest(const FString& Parameters)
{
	FInteriorWorld W(Layout(), FSimEntityId(1));
	W.SpawnTroop(FSimEntityId(10), CrewDefinition(), Rep, FVector(0, 0, 0), EInteriorBehaviour::Guard);
	W.SpawnTroop(FSimEntityId(11), CrewDefinition(), Rep, FVector(2, 1, 0), EInteriorBehaviour::Guard);
	W.SpawnTroop(FSimEntityId(20), MarineDefinition(), Sep, FVector(9, 0, 0), EInteriorBehaviour::Patrol);
	W.SpawnTroop(FSimEntityId(21), MarineDefinition(), Sep, FVector(11, 1, 0), EInteriorBehaviour::Patrol);

	const float RepBefore = FactionHealth(W, Rep);
	const float SepBefore = FactionHealth(W, Sep);
	StepInterior(W, 2.f); // short enough that nobody is removed yet
	TestTrue(TEXT("the crew took fire"), FactionHealth(W, Rep) < RepBefore);
	TestTrue(TEXT("the marines took fire"), FactionHealth(W, Sep) < SepBefore);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiLosTest, "SUI.Interior.WallsBlockLineOfSight", SUI_TEST_FLAGS)
bool FSuiLosTest::RunTest(const FString& Parameters)
{
	FInteriorWorld W(Layout(), FSimEntityId(3));
	TestTrue(TEXT("clear along the main corridor"), W.LineOfSightClear(FVector(-30, 0, 0), FVector(30, 0, 0)));
	TestTrue(TEXT("clear across the bridge"), W.LineOfSightClear(FVector(96, -10, 0), FVector(108, 10, 0)));
	TestFalse(TEXT("the hull blocks a line out to space"), W.LineOfSightClear(FVector(102, 0, 0), FVector(102, 40, 0)));
	TestFalse(TEXT("a wall blocks corridor to a med-bay corner"), W.LineOfSightClear(FVector(0, 0, 0), FVector(-16, -8, 0)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFirefightDeterminismTest, "SUI.Interior.AFirefightIsDeterministic", SUI_TEST_FLAGS)
bool FSuiFirefightDeterminismTest::RunTest(const FString& Parameters)
{
	auto RunHash = []()
	{
		FInteriorWorld W(Layout(), FSimEntityId(5));
		for (int32 i = 0; i < 4; ++i) W.SpawnTroop(FSimEntityId(10 + i), CrewDefinition(), Rep, FVector(0, (i - 1.5) * 1.2, 0), EInteriorBehaviour::Guard);
		for (int32 i = 0; i < 4; ++i) W.SpawnTroop(FSimEntityId(20 + i), MarineDefinition(), Sep, FVector(12, (i - 1.5) * 1.2, 0), EInteriorBehaviour::Patrol);
		StepInterior(W, 10.f);
		return W.StateHash();
	};
	TestEqual(TEXT("two identical firefights hash-match"), RunHash(), RunHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTroopDeathTest, "SUI.Interior.TroopsDieAtZeroHealth", SUI_TEST_FLAGS)
bool FSuiTroopDeathTest::RunTest(const FString& Parameters)
{
	FInteriorWorld W(Layout(), FSimEntityId(6));
	W.SpawnTroop(FSimEntityId(10), CrewDefinition(), Rep, FVector(0, 0, 0), EInteriorBehaviour::Guard); // outnumbered
	for (int32 i = 0; i < 5; ++i) W.SpawnTroop(FSimEntityId(20 + i), MarineDefinition(), Sep, FVector(4 + i * 0.5, (i - 2) * 0.8, 0), EInteriorBehaviour::Patrol);

	bool bRemoved = false;
	for (int32 s = 0; s < 10 * 30 && !bRemoved; ++s) { W.Step(FSimClock::DeltaTime); if (!ContainsUnit(W, FSimEntityId(10))) bRemoved = true; }
	TestTrue(TEXT("the outgunned crew member is killed and removed"), bRemoved);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFirefightWinnerTest, "SUI.Interior.OneSideWinsAFirefight", SUI_TEST_FLAGS)
bool FSuiFirefightWinnerTest::RunTest(const FString& Parameters)
{
	FInteriorWorld W(Layout(), FSimEntityId(7));
	for (int32 i = 0; i < 2; ++i) W.SpawnTroop(FSimEntityId(10 + i), CrewDefinition(), Rep, FVector(0, (i - 0.5) * 1.2, 0), EInteriorBehaviour::Guard);
	for (int32 i = 0; i < 5; ++i) W.SpawnTroop(FSimEntityId(20 + i), MarineDefinition(), Sep, FVector(14, (i - 2.0) * 1.0, 0), EInteriorBehaviour::Patrol);

	StepInterior(W, 25.f);
	TestEqual(TEXT("the outnumbered crew are wiped out"), AliveOfFaction(W, Rep), 0);
	TestTrue(TEXT("the marines win with survivors"), AliveOfFaction(W, Sep) > 0);
	return true;
}

// --- Boarding ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBoardCreatesTest, "SUI.Boarding.CreatesEnemyInteriorWithDefenders", SUI_TEST_FLAGS)
bool FSuiBoardCreatesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	if (!TestNotNull(TEXT("enemy ship"), Enemy)) return false;
	TestNull(TEXT("no interior before boarding"), World.GetInterior(Enemy->Id));

	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
	if (!TestNotNull(TEXT("boarding creates the enemy interior"), Interior)) return false;
	TestTrue(TEXT("the ship's own crew defend it"), AliveOfFaction(*Interior, Sep) >= 12);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBoardPartyTest, "SUI.Boarding.PartyAppearsAsTheAttacker", SUI_TEST_FLAGS)
bool FSuiBoardPartyTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
	if (!TestNotNull(TEXT("interior"), Interior)) return false;

	TestEqual(TEXT("six boarders deployed"), AliveOfFaction(*Interior, Rep), 6);
	const FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	if (TestNotNull(TEXT("a boarder is controlled"), Avatar)) TestEqual(TEXT("the controlled unit is a boarder (your faction)"), Avatar->FactionId, Rep);
	int32 Controlled = 0;
	for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits()) { if (Person->bPlayerControlled) ++Controlled; }
	TestEqual(TEXT("exactly one is controlled"), Controlled, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBoardFightTest, "SUI.Boarding.BoardersAndDefendersFight", SUI_TEST_FLAGS)
bool FSuiBoardFightTest::RunTest(const FString& Parameters)
{
	auto SetUp = [](FSimWorld& World) -> FInteriorWorld*
	{
		FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
		FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
		if (Interior) { if (FInteriorUnit* Avatar = Interior->GetPlayerAvatar()) Interior->SetUnitPlayerControlled(Avatar->Id, false); } // all AI, deterministic
		return Interior;
	};

	FSimWorld World(Content());
	FInteriorWorld* Interior = SetUp(World);
	if (!TestNotNull(TEXT("interior"), Interior)) return false;
	const float BoardersBefore = FactionHealth(*Interior, Rep);
	const float DefendersBefore = FactionHealth(*Interior, Sep);
	Step(World, 5.f);
	TestTrue(TEXT("the boarders took fire"), FactionHealth(*Interior, Rep) < BoardersBefore);
	TestTrue(TEXT("the defenders took fire"), FactionHealth(*Interior, Sep) < DefendersBefore);

	auto RunHash = [&SetUp]() { FSimWorld W(Content()); FInteriorWorld* Site = SetUp(W); Step(W, 8.f); return Site ? Site->StateHash() : 0u; };
	TestEqual(TEXT("the boarding firefight is deterministic"), RunHash(), RunHash());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNotBoardableTest, "SUI.Boarding.OnlyBoardableShipsCanBeBoarded", SUI_TEST_FLAGS)
bool FSuiNotBoardableTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Lancer = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Sep, U(0, 0, 0), FQuat::Identity);
	TestNull(TEXT("a ship with no interior can't be boarded"), World.BoardShip(Lancer->Id, Rep, 6));
	return true;
}

// --- Sabotage ---

namespace
{
	// Put the player-controlled unit at a room's centre, on the floor.
	void StandIn(const FInteriorLayoutDefinition& Deck, FInteriorUnit& Other, const TCHAR* RoomId)
	{
		if (const FInteriorRoom* Room = Deck.FindRoom(RoomId)) Other.Position = FVector(Room->Center.X, Room->Center.Y, Room->FloorZ());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSabotageRoomTest, "SUI.Interior.SabotageCompletesOnlyInASystemRoom", SUI_TEST_FLAGS)
bool FSuiSabotageRoomTest::RunTest(const FString& Parameters)
{
	// In a shield room: holding sabotage completes, after ~3 s, and queues the room's hardpoint slot.
	{
		FInteriorWorld W(Layout(), FSimEntityId(1));
		FInteriorUnit* Avatar = W.SpawnAvatar(FSimEntityId(100), true);
		StandIn(Layout(), *Avatar, TEXT("shield_room_port"));
		W.SetPlayerIntent(0.f, 0.f, false, Avatar->FacingYawDegrees, false, /*bSabotage*/ true);
		StepInterior(W, 4.f);
		TestTrue(TEXT("sabotage of the shield room queues shield_gen_01"), W.DrainDestroyedSystems().Contains(FName(TEXT("shield_gen_01"))));
	}
	// In the corridor, not a system room: nothing is queued.
	{
		FInteriorWorld W(Layout(), FSimEntityId(2));
		FInteriorUnit* Avatar = W.SpawnAvatar(FSimEntityId(100), true); // spawns in the corridor
		W.SetPlayerIntent(0.f, 0.f, false, Avatar->FacingYawDegrees, false, true);
		StepInterior(W, 4.f);
		TestEqual(TEXT("sabotage does nothing outside a system room"), W.DrainDestroyedSystems().Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSabotageHardpointTest, "SUI.Boarding.SabotagingAShieldRoomDropsItsHardpoint", SUI_TEST_FLAGS)
bool FSuiSabotageHardpointTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	World.EnterInterior(Dread->Id);
	FInteriorWorld* Interior = World.GetInterior(Dread->Id);
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	if (!TestNotNull(TEXT("a controlled unit"), Avatar)) return false;

	StandIn(*Dread->Definition->Interior, *Avatar, TEXT("shield_room_port"));
	Interior->SetPlayerIntent(0.f, 0.f, false, Avatar->FacingYawDegrees, false, true);
	Step(World, 4.f);

	const FSimHardpoint* Hardpoint = Dread->FindHardpoint(FName(TEXT("shield_gen_01")));
	TestTrue(TEXT("the shield-gen hardpoint is destroyed from inside"), Hardpoint != nullptr && Hardpoint->bIsDestroyed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSabotageShieldsTest, "SUI.Boarding.SabotagingBothShieldRoomsDropsTheShields", SUI_TEST_FLAGS)
bool FSuiSabotageShieldsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	Dread->CurrentShields = 1000.f; // shields up
	World.EnterInterior(Dread->Id);
	FInteriorWorld* Interior = World.GetInterior(Dread->Id);
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();

	StandIn(*Dread->Definition->Interior, *Avatar, TEXT("shield_room_port"));
	Interior->DebugCompleteSabotage();
	StandIn(*Dread->Definition->Interior, *Avatar, TEXT("shield_room_stbd"));
	Interior->DebugCompleteSabotage();
	Step(World, 0.5f);

	const FSimHardpoint* H1 = Dread->FindHardpoint(FName(TEXT("shield_gen_01")));
	const FSimHardpoint* H2 = Dread->FindHardpoint(FName(TEXT("shield_gen_02")));
	TestTrue(TEXT("both shield generators are destroyed"), H1 && H1->bIsDestroyed && H2 && H2->bIsDestroyed);
	TestTrue(TEXT("the ship's shields are down"), Dread->CurrentShields <= 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSabotageEngineTest, "SUI.Boarding.SabotagingTheEngineRoomDisablesTheEngine", SUI_TEST_FLAGS)
bool FSuiSabotageEngineTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	World.EnterInterior(Dread->Id);
	FInteriorWorld* Interior = World.GetInterior(Dread->Id);
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();

	StandIn(*Dread->Definition->Interior, *Avatar, TEXT("engine_room"));
	Interior->DebugCompleteSabotage();
	Step(World, 0.5f);

	const FSimHardpoint* Hardpoint = Dread->FindHardpoint(FName(TEXT("engine_main")));
	TestTrue(TEXT("the engine hardpoint is destroyed from inside"), Hardpoint != nullptr && Hardpoint->bIsDestroyed);
	return true;
}

// --- Capture ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBridgeHoldTest, "SUI.Interior.HoldingTheBridgeSignalsACapture", SUI_TEST_FLAGS)
bool FSuiBridgeHoldTest::RunTest(const FString& Parameters)
{
	// Holding the bridge takes the ship after CaptureSeconds and never touches a hardpoint. Capture is relative to the
	// owner, so set an owner and a different holder.
	{
		FInteriorWorld W(Layout(), FSimEntityId(1));
		W.SetOwnerFaction(Sep);
		FInteriorUnit* Avatar = W.SpawnAvatar(FSimEntityId(100), true);
		Avatar->FactionId = Rep; // an attacker, not the owner
		StandIn(Layout(), *Avatar, TEXT("bridge"));
		StepInterior(W, 1.f);
		TestTrue(TEXT("not captured after one second"), W.TakePendingCapture().IsNone());
		StepInterior(W, 3.f);
		const FName By = W.TakePendingCapture();
		TestEqual(TEXT("the holder's faction is named"), By, Avatar->FactionId);
		TestTrue(TEXT("the signal is consumed once"), W.TakePendingCapture().IsNone());
		TestEqual(TEXT("the bridge is not a hardpoint to destroy"), W.DrainDestroyedSystems().Num(), 0);
	}
	// A hold in an ordinary system room is sabotage, not capture.
	{
		FInteriorWorld W(Layout(), FSimEntityId(2));
		FInteriorUnit* Avatar = W.SpawnAvatar(FSimEntityId(100), true);
		StandIn(Layout(), *Avatar, TEXT("engine_room"));
		W.SetPlayerIntent(0.f, 0.f, false, Avatar->FacingYawDegrees, false, true);
		StepInterior(W, 4.f);
		TestTrue(TEXT("no capture from the engine room"), W.TakePendingCapture().IsNone());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCaptureFlipsTest, "SUI.Boarding.CapturingTheBridgeFlipsTheShip", SUI_TEST_FLAGS)
bool FSuiCaptureFlipsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
	if (!TestNotNull(TEXT("boarded"), Interior)) return false;
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	if (!TestNotNull(TEXT("a boarder is controlled"), Avatar)) return false;

	TArray<FOwnershipChangedEvent> Events;
	// Only the ship's own change of side. Craft parked in its hangar change side with it.
	World.Events.OnOwnershipChanged.AddLambda([&Events, Enemy](const FOwnershipChangedEvent& E) { if (E.EntityId == Enemy->Id) Events.Add(E); });

	TestEqual(TEXT("enemy before"), Enemy->FactionId, Sep);
	// Presence-based capture needs the bridge clear of defenders. This test is about the hold, not the firefight, so
	// treat the defenders as already cleared and let the lone boarder hold the bridge.
	for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits()) { if (Person->FactionId == Sep) Person->bAlive = false; }
	StandIn(*Enemy->Definition->Interior, *Avatar, TEXT("bridge"));
	Step(World, 4.f); // the real hold
	TestEqual(TEXT("the ship now flies for the boarders"), Enemy->FactionId, Rep);
	if (TestEqual(TEXT("ownership event raised once"), Events.Num(), 1))
	{
		TestEqual(TEXT("event entity"), Events[0].EntityId, Enemy->Id);
		TestEqual(TEXT("event old faction"), Events[0].PreviousFactionId, Sep);
		TestEqual(TEXT("event new faction"), Events[0].NewFactionId, Rep);
	}
	TestTrue(TEXT("the interior records the capture"), Interior->WasCaptured());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCaptureOwnBridgeTest, "SUI.Boarding.YouCannotCaptureYourOwnBridge", SUI_TEST_FLAGS)
bool FSuiCaptureOwnBridgeTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Dread = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	World.EnterInterior(Dread->Id);
	FInteriorWorld* Interior = World.GetInterior(Dread->Id);
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	if (!TestNotNull(TEXT("a controlled unit"), Avatar)) return false;

	int32 Flips = 0;
	World.Events.OnOwnershipChanged.AddLambda([&Flips](const FOwnershipChangedEvent&) { ++Flips; });
	StandIn(*Dread->Definition->Interior, *Avatar, TEXT("bridge"));
	Interior->SetPlayerIntent(0.f, 0.f, false, Avatar->FacingYawDegrees, false, true);
	Step(World, 8.f);
	TestEqual(TEXT("still your ship"), Dread->FactionId, Rep);
	TestEqual(TEXT("no ownership change"), Flips, 0);
	TestFalse(TEXT("not marked captured"), Interior->WasCaptured());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCapturedCrewTest, "SUI.Boarding.CapturedCrewKeepFighting", SUI_TEST_FLAGS)
bool FSuiCapturedCrewTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
	if (!TestNotNull(TEXT("boarded"), Interior)) return false;
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	StandIn(*Enemy->Definition->Interior, *Avatar, TEXT("bridge"));
	Interior->DebugCaptureBridge();
	Step(World, 0.2f);
	TestEqual(TEXT("captured"), Enemy->FactionId, Rep);
	TestEqual(TEXT("the interior is kept"), World.GetInterior(Enemy->Id), Interior);

	const int32 DefendersAtFlip = AliveOfFaction(*Interior, Sep);
	TestTrue(TEXT("the old crew are still aboard"), DefendersAtFlip > 0);
	const float DefenderHealth = FactionHealth(*Interior, Sep);
	const float BoarderHealth = FactionHealth(*Interior, Rep);
	Step(World, 5.f);
	TestTrue(TEXT("the fight carries on"), FactionHealth(*Interior, Sep) < DefenderHealth || FactionHealth(*Interior, Rep) < BoarderHealth);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCaptureFlagshipTest, "SUI.Boarding.CapturingTheEnemyFlagshipEndsTheMatch", SUI_TEST_FLAGS)
bool FSuiCaptureFlagshipTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet01"));
	if (!TestNotNull(TEXT("map"), Map)) return false;
	World.Match.Begin(*Map);
	FSimUnit* Flagship = World.Match.FlagshipOf(Sep);
	if (!TestNotNull(TEXT("enemy flagship"), Flagship)) return false;

	World.CaptureShip(*Flagship, Rep);
	TestNull(TEXT("it no longer counts as the Separatists' flagship"), World.Match.FlagshipOf(Sep));
	TestTrue(TEXT("and the flagship is still afloat"), Flagship->IsAlive());
	World.Step();
	World.Step();
	TestTrue(TEXT("the match ended"), World.Match.GetState() == EMatchState::Ended);
	TestEqual(TEXT("Republic wins"), World.Match.GetWinner(), Rep);
	TestEqual(TEXT("Separatists lose"), World.Match.GetLoser(), Sep);
	TestTrue(TEXT("flagship lost"), World.Match.GetReason().Contains(TEXT("flagship lost")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCaptureDeterminismTest, "SUI.Boarding.CaptureIsDeterministic", SUI_TEST_FLAGS)
bool FSuiCaptureDeterminismTest::RunTest(const FString& Parameters)
{
	auto Run = []()
	{
		FSimWorld World(Content());
		FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
		FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
		StandIn(*Enemy->Definition->Interior, *Interior->GetPlayerAvatar(), TEXT("bridge"));
		Interior->DebugCaptureBridge();
		Step(World, 8.f);
		return Interior->StateHash();
	};
	TestEqual(TEXT("a capture and the fight after it replay identically"), Run(), Run());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiContestedBridgeTest, "SUI.Boarding.ContestedBridgeDoesNotCapture", SUI_TEST_FLAGS)
bool FSuiContestedBridgeTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
	if (!TestNotNull(TEXT("boarded"), Interior)) return false;
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	if (!TestNotNull(TEXT("a boarder is controlled"), Avatar)) return false;

	// Leave exactly one living defender and keep it on the bridge. Nobody dies in this window, since it's about the contest,
	// not the firefight, so an owner trooper is always present to deny the capture.
	FInteriorUnit* Defender = nullptr;
	for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits()) { if (Person->bAlive && Person->FactionId == Sep) { Defender = Person.Get(); break; } }
	if (!TestNotNull(TEXT("a defender"), Defender)) return false;
	for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits())
	{
		Person->Health = 1.0e6f; // nobody falls, so the contest holds for the whole window
		if (Person->FactionId == Sep && Person.Get() != Defender) Person->bAlive = false;
	}
	Defender->Behaviour = EInteriorBehaviour::Guard;
	StandIn(*Enemy->Definition->Interior, *Defender, TEXT("bridge"));
	Defender->HomePost = Defender->Position;
	StandIn(*Enemy->Definition->Interior, *Avatar, TEXT("bridge"));

	TArray<FOwnershipChangedEvent> Events;
	World.Events.OnOwnershipChanged.AddLambda([&Events](const FOwnershipChangedEvent& E) { Events.Add(E); });
	Step(World, 6.f);
	TestEqual(TEXT("still the enemy's — a defender contested the bridge"), Enemy->FactionId, Sep);
	TestEqual(TEXT("no ownership change"), Events.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNoReinforceContestedTest, "SUI.Boarding.NoReinforcementsWhileContested", SUI_TEST_FLAGS)
bool FSuiNoReinforceContestedTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
	if (!TestNotNull(TEXT("boarded"), Interior)) return false;

	// Thin the defenders below their complement and freeze the fight. Any change in their count over the next 12 s could
	// only be reinforcement, which must stop while the ship is contested.
	int32 Killed = 0;
	for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits()) { if (Person->bAlive && Person->FactionId == Sep && Killed < 3) { Person->bAlive = false; ++Killed; } }
	for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits()) Person->Health = 1.0e6f;
	const int32 Sep0 = AliveOfFaction(*Interior, Sep);
	TestTrue(TEXT("a boarding fight is on"), Interior->FactionsPresent() >= 2);
	Step(World, 12.f); // well past the 10 s garrison-reinforcement interval
	TestEqual(TEXT("no crew were reinforced while the ship was contested"), AliveOfFaction(*Interior, Sep), Sep0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiRecaptureTest, "SUI.Boarding.RecapturedByTheOriginalCrew", SUI_TEST_FLAGS)
bool FSuiRecaptureTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 1, /*bPossessFirstBoarder*/ true); // a lone boarder vs the full crew
	if (!TestNotNull(TEXT("boarded"), Interior)) return false;
	FInteriorUnit* Avatar = Interior->GetPlayerAvatar();
	if (!TestNotNull(TEXT("a boarder"), Avatar)) return false;

	// The player seizes the bridge and the ship flips to the Republic.
	StandIn(*Enemy->Definition->Interior, *Avatar, TEXT("bridge"));
	Interior->DebugCaptureBridge();
	World.Step();
	if (!TestEqual(TEXT("captured by the Republic"), Enemy->FactionId, Rep)) return false;

	// The lone boarder is killed, the old crew retake the bridge and the ship goes back to the Separatists.
	Avatar->bAlive = false;
	Step(World, 30.f);
	TestEqual(TEXT("the original crew retook the ship"), Enemy->FactionId, Sep);
	return true;
}

// --- Enemy boarders ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEnemyBoardingTest, "SUI.Boarding.EnemyBoardingCraftFliesInAndBreaches", SUI_TEST_FLAGS)
bool FSuiEnemyBoardingTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Mine = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity); // the player's ship
	// An enemy carrier on the starboard side, away from the port door, so the shuttle has to go around the hull.
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Sep, U(900, 0, 600), FQuat::Identity);
	if (!TestNotNull(TEXT("your ship"), Mine) || !TestNotNull(TEXT("enemy carrier"), Carrier)) return false;
	Mine->FireStance = EFireStance::HoldFire; // this test is about the run, not AA
	Carrier->FireStance = EFireStance::HoldFire; // its guns would knock the target's hangar out mid-run

	FSimUnit* Craft = World.LaunchBoardingCraft(*Carrier, *Mine);
	if (!TestNotNull(TEXT("a boarding craft launched from the carrier"), Craft)) return false;
	TestTrue(TEXT("a boarding run is in flight"), World.HasBoardingRunInFlight(Sep));
	const FSimEntityId CraftId = Craft->Id;

	bool bBreached = false;
	for (int32 i = 0; i < 60 * 30 && !bBreached; ++i) { World.Step(); if (World.GetInterior(Mine->Id) != nullptr) bBreached = true; }
	FInteriorWorld* Interior = World.GetInterior(Mine->Id);
	if (!TestNotNull(TEXT("your ship was breached by the inbound party (it rounded the hull and landed in the bay)"), Interior)) return false;
	TestTrue(TEXT("an enemy boarding party is aboard"), AliveOfFaction(*Interior, Sep) > 0);
	TestNull(TEXT("the AI party did NOT seize your camera"), Interior->GetPlayerAvatar());
	TestFalse(TEXT("the run is finished once the party disembarked"), World.HasBoardingRunInFlight(Sep));

	// The shuttle landed in the bay and stays parked there.
	FSimUnit* Landed = World.FindUnit(CraftId);
	if (!TestNotNull(TEXT("the shuttle is still there, parked, not vanished"), Landed)) return false;
	TestTrue(TEXT("the shuttle is docked in your bay"), Landed->IsDocked() && Landed->DockShipId == Mine->Id);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEnemyRetakeTest, "SUI.Boarding.EnemyRetakesACapturedShip", SUI_TEST_FLAGS)
bool FSuiEnemyRetakeTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Taken = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Sep, U(900, 0, 600), FQuat::Identity); // clear of the hull, starboard side
	if (!TestNotNull(TEXT("the ship"), Taken) || !TestNotNull(TEXT("enemy carrier"), Carrier)) return false;

	World.CaptureShip(*Taken, Rep); // now it's ours, and a boardable enemy to the Separatists
	TestEqual(TEXT("captured by you"), Taken->FactionId, Rep);
	Taken->FireStance = EFireStance::HoldFire;
	Carrier->FireStance = EFireStance::HoldFire; // its guns would knock the target's hangar out mid-run

	FSimUnit* Craft = World.LaunchBoardingCraft(*Carrier, *Taken);
	if (!TestNotNull(TEXT("a retake party launched"), Craft)) return false;

	bool bBreached = false;
	for (int32 i = 0; i < 60 * 30 && !bBreached; ++i)
	{
		World.Step();
		FInteriorWorld* Interior = World.GetInterior(Taken->Id);
		if (Interior != nullptr && AliveOfFaction(*Interior, Sep) > 0) bBreached = true;
	}
	TestTrue(TEXT("the original side flew a party back aboard to retake it"), bBreached);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEnemyBoardingDeterminismTest, "SUI.Boarding.EnemyBoardingIsDeterministic", SUI_TEST_FLAGS)
bool FSuiEnemyBoardingDeterminismTest::RunTest(const FString& Parameters)
{
	auto Run = []()
	{
		FSimWorld World(Content());
		FSimUnit* Mine = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
		Mine->FireStance = EFireStance::HoldFire;
		FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Sep, U(0, 0, 200), FQuat::Identity);
		Carrier->FireStance = EFireStance::HoldFire;
		World.LaunchBoardingCraft(*Carrier, *Mine);
		Step(World, 25.f);
		return World.StateHash();
	};
	TestEqual(TEXT("an enemy boarding run replays identically"), Run(), Run());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEnemyAdmiralBoardsTest, "SUI.Boarding.EnemyAdmiralLaunchesABoardingParty", SUI_TEST_FLAGS)
bool FSuiEnemyAdmiralBoardsTest::RunTest(const FString& Parameters)
{
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet01"));
	const FAiProfileDefinition* Profile = Content().Find<FAiProfileDefinition>(TEXT("ai.hard"));
	if (!TestNotNull(TEXT("a map"), Map) || !TestNotNull(TEXT("an AI profile"), Profile)) return false;

	FSimWorld World(Content());
	World.Match.Begin(*Map);
	World.AddAiCommander(Sep, *Profile); // the enemy admiral
	// Give the Separatists a carrier to launch from and the player a boardable ship to be boarded, no map ship has an interior.
	World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Sep, U(0, 0, 300), FQuat::Identity);
	FSimUnit* Mine = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	if (!TestNotNull(TEXT("your boardable ship"), Mine)) return false;
	Mine->FireStance = EFireStance::HoldFire;

	bool bLaunched = false;
	for (int32 i = 0; i < 30 * 30 && !bLaunched; ++i) { World.Step(); if (World.HasBoardingRunInFlight(Sep)) bLaunched = true; }
	TestTrue(TEXT("the enemy admiral decided to board your ship and launched a party"), bLaunched);
	return true;
}

// --- Troop transport ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTransportTest, "SUI.Boarding.ATransportDeploysABiggerParty", SUI_TEST_FLAGS)
bool FSuiTransportTest::RunTest(const FString& Parameters)
{
	const FShipDefinition* Transport = Content().Find<FShipDefinition>(TEXT("ship.transport.shuttle"));
	if (!TestNotNull(TEXT("the troop transport is authored"), Transport)) return false;
	TestTrue(TEXT("it carries a boarding party bigger than a fighter"), Transport->BoardingPartySize >= 6);

	FSimWorld World(Content());
	FSimUnit* Craft = World.SpawnUnit(*Transport, Rep, U(0, 0, 0), FQuat::Identity);
	if (TestNotNull(TEXT("the transport spawns"), Craft)) TestTrue(TEXT("and can be flown"), Craft->CanBePossessed());

	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(2000, 0, 0), FQuat::Identity);
	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, Transport->BoardingPartySize, /*bPossessFirstBoarder*/ true);
	if (TestNotNull(TEXT("boarding the enemy"), Interior))
	{
		TestEqual(TEXT("the whole transport party deploys inside"), AliveOfFaction(*Interior, Rep), Transport->BoardingPartySize);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBoardingFightPersistsTest, "SUI.Boarding.LeavingAFightKeepsItRunningSoYouCanRejoin", SUI_TEST_FLAGS)
bool FSuiBoardingFightPersistsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	FInteriorWorld* Interior = World.BoardShip(Enemy->Id, Rep, 6, /*bPossessFirstBoarder*/ true);
	if (!TestNotNull(TEXT("boarding creates the enemy interior"), Interior)) return false;
	TestTrue(TEXT("both sides are aboard"), Interior->FactionsPresent() >= 2);

	World.ExitInterior(Enemy->Id); // the player hands the boarder back and leaves the fight
	TestNotNull(TEXT("the fight keeps running while both sides remain, so you can drop back in"), World.GetInterior(Enemy->Id));
	return true;
}

// --- Docking ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDockRideTest, "SUI.Boarding.ADockedCraftRidesItsCarrier", SUI_TEST_FLAGS)
bool FSuiDockRideTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, Carrier->TransformPoint(BayFloorSeat(*Carrier->Definition, Ship(TEXT("ship.transport.shuttle")))), FQuat::Identity);
	Craft->DockTo(*Carrier, FSimUnit::EDock::Docked);
	const FVector SeatLocal = Craft->DockSeatLocal;

	// Move and turn the carrier, then step: the craft should ride to the same seat in the carrier's new frame.
	Carrier->Position = U(500, 200, -300);
	Carrier->Rotation = FQuat(FVector::UpVector, FMath::DegreesToRadians(35.0));
	Step(World, 0.2f);

	const FVector Expect = Carrier->Position + Carrier->Rotation.RotateVector(SeatLocal);
	TestTrue(TEXT("the docked craft rides to its seat on the moved carrier"), FVector::Dist(Craft->Position, Expect) < 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDockNoEjectTest, "SUI.Boarding.ADockedCraftIsNotEjectedFromTheHull", SUI_TEST_FLAGS)
bool FSuiDockNoEjectTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, Carrier->TransformPoint(BayFloorSeat(*Carrier->Definition, Ship(TEXT("ship.transport.shuttle")))), FQuat::Identity);
	Craft->DockTo(*Carrier, FSimUnit::EDock::Docked);
	const FVector Before = Craft->Position;
	Step(World, 1.f); // without the dock exemption contacts would push it out of the hull

	TestTrue(TEXT("the parked craft stays put inside the bay"), FVector::Dist(Craft->Position, Before) < 1.0);
	const FVector Local = Carrier->InverseTransformPoint(Craft->Position);
	const FVector Half = Carrier->Definition->HitVolumeSize() * 0.5;
	TestTrue(TEXT("it is still inside the hull box (not pushed out)"), FMath::Abs(Local.X) < Half.X && FMath::Abs(Local.Y) < Half.Y && FMath::Abs(Local.Z) < Half.Z);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiLaunchClearsTest, "SUI.Boarding.ALaunchingCraftResumesFreeFlightOnceClear", SUI_TEST_FLAGS)
bool FSuiLaunchClearsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, Carrier->TransformPoint(BayFloorSeat(*Carrier->Definition, Ship(TEXT("ship.transport.shuttle")))), FQuat::Identity);
	Craft->DockTo(*Carrier, FSimUnit::EDock::Launching);
	TestTrue(TEXT("still launching while inside the hull"), Craft->IsDockingOrDocked());

	Craft->Position = U(0, 3000, 0); // the player has flown well clear of the carrier
	Step(World, 0.1f);
	TestTrue(TEXT("free flight resumes once clear of the carrier"), Craft->DockPhase == FSimUnit::EDock::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTakeOffStaysSolidTest, "SUI.Boarding.ACraftThatTookOffFromADeckCannotFlyThroughIt", SUI_TEST_FLAGS)
bool FSuiTakeOffStaysSolidTest::RunTest(const FString& Parameters)
{
	// Land on a Dreadnought, take off and pitch down: the hull is solid again as soon as the craft isn't inside it, so it
	// can't fly through the ship it just left.
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	const FShipDefinition& ShuttleDefinition = Ship(TEXT("ship.transport.shuttle"));
	// Nose-down over the solid top of the hull - read from its real, model-fitted shape, one metre clear of it.
	const double HalfLength = ShuttleDefinition.LengthMeters * 0.5;
	const double DeckTop = HullTopAt(*Carrier->Definition, -200.0, 0.0);
	const FVector DeckLocal(-200, 0, DeckTop + HalfLength + 1.0);
	const FQuat NoseDown = FRotationMatrix::MakeFromXZ(FVector(0, 0, -1), FVector(1, 0, 0)).ToQuat();
	FSimUnit* Craft = World.SpawnUnit(ShuttleDefinition, Rep, Carrier->TransformPoint(DeckLocal), NoseDown);
	Craft->SetFireStance(EFireStance::HoldFire);
	Craft->SetPlayerControlled(true);
	Craft->DockTo(*Carrier, FSimUnit::EDock::Launching); // it has just taken off from this ship

	Step(World, 0.1f);
	TestTrue(TEXT("clear of solid hull, so the ship is solid to it again at once"), Craft->DockPhase == FSimUnit::EDock::None);

	// Now dive at the deck. It must be stopped at the hull, not pass through.
	double LowestZ = TNumericLimits<double>::Max();
	Craft->Motor.SetVelocity(Craft->Forward() * 60.0);
	for (int32 i = 0; i < 90; ++i)
	{
		World.Step();
		LowestZ = FMath::Min(LowestZ, Carrier->InverseTransformPoint(Craft->Position).Z);
	}
	TestTrue(FString::Printf(TEXT("the craft never got inside the hull (lowest centre %.1f m above the ship's centre; the deck is at %.1f)"), LowestZ, DeckTop), LowestZ > DeckTop);
	TestEqual(TEXT("nothing is left overlapping"), World.Collision.CountOverlaps(World.GetUnits()), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiLandingSettlesTest, "SUI.Boarding.ALandingCraftSettlesAndDocks", SUI_TEST_FLAGS)
bool FSuiLandingSettlesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Target = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	Target->FireStance = EFireStance::HoldFire; // don't shoot the craft we are landing on it
	FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, Target->TransformPoint(BayFloorSeat(*Target->Definition, Ship(TEXT("ship.transport.shuttle")), 0.0, 5.0)), FQuat::Identity);
	Craft->DockTo(*Target, FSimUnit::EDock::Landing);
	Step(World, 2.5f);

	TestTrue(TEXT("the craft finishes landing and is docked"), Craft->IsDocked());
	const FVector Seat = Target->Position + Target->Rotation.RotateVector(Craft->DockSeatLocal);
	TestTrue(TEXT("it rests on its seat"), FVector::Dist(Craft->Position, Seat) < 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTransportSeatsTest, "SUI.Boarding.ATransportCarriesItsPartyAndEmptiesOnLanding", SUI_TEST_FLAGS)
bool FSuiTransportSeatsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, U(0, 0, 0), FQuat::Identity);
	Carrier->FireStance = EFireStance::HoldFire; // don't shoot the craft that's landing on it
	FSimUnit* Transport = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, Carrier->TransformPoint(BayFloorSeat(*Carrier->Definition, Ship(TEXT("ship.transport.shuttle")), 0.0, 5.0)), FQuat::Identity);
	FSimUnit* Fighter = World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Rep, U(0, 5000, 0), FQuat::Identity);

	TestTrue(TEXT("a transport has passenger seats"), Transport->PassengerCapacity() > 0);
	TestEqual(TEXT("a fighter carries no passengers (just its pilot)"), Fighter->PassengerCapacity(), 0);

	Transport->LoadBoardingParty(); // flies out of the bay loaded
	TestEqual(TEXT("launching fills the seats with the full party"), Transport->PassengersAboard, Transport->PassengerCapacity());

	Transport->DockTo(*Carrier, FSimUnit::EDock::Landing);
	Step(World, 2.5f);
	TestTrue(TEXT("the transport settles"), Transport->IsDocked());
	TestEqual(TEXT("its seats empty on landing, so the party can disembark and others re-board"), Transport->PassengersAboard, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDockedDieWithCarrierTest, "SUI.Boarding.ParkedCraftAreDestroyedWithTheirCarrier", SUI_TEST_FLAGS)
bool FSuiDockedDieWithCarrierTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, U(0, 0, 0), FQuat::Identity);
	FSimUnit* Parked = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, Carrier->TransformPoint(BayFloorSeat(*Carrier->Definition, Ship(TEXT("ship.transport.shuttle")))), FQuat::Identity);
	Parked->DockTo(*Carrier, FSimUnit::EDock::Docked);
	if (!TestTrue(TEXT("the craft starts alive and docked in the bay"), Parked->IsAlive() && Parked->IsDocked())) return false;

	Carrier->Kill(FSimEntityId::Invalid());
	TestFalse(TEXT("destroying the carrier destroys the craft parked in its hangar"), Parked->IsAlive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundNoRamTest, "SUI.Boarding.ACraftLandedOnThePlanetIsNotRammed", SUI_TEST_FLAGS)
bool FSuiGroundNoRamTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	// A planet that defines up, with the shell bounds a real round map uses.
	FCelestialBody Planet;
	Planet.Id = TEXT("p");
	Planet.Position = FVector::ZeroVector;
	Planet.Radius = 3000.f;
	Planet.bDefinesLocalFrame = true;
	Planet.bRouteAround = true;
	World.BattleSpace.ConfigureShell(Planet.Position, Planet.Radius, 10.0, 1200.0);
	TArray<FCelestialBody> Bodies; Bodies.Add(Planet);
	World.SpaceFrame.Configure(Bodies);

	const FVector Up = FVector::ZAxisVector;
	const FVector Surface = Planet.Position + Up * Planet.Radius;
	FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, Surface + Up * 6.0, FQuat::Identity);
	Craft->DockShipId = FSimEntityId();   // ground dock, no carrier, to IsGroundDock
	Craft->DockSeatLocal = Craft->Position;
	Craft->DockSeatRotation = Craft->Rotation;
	Craft->DockPhase = FSimUnit::EDock::Docked;
	const float HullBefore = Craft->CurrentHull;

	Step(World, 3.0f); // without the dock exemption, ResolvePlanetContact would ram it on the surface every tick
	TestTrue(TEXT("a craft parked on the planet surface takes no ram damage"), Craft->CurrentHull >= HullBefore - 0.01f);
	TestTrue(TEXT("and it stays landed on the ground"), Craft->IsDocked() && Craft->IsGroundDock());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundLandingTest, "SUI.Boarding.ACraftLandsSmoothlyOnTheGround", SUI_TEST_FLAGS)
bool FSuiGroundLandingTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, U(0, 0, 200), FQuat::Identity);
	// A ground/planet seat is a WORLD transform, invalid carrier id. Here, a point 180 m away.
	const FVector Seat = U(0, 0, 20);
	Craft->DockStartPosition = Craft->Position;
	Craft->DockStartRotation = Craft->Rotation;
	Craft->DockSeatLocal = Seat;
	Craft->DockSeatRotation = FQuat::Identity;
	Craft->DockShipId = FSimEntityId(); // ground
	Craft->DockLandProgress = 0.f;
	Craft->DockPhase = FSimUnit::EDock::Landing;

	Step(World, 0.3f); // partway: a smooth descent that has begun but not finished, not an instant snap
	TestTrue(TEXT("still descending partway through"), Craft->DockPhase == FSimUnit::EDock::Landing);
	TestTrue(TEXT("it has eased toward the seat but not arrived"),
		FVector::Dist(Craft->Position, Seat) < FVector::Dist(Craft->DockStartPosition, Seat) && FVector::Dist(Craft->Position, Seat) > 1.0);

	Step(World, 2.0f);
	TestTrue(TEXT("it finishes and is docked on the ground"), Craft->IsDocked() && Craft->IsGroundDock());
	TestTrue(TEXT("it rests on the ground seat"), FVector::Dist(Craft->Position, Seat) < 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundLaunchTest, "SUI.Boarding.TakingOffFromTheGroundFreesTheCraft", SUI_TEST_FLAGS)
bool FSuiGroundLaunchTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Rep, U(0, 0, 20), FQuat::Identity);
	Craft->DockSeatLocal = Craft->Position;
	Craft->DockShipId = FSimEntityId(); // on the ground
	Craft->DockPhase = FSimUnit::EDock::Launching;
	Step(World, 0.1f);
	TestTrue(TEXT("a ground take-off frees the craft to fly immediately"), Craft->DockPhase == FSimUnit::EDock::None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorHangarIsTheBayTest, "SUI.Interior.TheWalkableHangarIsTheShipsRealBay", SUI_TEST_FLAGS)
bool FSuiInteriorHangarIsTheBayTest::RunTest(const FString& Parameters)
{
	// The walkable hangar is the ship's real bay, so craft parked there stand where the troopers walk.
	const TArray<FString> ShipIds = BoardableShipIds();
	TestTrue(TEXT("every ship with a hangar can be boarded"), ShipIds.Num() >= 11);
	for (const FString& ShipId : ShipIds)
	{
		const TCHAR* Id = *ShipId;
		const FShipDefinition& Definition = Ship(Id);
		if (!TestTrue(FString::Printf(TEXT("%s has an interior and a bay"), Id), Definition.Interior != nullptr && Definition.HangarBay.IsSet())) continue;
		const FInteriorRoom* Hangar = Definition.Interior->FindRoom(TEXT("hangar_bay"));
		if (!TestNotNull(TEXT("a hangar room"), Hangar)) continue;
		TestTrue(FString::Printf(TEXT("%s: the walkable hangar is the real bay box"), Id),
			Hangar->Center.Equals(FVector(Definition.HangarBay.Center), 0.01) && Hangar->Extent.Equals(FVector(Definition.HangarBay.HalfExtent), 0.01));
		bool bOneDeck = true;
		for (const FInteriorRoom& Room : Definition.Interior->Rooms) bOneDeck &= FMath::IsNearlyEqual(Room.FloorZ(), Hangar->FloorZ(), 0.01);
		TestTrue(FString::Printf(TEXT("%s: every room is level with the bay's floor"), Id), bOneDeck);

		// A craft parked in the bay stands inside the room the troopers walk in.
		FSimWorld World(Content());
		FSimUnit* Carrier = World.SpawnUnit(Definition, Rep, FVector::ZeroVector, FQuat::Identity);
		FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.fighter.xwing")), Rep, FVector(0.0, 0.0, 2000.0), FQuat::Identity);
		FVector Seat;
		FQuat SeatRotation;
		if (TestTrue(FString::Printf(TEXT("%s: there is a berth in the bay"), Id), World.FindBerth(*Craft, *Carrier, Seat, SeatRotation)))
		{
			const FVector Local = Carrier->InverseTransformPoint(Seat);
			TestTrue(FString::Printf(TEXT("%s: a craft parked there stands in the walkable hangar"), Id), Hangar->ContainsXY(Local, 0.0) && Local.Z >= Hangar->FloorZ() - 0.5 && Local.Z <= Hangar->Center.Z + Hangar->Extent.Z);
		}
		// Every room can be walked to from the hangar, and nobody can stand on an open door in the floor.
		World.EnterInterior(Carrier->Id);
		FInteriorWorld* Interior = World.GetInterior(Carrier->Id);
		if (!TestNotNull(TEXT("aboard"), Interior)) continue;
		const int32 HangarIndex = Definition.Interior->Rooms.IndexOfByPredicate([](const FInteriorRoom& Room) { return Room.RoomId == FName(TEXT("hangar_bay")); });
		int32 Unreachable = 0;
		for (int32 RoomIndex = 0; RoomIndex < Definition.Interior->Rooms.Num(); ++RoomIndex)
		{
			TArray<FVector> Doors;
			if (!Interior->FindPath(HangarIndex, RoomIndex, Doors)) ++Unreachable;
		}
		TestEqual(FString::Printf(TEXT("%s: rooms that can't be reached from the hangar"), Id), Unreachable, 0);
		if (Definition.HangarBay.HasMouth() && Definition.HangarBay.OpenAxis() == 2 && Definition.HangarBay.OpenSign() < 0.0)
		{
			const FVector Door = Definition.HangarBay.MouthAxisCenter();
			TestFalse(FString::Printf(TEXT("%s: nobody can stand on the open belly door"), Id), Interior->IsWalkable(FVector(Door.X, Door.Y, Hangar->FloorZ())));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorDeckStretchesTest, "SUI.Interior.TheDeckStretchesAlongTheHull", SUI_TEST_FLAGS)
bool FSuiInteriorDeckStretchesTest::RunTest(const FString& Parameters)
{
	const FInteriorLayoutDefinition* Template = Content().Find<FInteriorLayoutDefinition>(TemplateInterior);
	if (!TestNotNull(TEXT("the template deck"), Template)) return false;
	auto BridgeToEngine = [](const FInteriorLayoutDefinition& Layout)
	{
		const FInteriorRoom* Bridge = Layout.FindRoom(TEXT("bridge"));
		const FInteriorRoom* Engine = Layout.FindRoom(TEXT("engine_room"));
		return Bridge && Engine ? FMath::Abs(Bridge->Center.X - Engine->Center.X) : 0.0;
	};
	const double TemplateLength = BridgeToEngine(*Template);

	const TArray<FString> ShipIds = BoardableShipIds();
	TestTrue(TEXT("every ship with a hangar can be boarded"), ShipIds.Num() >= 11);
	for (const FString& ShipId : ShipIds)
	{
		const TCHAR* Id = *ShipId;
		const FShipDefinition& Definition = Ship(Id);
		if (!TestNotNull(TEXT("an interior"), Definition.Interior)) continue;
		const FInteriorLayoutDefinition& Deck = *Definition.Interior;
		const double DeckLength = BridgeToEngine(Deck);
		UE_LOG(LogTemp, Display, TEXT("%s: bridge to engine room %.0f m (template %.0f m), ship %.0f m long"), Id, DeckLength, TemplateLength, Definition.LengthMeters);
		TestTrue(FString::Printf(TEXT("%s: the deck runs along the ship (%.0f m in a %.0f m ship)"), Id, DeckLength, Definition.LengthMeters), DeckLength > 0.3 * Definition.LengthMeters);
		const double InsideShare = Definition.DeckInsideHullShare(Deck);
		UE_LOG(LogTemp, Display, TEXT("%s: %.0f%% of the deck is inside the hull"), Id, InsideShare * 100.0);
		TestTrue(FString::Printf(TEXT("%s: the deck is inside the hull (%.0f%%)"), Id, InsideShare * 100.0), InsideShare > 0.8);

		FSimWorld World(Content());
		FSimUnit* Carrier = World.SpawnUnit(Definition, Rep, FVector::ZeroVector, FQuat::Identity);
		World.EnterInterior(Carrier->Id);
		const FInteriorWorld* Interior = World.GetInterior(Carrier->Id);
		if (!TestNotNull(TEXT("aboard"), Interior)) continue;
		const int32 HangarIndex = Deck.Rooms.IndexOfByPredicate([](const FInteriorRoom& Room) { return Room.RoomId == FName(TEXT("hangar_bay")); });
		for (int32 RoomIndex = 0; RoomIndex < Deck.Rooms.Num(); ++RoomIndex)
		{
			if (Deck.Rooms[RoomIndex].SystemSlotId.IsNone()) continue;
			TArray<FVector> Doors;
			TestTrue(FString::Printf(TEXT("%s: %s can be reached from the hangar"), Id, *Deck.Rooms[RoomIndex].RoomId.ToString()),
				Interior->FindPath(HangarIndex, RoomIndex, Doors));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorParkedCraftAreSolidTest, "SUI.Interior.NobodyWalksThroughACraftParkedInTheHangar", SUI_TEST_FLAGS)
bool FSuiInteriorParkedCraftAreSolidTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, FVector::ZeroVector, FQuat::Identity);
	const FHangarBay& Bay = Carrier->Definition->HangarBay;
	const FShipDefinition& TransportDefinition = Ship(TEXT("ship.transport.shuttle"));
	const FVector Deck(Bay.Center.X, Bay.Center.Y, Bay.Center.Z - Bay.HalfExtent.Z + TransportDefinition.HeightMeters * 0.5);
	FSimUnit* Transport = World.SpawnUnit(TransportDefinition, Rep, Carrier->TransformPoint(Deck), Carrier->Rotation);
	Transport->DockTo(*Carrier, FSimUnit::EDock::Docked);

	World.EnterInterior(Carrier->Id);
	FInteriorWorld* Interior = World.GetInterior(Carrier->Id);
	if (!TestNotNull(TEXT("aboard"), Interior)) return false;
	Step(World, 0.5f);

	// Everyone, crew and player, walks or stands outside the parked transport's footprint.
	FInteriorUnit* Me = Interior->GetPlayerAvatar();
	if (!TestNotNull(TEXT("an avatar"), Me)) return false;
	Me->Position = Me->PreviousPosition = FVector(Deck.X - 25.0, Deck.Y, Interior->FloorAt(Deck.X - 25.0, Deck.Y));
	bool bInside = false;
	for (int32 Tick = 0; Tick < 150; ++Tick)
	{
		Interior->SetPlayerIntent(1.f, 0.f, true, 0.0, false, false); // straight at the transport
		World.Step();
		for (const TUniquePtr<FInteriorUnit>& Person : Interior->GetUnits())
		{
			if (Person->bAlive && Interior->InObstacle(Person->Position, 0.0)) bInside = true;
		}
	}
	TestFalse(TEXT("nobody walks into the parked transport"), bInside);
	TestTrue(TEXT("the player walked up to it"), FVector2D::Distance(FVector2D(Me->Position), FVector2D(Deck.X - 25.0, Deck.Y)) > 5.0);
	TestFalse(TEXT("and stands outside it"), Interior->InObstacle(Me->Position, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorGetOutBesideTheCraftTest, "SUI.Interior.GettingOutOfAParkedCraftPutsYouBesideIt", SUI_TEST_FLAGS)
bool FSuiInteriorGetOutBesideTheCraftTest::RunTest(const FString& Parameters)
{
	// Getting out of a craft parked in your own ship's hangar puts you on the deck next to it, on every boardable ship.
	for (const FString& ShipId : BoardableShipIds())
	{
		const TCHAR* Id = *ShipId;
		FSimWorld World(Content());
		FSimUnit* Carrier = World.SpawnUnit(Ship(Id), Rep, FVector::ZeroVector, FQuat::Identity);
		FSimUnit* Craft = World.SpawnUnit(Ship(TEXT("ship.fighter.xwing")), Rep, FVector(0.0, 0.0, 2000.0), FQuat::Identity);
		FVector Seat;
		FQuat SeatRotation;
		if (!World.FindBerth(*Craft, *Carrier, Seat, SeatRotation)) continue; // the bay test reports a missing berth
		Craft->Position = Seat;
		Craft->Rotation = SeatRotation;
		Craft->DockTo(*Carrier, FSimUnit::EDock::Docked);

		World.Commands.Enqueue(MakeShared<FInteriorEnterCommand>(World.Clock.CurrentTick + 1, Carrier->Id, Carrier->Id, Craft->Id));
		World.Step();
		FInteriorWorld* Interior = World.GetInterior(Carrier->Id);
		const FInteriorUnit* Me = Interior ? Interior->GetPlayerAvatar() : nullptr;
		if (!TestNotNull(FString::Printf(TEXT("%s: aboard"), Id), Me)) continue;

		FVector Min, Max;
		Craft->Definition->PartBounds(Min, Max);
		const FVector CraftLocal = Carrier->InverseTransformPoint(Craft->TransformPoint((Min + Max) * 0.5));
		const double Reach = FVector2D(Max.X - Min.X, Max.Y - Min.Y).Size() * 0.5 + 4.0;
		const double Distance = FVector2D::Distance(FVector2D(Me->Position), FVector2D(CraftLocal));
		TestTrue(FString::Printf(TEXT("%s: in the hangar"), Id), Interior->PlayerInRoom(TEXT("hangar_bay")));
		TestTrue(FString::Printf(TEXT("%s: right beside the craft (%.1f m from its middle, at most %.1f)"), Id, Distance, Reach), Distance <= Reach);
		TestFalse(FString::Printf(TEXT("%s: not inside the craft"), Id), Interior->InObstacle(Me->Position, 0.0));
		TestTrue(FString::Printf(TEXT("%s: on deck you can walk on, not over the open door"), Id), Interior->IsWalkable(Me->Position));
	}

	// A craft that isn't parked in this ship, still flying or parked in another ship, is ignored: you start at your post.
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit* Other = World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Rep, FVector(3000.0, 0.0, 0.0), FQuat::Identity);
	FSimUnit* Flying = World.SpawnUnit(Ship(TEXT("ship.fighter.xwing")), Rep, FVector(0.0, 0.0, 600.0), FQuat::Identity);
	FSimUnit* ParkedElsewhere = World.SpawnUnit(Ship(TEXT("ship.fighter.xwing")), Rep, FVector(3000.0, 0.0, 600.0), FQuat::Identity);
	FVector Seat;
	FQuat SeatRotation;
	if (TestTrue(TEXT("the other Venator has a berth"), World.FindBerth(*ParkedElsewhere, *Other, Seat, SeatRotation)))
	{
		ParkedElsewhere->Position = Seat;
		ParkedElsewhere->Rotation = SeatRotation;
		ParkedElsewhere->DockTo(*Other, FSimUnit::EDock::Docked);
	}
	FInteriorWorld* Plain = World.EnterInterior(Carrier->Id);
	if (!TestNotNull(TEXT("aboard the Venator"), Plain)) return false;
	const FVector Post = Plain->GetPlayerAvatar()->Position;
	World.ExitInterior(Carrier->Id);
	for (const FSimUnit* Craft : { Flying, ParkedElsewhere })
	{
		FInteriorWorld* Interior = World.EnterInterior(Carrier->Id, Craft->Id);
		if (!TestNotNull(TEXT("aboard"), Interior)) continue;
		TestTrue(TEXT("a craft not parked here doesn't move you"), Interior->GetPlayerAvatar()->Position.Equals(Post, 0.01));
		World.ExitInterior(Carrier->Id);
	}
	return true;
}

#endif
