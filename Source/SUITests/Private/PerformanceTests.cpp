#include "SuiTestUtils.h"
#include "HAL/PlatformTime.h"
#include "SimSquadron.h"
#include "SuiSandbox.h"
#include "InteriorWorld.h"
#include "CraftCollision.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// The big load: 60 ships and 40 squadrons closing to fight. Times the simulation step at peak load. Frame rate is
// measured in the game, key F3, not here.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTargetLoadPerfTest, "SUI.Performance.TargetLoadTickTimeIsUnderBudget", SUI_TEST_FLAGS)
bool FSuiTargetLoadPerfTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiSandbox Sandbox(World, nullptr, nullptr, Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02")));
	Sandbox.Enter(ESuiSandbox::Squadrons, 4);

	int32 Ships = 0;
	for (const FSimUnit* Unit : World.GetUnits()) { if (!Unit->Squadron && Unit->Definition->ShipClass != EShipClass::Structure) ++Ships; }
	TestEqual(TEXT("60 ships"), Ships, 60);
	TestEqual(TEXT("40 squadrons"), World.GetSquadrons().Num(), 40);

	Step(World, 10.f); // warm up: the fleets close and start fighting, projectiles in flight = peak load

	const int32 Ticks = 300; // 10 s of simulation
	double Total = 0.0, Worst = 0.0;
	int32 PeakCraft = 0, PeakShots = 0;
	for (int32 i = 0; i < Ticks; ++i)
	{
		const double T0 = FPlatformTime::Seconds();
		World.Step();
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		Total += Ms;
		Worst = FMath::Max(Worst, Ms);
		int32 Craft = 0;
		for (const FSimSquadron* Squadron : World.GetSquadrons()) Craft += Squadron->AliveCount();
		PeakCraft = FMath::Max(PeakCraft, Craft);
		PeakShots = FMath::Max(PeakShots, World.Projectiles.GetActive().Num());
	}
	const double Avg = Total / Ticks;
	AddInfo(FString::Printf(TEXT("Target load sim tick: avg %.3f ms, worst %.3f ms over %d ticks; peak craft %d, peak shots %d."),
		Avg, Worst, Ticks, PeakCraft, PeakShots));

	// The 30 Hz clock allows 33.3 ms per tick. The sim must stay comfortably inside it so real time is kept. Loose
	// bounds, the dev reference is ~5 ms, so test-harness noise does not flake it, while gross regressions still fail.
	TestTrue(FString::Printf(TEXT("average tick within budget (avg %.3f ms)"), Avg), Avg < 20.0);
	TestTrue(FString::Printf(TEXT("worst tick within budget (worst %.3f ms)"), Worst), Worst < 60.0);
	return true;
}

// Several boarding fights at once, the most expensive thing the interior sim does. Troop health is pinned so nobody
// falls and the fights stay at full intensity for the whole measurement.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInteriorLoadPerfTest, "SUI.Performance.InteriorTargetLoadTickTimeIsUnderBudget", SUI_TEST_FLAGS)
bool FSuiInteriorLoadPerfTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());

	const int32 NumShips = 4; // four fights at once, more than a real battle has
	const int32 PartySize = 8;    // a full boarding party per ship
	for (int32 s = 0; s < NumShips; ++s)
	{
		// Spaced far apart so the capital hulls never overlap, no exterior collision cost to muddy the interior number.
		FSimUnit* Ship = World.SpawnUnit(SuiTest::Ship(TEXT("ship.battleship.dreadnought")), Sep, U(s * 6000.0, 0, 0), FQuat::Identity);
		if (!TestNotNull(TEXT("ship"), Ship)) return false;
		FInteriorWorld* Interior = World.BoardShip(Ship->Id, Rep, PartySize, /*bPossessFirstBoarder*/ false);
		if (!TestNotNull(TEXT("interior"), Interior)) return false;
	}

	Step(World, 3.f); // warm up until everyone is shooting

	// Pin everyone's health so the firefight stays at full strength for the whole window, a sustained-peak measurement.
	int32 PeakUnits = 0;
	for (const TPair<FSimEntityId, TUniquePtr<FInteriorWorld>>& Pair : World.GetInteriors())
	{
		for (const TUniquePtr<FInteriorUnit>& Person : Pair.Value->GetUnits()) Person->Health = 1.0e9f;
		PeakUnits += Pair.Value->GetUnits().Num();
	}
	TestEqual(TEXT("four occupied interiors under load"), World.GetInteriors().Num(), NumShips);

	const int32 Ticks = 300; // 10 s of simulation
	double Total = 0.0, Worst = 0.0;
	for (int32 i = 0; i < Ticks; ++i)
	{
		const double T0 = FPlatformTime::Seconds();
		World.Step();
		const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
		Total += Ms;
		Worst = FMath::Max(Worst, Ms);
	}
	const double Avg = Total / Ticks;
	AddInfo(FString::Printf(TEXT("Interior target load (%d boarding fights, %d troops) sim tick: avg %.3f ms, worst %.3f ms over %d ticks."),
		NumShips, PeakUnits, Avg, Worst, Ticks));

	// Same budget shape as the fleet perf test: comfortably inside the 33.3 ms tick, with loose bounds against noise.
	TestTrue(FString::Printf(TEXT("average interior tick within budget (avg %.3f ms)"), Avg), Avg < 20.0);
	TestTrue(FString::Printf(TEXT("worst interior tick within budget (worst %.3f ms)"), Worst), Worst < 60.0);
	return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS
