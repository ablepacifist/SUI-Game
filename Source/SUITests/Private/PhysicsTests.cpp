#include "SuiTestUtils.h"
#include "ProjectileSystem.h"
#include "CraftCollision.h"
#include "SimUnit.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// No hull ever passes through another within a tick, at any speed.

namespace
{
	// How far the Dreadnought's real, model-fitted, hull reaches to starboard at its middle: a shot in from far out along
	// -Y stops there. Tests place craft against that side instead of assuming a box width.
	double DreadnoughtStarboardSide()
	{
		static double Side = -1.0;
		if (Side < 0.0)
		{
			FSimWorld W(Content());
			const FSimUnit& Docked = *W.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, FVector::ZeroVector, FQuat::Identity);
			double Distance = 0.0;
			FVector Hit;
			Side = FProjectileSystem::SweepUnit(Docked, FVector(0, 400, 0), FVector(0, -400, 0), 0.0, Distance, Hit) ? Hit.Y : 50.0;
		}
		return Side;
	}

	// A ship whose hull proxy reaches far past its small nominal box: a 20 m cube HitVolumeSize, but a solid pod
	// 100 m off the bow. BoundingRadius must enclose the pod, or broadphase misses a neighbour sitting by it.
	FShipDefinition MakeOutriggerDefinition()
	{
		FShipDefinition Definition;
		Definition.Id = TEXT("ship.test.outrigger");
		Definition.ShipClass = EShipClass::Frigate;
		Definition.LengthMeters = 20.f;
		Definition.WidthMeters = 20.f;
		Definition.HeightMeters = 20.f;
		FCollisionBox Pod;
		Pod.Center = FVector(100, 0, 0); // ship-local bow +X
		Pod.HalfExtent = FVector(10, 10, 10);
		Definition.CollisionBoxes.Add(Pod);
		return Definition;
	}
}

// The bounding radius must cover every hull box.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiProxyRadiusTest, "SUI.Physics.BoundingRadiusCoversProxyBoxes", SUI_TEST_FLAGS)
bool FSuiProxyRadiusTest::RunTest(const FString& Parameters)
{
	const FShipDefinition Definition = MakeOutriggerDefinition(); // outlives World below

	// The enclosing radius reaches the far pod's far corner (~|(110,10,10)| > 110), not the 20 m cube diagonal (~17).
	const float Radius = Definition.ProxyBoundingRadius();
	TestTrue(FString::Printf(TEXT("radius reaches the outrigger pod (%.1f m)"), Radius), Radius > 109.f);

	// Broadphase: a craft overlapping the FAR pod must still be found and separated. With the old radius, ~17 m, the
	// pair would be rejected at 100 m apart and the overlap missed.
	FSimWorld World(Content());
	World.SpawnUnit(Definition, Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit& Other = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Sep, FVector(100, 0, 0), FQuat::Identity);
	Other.PreviousPosition = Other.Position; // sitting still, inside the pod
	TestTrue(TEXT("precondition: the craft overlaps the far pod"), World.Collision.CountOverlaps(World.GetUnits()) > 0);

	World.Collision.ResolveContacts(World.GetUnits());
	TestTrue(TEXT("the overlap by the far pod was actually found"), World.Collision.ContactsResolvedTotal > 0);
	TestEqual(TEXT("and resolved"), World.Collision.CountOverlaps(World.GetUnits()), 0);
	return true;
}

// A craft that would cross a hull in one tick is stopped at the surface.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNoTunnelTest, "SUI.Physics.NoTunnellingAtHighSpeed", SUI_TEST_FLAGS)
bool FSuiNoTunnelTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Hull = *World.SpawnUnit(BoxFrigate(), Sep, FVector::ZeroVector, FQuat::Identity); // 250 x 55 x 38, one box
	Hull.SetFireStance(EFireStance::HoldFire);
	FSimUnit& Craft = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Rep, FVector(0, -100, 0), FQuat::Identity);

	// One tick of very fast motion straight across the 55 m-wide hull, key Y: -100 to +100, 200 m in a tick. The end
	// positions are both clear of the hull, so the static test alone would see nothing and the craft would tunnel.
	Craft.PreviousPosition = FVector(0, -100, 0);
	Craft.Position = FVector(0, 100, 0);

	FVector Direction;
	double Depth;
	TestFalse(TEXT("the end positions do NOT overlap (a static test would miss the pass-through)"),
		FCraftCollision::ComputePenetration(Craft, Hull, Direction, Depth));
	TestTrue(TEXT("the pair needs swept substeps at this speed"), FCraftCollision::SweptSubsteps(Craft, Hull) > 1);
	double Toi;
	TestTrue(TEXT("the swept test catches the mid-tick crossing"),
		FCraftCollision::SweptPenetration(Craft, Hull, Direction, Depth, Toi));
	TestTrue(FString::Printf(TEXT("first contact is mid-tick (toi %.2f)"), Toi), Toi > 0.0 && Toi < 1.0);

	// The craft is rewound to the contact and pushed out on the near side.
	World.Collision.ResolveContacts(World.GetUnits());
	TestTrue(FString::Printf(TEXT("stopped before passing through (Y %.1f)"), Craft.Position.Y), Craft.Position.Y < 0.0);
	TestEqual(TEXT("no overlap remains"), World.Collision.CountOverlaps(World.GetUnits()), 0);
	return true;
}

