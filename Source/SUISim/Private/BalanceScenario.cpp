#include "BalanceScenario.h"
#include "ContentRegistry.h"
#include "SimCommands.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

namespace SuiBalance
{
	namespace
	{
		const double LineSpacingMeters = 300.0; // between ships in a side's firing line

		void SpawnSide(FSimWorld& World, const FSide& Side, double X, const FQuat& Facing, TArray<FSimUnit*>& Out)
		{
			TArray<FName> Flat;
			for (const FGroup& G : Side.Groups)
			{
				for (int32 i = 0; i < FMath::Max(1, G.Count); ++i) Flat.Add(G.DefinitionId);
			}
			double Y = -LineSpacingMeters * (Flat.Num() - 1) * 0.5;
			for (const FName& Definition : Flat)
			{
				if (FSimUnit* U = World.SpawnUnit(Definition, Side.Faction, FVector(X, Y, 0.0), Facing))
				{
					U->SetFireStance(EFireStance::FireAtWill);
					Out.Add(U);
				}
				Y += LineSpacingMeters;
			}
		}

		double MaxRangeMeters(const TArray<FSimUnit*>& Units)
		{
			double R = 0.0;
			for (const FSimUnit* U : Units) R = FMath::Max(R, static_cast<double>(U->GetMaxWeaponRangeMeters()));
			return R;
		}

		void SumHealth(const TArray<FSimUnit*>& Units, double& OutHull, double& OutShields, int32& OutAlive)
		{
			OutHull = 0.0; OutShields = 0.0; OutAlive = 0;
			for (const FSimUnit* U : Units)
			{
				if (!U->IsAlive()) continue;
				++OutAlive;
				OutHull += U->CurrentHull;
				OutShields += U->CurrentShields;
			}
		}

		FSideResult MakeSideResult(FName Faction, const TArray<FSimUnit*>& Units, double StartHull, double StartShields)
		{
			FSideResult R;
			R.Faction = Faction;
			R.StartCount = Units.Num();
			R.StartHull = StartHull;
			R.StartShields = StartShields;
			SumHealth(Units, R.EndHull, R.EndShields, R.Survivors);
			return R;
		}

		bool AnyAlive(const TArray<FSimUnit*>& Units)
		{
			for (const FSimUnit* U : Units) if (U->IsAlive()) return true;
			return false;
		}
	}

