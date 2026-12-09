#include "SuiTestUtils.h"
#include "ProjectileSystem.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	FSimUnit& SpawnQuiet(FSimWorld& World, const TCHAR* DefinitionId, FName Faction, const FVector& Position, double Yaw = 0.0)
	{
		FSimUnit& Unit = *World.SpawnUnit(Ship(DefinitionId), Faction, Position, UEuler(0, Yaw, 0));
		Unit.SetFireStance(EFireStance::HoldFire); // these tests are about flying, not shooting
		return Unit;
	}

	/** The plain one-box frigate, 250 x 55 x 38: these tests reason about a single box, not a fitted hull. */
	FSimUnit& SpawnQuietBox(FSimWorld& World, FName Faction, const FVector& Position, double Yaw = 0.0)
	{
		FSimUnit& Ship = *World.SpawnUnit(BoxFrigate(), Faction, Position, UEuler(0, Yaw, 0));
		Ship.SetFireStance(EFireStance::HoldFire);
		return Ship;
	}

	int32 StepCountingOverlaps(FSimWorld& World, float Seconds)
	{
		int32 Worst = 0;
		const int32 Ticks = FMath::RoundToInt(Seconds * FSimClock::TickRate);
		for (int32 i = 0; i < Ticks; ++i)
		{
			World.Step();
			Worst = FMath::Max(Worst, World.Collision.CountOverlaps(World.GetUnits()));
		}
		return Worst;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiProbeBoxTest, "SUI.Collision.ProbeBoxFindsHullAndLeavesThroughNearestFace", SUI_TEST_FLAGS)
bool FSuiProbeBoxTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Frigate = SpawnQuietBox(World, Sep, FVector::ZeroVector);
	const double HalfH = Frigate.Definition->HeightMeters * 0.5;
	FVector Away;
	double Closeness;

	TestTrue(TEXT("above the deck: found"), FCraftCollision::ProbeBox(Frigate, U(0, HalfH + 5, 0), 15.0, Away, Closeness));
	TestTrue(TEXT("above the deck: steer up"), FVector::DotProduct(Away, FVector::UpVector) > 0.99);
	TestTrue(TEXT("closeness > 0"), Closeness > 0.0);

	TestTrue(TEXT("inside: found"), FCraftCollision::ProbeBox(Frigate, U(0, 0, 100), 15.0, Away, Closeness));
	TestEqual(TEXT("inside counts as touching"), Closeness, 1.0, 0.001);
	TestTrue(TEXT("height is the thinnest way out: leave through the top"), FVector::DotProduct(Away, FVector::UpVector) > 0.99);

	TestFalse(TEXT("far away: nothing"), FCraftCollision::ProbeBox(Frigate, U(500, 0, 0), 15.0, Away, Closeness));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiObbPenetrationTest, "SUI.Collision.OrientedBoxPenetration", SUI_TEST_FLAGS)
bool FSuiObbPenetrationTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& A = SpawnQuietBox(World, Rep, FVector::ZeroVector);       // 250 x 55 x 38
	FSimUnit& B = SpawnQuietBox(World, Rep, FVector(0, 50, 0));         // side by side, 5 m overlap in Y
	FVector Direction;
	double Depth;
	TestTrue(TEXT("overlapping boxes penetrate"), FCraftCollision::ComputePenetration(B, A, Direction, Depth));
	TestEqual(TEXT("depth along the thin axis"), Depth, 5.0, 1e-6);
	TestTrue(TEXT("direction moves B away from A (+Y)"), Direction.Y > 0.99);

	B.Position = FVector(0, 60, 0);
	TestFalse(TEXT("separated boxes do not"), FCraftCollision::ComputePenetration(B, A, Direction, Depth));

	// Rotated 45 degrees round up: corners reach further than the axis-aligned extents.
	B.Position = FVector(0, 60, 0);
	B.Rotation = UEuler(0, 45, 0);
	TestTrue(TEXT("a turned hull reaches across"), FCraftCollision::ComputePenetration(B, A, Direction, Depth));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSpatialGridTest, "SUI.Collision.SpatialGridFindsNeighboursButNotFarShips", SUI_TEST_FLAGS)
