#include "SuiTestUtils.h"
#include "SimUnit.h"
#include "SimTurret.h"
#include "CraftCollision.h"
#include "Math/RotationMatrix.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Ground structures stand on the surface and fleets bombard them from orbit. They never move, nothing pushes them, and
// the planet blocks the sight lines, so only ships above the horizon can hit them.

namespace
{
	// The planet02-sized moon at the origin, with the 300..4000 m orbit band.
	void MakeMoon(FSimWorld& World, FCelestialBody& Out)
	{
		Out = SuiTest::Planet(3000.f);
		World.BattleSpace.ConfigureShell(Out.Position, Out.Radius, 300.0, 4000.0);
		World.SpaceFrame.Configure({ Out });
	}

	FSimUnit* PlaceStructure(FSimWorld& World, const FCelestialBody& Body, const TCHAR* DefinitionId, FName Faction, double LatitudeDegrees, double LongitudeDegrees)
	{
		FSurfaceSite Site;
		Site.LatitudeDeg = LatitudeDegrees;
		Site.LongitudeDeg = LongitudeDegrees;
		FSurfaceStructure Structure;
		Structure.DefinitionId = DefinitionId;
		Structure.FactionId = Faction;
		FVector Position;
		FQuat Rotation;
		FSimWorld::SurfaceStructurePose(Body, Site, Structure, Ship(DefinitionId), Position, Rotation);
		return World.SpawnUnit(Ship(DefinitionId), Faction, Position, Rotation);
	}

	double AltitudeOf(const FCelestialBody& Body, const FVector& P) { return FVector::Dist(P, Body.Position) - Body.Radius; }

	// A Venator at the given angle round the moon from the structure at - lat 0, lon 0, at the given altitude, rolled so
	// its deck, where its guns are, faces the structure.
	FSimUnit* PlaceAttacker(FSimWorld& World, const FCelestialBody& Body, double AngleDegrees, double Altitude, const FSimUnit& Target)
	{
		const double A = FMath::DegreesToRadians(AngleDegrees);
		const FVector Position = Body.Position + FVector(FMath::Cos(A), FMath::Sin(A), 0.0) * (Body.Radius + Altitude);
		const FVector ToTarget = (Target.Position - Position).GetSafeNormal();
		const FQuat Rotation = FRotationMatrix::MakeFromZX(ToTarget, FVector::ZAxisVector).ToQuat();
		return World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Rep, Position, Rotation);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSurfaceMapStructuresTest, "SUI.Surface.TheBattleMoonHasGroundStructuresStandingOnItsSurface", SUI_TEST_FLAGS)