// The planet02 battle: times the simulation over a few minutes of AI-vs-AI fighting in 10 s chunks, with counts, so a
// slowdown shows where it comes from.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlanet02PerfTest, "SUI.Performance.Planet02BattleTickTime", SUI_TEST_FLAGS)
bool FSuiPlanet02PerfTest::RunTest(const FString& Parameters)
{
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
	if (!TestNotNull(TEXT("the planet02 map"), Map)) return false;
	FSimWorld World(Content());
	World.Match.Begin(*Map);
	// As the game starts it, watch mode: an AI commands each side, both sides' carriers launch on their own.
	const FAiProfileDefinition* Ai = Content().Find<FAiProfileDefinition>(TEXT("ai.normal"));
	if (!TestNotNull(TEXT("an AI profile"), Ai)) return false;
	World.AddAiCommander(TEXT("faction.separatist"), *Ai);
	World.AddAiCommander(TEXT("faction.republic"), *Ai, 777);
	double OverallTotal = 0.0, OverallWorst = 0.0;
	int32 OverallTicks = 0;
	for (int32 Chunk = 0; Chunk < 18; ++Chunk)
	{
		double Total = 0.0, Worst = 0.0;
		FString WorstBreakdown;
		for (int32 i = 0; i < 300; ++i)
		{
			const double T0 = FPlatformTime::Seconds();
			World.Step();
			const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
			Total += Ms;
			if (Ms > Worst)
			{
				Worst = Ms;
				WorstBreakdown.Reset();
				for (int32 p = 0; p < FSimWorld::PhaseCount; ++p)
				{
					if (World.PhaseMilliseconds[p] >= 0.5) WorstBreakdown += FString::Printf(TEXT(" %s %.1f"), FSimWorld::PhaseName(p), World.PhaseMilliseconds[p]);
				}
				const FCraftCollision::FContactStats& Cs = FCraftCollision::Stats;
				WorstBreakdown += FString::Printf(TEXT(" | pairs %d, swept %d, penetration calls %d, box tests %lld, maxed pairs %d"), Cs.Pairs, Cs.SweptCalls, Cs.PenetrationCalls, Cs.BoxTests, Cs.MaxedPairs);
				// Who: the overlapping capital pairs right now.
				for (const FSimUnit* A : World.GetUnits())
				{
					if (!A->IsAlive() || A->Squadron || !A->Definition) continue;
					for (const FSimUnit* B : World.GetUnits())
					{
						if (B->Id.Value <= A->Id.Value || !B->IsAlive() || B->Squadron || !B->Definition) continue;
						if (FVector::Dist(A->Position, B->Position) < A->BoundingRadius() + B->BoundingRadius())
							WorstBreakdown += FString::Printf(TEXT(" [%s~%s %.0fm]"), *A->Definition->Id.ToString().RightChop(5), *B->Definition->Id.ToString().RightChop(5), FVector::Dist(A->Position, B->Position));
					}
				}
			}
		}
		if (Worst > 10.0) AddInfo(FString::Printf(TEXT("    worst tick (%.1f ms) went on:%s"), Worst, *WorstBreakdown));
		int32 Ships = 0, Craft = 0;
		for (const FSimUnit* Unit : World.GetUnits()) { if (Unit->Squadron) ++Craft; else ++Ships; }
		AddInfo(FString::Printf(TEXT("planet02 t=%3d-%3d s: tick avg %.2f ms, worst %.2f ms | ships %d, craft %d, squadrons %d, shots %d, interiors %d"),
			Chunk * 10, Chunk * 10 + 10, Total / 300.0, Worst, Ships, Craft, World.GetSquadrons().Num(), World.Projectiles.GetActive().Num(), World.GetInteriors().Num()));
		OverallTotal += Total;
		OverallWorst = FMath::Max(OverallWorst, Worst);
		OverallTicks += 300;
	}
	const double Avg = OverallTotal / OverallTicks;
	AddInfo(FString::Printf(TEXT("planet02 overall: avg %.2f ms, worst %.2f ms"), Avg, OverallWorst));
	TestTrue(FString::Printf(TEXT("the planet02 battle's sim keeps well inside its 33 ms tick (avg %.2f ms)"), Avg), Avg < 8.0);
	TestTrue(FString::Printf(TEXT("and never stalls a frame (worst %.2f ms)"), OverallWorst), OverallWorst < 33.0);
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
// Balance probe, not a pass/fail check: who wins planet02 when an AI commands each side, over a few seeds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlanet02BalanceProbe, "Probe.Planet02WhoWins", SUI_TEST_FLAGS)
bool FSuiPlanet02BalanceProbe::RunTest(const FString& Parameters)
{
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
	const FAiProfileDefinition* Ai = Content().Find<FAiProfileDefinition>(TEXT("ai.normal"));
	if (!Map || !Ai) return false;
	const FName Rebels(TEXT("faction.republic"));
	// Variants: 0 as shipped, 1 no outpost, 2 Rebel CR90 to MC30c, 3 both.
	const int32 FirstVariant = Parameters.IsEmpty() ? 0 : FCString::Atoi(*Parameters);
	for (int32 Variant = FirstVariant; Variant < 4; ++Variant)
	{
		FBattleMapDefinition BattleMap = *Map;
		// 0 as shipped, the map's own caps; 1..3 the Rebel cap at 20, 24, 32 for comparison.
		static const int32 RebelCaps[4] = { 0, 20, 24, 32 };
		for (FBattleSide& Side : BattleMap.Sides) { if (Side.FactionId == Rebels && RebelCaps[Variant] > 0) Side.PopulationCap = RebelCaps[Variant]; }
		int32 RebelWins = 0, EmpireWins = 0, Draws = 0;
		FString Lines;
		for (uint32 Seed = 1; Seed <= 6; ++Seed)
		{
			FSimWorld World(Content());
			World.Match.Begin(BattleMap);
			World.AddAiCommander(TEXT("faction.separatist"), *Ai, Seed * 101);
			World.AddAiCommander(Rebels, *Ai, Seed * 977);
			FName Winner;
			World.Events.OnMatchEnded.AddLambda([&](const FMatchEndedEvent& E) { Winner = E.WinnerFactionId; });
			TMap<FString, int32> Spawned[2];
			TMap<FString, float> FlagshipDamageBy[2];
			World.Events.OnUnitDamaged.AddLambda([&](const FUnitDamagedEvent& E)
			{
				const FSimUnit* Target = World.FindUnit(E.TargetId);
				if (!Target || (Target != World.Match.FlagshipOf(Rebels) && Target != World.Match.FlagshipOf(TEXT("faction.separatist")))) return;
				const FSimUnit* Unit = World.FindUnit(E.AttackerId);
				FString Who = Unit && Unit->Definition ? Unit->Definition->Id.ToString().RightChop(5) : FString(TEXT("?"));
				if (Unit && Unit->Squadron) Who = TEXT("[craft] ") + Who;
				FlagshipDamageBy[Target->FactionId == Rebels ? 0 : 1].FindOrAdd(Who) += E.DamageAmount;
			});
			World.Events.OnUnitSpawned.AddLambda([&](const FUnitSpawnedEvent& E)
			{
				if (World.Clock.CurrentTick < 2) return;
				const FString Id = E.DefinitionId.ToString().RightChop(5);
				if (Id.Contains(TEXT("fighter")) || Id.Contains(TEXT("bomber")) || Id.Contains(TEXT("interceptor")) || Id.Contains(TEXT("site.")) || Id.Contains(TEXT("shuttle"))) return;
				Spawned[E.FactionId == Rebels ? 0 : 1].FindOrAdd(Id)++;
			});
			int32 Ticks = 0;
			while (World.Match.IsRunning() && Ticks < 30 * 60 * 20) { World.Step(); ++Ticks; }
			if (Winner == Rebels) ++RebelWins; else if (Winner.IsNone()) ++Draws; else ++EmpireWins;
			Lines += FString::Printf(TEXT(" %s@%.0fs"), Winner == Rebels ? TEXT("R") : Winner.IsNone() ? TEXT("-") : TEXT("E"), Ticks / 30.0);
			if (false)
			{
				FString R, E;
				for (const auto& P : Spawned[0]) R += FString::Printf(TEXT(" %s x%d"), *P.Key, P.Value);
				for (const auto& P : Spawned[1]) E += FString::Printf(TEXT(" %s x%d"), *P.Key, P.Value);
				AddInfo(FString::Printf(TEXT("  seed %u reinforcements: Rebels[%s ] Empire[%s ]"), Seed, *R, *E));
				for (int32 Side = 0; Side < 2; ++Side)
				{
					FlagshipDamageBy[Side].ValueSort([](float Unit, float B) { return Unit > B; });
					FString D;
					int32 Shown = 0;
					for (const auto& P : FlagshipDamageBy[Side]) { if (Shown++ < 6) D += FString::Printf(TEXT(" %s %.0f"), *P.Key, P.Value); }
					AddInfo(FString::Printf(TEXT("    %s flagship took damage from:%s"), Side == 0 ? TEXT("Rebel") : TEXT("Imperial"), *D));
				}
			}
		}
		static const TCHAR* Names[4] = { TEXT("as shipped (map caps)"), TEXT("Rebel pop cap 20"), TEXT("Rebel pop cap 24"), TEXT("Rebel pop cap 32") };
		AddInfo(FString::Printf(TEXT("%-22s Rebels %d, Empire %d, undecided %d |%s"), Names[Variant], RebelWins, EmpireWins, Draws, *Lines));
		if (!Parameters.IsEmpty()) break;
	}
	return true;
}
#endif