bool FSuiSpatialGridTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = SpawnQuiet(World, TEXT("ship.fighter.dagger"), Rep, FVector::ZeroVector);
	FSimUnit& Near = SpawnQuiet(World, TEXT("ship.fighter.dagger"), Rep, U(100, 0, 0));
	FSimUnit& Far = SpawnQuiet(World, TEXT("ship.fighter.dagger"), Rep, U(9000, 0, 0));
	World.Step();
	TArray<FSimUnit*> Results;
	World.Grid.Query(Unit.Position, 200.0, Results);
	TestTrue(TEXT("finds itself"), Results.Contains(&Unit));
	TestTrue(TEXT("finds the neighbour"), Results.Contains(&Near));
	TestFalse(TEXT("not the far one"), Results.Contains(&Far));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFighterAvoidsFrigateTest, "SUI.Collision.AiFighterSteersAroundAFrigate", SUI_TEST_FLAGS)
bool FSuiFighterAvoidsFrigateTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	SpawnQuietBox(World, Sep, FVector::ZeroVector);
	FSimUnit& Fighter = SpawnQuiet(World, TEXT("ship.fighter.dagger"), Rep, U(0, 0, -1500));
	Fighter.Navigator.SetDestination(U(0, 0, 1500)); // straight through the frigate
	const int32 Worst = StepCountingOverlaps(World, 15.f);
	TestEqual(TEXT("steered round without touching"), World.Collision.ContactsResolvedTotal, 0);
	TestEqual(TEXT("never overlapped"), Worst, 0);
	TestTrue(FString::Printf(TEXT("got past the frigate (X %.0f)"), Fighter.Position.X), Fighter.Position.X > 300.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCapitalCollisionCourseTest, "SUI.Collision.CapitalShipsOnACollisionCourseNeverOverlap", SUI_TEST_FLAGS)
bool FSuiCapitalCollisionCourseTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& A = SpawnQuietBox(World, Rep, U(-1200, 0, 0), 90.0);
	FSimUnit& B = SpawnQuietBox(World, Sep, U(1200, 0, 0), -90.0);
	A.Navigator.SetDestination(U(1200, 0, 0));
	B.Navigator.SetDestination(U(-1200, 0, 0));
	const int32 Worst = StepCountingOverlaps(World, 40.f);
	TestEqual(TEXT("hulls never pass through each other"), Worst, 0);
	// Enemy capitals don't dodge each other: they hold course and meet, and contacts keep them apart.
	TestTrue(TEXT("they met and the hulls collided rather than dodging aside"), World.Collision.ContactsResolvedTotal > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCapitalIgnoresFightersTest, "SUI.Collision.CapitalShipsDoNotDodgeFightersFightersGetPushed", SUI_TEST_FLAGS)
bool FSuiCapitalIgnoresFightersTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Frigate = SpawnQuietBox(World, Rep, FVector::ZeroVector);
	Frigate.Navigator.SetDestination(U(0, 0, 3000));
	FSimUnit& Parked = SpawnQuiet(World, TEXT("ship.fighter.dagger"), Sep, U(0, 0, 400)); // in the frigate's path, not moving
	StepCountingOverlaps(World, 10.f);
	TestTrue(TEXT("the frigate kept its course"), FMath::Abs(Frigate.Position.Y) < 1.0);
	TestTrue(TEXT("...and went through the fighter's spot"), Frigate.Position.X > 400.0);
	TestTrue(TEXT("the fighter was shoved aside"), FVector::Distance(Parked.Position, U(0, 0, 400)) > 5.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSquadronNoCollideTest, "SUI.Collision.FighterSquadronInFormationDoesNotCollide", SUI_TEST_FLAGS)
bool FSuiSquadronNoCollideTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = *World.CreateSquadron(*Content().Find<FSquadronDefinition>(TEXT("squadron.fighter.dagger")), Rep, FVector::ZeroVector, U(0, 0, 1), nullptr);
	Squadron.OrderPatrol(FVector::ZeroVector);
	const int32 Worst = StepCountingOverlaps(World, 20.f);
	TestEqual(TEXT("never overlaps"), Worst, 0);
	TestTrue(FString::Printf(TEXT("formation flying needs no contact resolution (%d)"), World.Collision.ContactsResolvedTotal), World.Collision.ContactsResolvedTotal <= 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInsideHullPushedOutTest, "SUI.Collision.AiCraftInsideAHullIsPushedOutWithoutDamage", SUI_TEST_FLAGS)
bool FSuiInsideHullPushedOutTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	SpawnQuietBox(World, Sep, FVector::ZeroVector);
	FSimUnit& Fighter = SpawnQuiet(World, TEXT("ship.fighter.dagger"), Rep, U(0, 0, 50)); // spawned inside the frigate
	World.Step();
	TestEqual(TEXT("no overlap left"), World.Collision.CountOverlaps(World.GetUnits()), 0);
	TestEqual(TEXT("hull untouched"), Fighter.CurrentHull, Fighter.Definition->BaseHull);
	TestEqual(TEXT("shields untouched"), Fighter.CurrentShields, Fighter.Definition->BaseShields);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlayerRammingTest, "SUI.Collision.PlayerRammingAHullIsWarnedPushedAndDamaged", SUI_TEST_FLAGS)
bool FSuiPlayerRammingTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FShipDefinition& FrigateDefinition = BoxFrigate();
	SpawnQuietBox(World, Sep, FVector::ZeroVector);
	FSimUnit& Fighter = SpawnQuiet(World, TEXT("ship.fighter.dagger"), Rep, U(-400, 0, 0), 90.0); // pointing at the frigate's side
	World.Commands.Enqueue(MakeShared<FPossessCommand>(World.Clock.CurrentTick + 1, FSimEntityId::Invalid(), Fighter.Id));
	World.Step();
	TestTrue(TEXT("possessed"), Fighter.bIsPlayerControlled);

	bool bWarned = false;
	int32 Worst = 0;
	bool bSteered = false;
	const float StartHealth = Fighter.CurrentHull + Fighter.CurrentShields;
	for (int32 i = 0; i < 5 * 30; ++i)
	{
		World.Commands.Enqueue(MakeShared<FFlightInputCommand>(World.Clock.CurrentTick + 1, Fighter.Id, 1.f, 0.f, 0.f, 0.f, false, false, false));
		World.Step();
		bWarned |= Fighter.bProximityWarning;
		Worst = FMath::Max(Worst, World.Collision.CountOverlaps(World.GetUnits()));
		bSteered |= Fighter.Motor.GetIntent().Yaw != 0.f;
	}
	TestFalse(TEXT("the player's craft is never steered by avoidance"), bSteered);
	TestTrue(TEXT("the HUD warning fires before impact"), bWarned);
	TestTrue(TEXT("the player really flew into the hull"), World.Collision.ContactsResolvedTotal > 0);
	TestEqual(TEXT("...but was pushed back out every tick"), Worst, 0);
	TestTrue(TEXT("ramming damages the player's craft"), Fighter.CurrentHull + Fighter.CurrentShields < StartHealth);
	TestTrue(TEXT("still outside the frigate's side"), Fighter.Position.Y < -FrigateDefinition.WidthMeters * 0.5 + 1.0);
	return true;
}

// --- Hull boxes ---

