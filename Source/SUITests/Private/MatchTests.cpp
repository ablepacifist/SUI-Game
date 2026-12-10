#include "SuiTestUtils.h"
#include "HAL/PlatformTime.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	const TCHAR* FlatMap = TEXT("map.orbit.planet01");
	const TCHAR* RoundMap = TEXT("map.orbit.planet02");

	const FBattleMapDefinition& Map(const TCHAR* Id)
	{
		const FBattleMapDefinition* BattleMap = Content().Find<FBattleMapDefinition>(Id);
		check(BattleMap);
		return *BattleMap;
	}

	const FAiProfileDefinition& Ai(const TCHAR* Id)
	{
		const FAiProfileDefinition* P = Content().Find<FAiProfileDefinition>(Id);
		check(P);
		return *P;
	}

	void KillAll(FSimWorld& World, FName Faction)
	{
		for (FSimUnit* Unit : TArray<FSimUnit*>(World.GetUnits()))
		{
			if (Unit->IsAlive() && Unit->FactionId == Faction) Unit->Kill(FSimEntityId(9999));
		}
	}

	void BothMaps(TArray<FString>& OutNames, TArray<FString>& OutCommands)
	{
		for (const TCHAR* Id : { FlatMap, RoundMap })
		{
			OutNames.Add(Id);
			OutCommands.Add(Id);
		}
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FSuiMatchBeginTest, "SUI.Match.BeginPlacesBothFleetsWithFlagships", SUI_TEST_FLAGS)
void FSuiMatchBeginTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const { BothMaps(OutNames, OutCommands); }
bool FSuiMatchBeginTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FBattleMapDefinition& BattleMap = Map(*Parameters);
	World.Match.Begin(BattleMap);
	TestTrue(TEXT("running"), World.Match.IsRunning());
	TestEqual(TEXT("two sides"), World.Match.GetFactions().Num(), 2);
	for (const FName& Faction : { Rep, Sep })
	{
		const FSimUnit* Flagship = World.Match.FlagshipOf(Faction);
		if (!TestNotNull(TEXT("flagship"), Flagship)) continue;
		TestTrue(TEXT("the flagship is a carrier"), Flagship->Definition->HangarCapacity > 0); // Rebel Venator / Imperial Acclamator
		TestEqual(TEXT("flagships are tougher"), Flagship->GetMaxHull(), Flagship->Definition->BaseHull * BattleMap.GetFlagshipHullMultiplier(), 0.01f);
		TestEqual(TEXT("full hull"), Flagship->CurrentHull, Flagship->GetMaxHull(), 0.01f);
		const int32 Used = World.Reinforcements.PopulationUsed(Faction);
		TestTrue(FString::Printf(TEXT("starting fleet drew population (%d / cap %d)"), Used, BattleMap.FindSide(Faction)->PopulationCap),
			Used > 0 && Used <= BattleMap.FindSide(Faction)->PopulationCap);
	}
	TestTrue(TEXT("a planet"), World.BattleSpace.bHasPlanet);
	if (Parameters != RoundMap) return true;

	// Round map: each fleet starts upright on its side of the planet, facing the enemy along the surface.
	TestTrue(TEXT("the planet defines up"), World.SpaceFrame.HasFrameBody());
	TestTrue(TEXT("shell bounds"), World.BattleSpace.bIsShell);
	const FVector RepZone = World.Reinforcements.JumpPointCenter(World.Reinforcements.HomeJumpPoint(Rep));
	const FVector SepZone = World.Reinforcements.JumpPointCenter(World.Reinforcements.HomeJumpPoint(Sep));
	TestTrue(TEXT("the planet lies between the fleets"), World.SpaceFrame.IsOccluded(RepZone, SepZone));
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->Squadron || Unit->IsStructure()) continue; // ground structures stand on the moon, SUI.Surface.* checks them
		const FVector Enemy = Unit->FactionId == Rep ? SepZone : RepZone;
		TestTrue(FString::Printf(TEXT("%s upright"), *Unit->Definition->Id.ToString()), FVector::DotProduct(Unit->Up(), World.SpaceFrame.LocalUp(Unit->Position)) > 0.95);
		TestTrue(FString::Printf(TEXT("%s faces the enemy"), *Unit->Definition->Id.ToString()), FVector::DotProduct(Unit->Forward(), World.SpaceFrame.TangentToward(Unit->Position, Enemy)) > 0.95);
		const double Altitude = World.SpaceFrame.Altitude(Unit->Position);
		TestTrue(TEXT("in the shell"), Altitude >= BattleMap.OrbitMinAltitude && Altitude <= BattleMap.OrbitMaxAltitude);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFlagshipLossTest, "SUI.Match.FlagshipDestroyedEndsTheMatch", SUI_TEST_FLAGS)
