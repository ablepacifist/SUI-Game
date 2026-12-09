#include "SuiTestUtils.h"
#include "SimUnit.h"
#include "SimCommands.h"
#include "ProjectileSystem.h"
#include "Math/RotationMatrix.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Ground defences: a planetary ion cannon - strips shields, 3.5 km - and AA batteries - flak against fighters, 1.3 km.
// Like every gun they are limited by range and by their horizon.

namespace
{
	void MakeMoon(FSimWorld& World, FCelestialBody& Out)
	{
		Out = SuiTest::Planet(3000.f);
		World.BattleSpace.ConfigureShell(Out.Position, Out.Radius, 300.0, 4000.0);
		World.SpaceFrame.Configure({ Out });
	}

	// A ground structure of the Empire's, Separatist ids, at - lat, lon, guns free.
	FSimUnit* PlaceDefence(FSimWorld& World, const FCelestialBody& Moon, const TCHAR* DefinitionId, double LatitudeDegrees, double LongitudeDegrees)
	{
		FSurfaceSite Site;
		Site.LatitudeDeg = LatitudeDegrees;
		Site.LongitudeDeg = LongitudeDegrees;
		FSurfaceStructure Structure;
		Structure.DefinitionId = DefinitionId;
		Structure.FactionId = Sep;
		FVector Position;
		FQuat Rotation;
		FSimWorld::SurfaceStructurePose(Moon, Site, Structure, Ship(DefinitionId), Position, Rotation);
		FSimUnit* Unit = World.SpawnUnit(Ship(DefinitionId), Sep, Position, Rotation);
		Unit->SetFireStance(EFireStance::FireAtWill);
		return Unit;
	}

	// A Rebel ship hanging still at Altitude, AngleDegrees round the moon, in the equator's plane, from lat 0 / lon 0,
	// holding its own fire so only the ground shoots.
	FSimUnit* PlaceShip(FSimWorld& World, const FCelestialBody& Moon, const TCHAR* DefinitionId, double AngleDegrees, double Altitude)
	{
		const double A = FMath::DegreesToRadians(AngleDegrees);
		const FVector Up(FMath::Cos(A), FMath::Sin(A), 0.0);
		const FVector Position = Moon.Position + Up * (Moon.Radius + Altitude);
		FSimUnit* Unit = World.SpawnUnit(Ship(DefinitionId), Rep, Position, FRotationMatrix::MakeFromZX(Up, FVector::ZAxisVector).ToQuat());
		Unit->SetFireStance(EFireStance::HoldFire);
		return Unit;
	}

	struct FLoss { float Shields = 0.f; float Hull = 0.f; float Total() const { return Shields + Hull; } };