namespace
{
	// A synthetic ship whose single box is 100 x 40 x 20, but whose hull is two pods at the ends with an
	// OPEN gap between them where |X| < 25. Collision functions take the unit's Definition, so a local def works.
	FShipDefinition MakeGappedProxyDefinition()
	{
		FShipDefinition Definition;
		Definition.Id = TEXT("ship.test.proxy");
		Definition.ShipClass = EShipClass::Frigate;
		Definition.LengthMeters = 100.f;
		Definition.WidthMeters = 40.f;
		Definition.HeightMeters = 20.f;
		FCollisionBox Pod;
		Pod.HalfExtent = FVector(10, 15, 8);
		Pod.Center = FVector(-35, 0, 0);
		Definition.CollisionBoxes.Add(Pod);
		Pod.Center = FVector(35, 0, 0);
		Definition.CollisionBoxes.Add(Pod);
		return Definition;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCollisionProxyGapTest, "SUI.Collision.HullProxyLeavesGapsOpen", SUI_TEST_FLAGS)
bool FSuiCollisionProxyGapTest::RunTest(const FString& Parameters)
{
	const FShipDefinition Definition = MakeGappedProxyDefinition(); // outlives World below
	FSimWorld World(Content());
	FSimUnit& Ship = *World.SpawnUnit(Definition, Sep, FVector::ZeroVector, FQuat::Identity);
	FVector Away;
	double Closeness;

	// Avoidance: the gap at the ship centre is open, a single 100x40x20 box would report a contact here.
	TestFalse(TEXT("gap is open — no invisible wall"), FCraftCollision::ProbeBox(Ship, FVector(0, 0, 0), 5.0, Away, Closeness));
	// A pod is solid.
	TestTrue(TEXT("a pod is solid"), FCraftCollision::ProbeBox(Ship, FVector(-35, 0, 0), 5.0, Away, Closeness));
	TestEqual(TEXT("inside the pod counts as touching"), Closeness, 1.0, 1e-6);

	// Projectiles: a shot across the width through the gap at X=0 misses. Through a pod at X=-35 hits.
	double Distance;
	FVector Point;
	TestFalse(TEXT("shot through the gap misses"), FProjectileSystem::SweepUnit(Ship, FVector(0, -100, 0), FVector(0, 200, 0), 1.0, Distance, Point));
	TestTrue(TEXT("shot through a pod hits"), FProjectileSystem::SweepUnit(Ship, FVector(-35, -100, 0), FVector(0, 200, 0), 1.0, Distance, Point));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCollisionProxyParityTest, "SUI.Collision.EmptyProxyMatchesSingleBox", SUI_TEST_FLAGS)
bool FSuiCollisionProxyParityTest::RunTest(const FString& Parameters)
{
	// Safety invariant: one explicit box equal to HitVolumeSize must behave exactly like no proxy at all.
	FShipDefinition Plain;
	Plain.Id = TEXT("ship.test.plain");
	Plain.ShipClass = EShipClass::Frigate;
	Plain.LengthMeters = 120.f;
	Plain.WidthMeters = 50.f;
	Plain.HeightMeters = 30.f;

	FShipDefinition Boxed = Plain;
	Boxed.Id = TEXT("ship.test.boxed");
	FCollisionBox Whole;
	Whole.Center = FVector::ZeroVector;
	Whole.HalfExtent = Plain.HitVolumeSize() * 0.5;
	Boxed.CollisionBoxes.Add(Whole);

	FSimWorld World(Content());
	FSimUnit& A = *World.SpawnUnit(Plain, Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit& B = *World.SpawnUnit(Boxed, Sep, FVector::ZeroVector, FQuat::Identity);

	const FVector Probes[] = { FVector(0, 0, 0), FVector(40, 10, 5), FVector(70, 0, 0), FVector(0, 30, 0), FVector(55, 20, 10) };
	for (const FVector& P : Probes)
	{
		FVector AwayA, AwayB;
		double CloseA, CloseB;
		const bool HitA = FCraftCollision::ProbeBox(A, P, 10.0, AwayA, CloseA);
		const bool HitB = FCraftCollision::ProbeBox(B, P, 10.0, AwayB, CloseB);
		TestEqual(TEXT("same contact decision"), HitB, HitA);
		if (HitA && HitB)
		{
			TestEqual(TEXT("same closeness"), CloseB, CloseA, 1e-6);
			TestTrue(TEXT("same away direction"), AwayB.Equals(AwayA, 1e-4));
		}
		double Da, Db;
		FVector Pa, Pb;
		const bool SweepA = FProjectileSystem::SweepUnit(A, FVector(200, 0, 0), FVector(-400, 0, 0), 1.5, Da, Pa);
		const bool SweepB = FProjectileSystem::SweepUnit(B, FVector(200, 0, 0), FVector(-400, 0, 0), 1.5, Db, Pb);
		TestEqual(TEXT("same sweep decision"), SweepB, SweepA);
		if (SweepA && SweepB) TestEqual(TEXT("same sweep distance"), Db, Da, 1e-6);
	}
	return true;
}

// The dreadnought's hull is fitted to its real model, with its boarding bay carved in as a ROOM behind a DOOR on the
// port side, its hangarBay data, where its walkable interior's hangar is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDreadnoughtBayCavityTest, "SUI.Collision.DreadnoughtHasAHollowHangarBay", SUI_TEST_FLAGS)
bool FSuiDreadnoughtBayCavityTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Dread = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, FVector::ZeroVector, FQuat::Identity);
	if (!TestTrue(TEXT("the dreadnought has a hull collision proxy"), Dread.Definition->HasCollisionProxy())) return false;

