#include "SuiTestUtils.h"
#include "BalanceScenario.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	SuiBalance::FSide Side(FName Faction, const TCHAR* Definition, int32 Count)
	{
		SuiBalance::FSide S;
		S.Faction = Faction;
		S.Groups.Add({ FName(Definition), Count });
		return S;
	}

	FString ReportRow(const SuiBalance::FResult& R)
	{
		return FString::Printf(TEXT("| %s | %s | %.0f%s | %d/%d | %.0f | %.0f | %d/%d | %.0f | %.0f |\n"),
			*R.Name, R.Winner.IsNone() ? TEXT("draw") : *R.Winner.ToString(), R.ElapsedSeconds, R.bTimedOut ? TEXT(" cap") : TEXT(""),
			R.A.Survivors, R.A.StartCount, R.A.HullRemainingFraction() * 100.0, R.A.ShieldRemainingFraction() * 100.0,
			R.B.Survivors, R.B.StartCount, R.B.HullRemainingFraction() * 100.0, R.B.ShieldRemainingFraction() * 100.0);
	}
}

// Runs the balance matrix and writes Saved/Balance/balance_latest.csv and .md. Run it with Tools/balance.ps1.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBalanceReportTest, "SUI.Balance.WriteReport", SUI_TEST_FLAGS)
bool FSuiBalanceReportTest::RunTest(const FString& Parameters)
{
	using namespace SuiBalance;
	const TArray<FScenario> Matrix = DefaultMatrix();

	FString Csv = CsvHeader() + TEXT("\n");
	FString Md = TEXT("# Balance report\n\n");
	Md += FString::Printf(TEXT("Generated %s — %d scenarios.\n\n"), *FDateTime::Now().ToString(), Matrix.Num());
	Md += TEXT("| scenario | winner | time (s) | A surv | A hull% | A shld% | B surv | B hull% | B shld% |\n");
	Md += TEXT("|---|---|--:|--:|--:|--:|--:|--:|--:|\n");
	for (const FScenario& S : Matrix)
	{
		const FResult R = Run(Content(), S);
		Csv += CsvRow(R) + TEXT("\n");
		Md += ReportRow(R);
		AddInfo(CsvRow(R));
	}

	const FString Direction = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Balance"));
	const FString CsvPath = FPaths::Combine(Direction, TEXT("balance_latest.csv"));
	const FString MdPath = FPaths::Combine(Direction, TEXT("balance_latest.md"));
	TestTrue(TEXT("wrote the CSV report"), FFileHelper::SaveStringToFile(Csv, *CsvPath));
	TestTrue(TEXT("wrote the Markdown report"), FFileHelper::SaveStringToFile(Md, *MdPath));
	AddInfo(FString::Printf(TEXT("report written to %s"), *MdPath));
	return true;
}

// Exercises the balance harness on the current roster and logs the numbers, the pre-rebalance baseline. The only
// hard assertion is a relationship that must always hold. The figures are read from the test log to drive tuning.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBalanceHarnessTest, "SUI.Balance.ScenarioHarnessProducesBaselineNumbers", SUI_TEST_FLAGS)
bool FSuiBalanceHarnessTest::RunTest(const FString& Parameters)
{
	using namespace SuiBalance;

	TArray<FScenario> Scenarios;
	auto Add = [&](const TCHAR* Name, FSide A, FSide B, EMode Mode, double SepMeters, float Cap)
	{
		FScenario S; S.Name = Name; S.A = MoveTemp(A); S.B = MoveTemp(B); S.Mode = Mode; S.SeparationMeters = SepMeters; S.TimeCapSeconds = Cap;
		Scenarios.Add(MoveTemp(S));
	};

	Add(TEXT("frigate_v_frigate"), Side(Rep, TEXT("ship.frigate.lancer"), 1), Side(Sep, TEXT("ship.frigate.lancer"), 1), EMode::Slugfest, 3000, 150);
	Add(TEXT("frigate_v_corvette"), Side(Rep, TEXT("ship.frigate.lancer"), 1), Side(Sep, TEXT("ship.corvette.crusader"), 1), EMode::Slugfest, 3000, 150);
	Add(TEXT("battleship_v_frigate"), Side(Rep, TEXT("ship.battleship.dreadnought"), 1), Side(Sep, TEXT("ship.frigate.lancer"), 1), EMode::Slugfest, 3000, 180);
	Add(TEXT("bombers5_v_frigate"), Side(Rep, TEXT("ship.bomber.broadsword"), 5), Side(Sep, TEXT("ship.frigate.lancer"), 1), EMode::OrderedAttack, 4000, 120);
	Add(TEXT("fighters5_v_corvette"), Side(Rep, TEXT("ship.fighter.dagger"), 5), Side(Sep, TEXT("ship.corvette.crusader"), 1), EMode::OrderedAttack, 3000, 120);

	AddInfo(CsvHeader());
	FResult BattleshipResult;
	bool bGotBattleship = false;
	for (const FScenario& S : Scenarios)
	{
		FResult R = Run(Content(), S);
		AddInfo(CsvRow(R));
		if (S.Name == TEXT("battleship_v_frigate")) { BattleshipResult = R; bGotBattleship = true; }
	}

	if (TestTrue(TEXT("the battleship scenario ran"), bGotBattleship))
	{
		TestEqual(TEXT("a Dreadnought beats a single Lancer frigate"), BattleshipResult.Winner, Rep);
		TestTrue(TEXT("the Dreadnought survives with hull to spare"), BattleshipResult.A.HullRemainingFraction() > 0.3);
	}
	return true;
}

#endif