	FLoss Bombarded(FSimWorld& World, const FSimUnit& Target, float Seconds)
	{
		const float S0 = Target.CurrentShields, H0 = Target.CurrentHull;
		Step(World, Seconds);
		FLoss L;
		L.Shields = S0 - Target.CurrentShields;
		L.Hull = H0 - Target.CurrentHull;
		return L;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiIonCannonTest, "SUI.Surface.AnIonCannonStripsTheShieldsOfAShipOverhead", SUI_TEST_FLAGS)
bool FSuiIonCannonTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Cannon = PlaceDefence(World, Moon, TEXT("ship.structure.ion_cannon"), 0.0, 0.0);
	FSimUnit* Target = PlaceShip(World, Moon, TEXT("ship.battleship.dreadnought"), 10.0, 1500.0);
	const double Distance = FVector::Dist(Cannon->Position, Target->Position);
	TestFalse(TEXT("the ship is above the cannon's horizon"), World.SpaceFrame.IsOccluded(Cannon->Position, Target->Position));
	TestTrue(FString::Printf(TEXT("and within its 3.5 km (%.0f m)"), Distance), Distance < 3400.0);
	const FLoss L = Bombarded(World, *Target, 40.f);
	TestTrue(FString::Printf(TEXT("the ion cannon hit the ship (%.0f shields, %.0f hull lost in 40 s)"), L.Shields, L.Hull), L.Total() > 0.f);
	TestTrue(FString::Printf(TEXT("ion strips shields: most of the damage went on them (%.0f vs %.0f hull)"), L.Shields, L.Hull), L.Shields > 3.f * FMath::Max(0.f, L.Hull));
	TestTrue(FString::Printf(TEXT("and a lot of them (%.0f of %.0f)"), L.Shields, Target->GetMaxShields()), L.Shields >= 3000.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiIonDisableTest, "SUI.Surface.AnIonBlastKnocksOutAShipsEnginesAndGuns", SUI_TEST_FLAGS)
bool FSuiIonDisableTest::RunTest(const FString& Parameters)
{
	// A Dreadnought crossing over the ion cannon while firing at it. A blast knocks its engines and guns out, so it coasts
	// and the cannon stops taking fire. It comes back, shrugs off the next blasts for a while, and can be hit again
	// later.
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Cannon = PlaceDefence(World, Moon, TEXT("ship.structure.ion_cannon"), 0.0, 0.0);
	FSimUnit* Ship = PlaceShip(World, Moon, TEXT("ship.battleship.dreadnought"), 14.0, 1500.0);
	Ship->SetFireStance(EFireStance::FireAtWill);
	const double Far = FMath::DegreesToRadians(-30.0);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Ship->Id,
		Moon.Position + FVector(FMath::Cos(Far), FMath::Sin(Far), 0.0) * (Moon.Radius + 1500.0)));
	const float Disable = Content().Find<FProjectileDefinition>(TEXT("projectile.ion.planetary"))->IonDisableSeconds;
	const float Immune = World.Rules().IonDisableImmunitySeconds;
	TestTrue(TEXT("the planetary blast disables"), Disable > 0.f && Immune > 0.f);

	// Until the first blast lands.
	int32 Tick = 0;
	const int32 MaxTicks = 30 * 60;
	float SpeedBefore = 0.f;
	while (Tick < MaxTicks && !Ship->IsIonDisabled()) { SpeedBefore = Ship->Motor.GetCurrentSpeed(); World.Step(); ++Tick; }
	if (!TestTrue(FString::Printf(TEXT("an ion blast knocked the ship out (after %.1f s)"), Tick / 30.0), Ship->IsIonDisabled())) return false;
	TestTrue(FString::Printf(TEXT("it was under way when hit (%.1f m/s)"), SpeedBefore), SpeedBefore > 5.f);

	// While knocked out: no engines, it slows right down, no guns, the cannon stops taking damage after shots in flight land.
	const int32 HitTick = Tick;
	auto ShotsInFlight = [&World, Ship]()
	{
		int32 N = 0;
		for (const FSimProjectile& Projectile : World.Projectiles.GetActive()) { if (Projectile.AttackerId == Ship->Id) ++N; }
		return N;
	};
	int32 Shots = ShotsInFlight();
	bool bFiredWhileDown = false;
	while (Ship->IsIonDisabled() && Tick < MaxTicks)
	{
		World.Step();
		++Tick;
		const int32 Now = ShotsInFlight();
		bFiredWhileDown |= Now > Shots; // a new shot of its own appeared
		Shots = Now;
	}
	const float DisabledFor = (Tick - HitTick) / 30.f;
	TestTrue(FString::Printf(TEXT("knocked out for about %.0f s (%.1f s)"), Disable, DisabledFor), FMath::Abs(DisabledFor - Disable) < 0.2f);
	const float SpeedAtEnd = Ship->Motor.GetCurrentSpeed();
	TestTrue(FString::Printf(TEXT("with its engines dead it coasted down (%.1f -> %.1f m/s)"), SpeedBefore, SpeedAtEnd), SpeedAtEnd < SpeedBefore * 0.5f);
	TestFalse(TEXT("and its guns were silent: it fired not one shot while knocked out (shots already in flight still land)"), bFiredWhileDown);

	// Back online, then immune: the cannon keeps hitting it, every 5 s, but can't knock it out again yet.
	TestTrue(TEXT("back online, and shrugging off ion disables for a while"), !Ship->IsIonDisabled() && Ship->IonImmuneSeconds > 0.f);
	const float HullBefore = Ship->CurrentHull + Ship->CurrentShields;
	bool bReDisabled = false;
	for (int32 i = 0; i < static_cast<int32>((Immune - 0.5f) * 30.f); ++i) { World.Step(); bReDisabled |= Ship->IsIonDisabled(); }
	TestFalse(TEXT("no second knock-out during the immunity"), bReDisabled);
	TestTrue(TEXT("though the blasts still hurt it"), Ship->CurrentHull + Ship->CurrentShields < HullBefore);
	TestTrue(TEXT("and it was moving again"), Ship->Motor.GetCurrentSpeed() > SpeedAtEnd + 1.f || FVector::Dist(Ship->Position, Ship->PreviousPosition) > 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundGunHorizonTest, "SUI.Surface.AGroundGunIsBlindBeyondTheHorizon", SUI_TEST_FLAGS)
bool FSuiGroundGunHorizonTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Cannon = PlaceDefence(World, Moon, TEXT("ship.structure.ion_cannon"), 0.0, 0.0);
	FSimUnit* Target = PlaceShip(World, Moon, TEXT("ship.battleship.dreadnought"), 39.0, 320.0); // low, a good way round the moon
	const double Distance = FVector::Dist(Cannon->Position, Target->Position);
	TestTrue(FString::Printf(TEXT("the ship is within the cannon's range (%.0f m < 3500 m)"), Distance), Distance < 3300.0);
	TestTrue(TEXT("but below its horizon: the moon is in the way"), World.SpaceFrame.IsOccluded(Cannon->Position, Target->Position));
	const FLoss L = Bombarded(World, *Target, 40.f);
	TestEqual(TEXT("so nothing reaches it"), L.Total(), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundGunRangeTest, "SUI.Surface.AGroundGunCannotReachAShipOutOfRange", SUI_TEST_FLAGS)
bool FSuiGroundGunRangeTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Cannon = PlaceDefence(World, Moon, TEXT("ship.structure.ion_cannon"), 0.0, 0.0);
	FSimUnit* Target = PlaceShip(World, Moon, TEXT("ship.battleship.dreadnought"), 0.0, 3900.0); // straight overhead, high
	const double Distance = FVector::Dist(Cannon->Position, Target->Position);
	TestFalse(TEXT("the ship is in plain sight overhead"), World.SpaceFrame.IsOccluded(Cannon->Position, Target->Position));
	TestTrue(FString::Printf(TEXT("but beyond the cannon's 3.5 km (%.0f m)"), Distance), Distance > 3700.0);
	const FLoss L = Bombarded(World, *Target, 40.f);
	TestEqual(TEXT("so nothing reaches it"), L.Total(), 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAABatteryTest, "SUI.Surface.AnAABatteryShootsFightersOutOfTheSky", SUI_TEST_FLAGS)
bool FSuiAABatteryTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Battery = PlaceDefence(World, Moon, TEXT("ship.structure.aa_battery"), 0.0, 0.0);
	FSimUnit* Fighter = PlaceShip(World, Moon, TEXT("ship.fighter.xwing"), 6.0, 500.0);
	const double Distance = FVector::Dist(Battery->Position, Fighter->Position);
	TestTrue(FString::Printf(TEXT("the fighter is within the battery's 1.3 km (%.0f m)"), Distance), Distance < 1200.0);
	double DiedAt = -1.0;
	for (int32 i = 0; i < 30 * 30 && DiedAt < 0.0; ++i)
	{
		World.Step();
		if (!Fighter->IsAlive()) DiedAt = i / 30.0;
	}
	TestTrue(FString::Printf(TEXT("the battery shot the fighter down (after %.1f s)"), DiedAt), DiedAt >= 0.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiOutpostDefencesTest, "SUI.Surface.TheOutpostHasAnIonCannonAndAABatteries", SUI_TEST_FLAGS)
bool FSuiOutpostDefencesTest::RunTest(const FString& Parameters)
{
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
	if (!TestNotNull(TEXT("the planet02 map"), Map)) return false;
	FSimWorld World(Content());
	World.Match.Begin(*Map);
	int32 Ion = 0, AA = 0;
	for (const FSimUnit* Unit : World.GetUnits())
	{
		if (Unit == nullptr || Unit->Definition == nullptr) continue;
		if (Unit->Definition->Id == FName(TEXT("ship.structure.ion_cannon"))) ++Ion;
		if (Unit->Definition->Id == FName(TEXT("ship.structure.aa_battery"))) ++AA;
	}
	TestEqual(TEXT("the Imperial outpost has a planetary ion cannon"), Ion, 1);
	TestTrue(FString::Printf(TEXT("and anti-air batteries (%d)"), AA), AA >= 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiGroundDefenceDeterminismTest, "SUI.Surface.GroundDefencesAreDeterministic", SUI_TEST_FLAGS)
bool FSuiGroundDefenceDeterminismTest::RunTest(const FString& Parameters)
{
	auto Run = []() -> uint32
	{
		FSimWorld World(Content());
		FCelestialBody Moon;
		MakeMoon(World, Moon);
		PlaceDefence(World, Moon, TEXT("ship.structure.ion_cannon"), 0.0, 0.0);
		PlaceDefence(World, Moon, TEXT("ship.structure.aa_battery"), 0.0, 3.0);
		PlaceShip(World, Moon, TEXT("ship.battleship.dreadnought"), 12.0, 1400.0);
		PlaceShip(World, Moon, TEXT("ship.fighter.xwing"), 4.0, 600.0);
		Step(World, 25.f);
		return World.StateHash();
	};
	TestEqual(TEXT("two identical bombardments from the ground play out identically"), Run(), Run());
	return true;
}


#endif