	const FHangarBay& Bay = Dread.Definition->HangarBay;
	if (!TestTrue(TEXT("its bay is a room behind a door on the port side"), Bay.HasMouth() && Bay.Open.Y < -0.5)) return false;
	const FVector BayCenter = Bay.Center, Half = Bay.HalfExtent, Door = Bay.MouthCenterLocal();
	FVector Away; double Closeness;
	// The middle of the bay is hollow, so a craft can sit in it.
	TestFalse(TEXT("the middle of the hangar bay is open"), FCraftCollision::ProbeBox(Dread, BayCenter, 3.0, Away, Closeness));
	// Its deck, roof and inner, starboard, wall are solid.
	TestTrue(TEXT("the bay deck is solid"), FCraftCollision::ProbeBox(Dread, BayCenter - FVector(0, 0, Half.Z + 1.0), 0.5, Away, Closeness));
	TestTrue(TEXT("the bay roof is solid"), FCraftCollision::ProbeBox(Dread, BayCenter + FVector(0, 0, Half.Z + 1.0), 0.5, Away, Closeness));
	TestTrue(TEXT("the inner wall is solid"), FCraftCollision::ProbeBox(Dread, BayCenter + FVector(0, Half.Y + 1.0, 0), 0.5, Away, Closeness));
	// Fore and aft of the door the side of the hull is solid: the only way in is through the door.
	TestTrue(TEXT("forward of the bay is solid hull"), FCraftCollision::ProbeBox(Dread, FVector(BayCenter.X + Half.X + 10.0, BayCenter.Y, BayCenter.Z), 0.5, Away, Closeness));
	TestTrue(TEXT("aft of the bay is solid hull"), FCraftCollision::ProbeBox(Dread, FVector(BayCenter.X - Half.X - 10.0, BayCenter.Y, BayCenter.Z), 0.5, Away, Closeness));

	// A shot in through the door carries on to the far wall, so the door is really open.
	double Distance; FVector Point;
	const bool bHit = FProjectileSystem::SweepUnit(Dread, Dread.TransformPoint(Door - FVector(0, 10, 0)), FVector(0, 200, 0), 1.0, Distance, Point);
	TestTrue(TEXT("a shot enters the open bay door"), bHit);
	if (bHit) TestTrue(TEXT("and carries deep to the back wall, not stopped at the door"), Point.Y > BayCenter.Y);
	return true;
}

// --- Openings ---