	FResult Run(const FContentRegistry& Content, const FScenario& Scenario)
	{
		FSimWorld World(Content);
		TArray<FSimUnit*> AUnits, BUnits;

		const double Sep0 = FMath::Max(1000.0, Scenario.SeparationMeters);
		SpawnSide(World, Scenario.A, -Sep0 * 0.5, SimMath::LocalEuler(0.0, 0.0, 0.0), AUnits);   // faces +X, toward B
		SpawnSide(World, Scenario.B, +Sep0 * 0.5, SimMath::LocalEuler(0.0, 180.0, 0.0), BUnits); // faces -X, toward A

		if (Scenario.Mode == EMode::Slugfest)
		{
			// Place both sides inside the shorter side's weapon range, stationary, so they actually trade fire.
			const double RA = MaxRangeMeters(AUnits), RB = MaxRangeMeters(BUnits);
			double Sep = 0.7 * FMath::Min(RA > 0.0 ? RA : 2000.0, RB > 0.0 ? RB : 2000.0);
			Sep = FMath::Clamp(Sep, 400.0, 6000.0);
			for (FSimUnit* Unit : AUnits) { Unit->Position.X = -Sep * 0.5; Unit->PreviousPosition = Unit->Position; }
			for (FSimUnit* Unit : BUnits) { Unit->Position.X = +Sep * 0.5; Unit->PreviousPosition = Unit->Position; }
		}
		else
		{
			// Each ship is ordered onto the first enemy. Its turrets retarget to whatever they can reach.
			FSimUnit* AFirst = AUnits.Num() > 0 ? AUnits[0] : nullptr;
			FSimUnit* BFirst = BUnits.Num() > 0 ? BUnits[0] : nullptr;
			if (AFirst) for (FSimUnit* Unit : BUnits) World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Unit->Id, AFirst->Id));
			if (BFirst) for (FSimUnit* Unit : AUnits) World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Unit->Id, BFirst->Id));
		}

		double StartHullA, StartShieldsA, StartHullB, StartShieldsB;
		int32 Ignore;
		SumHealth(AUnits, StartHullA, StartShieldsA, Ignore);
		SumHealth(BUnits, StartHullB, StartShieldsB, Ignore);

		const int32 CapTicks = FMath::RoundToInt(Scenario.TimeCapSeconds * FSimClock::TickRate);
		int32 Ticks = 0;
		while (Ticks < CapTicks && AnyAlive(AUnits) && AnyAlive(BUnits))
		{
			World.Step();
			++Ticks;
		}

		FResult R;
		R.Name = Scenario.Name;
		R.ElapsedSeconds = Ticks / static_cast<float>(FSimClock::TickRate);
		R.bTimedOut = Ticks >= CapTicks;
		R.A = MakeSideResult(Scenario.A.Faction, AUnits, StartHullA, StartShieldsA);
		R.B = MakeSideResult(Scenario.B.Faction, BUnits, StartHullB, StartShieldsB);
		const bool bA = R.A.Survivors > 0, bB = R.B.Survivors > 0;
		R.Winner = (bA && !bB) ? Scenario.A.Faction : (bB && !bA) ? Scenario.B.Faction : NAME_None;
		return R;
	}

	TArray<FScenario> DefaultMatrix()
	{
		const FName Rep(TEXT("faction.republic")), Sep(TEXT("faction.separatist"));
		auto One = [](FName Faction, const TCHAR* Definition, int32 Count = 1) { FSide S; S.Faction = Faction; S.Groups.Add({ FName(Definition), Count }); return S; };

		TArray<FScenario> M;
		auto Add = [&](const TCHAR* Name, FSide A, FSide B, EMode Mode, double SepM, float Cap)
		{
			FScenario S; S.Name = Name; S.A = MoveTemp(A); S.B = MoveTemp(B); S.Mode = Mode; S.SeparationMeters = SepM; S.TimeCapSeconds = Cap; M.Add(MoveTemp(S));
		};

		const TCHAR* Lancer = TEXT("ship.frigate.lancer");
		const TCHAR* Crusader = TEXT("ship.corvette.crusader");
		const TCHAR* Venator = TEXT("ship.carrier.venator");
		const TCHAR* Dread = TEXT("ship.battleship.dreadnought");
		const TCHAR* Dagger = TEXT("ship.fighter.dagger");
		const TCHAR* Broadsword = TEXT("ship.bomber.broadsword");

		// Capital / line-ship 1v1 duels, pure firepower vs survivability.
		Add(TEXT("lancer_v_lancer"), One(Rep, Lancer), One(Sep, Lancer), EMode::Slugfest, 3000, 150);
		Add(TEXT("lancer_v_crusader"), One(Rep, Lancer), One(Sep, Crusader), EMode::Slugfest, 3000, 150);
		Add(TEXT("lancer_v_venator"), One(Rep, Lancer), One(Sep, Venator), EMode::Slugfest, 3000, 180);
		Add(TEXT("lancer_v_dreadnought"), One(Rep, Lancer), One(Sep, Dread), EMode::Slugfest, 3000, 180);
		Add(TEXT("venator_v_dreadnought"), One(Rep, Venator), One(Sep, Dread), EMode::Slugfest, 3000, 240);
		Add(TEXT("crusader_v_crusader"), One(Rep, Crusader), One(Sep, Crusader), EMode::Slugfest, 2000, 150);

		// Bombers vs capital ships - the anti-capital threat. Tests torpedoes vs shields/hull.
		Add(TEXT("bombers5_v_lancer"), One(Rep, Broadsword, 5), One(Sep, Lancer), EMode::OrderedAttack, 4000, 120);
		Add(TEXT("bombers5_v_venator"), One(Rep, Broadsword, 5), One(Sep, Venator), EMode::OrderedAttack, 4000, 120);
		Add(TEXT("bombers5_v_dreadnought"), One(Rep, Broadsword, 5), One(Sep, Dread), EMode::OrderedAttack, 4500, 150);

		// Fighters against anti-fighter screens.
		Add(TEXT("fighters5_v_crusader"), One(Rep, Dagger, 5), One(Sep, Crusader), EMode::OrderedAttack, 3000, 120);
		Add(TEXT("fighters8_v_crusader"), One(Rep, Dagger, 8), One(Sep, Crusader), EMode::OrderedAttack, 3000, 120);
		Add(TEXT("fighters5_v_lancer"), One(Rep, Dagger, 5), One(Sep, Lancer), EMode::OrderedAttack, 3000, 120);
		Add(TEXT("fighters5_v_fighters5"), One(Rep, Dagger, 5), One(Sep, Dagger, 5), EMode::OrderedAttack, 3000, 120);

		// Bombers against a corvette screen.
		{
			FSide Definition; Definition.Faction = Sep; Definition.Groups.Add({ FName(Lancer), 1 }); Definition.Groups.Add({ FName(Crusader), 1 });
			Add(TEXT("bombers5_v_lancer+crusader"), One(Rep, Broadsword, 5), MoveTemp(Definition), EMode::OrderedAttack, 4000, 120);
		}

		// Thrawn's Revenge roster duels.
		Add(TEXT("tr_isd_v_mc90"), One(Rep, TEXT("ship.battleship.mc90")), One(Sep, TEXT("ship.battleship.isd")), EMode::Slugfest, 4000, 300);
		Add(TEXT("tr_victory_v_nebulon"), One(Rep, TEXT("ship.frigate.nebulon_b")), One(Sep, TEXT("ship.frigate.victory")), EMode::Slugfest, 3000, 240);
		Add(TEXT("tr_xwing5_v_lancer_aa"), One(Rep, TEXT("ship.fighter.xwing"), 5), One(Sep, TEXT("ship.frigate.lancer_aa")), EMode::OrderedAttack, 3000, 120);
		Add(TEXT("tr_tie8_v_cr90"), One(Sep, TEXT("ship.fighter.tie"), 8), One(Rep, TEXT("ship.corvette.cr90")), EMode::OrderedAttack, 3000, 120);
		Add(TEXT("tr_ywing5_v_isd"), One(Rep, TEXT("ship.bomber.ywing"), 5), One(Sep, TEXT("ship.battleship.isd")), EMode::OrderedAttack, 5000, 180);
		Add(TEXT("tr_awing6_v_tie6"), One(Rep, TEXT("ship.interceptor.awing"), 6), One(Sep, TEXT("ship.fighter.tie"), 6), EMode::OrderedAttack, 3000, 120);
		return M;
	}

	FString CsvHeader()
	{
		return TEXT("scenario,winner,elapsed_s,timed_out,A_faction,A_start,A_survivors,A_hull_pct,A_shield_pct,B_faction,B_start,B_survivors,B_hull_pct,B_shield_pct");
	}

	FString CsvRow(const FResult& R)
	{
		return FString::Printf(TEXT("%s,%s,%.1f,%d,%s,%d,%d,%.0f,%.0f,%s,%d,%d,%.0f,%.0f"),
			*R.Name, R.Winner.IsNone() ? TEXT("draw") : *R.Winner.ToString(), R.ElapsedSeconds, R.bTimedOut ? 1 : 0,
			*R.A.Faction.ToString(), R.A.StartCount, R.A.Survivors, R.A.HullRemainingFraction() * 100.0, R.A.ShieldRemainingFraction() * 100.0,
			*R.B.Faction.ToString(), R.B.StartCount, R.B.Survivors, R.B.HullRemainingFraction() * 100.0, R.B.ShieldRemainingFraction() * 100.0);
	}
}