bool FSuiFlagshipLossTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	World.Match.Begin(Map(FlatMap));
	TOptional<FMatchEndedEvent> Ended;
	int32 EndCount = 0;
	World.Events.OnMatchEnded.AddLambda([&](const FMatchEndedEvent& E) { Ended = E; ++EndCount; });
	Step(World, 1.f);
	TestTrue(TEXT("nothing has happened yet"), World.Match.IsRunning());
	World.Match.FlagshipOf(Sep)->Kill(FSimEntityId(9999));
	World.Step();
	World.Step();
	TestTrue(TEXT("ended"), World.Match.GetState() == EMatchState::Ended);
	TestEqual(TEXT("Republic wins"), World.Match.GetWinner(), Rep);
	TestEqual(TEXT("Separatists lose"), World.Match.GetLoser(), Sep);
	TestTrue(TEXT("because of the flagship"), World.Match.GetReason().Contains(TEXT("flagship")));
	TestTrue(TEXT("event raised"), Ended.IsSet() && Ended->WinnerFactionId == Rep);
	Step(World, 1.f);
	TestEqual(TEXT("ends once only"), EndCount, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFleetLossTest, "SUI.Match.FleetDestroyedOnlyEndsWithNothingLeftToCallIn", SUI_TEST_FLAGS)