// The dreadnought's hangar opening resolves to a real rectangle on the open port mouth, derived from the hangar
// hardpoint and the collision-box cavity, no authored data needed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarOpeningTest, "SUI.Opening.DreadnoughtHasAHangarOpening", SUI_TEST_FLAGS)
bool FSuiHangarOpeningTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Dread = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Sep, FVector::ZeroVector, FQuat::Identity);

	FResolvedOpening Opening;
	if (!TestTrue(TEXT("a hangar opening resolves"), World.ResolveOpening(Dread, FName(TEXT("hangar")), Opening))) return false;
	TestTrue(FString::Printf(TEXT("the mouth has a real size (%.0f x %.0f m)"), Opening.HalfSize.X * 2, Opening.HalfSize.Y * 2), Opening.HalfSize.X > 10.0 && Opening.HalfSize.Y > 10.0);
	TestTrue(TEXT("the normal points outward from the hull"), FVector::DotProduct(Opening.Normal, (Opening.Center - Dread.Position).GetSafeNormal()) > 0.5);
	TestTrue(TEXT("the across/up axes are perpendicular to the normal"), FMath::Abs(FVector::DotProduct(Opening.Normal, Opening.TangentU)) < 0.01 && FMath::Abs(FVector::DotProduct(Opening.Normal, Opening.TangentV)) < 0.01);

	// A point set in from the mouth is open bay, not solid hull, so a craft can fly in and sit there.
	FVector Away; double Closeness;
	const FVector JustInside = Opening.Center - Opening.Normal * 30.0;
	TestFalse(TEXT("inside the mouth is open bay"), FCraftCollision::ProbeBox(Dread, Dread.InverseTransformPoint(JustInside), 3.0, Away, Closeness));
	return true;
}

// A berth is picked clear of craft already parked in the bay.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBerthAvoidsParkedTest, "SUI.Boarding.BerthAvoidsParkedCraft", SUI_TEST_FLAGS)
bool FSuiBerthAvoidsParkedTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Mine = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit& Incoming = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Sep, U(0, 0, -2000), FQuat::Identity);

	FVector EmptySeat; FQuat Rotation;
	if (!TestTrue(TEXT("a berth resolves in the empty bay"), World.FindBerth(Incoming, Mine, EmptySeat, Rotation))) return false;

	// Park a craft exactly where the empty-bay berth would be. The next berth must dodge it.
	FSimUnit& Parked = *World.SpawnUnit(Ship(TEXT("ship.transport.shuttle")), Sep, EmptySeat, FQuat::Identity);
	FVector Seat2;
	if (!TestTrue(TEXT("a berth still resolves with a craft parked"), World.FindBerth(Incoming, Mine, Seat2, Rotation))) return false;

	const double Clear = FVector::Distance(Seat2, Parked.Position);
	TestTrue(FString::Printf(TEXT("the new berth clears the parked craft (%.0f m, need > %.0f)"), Clear, (double)(Incoming.BoundingRadius() + Parked.BoundingRadius())),
		Clear > Incoming.BoundingRadius() + Parked.BoundingRadius());
	return true;
}

// A boarding craft is never exempt from its target's hull: it flies through the opening or gets pushed out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTargetHullSolidTest, "SUI.Boarding.TargetHullStaysSolid", SUI_TEST_FLAGS)
bool FSuiTargetHullSolidTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Mine = *World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit& Carrier = *World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Sep, U(900, 0, 600), FQuat::Identity);
	FSimUnit* Craft = World.LaunchBoardingCraft(Carrier, Mine);
	if (!TestNotNull(TEXT("a boarding craft launched"), Craft)) return false;

	TestFalse(TEXT("the boarding craft is NOT exempt from its target's hull in flight"), World.Collision.IgnoresForLanding(*Craft, Mine));
	TestFalse(TEXT("...and the reverse is not exempt either"), World.Collision.IgnoresForLanding(Mine, *Craft));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHullGroupsExactTest, "SUI.Collision.DetailedHullsSkipFarBoxesWithoutChangingAnyResult", SUI_TEST_FLAGS)