// A collision damages both ships by mass: a fighter hitting a capital is wrecked and thrown, the capital barely
// notices.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCollisionBothDamagedTest, "SUI.Physics.CollisionDamagesBothScaledByMass", SUI_TEST_FLAGS)
bool FSuiCollisionBothDamagedTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Cap = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, FVector::ZeroVector, FQuat::Identity);
	Cap.SetFireStance(EFireStance::HoldFire);
	FSimUnit& Ftr = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Sep, FVector(0, DreadnoughtStarboardSide() + 2.0, 0), FQuat::Identity); // overlapping the capital's starboard side
	Ftr.PreviousPosition = Ftr.Position;
	Ftr.Motor.SetVelocity(FVector(0, -60, 0)); // flying into the hull at 60 m/s

	const float CapBefore = Cap.CurrentHull + Cap.CurrentShields;
	const float FtrBefore = Ftr.CurrentHull + Ftr.CurrentShields;
	World.Collision.ResolveContacts(World.GetUnits());
	const float CapLoss = CapBefore - (Cap.CurrentHull + Cap.CurrentShields);
	const float FtrLoss = FtrBefore - (Ftr.CurrentHull + Ftr.CurrentShields);

	TestTrue(FString::Printf(TEXT("the fighter took damage (%.0f)"), FtrLoss), FtrLoss > 0.f);
	TestTrue(FString::Printf(TEXT("the capital ALSO took damage (%.0f) — not player-only any more"), CapLoss), CapLoss > 0.f);
	TestTrue(FString::Printf(TEXT("the fighter is hurt far more than the capital (%.0f vs %.0f)"), FtrLoss, CapLoss), FtrLoss > CapLoss * 5.f);
	TestTrue(FString::Printf(TEXT("the fighter is flung back (vY %.1f)"), Ftr.GetVelocity().Y), Ftr.GetVelocity().Y > -50.0);
	TestTrue(FString::Printf(TEXT("the capital barely moves (|v| %.2f)"), Cap.GetVelocity().Size()), Cap.GetVelocity().Size() < 3.0);
	return true;
}

// Two interlocked hulls are separated completely, every overlapping box pair, not just the deepest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInterlockedCapitalsTest, "SUI.Physics.InterlockedCapitalsFullySeparate", SUI_TEST_FLAGS)
bool FSuiInterlockedCapitalsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& A = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit& B = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, FVector(0, 2.0 * DreadnoughtStarboardSide() - 20.0, 0), FQuat::Identity); // offset along width, world Y: hulls overlap ~20 m across many box-pairs
	A.SetFireStance(EFireStance::HoldFire);
	B.SetFireStance(EFireStance::HoldFire);
	A.PreviousPosition = A.Position;
	B.PreviousPosition = B.Position;

	if (!TestTrue(TEXT("precondition: the two hulls start overlapping"), World.Collision.CountOverlaps(World.GetUnits()) > 0)) return false;
	World.Collision.ResolveContacts(World.GetUnits());
	TestEqual(TEXT("every overlapping part is separated — nothing left phasing"), World.Collision.CountOverlaps(World.GetUnits()), 0);
	return true;
}

// A resting overlap is eased apart with no damage or knockback.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiRestingOverlapNoDamageTest, "SUI.Physics.RestingOverlapTakesNoDamage", SUI_TEST_FLAGS)
bool FSuiRestingOverlapNoDamageTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Cap = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, FVector::ZeroVector, FQuat::Identity);
	Cap.SetFireStance(EFireStance::HoldFire);
	FSimUnit& Ftr = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Sep, FVector(0, DreadnoughtStarboardSide() + 2.0, 0), FQuat::Identity); // overlapping, at rest
	Ftr.PreviousPosition = Ftr.Position;

	const float FtrBefore = Ftr.CurrentHull + Ftr.CurrentShields;
	World.Collision.ResolveContacts(World.GetUnits());
	TestEqual(TEXT("a resting overlap does no damage"), Ftr.CurrentHull + Ftr.CurrentShields, FtrBefore);
	TestEqual(TEXT("...and is fully separated"), World.Collision.CountOverlaps(World.GetUnits()), 0);
	return true;
}

// A full tick stays deterministic with the physics state in the hash.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSweptDeterminismTest, "SUI.Physics.SweptResolutionIsDeterministic", SUI_TEST_FLAGS)
bool FSuiSweptDeterminismTest::RunTest(const FString& Parameters)
{
	auto RunHashes = [](TArray<uint32>& Out)
	{
		FSimWorld World(Content());
		FSimUnit& A = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, U(-1200, 0, 0), UEuler(0, 90, 0));
		FSimUnit& B = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Sep, U(1200, 0, 0), UEuler(0, -90, 0));
		A.SetFireStance(EFireStance::HoldFire);
		B.SetFireStance(EFireStance::HoldFire);
		A.Navigator.SetDestination(U(1200, 0, 0)); // a head-on collision course: they must resolve contacts and pass
		B.Navigator.SetDestination(U(-1200, 0, 0));
		for (int32 i = 0; i < 20 * 30; ++i) { World.Step(); Out.Add(World.StateHash()); }
	};
	TArray<uint32> H1, H2;
	RunHashes(H1);
	RunHashes(H2);
	if (!TestEqual(TEXT("same tick count"), H1.Num(), H2.Num())) return false;
	bool bAllEqual = true;
	for (int32 i = 0; i < H1.Num(); ++i) { if (H1[i] != H2[i]) { bAllEqual = false; break; } }
	TestTrue(TEXT("two identical runs hash-match every tick"), bAllEqual);
	return true;
}

#endif