bool FSuiFleetLossTest::RunTest(const FString& Parameters)
{
	// Only the fleet rule: each side starts with one frigate and has one more in reserve.
	const FShipDefinition& Frigate = Ship(TEXT("ship.frigate.lancer"));
	FFleetRosterDefinition Rosters[2];
	FBattleMapDefinition Map;
	const FName Factions[2] = { Rep, Sep };
	const double Xs[2] = { -3000.0, 3000.0 };
	for (int32 i = 0; i < 2; ++i)
	{
		FFleetRosterEntry Entry;
		Entry.Ship = Frigate.Id;
		Entry.ShipDefinition = &Frigate;
		Entry.Count = 1;
		Rosters[i].Entries.Add(Entry);
		FBattleSide& Side = Map.Sides.AddDefaulted_GetRef();
		Side.FactionId = Factions[i];
		Side.RosterDefinition = &Rosters[i];
		FJumpPoint& Point = Map.JumpPoints.AddDefaulted_GetRef();
		Point.Id = FName(*FString::Printf(TEXT("jump.%d"), i));
		Point.Center = U(0, 0, Xs[i]);
		Point.Radius = 1000.f;
		Side.HomeJumpPoint = Point.Id;
		FStartingUnit Start;
		Start.DefinitionId = Frigate.Id;
		Start.Position = U(0, 0, Xs[i]);
		Side.StartingFleet.Add(Start);
	}
	Map.VictoryConditions = EVictoryConditions::FleetDestroyed;
	Map.ResolveBodies();

	FSimWorld World(Content());
	World.Match.Begin(Map);
	KillAll(World, Sep);
	Step(World, 1.f);
	TestTrue(TEXT("reinforcements left: still in the fight"), World.Match.IsRunning());
	TestTrue(TEXT("calls in the reserve"), World.Reinforcements.Reinforce(Sep, Frigate.Id, U(0, 0, 3000), FQuat::Identity) == EReinforceResult::Accepted);
	Step(World, 1.f);
	TestTrue(TEXT("the last frigate is arriving"), World.Match.IsRunning());
	KillAll(World, Sep);
	World.Step();
	World.Step();
	TestTrue(TEXT("ended"), World.Match.GetState() == EMatchState::Ended);
	TestEqual(TEXT("Republic wins"), World.Match.GetWinner(), Rep);
	TestTrue(TEXT("fleet destroyed"), World.Match.GetReason().Contains(TEXT("fleet destroyed")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlanetTakenTest, "SUI.Match.TakingTheGroundDoesNotEndTheBattle", SUI_TEST_FLAGS)
bool FSuiPlanetTakenTest::RunTest(const FString& Parameters)
{
	// There is no victory on the ground yet: the Republic takes every building of the Imperial outpost and the battle goes on.
	FSimWorld World(Content());
	World.Match.Begin(Map(RoundMap));
	TArray<FSimUnit*> Outpost;
	for (FSimUnit* Unit : World.GetUnits()) { if (Unit->IsStructure() && Unit->FactionId == Sep) Outpost.Add(Unit); }
	TestTrue(TEXT("the enemy has an outpost"), Outpost.Num() > 0);
	for (FSimUnit* Building : Outpost) World.CaptureShip(*Building, Rep);
	Step(World, 2.f);
	TestTrue(TEXT("the battle is still on"), World.Match.IsRunning());
	TestTrue(TEXT("and the Empire hasn't lost"), World.Match.LossReason(Sep).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAiRetakesGroundTest, "SUI.Match.TheEnemyLandsTroopsToRetakeItsGround", SUI_TEST_FLAGS)
bool FSuiAiRetakesGroundTest::RunTest(const FString& Parameters)
{
	// Capture one of the Imperial outpost's buildings: the Imperial AI lands a squad outside the outpost to take it back.
	FSimWorld World(Content());
	World.Match.Begin(Map(RoundMap));
	World.AddAiCommander(Sep, Ai(TEXT("ai.normal")));
	FSimUnit* Captured = nullptr;
	for (FSimUnit* Unit : World.GetUnits()) { if (Unit->IsStructure() && Unit->FactionId == Sep && Unit->Definition->PlanetaryShieldRadius <= 0.f) { Captured = Unit; break; } }
	if (!TestNotNull(TEXT("a building to capture"), Captured)) return false;
	Captured->SetFaction(Rep);
	// Guns hold fire on both sides: a captured gun would shoot the transport down on its way in, and the outpost's own guns
	// would knock down the captured building before the squad gets there. This test is about the landing.
	for (FSimUnit* Unit : World.GetUnits()) { if (Unit->IsStructure()) Unit->SetFireStance(EFireStance::HoldFire); }
	// The transport comes from the deck of one of their carriers: it takes off, flies down and sets down. Nothing appears
	// on the ground out of nowhere.
	World.Step();
	TSet<FSimEntityId> OnDecks;
	for (const FSimUnit* Unit : World.GetUnits()) { if (Unit->FactionId == Sep && Unit->IsInHangar()) OnDecks.Add(Unit->Id); }
	TestTrue(TEXT("their carriers have transports on their decks"), OnDecks.Num() > 0);
	const FSimUnit* Transport = nullptr;
	double Seconds = 0.0;
	for (; Seconds < 150.0 && Transport == nullptr; Seconds += 1.0)
	{
		Step(World, 1.f);
		for (const FSimUnit* Unit : World.GetUnits()) { if (Unit->FactionId == Sep && Unit->IsGroundDock() && Unit->IsDocked()) Transport = Unit; }
	}
	if (!TestNotNull(TEXT("an Imperial transport landed on the moon"), Transport)) return true;
	TestTrue(TEXT("it is one that was parked on a carrier's deck"), OnDecks.Contains(Transport->Id));
	UE_LOG(LogTemp, Display, TEXT("SUIGROUND the Imperial transport set down %.0f s after the building was taken"), Seconds);
	World.Step();
	TestTrue(TEXT("it set down near the building"), FVector::Distance(Transport->Position, Captured->Position) < 800.0);
	int32 Marines = 0;
	for (const auto& Pair : World.GetInteriors())
	{
		if (!World.IsGroundSite(Pair.Key)) continue;
		for (const FInteriorUnit* Person : Pair.Value->CrewOfFaction(Sep)) { if (Person->bAlive && Person->Behaviour == EInteriorBehaviour::Assault) ++Marines; }
	}
	TestTrue(FString::Printf(TEXT("its squad is out and going for the objective (%d)"), Marines), Marines >= 4);
	Step(World, 10.f);
	int32 Transports = 0;
	for (const FSimUnit* Unit : World.GetUnits()) { if (Unit->FactionId == Sep && Unit->IsGroundDock()) ++Transports; }
	TestEqual(TEXT("one landing at a time"), Transports, 1);
	return true;
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FSuiAiCommanderTest, "SUI.Match.AiReinforcesWithinZoneAndCapThenAttacks", SUI_TEST_FLAGS)
void FSuiAiCommanderTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const { BothMaps(OutNames, OutCommands); }
bool FSuiAiCommanderTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FBattleMapDefinition& BattleMap = Map(*Parameters);
	World.Match.Begin(BattleMap);
	FFleetAiCommander& AiCmd = *World.AddAiCommander(Sep, Ai(TEXT("ai.hard")));
	const int32 Home = World.Reinforcements.HomeJumpPoint(Sep);
	TSet<FSimEntityId> Seen;
	bool bAllInZone = true;
	int32 WorstPop = 0;
	for (int32 i = 0; i < 120 * 30 && AiCmd.TimesAttacked == 0; ++i)
	{
		World.Step();
		WorstPop = FMath::Max(WorstPop, World.Reinforcements.PopulationUsed(Sep));
		for (const FSimUnit* Unit : World.GetUnits())
		{
			if (Unit->FactionId != Sep || Unit->ArrivalPhase != EArrivalPhase::Vulnerable) continue;
			bool bAlreadySeen = false;
			Seen.Add(Unit->Id, &bAlreadySeen);
			if (!bAlreadySeen && Unit->Squadron == nullptr && World.Reinforcements.JumpPointAt(Unit->Position) != Home) bAllInZone = false;
		}
	}
	TestTrue(TEXT("calls in reinforcements"), AiCmd.ReinforcementsCalled > 0);
	TestTrue(TEXT("they arrive"), Seen.Num() > 0);
	TestTrue(TEXT("every drop lands in its home jump point"), bAllInZone);
	TestTrue(TEXT("never above the cap"), WorstPop <= World.Reinforcements.PopulationCap(Sep));
	TestTrue(TEXT("attacks once strong enough"), AiCmd.GetMode() == EAiFleetMode::Attacking);
	TestTrue(TEXT("moves ships through commands"), AiCmd.MoveOrdersIssued > 0);
	return true;
}

namespace
{
	/** A full AI-vs-AI battle to a result, the balance probe. Logs who won and how. */
	void RunSkirmish(FAutomationTestBase& Test, const TCHAR* MapId, const TCHAR* RepProfile, const TCHAR* SepProfile)
	{
		FSimWorld World(Content());
		World.Match.Begin(Map(MapId));
		FFleetAiCommander& RepAi = *World.AddAiCommander(Rep, Ai(RepProfile));
		FFleetAiCommander& SepAi = *World.AddAiCommander(Sep, Ai(SepProfile));

		const bool bRound = World.SpaceFrame.HasFrameBody();
		int32 PlanetImpacts = 0;
		World.Events.OnProjectileBodyImpact.AddLambda([&](const FProjectileBodyImpactEvent&) { ++PlanetImpacts; });
		double Lowest = TNumericLimits<double>::Max(), WidestArc = 0.0;
		FString LowestWho;
		TMap<FSimEntityId, FVector> FirstDirection;
		int32 WorstRep = 0, WorstSep = 0;

		const double Start = FPlatformTime::Seconds();
		const int32 Limit = FMath::RoundToInt(25.f * 60.f * FSimClock::TickRate);
		int32 Ticks = 0;
		while (World.Match.IsRunning() && Ticks < Limit)
		{
			World.Step();
			++Ticks;
			if (Ticks % 30 == 0)
			{
				WorstRep = FMath::Max(WorstRep, World.Reinforcements.PopulationUsed(Rep));
				WorstSep = FMath::Max(WorstSep, World.Reinforcements.PopulationUsed(Sep));
			}
			if (bRound && Ticks % 10 == 0)
			{
				const FVector C = World.SpaceFrame.GetPrimary().Position;
				for (const FSimUnit* Unit : World.GetUnits())
				{
					if (!Unit->IsAlive() || Unit->IsStructure()) continue; // ground structures stand on the surface by design
					const double Altitude = World.SpaceFrame.Altitude(Unit->Position);
					if (Altitude < Lowest)
					{
						Lowest = Altitude;
						LowestWho = FString::Printf(TEXT("%s at %.0fs"), *Unit->Definition->Id.ToString(), World.Match.GetElapsedSeconds());
					}
					if (Unit->ArrivalPhase == EArrivalPhase::InHyperspace) continue;
					if (const FVector* First = FirstDirection.Find(Unit->Id)) WidestArc = FMath::Max(WidestArc, SimMath::AngleDegrees(*First, Unit->Position - C));
					else FirstDirection.Add(Unit->Id, (Unit->Position - C).GetSafeNormal());
				}
			}
		}
		const FMatchSideStats& Rs = *World.Match.StatsFor(Rep);
		const FMatchSideStats& Ss = *World.Match.StatsFor(Sep);
		Test.AddInfo(FString::Printf(TEXT("%s AI vs AI: ended after %.1f min (%.0f s real). Winner %s: %s. REP(%s) reinf %d attacks %d sq %d abilities %d waves %d destroyed %d lost %d | SEP(%s) reinf %d attacks %d sq %d abilities %d waves %d destroyed %d lost %d"),
			MapId, World.Match.GetElapsedSeconds() / 60.f, FPlatformTime::Seconds() - Start, *World.Match.GetWinner().ToString(), *World.Match.GetReason(),
			RepProfile, RepAi.ReinforcementsCalled, RepAi.AttackOrdersIssued, RepAi.SquadronOrdersIssued, RepAi.AbilitiesUsed, RepAi.TimesAttacked, Rs.UnitsDestroyed, Rs.UnitsLost,
			SepProfile, SepAi.ReinforcementsCalled, SepAi.AttackOrdersIssued, SepAi.SquadronOrdersIssued, SepAi.AbilitiesUsed, SepAi.TimesAttacked, Ss.UnitsDestroyed, Ss.UnitsLost));
		if (bRound)
		{
			Test.AddInfo(FString::Printf(TEXT("Round map: lowest altitude %.0f m (%s), widest arc %.0f deg, shots stopped by the planet %d"), Lowest, *LowestWho, WidestArc, PlanetImpacts));
		}

		Test.TestTrue(TEXT("reaches a result within 25 minutes"), World.Match.GetState() == EMatchState::Ended);
		for (const FFleetAiCommander* Commander : { &RepAi, &SepAi })
		{
			Test.TestTrue(FString::Printf(TEXT("%s reinforced"), *Commander->FactionId.ToString()), Commander->ReinforcementsCalled > 0);
			Test.TestTrue(FString::Printf(TEXT("%s ordered attacks"), *Commander->FactionId.ToString()), Commander->AttackOrdersIssued > 0);
			Test.TestTrue(FString::Printf(TEXT("%s went on the attack"), *Commander->FactionId.ToString()), Commander->TimesAttacked > 0);
		}
		Test.TestTrue(TEXT("abilities were used"), RepAi.AbilitiesUsed + SepAi.AbilitiesUsed > 0);
		Test.TestTrue(TEXT("there was a fight"), Rs.UnitsDestroyed + Ss.UnitsDestroyed > 0);
		// The cap only gates what the admiral calls in. Carrier squadrons can push the population a bit over it. Guard
		// against a runaway with a 50% margin.
		const int32 RepRunaway = World.Reinforcements.PopulationCap(Rep) * 3 / 2;
		const int32 SepRunaway = World.Reinforcements.PopulationCap(Sep) * 3 / 2;
		Test.TestTrue(FString::Printf(TEXT("Republic population didn't run away (worst %d / cap %d)"), WorstRep, World.Reinforcements.PopulationCap(Rep)), WorstRep <= RepRunaway);
		Test.TestTrue(FString::Printf(TEXT("Separatist population didn't run away (worst %d / cap %d)"), WorstSep, World.Reinforcements.PopulationCap(Sep)), WorstSep <= SepRunaway);
		if (bRound)
		{
			Test.TestTrue(FString::Printf(TEXT("nothing goes below the surface (lowest: %s)"), *LowestWho), Lowest > 0.0);
			Test.TestTrue(TEXT("the planet stops shots fired across it"), PlanetImpacts > 0);
			Test.TestTrue(TEXT("ships travel round the planet"), WidestArc > 60.0);
		}
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FSuiSkirmishTest, "SUI.Match.AiVsAiFullSkirmishPlaysToAResult", SUI_TEST_FLAGS)
void FSuiSkirmishTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Id : { FlatMap, RoundMap })
	{
		OutNames.Add(FString(Id) + TEXT(" normal-v-hard"));
		OutCommands.Add(FString(Id) + TEXT("|ai.normal|ai.hard"));
		OutNames.Add(FString(Id) + TEXT(" hard-v-normal"));
		OutCommands.Add(FString(Id) + TEXT("|ai.hard|ai.normal"));
	}
}
bool FSuiSkirmishTest::RunTest(const FString& Parameters)
{
	TArray<FString> Parts;
	Parameters.ParseIntoArray(Parts, TEXT("|"));
	RunSkirmish(*this, *Parts[0], *Parts[1], *Parts[2]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAiProfilesTest, "SUI.Match.AuthoredAiProfilesGetHarder", SUI_TEST_FLAGS)
bool FSuiAiProfilesTest::RunTest(const FString& Parameters)
{
	const FAiProfileDefinition& Easy = Ai(TEXT("ai.easy"));
	const FAiProfileDefinition& Normal = Ai(TEXT("ai.normal"));
	const FAiProfileDefinition& Hard = Ai(TEXT("ai.hard"));
	TestTrue(TEXT("easy decides slower than normal"), Easy.DecisionIntervalSeconds > Normal.DecisionIntervalSeconds);
	TestTrue(TEXT("normal slower than hard"), Normal.DecisionIntervalSeconds > Hard.DecisionIntervalSeconds);
	TestTrue(TEXT("easy reinforces slower"), Easy.ReinforceIntervalSeconds > Hard.ReinforceIntervalSeconds);
	TestTrue(TEXT("hard targets shield generators"), Hard.bTargetShieldGenerators);
	return true;
}

namespace
{
	/** Plays a battle for the given time and returns a fingerprint of every unit's exact state. */
	FString Fingerprint(const TCHAR* MapId, float Seconds)
	{
		FSimWorld World(Content());
		World.Match.Begin(Map(MapId));
		World.AddAiCommander(Rep, Ai(TEXT("ai.normal")));
		World.AddAiCommander(Sep, Ai(TEXT("ai.hard")));
		const int32 Ticks = FMath::RoundToInt(Seconds * FSimClock::TickRate);
		for (int32 i = 0; i < Ticks && World.Match.IsRunning(); ++i) World.Step();

		TArray<FSimUnit*> Units = World.GetUnits();
		Units.Sort([](const FSimUnit& A, const FSimUnit& B) { return A.Id.Value < B.Id.Value; });
		FString Out = FString::Printf(TEXT("%u|%d|"), World.Clock.CurrentTick, Units.Num());
		for (const FSimUnit* Unit : Units)
		{
			Out += FString::Printf(TEXT("%d:%.17g,%.17g,%.17g;%.17g,%.17g,%.17g,%.17g;%.9g,%.9g|"), Unit->Id.Value,
				Unit->Position.X, Unit->Position.Y, Unit->Position.Z, Unit->Rotation.X, Unit->Rotation.Y, Unit->Rotation.Z, Unit->Rotation.W, Unit->CurrentHull, Unit->CurrentShields);
		}
		return Out;
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FSuiDeterminismTest, "SUI.Determinism.SameBattlePlaysOutIdenticallyTwice", SUI_TEST_FLAGS)
void FSuiDeterminismTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const { BothMaps(OutNames, OutCommands); }
bool FSuiDeterminismTest::RunTest(const FString& Parameters)
{
	const FString First = Fingerprint(*Parameters, 120.f);
	const FString Second = Fingerprint(*Parameters, 120.f);
	TestTrue(TEXT("a real battle happened"), First.Len() > 100);
	if (First != Second)
	{
		int32 i = 0;
		while (i < First.Len() && i < Second.Len() && First[i] == Second[i]) ++i;
		const int32 From = FMath::Max(0, i - 80);
		AddError(FString::Printf(TEXT("Runs diverged at character %d:\n first: ...%s\nsecond: ...%s"), i, *First.Mid(From, 200), *Second.Mid(From, 200)));
	}
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiKeepPlayingTest, "SUI.Match.KeepPlayingCarriesTheBattleOn", SUI_TEST_FLAGS)
bool FSuiKeepPlayingTest::RunTest(const FString& Parameters)
{
	// After a result the player can keep playing: the battle runs again, the AI keeps fighting, and it can't end twice.
	FSimWorld World(Content());
	World.Match.Begin(Map(RoundMap));
	FFleetAiCommander* Enemy = World.AddAiCommander(Sep, Ai(TEXT("ai.normal")));
	World.Match.End(Rep, Sep, TEXT("forced for the test"));
	TestTrue(TEXT("ended"), World.Match.GetState() == EMatchState::Ended);
	World.Match.KeepPlaying();
	TestTrue(TEXT("running again"), World.Match.IsRunning());
	TestFalse(TEXT("and it can't end again"), World.Match.CanEnd());
	const float Before = World.Match.GetElapsedSeconds();
	Step(World, 3.f);
	TestTrue(TEXT("the clock runs"), World.Match.GetElapsedSeconds() > Before + 2.f);
	World.Match.End(Sep, Rep, TEXT("should be ignored"));
	TestTrue(TEXT("a second result is ignored"), World.Match.IsRunning() && World.Match.GetWinner() == Rep);
	TestNotNull(TEXT("the enemy commander is still there"), Enemy);
	return true;
}

#endif