bool FSuiSurfaceMapStructuresTest::RunTest(const FString& Parameters)
{
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
	if (!TestNotNull(TEXT("the planet02 map"), Map)) return false;
	FSimWorld World(Content());
	World.Match.Begin(*Map);
	const FCelestialBody& Moon = World.SpaceFrame.GetBodies()[0];

	TArray<FSimUnit*> Structures;
	for (FSimUnit* Unit : World.GetUnits()) { if (Unit->IsStructure()) Structures.Add(Unit); }
	TestTrue(FString::Printf(TEXT("the battle starts with ground structures on the moon (%d)"), Structures.Num()), Structures.Num() >= 3);

	TArray<FVector> Positions;
	TArray<FQuat> Rotations;
	for (const FSimUnit* Ship : Structures)
	{
		const FString Name = Ship->Definition->Id.ToString();
		const double Altitude = AltitudeOf(Moon, Ship->Position);
		TestTrue(FString::Printf(TEXT("%s: its base is on the ground (centre %.2f m up, half its height is %.1f)"), *Name, Altitude, Ship->Definition->HeightMeters * 0.5),
			FMath::IsNearlyEqual(Altitude, Ship->Definition->HeightMeters * 0.5, 0.5));
		const FVector Radial = (Ship->Position - Moon.Position).GetSafeNormal();
		TestTrue(*(Name + TEXT(": it stands upright to the moon's local up")), FVector::DotProduct(Ship->Up(), Radial) > 0.999);
		Positions.Add(Ship->Position);
		Rotations.Add(Ship->Rotation);
	}

	Step(World, 10.f);
	for (int32 i = 0; i < Structures.Num(); ++i)
	{
		const FString Name = Structures[i]->Definition->Id.ToString();
		TestTrue(*(Name + TEXT(": it has not moved (no gravity, no drift)")), Structures[i]->Position.Equals(Positions[i], 1e-6));
		TestTrue(*(Name + TEXT(": nor turned")), Structures[i]->Rotation.Equals(Rotations[i], 1e-6));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSurfaceAnchoredTest, "SUI.Surface.AStructureCannotBePushedOrFlown", SUI_TEST_FLAGS)
bool FSuiSurfaceAnchoredTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Tower = PlaceStructure(World, Moon, TEXT("ship.structure.turbolaser_tower"), Sep, 0.0, 0.0);
	if (!TestNotNull(TEXT("a tower"), Tower)) return false;
	Tower->SetFireStance(EFireStance::HoldFire);
	const FVector Where = Tower->Position;
	TestFalse(TEXT("you cannot take the controls of a ground structure"), Tower->SetPlayerControlled(true));

	// A frigate driven straight into the tower: the tower stays put, the frigate is the one stopped and shoved.
	const FVector Up = (Where - Moon.Position).GetSafeNormal();
	const FVector Side = FVector::CrossProduct(Up, FVector::ZAxisVector).GetSafeNormal();
	FSimUnit* Frigate = World.SpawnUnit(BoxFrigate(), Rep, Where + Side * 160.0, FRotationMatrix::MakeFromXZ(-Side, Up).ToQuat());
	Frigate->SetFireStance(EFireStance::HoldFire);
	Frigate->SetPlayerControlled(true);
	Frigate->Motor.SetVelocity(-Side * 60.0);
	FControlIntent Full;
	Full.Throttle = 1.f;
	for (int32 i = 0; i < 30 * 6; ++i)
	{
		Frigate->ApplyPlayerInput(Full, false, false, nullptr);
		World.Step();
	}
	TestTrue(FString::Printf(TEXT("the tower did not move (%.4f m)"), FVector::Dist(Tower->Position, Where)), Tower->Position.Equals(Where, 1e-6));
	TestEqual(TEXT("and the frigate never ended up inside it"), World.Collision.CountOverlaps(World.GetUnits()), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSurfaceBombardTest, "SUI.Surface.AShipInOrbitBombardsAStructureUntilItIsDestroyed", SUI_TEST_FLAGS)
bool FSuiSurfaceBombardTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Moon;
	MakeMoon(World, Moon);
	FSimUnit* Tower = PlaceStructure(World, Moon, TEXT("ship.structure.turbolaser_tower"), Sep, 0.0, 0.0);
	if (!TestNotNull(TEXT("a tower"), Tower)) return false;
	Tower->SetFireStance(EFireStance::HoldFire); // it doesn't shoot back: this test is about the bombardment
	const FSimEntityId TowerId = Tower->Id;
	// A Venator high above it, in the orbit band, ordered to attack it - the bombardment order.
	FSimUnit* Ship = PlaceAttacker(World, Moon, 8.0, 1200.0, *Tower);
	if (!TestNotNull(TEXT("an attacker"), Ship)) return false;
	Ship->SetFireStance(EFireStance::FireAtWill);
	Ship->SetOrderedTarget(Tower);

	double LowestAlt = TNumericLimits<double>::Max();
	bool bDestroyed = false;
	int32 Ticks = 0;
	for (; Ticks < 30 * 180 && !bDestroyed; ++Ticks)
	{
		World.Step();
		LowestAlt = FMath::Min(LowestAlt, AltitudeOf(Moon, Ship->Position));
		const FSimUnit* Target = World.FindUnit(TowerId);
		bDestroyed = Target == nullptr || !Target->IsAlive();
	}
	TestTrue(FString::Printf(TEXT("the ship shelled the ground structure from orbit until it was destroyed (%.0f s)"), Ticks / 30.0), bDestroyed);
	TestTrue(FString::Printf(TEXT("it fought from the orbit band, never diving to the ground (lowest %.0f m)"), LowestAlt), LowestAlt > 250.0);
	TestTrue(TEXT("and is unharmed"), Ship->IsAlive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSurfaceHorizonTest, "SUI.Surface.TheMoonBlocksBombardmentFromBeyondTheHorizon", SUI_TEST_FLAGS)
bool FSuiSurfaceHorizonTest::RunTest(const FString& Parameters)
{
	// The same ship rolled to bring its deck guns onto the tower: 25 degrees around the moon it hits. At 39 degrees,
	// still in range but past the horizon, nothing gets through.
	auto Run = [this](double AngleDegrees, double& OutDistance, bool& bOutSightBlocked) -> float
	{
		FSimWorld World(Content());
		FCelestialBody Moon;
		MakeMoon(World, Moon);
		FSimUnit* Tower = PlaceStructure(World, Moon, TEXT("ship.structure.turbolaser_tower"), Sep, 0.0, 0.0);
		Tower->SetFireStance(EFireStance::HoldFire);
		FSimUnit* Ship = PlaceAttacker(World, Moon, AngleDegrees, 300.0, *Tower);
		Ship->SetFireStance(EFireStance::FireAtWill);
		OutDistance = FVector::Dist(Ship->Position, Tower->Position);
		bOutSightBlocked = World.SpaceFrame.IsOccluded(Ship->Position, Tower->Position);
		const float Before = Tower->CurrentHull + Tower->CurrentShields;
		Step(World, 20.f);
		return Before - (Tower->CurrentHull + Tower->CurrentShields);
	};
	double NearDistance = 0.0, FarDistance = 0.0;
	bool bNearBlocked = true, bFarBlocked = false;
	const float NearDamage = Run(25.0, NearDistance, bNearBlocked);
	const float FarDamage = Run(39.0, FarDistance, bFarBlocked);
	TestFalse(TEXT("above the horizon the sight line is clear"), bNearBlocked);
	TestTrue(FString::Printf(TEXT("and the ship hits the tower (%.0f damage at %.0f m)"), NearDamage, NearDistance), NearDamage > 0.f);
	TestTrue(FString::Printf(TEXT("beyond the horizon the tower is still within gun range (%.0f m < 2200 m)"), FarDistance), FarDistance < 2200.0);
	TestTrue(TEXT("but the moon blocks the sight line"), bFarBlocked);
	TestEqual(TEXT("so no shot reaches it"), FarDamage, 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSurfaceDeterminismTest, "SUI.Surface.BombardmentIsDeterministic", SUI_TEST_FLAGS)
bool FSuiSurfaceDeterminismTest::RunTest(const FString& Parameters)
{
	auto Run = [this]() -> uint32
	{
		FSimWorld World(Content());
		FCelestialBody Moon;
		MakeMoon(World, Moon);
		FSimUnit* Tower = PlaceStructure(World, Moon, TEXT("ship.structure.turbolaser_tower"), Sep, 0.0, 0.0);
		FSimUnit* Gen = PlaceStructure(World, Moon, TEXT("ship.structure.shield_generator"), Sep, 2.0, 1.0);
		FSimUnit* Ship = PlaceAttacker(World, Moon, 8.0, 1200.0, *Tower);
		Ship->SetFireStance(EFireStance::FireAtWill);
		Ship->SetOrderedTarget(Gen);
		Step(World, 40.f);
		return World.StateHash();
	};
	TestEqual(TEXT("two identical bombardments end in the identical state"), Run(), Run());
	return true;
}

#endif