bool FSuiHullGroupsExactTest::RunTest(const FString& Parameters)
{
	// Hulls are fitted closely to their models, hundreds of boxes. Hit and contact tests skip whole groups of boxes that
	// cannot be touched. That must never change an answer: compare against the same hull with no groups, every box.
	FSimRandom Random(4242);
	int32 Ships = 0;
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || Definition->CollisionBoxes.Num() < 50) continue;
		++Ships;
		TestTrue(*(Definition->Id.ToString() + TEXT(": its boxes are grouped")), Definition->HasCollisionGroups());
		FShipDefinition Plain = *Definition;
		Plain.CollisionGroups.Reset();
		FVector Min, Max;
		Definition->PartBounds(Min, Max);
		int32 Mismatch = 0;
		for (int32 i = 0; i < 2000; ++i)
		{
			const FVector P(FMath::Lerp(Min.X, Max.X, Random.NextFloat()), FMath::Lerp(Min.Y, Max.Y, Random.NextFloat()), FMath::Lerp(Min.Z, Max.Z, Random.NextFloat()));
			if (Definition->PointInAnyPart(P) != Plain.PointInAnyPart(P)) ++Mismatch;
		}
		TestEqual(*(Definition->Id.ToString() + TEXT(": point-in-hull agrees with checking every box")), Mismatch, 0);

		// Hull against hull and shots, at random poses near each other.
		FSimWorld World(Content());
		FSimUnit& A = *World.SpawnUnit(*Definition, Rep, FVector::ZeroVector, FQuat::Identity);
		FSimUnit& B = *World.SpawnUnit(Ship(TEXT("ship.corvette.cr90")), Sep, FVector::ZeroVector, FQuat::Identity);
		FSimWorld PlainWorld(Content());
		FSimUnit& PA = *PlainWorld.SpawnUnit(Plain, Rep, FVector::ZeroVector, FQuat::Identity);
		FShipDefinition PlainB = Ship(TEXT("ship.corvette.cr90"));
		PlainB.CollisionGroups.Reset();
		FSimUnit& PB = *PlainWorld.SpawnUnit(PlainB, Sep, FVector::ZeroVector, FQuat::Identity);
		int32 DepthMismatch = 0, ShotMismatch = 0;
		for (int32 i = 0; i < 20; ++i) // every-box comparisons are slow on detailed hulls: a handful of poses is enough
		{
			const FVector Position(FMath::Lerp(Min.X, Max.X, Random.NextFloat()), FMath::Lerp(Min.Y, Max.Y, Random.NextFloat()), FMath::Lerp(Min.Z, Max.Z, Random.NextFloat()));
			const FQuat Rotation = UEuler(Random.NextFloat() * 360.0 - 180.0, Random.NextFloat() * 180.0 - 90.0, Random.NextFloat() * 360.0 - 180.0);
			B.Position = PB.Position = Position;
			B.Rotation = PB.Rotation = Rotation;
			FVector D1, D2;
			double Depth1 = 0.0, Depth2 = 0.0;
			bool bDeep1 = false, bDeep2 = false;
			const bool b1 = FCraftCollision::ComputePenetration(A, B, D1, Depth1, &bDeep1);
			const bool b2 = FCraftCollision::ComputePenetration(PA, PB, D2, Depth2, &bDeep2);
			// Shallow contacts must agree exactly. Two hulls far into each other stop the search early, bounded work, and
			// are pushed apart whole, so there both must only agree that they overlap and are deeply interlocked.
			if (bDeep1 || bDeep2) { if (b1 != b2 || bDeep1 != bDeep2) ++DepthMismatch; }
			else if (b1 != b2 || (b1 && !FMath::IsNearlyEqual(Depth1, Depth2, 1e-6))) ++DepthMismatch;
			const FVector Start = Position + FVector(Random.NextFloat() - 0.5, Random.NextFloat() - 0.5, Random.NextFloat() - 0.5) * 2000.0;
			double S1 = 0.0, S2 = 0.0;
			FVector H1, H2;
			const bool h1 = FProjectileSystem::SweepUnit(A, Start, Position - Start, 0.5, S1, H1);
			const bool h2 = FProjectileSystem::SweepUnit(PA, Start, Position - Start, 0.5, S2, H2);
			if (h1 != h2 || (h1 && !FMath::IsNearlyEqual(S1, S2, 1e-6))) ++ShotMismatch;
		}
		TestEqual(*(Definition->Id.ToString() + TEXT(": hull-against-hull contacts agree")), DepthMismatch, 0);
		TestEqual(*(Definition->Id.ToString() + TEXT(": shots agree")), ShotMismatch, 0);
	}
	TestTrue(FString::Printf(TEXT("detailed hulls were checked (%d)"), Ships), Ships >= 10);
	return true;
}

#endif
