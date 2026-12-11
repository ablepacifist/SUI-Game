#include "SuiTestUtils.h"
#include "CraftCollision.h"
#include "SimSquadron.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Every carrier's hangar is a hollow in its hull where its model has one. Craft start inside, are flung out through the
// door and come home through it. These tests check, tick by tick, that no craft ever overlaps its carrier's hull.

namespace
{
	/** How deep Craft's solid shape is inside Ship's solid hull right now, 0 = not touching. */
	double DepthInHull(const FSimUnit& Craft, const FSimUnit& Ship)
	{
		FVector Direction;
		double Depth = 0.0;
		return FCraftCollision::ComputePenetration(Craft, Ship, Direction, Depth) ? FMath::Max(0.0, Depth) : 0.0;
	}

	/** The deepest any craft of the carrier's squadrons sits in the carrier's hull this tick. When that beats
	 *  *InOutRecord, OutWhere says what that craft was doing and where it was relative to the bay mouth. */
	double WorstSquadronDepth(const FSimUnit& Carrier, double* InOutRecord = nullptr, FString* OutWhere = nullptr)
	{
		double Worst = 0.0;
		if (Carrier.Hangar == nullptr) return Worst;
		for (const FSimSquadron* Squadron : Carrier.Hangar->GetActiveSquadrons())
		{
			for (const FSimUnit* Craft : Squadron->GetMembers())
			{
				const double Depth = DepthInHull(*Craft, Carrier);
				Worst = FMath::Max(Worst, Depth);
				if (InOutRecord != nullptr && OutWhere != nullptr && Depth > *InOutRecord)
				{
					*InOutRecord = Depth;
					FResolvedBay Bay;
					Carrier.Hangar->GetBay(Bay);
					const FVector From = Craft->Position - Bay.Mouth.Center;
					*OutWhere = FString::Printf(TEXT("squadron state %d, dock phase %d, %.1f m out from the mouth plane, %.1f / %.1f m off its centre (frame %.1f / %.1f), %.0f m/s"),
						static_cast<int32>(Squadron->GetState()), static_cast<int32>(Craft->DockPhase), FVector::DotProduct(From, Bay.Mouth.Normal),
						FMath::Abs(FVector::DotProduct(From, Bay.Mouth.TangentU)), FMath::Abs(FVector::DotProduct(From, Bay.Mouth.TangentV)),
						Bay.Mouth.HalfSize.X, Bay.Mouth.HalfSize.Y, Craft->GetVelocity().Size());
				}
			}
		}
		return Worst;
	}

	/** Touching is fine, a craft resting against a wall. This much overlap is being inside solid hull. */
	constexpr double Overlap = 0.5;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarBayCarvedTest, "SUI.Hangar.EveryCarrierHasARealBayWhereItsModelHasOneThatItsCraftFit", SUI_TEST_FLAGS)
bool FSuiHangarBayCarvedTest::RunTest(const FString& Parameters)
{
	int32 Carriers = 0;
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || Definition->HangarCapacity <= 0) continue;
		++Carriers;
		const FString Name = Definition->Id.ToString();
		FSimWorld World(Content());
		FSimUnit* Carrier = World.SpawnUnit(*Definition, Rep, FVector(1000, 2000, 3000), UEuler(20, 50, 10)); // any pose: the bay rides the hull
		if (!TestNotNull(*(Name + TEXT(" spawns")), Carrier) || !TestNotNull(*(Name + TEXT(" has a hangar")), Carrier->Hangar.Get())) continue;
		Carrier->Hangar->bAutoLaunch = false;

		FResolvedBay Bay;
		if (!TestTrue(*(Name + TEXT(": its hull has a real hangar bay (a hollow behind the opening)")), Carrier->Hangar->GetBay(Bay))) continue;

		// Wherever the model has it: most are belly bays, but the Mon Cal ships have side hangars.
		TestTrue(*(Name + TEXT(": the bay was placed on the model (an authored hangarBay), so it gets entrance lights")), Definition->HangarBay.IsSet());
		// The bay is hollow and the hull round it is solid.
		TestFalse(*(Name + TEXT(": the middle of the bay is open space")), FSimWorld::IsInsideHull(*Carrier, Bay.Mouth.Center - Bay.Mouth.Normal * (Bay.Depth * 0.5)));
		// The bay has a ceiling: open just inside the door and solid a little past the ceiling ResolveBay measured.
		TestFalse(*(Name + TEXT(": open just inside the mouth")), FSimWorld::IsInsideHull(*Carrier, Bay.Mouth.Center - Bay.Mouth.Normal * FMath::Max(2.0, Bay.Depth - 4.0)));
		TestTrue(*(Name + TEXT(": the bay has a solid ceiling (does not run through the hull)")), FSimWorld::IsInsideHull(*Carrier, Bay.Mouth.Center - Bay.Mouth.Normal * (Bay.Depth + 2.0)));
		TestFalse(*(Name + TEXT(": nothing blocks the mouth")), FSimWorld::IsInsideHull(*Carrier, Bay.Mouth.Center + Bay.Mouth.Normal * 3.0));
		UE_LOG(LogTemp, Display, TEXT("SUIHANGAR %-26s mouth %.0f x %.0f m, %.0f m deep"), *Name, Bay.Mouth.HalfSize.X * 2.0, Bay.Mouth.HalfSize.Y * 2.0, Bay.Depth);

		// Every squadron it carries has launch lanes that fit, clear of the hull end to end. A boarding shuttle is
		// bigger than a fighter and only launched from a few ships. The Venator's shuttle fit is its own test.
		auto CheckLanes = [&](const FShipDefinition& Craft, int32 Count, const FString& What)
		{
			TArray<FVector> Starts, Exits;
			FQuat Rotation;
			if (!TestTrue(FString::Printf(TEXT("%s: the bay has launch lanes for %s (%d craft)"), *Name, *What, Count), Carrier->Hangar->GetLaunchLanes(Craft, Count, Starts, Exits, Rotation))) return;
			const FVector Half(Craft.LengthMeters * 0.5, Craft.WidthMeters * 0.5, Craft.HeightMeters * 0.5);
			bool bClear = true;
			for (int32 i = 0; i < Starts.Num() && bClear; ++i)
			{
				for (int32 Step = 0; Step <= 20 && bClear; ++Step)
				{
					const FVector Centre = FMath::Lerp(Starts[i], Exits[i], Step / 20.0);
					for (int32 Corner = 0; Corner < 8 && bClear; ++Corner)
					{
						const FVector Local(Corner & 1 ? Half.X : -Half.X, Corner & 2 ? Half.Y : -Half.Y, Corner & 4 ? Half.Z : -Half.Z);
						bClear = !FSimWorld::IsInsideHull(*Carrier, Centre + Rotation.RotateVector(Local));
					}
				}
			}
			TestTrue(FString::Printf(TEXT("%s: every lane for %s runs clear of the hull from its start to outside the mouth"), *Name, *What), bClear);
		};
		for (const FName& SquadronId : Definition->HangarSquadronIds)
		{
			const FSquadronDefinition* Squadron = Content().Find<FSquadronDefinition>(SquadronId);
			if (TestNotNull(*(Name + TEXT(": squadron type")), Squadron) && Squadron->Craft != nullptr) CheckLanes(*Squadron->Craft, Squadron->SquadronSize, SquadronId.ToString());
		}
	}
	TestTrue(FString::Printf(TEXT("the content has carriers to check (%d)"), Carriers), Carriers >= 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarLaunchFromBayTest, "SUI.Hangar.SquadronsLaunchFromInsideTheBayAndNeverTouchTheHull", SUI_TEST_FLAGS)
bool FSuiHangarLaunchFromBayTest::RunTest(const FString& Parameters)
{
	// Each carrier, UNDER WAY and turning - the hard case: the bay is moving, launches every squadron type it carries.
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || Definition->HangarCapacity <= 0) continue;
		const FString Name = Definition->Id.ToString();
		FSimWorld World(Content());
		FSimUnit* Carrier = World.SpawnUnit(*Definition, Rep, FVector::ZeroVector, FQuat::Identity);
		if (!TestNotNull(*(Name + TEXT(" spawns")), Carrier) || Carrier->Hangar == nullptr) continue;
		Carrier->Hangar->bAutoLaunch = false;
		Carrier->SetFireStance(EFireStance::HoldFire);
		World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Carrier->Id, FVector(3000, 3000, 400)));
		Step(World, 12.f); // up to speed and turning
		TestTrue(FString::Printf(TEXT("%s is under way (%.0f m/s)"), *Name, Carrier->GetVelocity().Size()), Carrier->GetVelocity().Size() > 5.0);

		const float HullBefore = Carrier->CurrentHull;
		for (const FSquadronDefinition* Type : Carrier->Hangar->GetSquadronTypes())
		{
			Step(World, Carrier->Definition->LaunchIntervalSeconds + 0.5f);
			FSimSquadron* Squadron = Carrier->Hangar->Launch(Type);
			if (!TestNotNull(*FString::Printf(TEXT("%s launches %s"), *Name, *Type->Id.ToString()), Squadron)) continue;
			const int32 Launched = Squadron->AliveCount(); // a small deck may hold only part of a flight

			FResolvedBay Bay;
			Carrier->Hangar->GetBay(Bay);
			int32 InBay = 0;
			for (const FSimUnit* Craft : Squadron->GetMembers())
			{
				const FVector From = Craft->Position - Bay.Mouth.Center;
				const bool bBehindMouth = FVector::DotProduct(From, Bay.Mouth.Normal) < 0.0;
				const bool bInFrame = FMath::Abs(FVector::DotProduct(From, Bay.Mouth.TangentU)) < Bay.Mouth.HalfSize.X
					&& FMath::Abs(FVector::DotProduct(From, Bay.Mouth.TangentV)) < Bay.Mouth.HalfSize.Y;
				// Behind the door, or parked on the deck of the room behind it.
				const bool bOnDeck = Definition->HangarBay.RoomContains(Carrier->InverseTransformPoint(Craft->Position), -0.6);
				InBay += (bBehindMouth && bInFrame) || bOnDeck ? 1 : 0;
			}
			TestEqual(*FString::Printf(TEXT("%s: every %s craft starts inside the bay"), *Name, *Type->Id.ToString()), InBay, Squadron->AliveCount());

			double Worst = 0.0;
			// A craft knocked while leaving: still in the door, or within two seconds of being let go. After that it's
			// flying with its squadron beside a turning carrier, which isn't the launch.
			TMap<FSimEntityId, int32> LetGo;
			TSet<FSimEntityId> Knocked;
			int32 Tick = 0;
			const FDelegateHandle Hits = World.Events.OnUnitDamaged.AddLambda([&](const FUnitDamagedEvent& E)
			{
				const FSimUnit* Victim = World.FindUnit(E.TargetId);
				if (Victim == nullptr || !Squadron->GetMembers().Contains(Victim)) return;
				const int32* At = LetGo.Find(E.TargetId);
				if (At != nullptr && Tick - *At > 60) return;
				Knocked.Add(E.TargetId);
				const FSimUnit* By = World.FindUnit(E.AttackerId);
				const FVector Where = Carrier->InverseTransformPoint(Victim->Position);
				UE_LOG(LogTemp, Display, TEXT("SUIKNOCK %s: craft %u hit for %.0f by %s, dock phase %d, at (%.0f %.0f %.0f) in the carrier's frame"), *Name, E.TargetId.Value, E.DamageAmount,
					By && By->Definition ? *By->Definition->Id.ToString() : TEXT("nothing"), static_cast<int32>(Victim->DockPhase), Where.X, Where.Y, Where.Z);
			});
			// Until every craft has left the door, and a second more.
			int32 Released = -1;
			for (; Tick < 30 * 22 && (Released < 0 || Tick < Released + 30); ++Tick)
			{
				World.Step();
				Worst = FMath::Max(Worst, WorstSquadronDepth(*Carrier));
				for (const FSimUnit* Craft : Squadron->GetMembers()) { if (!Craft->IsDockingOrDocked() && !LetGo.Contains(Craft->Id)) LetGo.Add(Craft->Id, Tick); }
				if (Released < 0 && LetGo.Num() == Squadron->AliveCount()) Released = Tick;
			}
			World.Events.OnUnitDamaged.Remove(Hits);
			TestTrue(FString::Printf(TEXT("%s: %s never overlap the carrier's hull on the way out (worst %.2f m)"), *Name, *Type->Id.ToString(), Worst), Worst < Overlap);
			TestEqual(*FString::Printf(TEXT("%s: all %s craft survive the launch"), *Name, *Type->Id.ToString()), Squadron->AliveCount(), Launched);
			int32 Free = 0;
			const int32 Damaged = Knocked.Num();
			for (const FSimUnit* Craft : Squadron->GetMembers()) Free += Craft->IsDockingOrDocked() ? 0 : 1;
			TestEqual(*FString::Printf(TEXT("%s: all %s craft are flying free"), *Name, *Type->Id.ToString()), Free, Squadron->AliveCount());
			TestEqual(*FString::Printf(TEXT("%s: no %s craft was damaged leaving"), *Name, *Type->Id.ToString()), Damaged, 0);
		}
		TestEqual(*(Name + TEXT(": the carrier's hull took no knocks from its own craft")), Carrier->CurrentHull, HullBefore);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarReturnThroughMouthTest, "SUI.Hangar.SquadronsComeHomeThroughTheBayMouth", SUI_TEST_FLAGS)
bool FSuiHangarReturnThroughMouthTest::RunTest(const FString& Parameters)
{
	// Squadrons are sent far off in each direction - above, ahead, astern, abeam, below - and then ordered home. Every
	// craft must dock without ever being inside the hull.
	struct FWay { const TCHAR* Name; FVector Local; };
	const FWay Ways[] = {
		{ TEXT("overhead"), FVector(0, 0, 1) },
		{ TEXT("dead ahead"), FVector(1, 0, 0) },
		{ TEXT("dead astern"), FVector(-1, 0, 0) },
		{ TEXT("the starboard beam"), FVector(0, 1, 0) },
		{ TEXT("below"), FVector(0, 0, -1) },
	};
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || Definition->HangarCapacity <= 0) continue;
		for (const FWay& Way : Ways)
		{
			const FString Name = FString::Printf(TEXT("%s from %s"), *Definition->Id.ToString(), Way.Name);
			FSimWorld World(Content());
			FSimUnit* Carrier = World.SpawnUnit(*Definition, Rep, FVector::ZeroVector, FQuat::Identity);
			if (!TestNotNull(*(Name + TEXT(" spawns")), Carrier) || Carrier->Hangar == nullptr) continue;
			Carrier->Hangar->bAutoLaunch = false;
			const int32 Reserves = Carrier->Hangar->GetReserves();
			const float HullBefore = Carrier->CurrentHull;
			FResolvedBay Bay;
			if (!TestTrue(*(Name + TEXT(": has a bay")), Carrier->Hangar->GetBay(Bay))) continue;

			const FSquadronDefinition* Type = Carrier->Hangar->GetSquadronTypes().Num() > 0 ? Carrier->Hangar->GetSquadronTypes()[0] : nullptr;
			Step(World, 1.f); // the first flight is brought up to the deck
			FSimSquadron* Squadron = Type ? Carrier->Hangar->Launch(Type) : nullptr;
			if (!TestNotNull(*(Name + TEXT(": launches a squadron")), Squadron)) continue;
			const int32 Size = Squadron->AliveCount();
			Squadron->OrderPatrol(Carrier->TransformPoint(Way.Local * 1500.0), true);
			// If a craft is lost on the way, say how and where, relative to the carrier, so a failure points at the cause.
			FString Losses;
			World.Events.OnUnitDestroyed.AddLambda([&](const FUnitDestroyedEvent& E)
			{
				const FSimUnit* Unit = World.FindUnit(E.EntityId);
				const FSimUnit* Other = World.FindUnit(E.KillerId);
				if (Unit == nullptr) return;
				const FVector LocalPoint = Carrier->InverseTransformPoint(Unit->Position);
				Losses += FString::Printf(TEXT("[%s lost at tick %u at (%.0f, %.0f, %.0f) by %s] "), *Unit->Definition->Id.ToString(), E.Tick, LocalPoint.X, LocalPoint.Y, LocalPoint.Z,
					Other ? *Other->Definition->Id.ToString() : TEXT("nothing"));
			});

			double Worst = 0.0, Record = 0.0;
			FString Where = TEXT("-");
			for (int32 i = 0; i < 30 * 25; ++i)
			{
				World.Step();
				Worst = FMath::Max(Worst, WorstSquadronDepth(*Carrier, &Record, &Where));
			}
			TestEqual(*(Name + TEXT(": the squadron is all out there ") + Losses), Squadron->AliveCount(), Size);
			Squadron->OrderReturnToHangar();
			int32 Ticks = 0;
			for (; Ticks < 30 * 200 && !Squadron->IsWipedOut(); ++Ticks)
			{
				World.Step();
				Worst = FMath::Max(Worst, WorstSquadronDepth(*Carrier, &Record, &Where));
			}
			TestTrue(FString::Printf(TEXT("%s: every craft came home and docked (%d still out after %.0f s)"), *Name, Squadron->AliveCount(), Ticks / 30.0), Squadron->IsWipedOut());
			TestTrue(FString::Printf(TEXT("%s: none was ever inside the hull, out or home (worst %.2f m: %s)"), *Name, Worst, *Where), Worst < Overlap);
			TestEqual(*(Name + TEXT(": the hangar slot is free again")), Carrier->Hangar->GetActiveSquadrons().Num(), 0);
			if (Reserves >= 0) TestEqual(*(Name + TEXT(": the squadron is back in the reserve")), Carrier->Hangar->GetReserves(), Reserves);
			TestEqual(*(Name + TEXT(": the carrier's hull took no knocks from its own craft")), Carrier->CurrentHull, HullBefore);
			UE_LOG(LogTemp, Display, TEXT("SUIHANGAR %-52s %d craft home in %3.0f s, worst hull overlap %.2f m"), *Name, Size, Ticks / 30.0, Worst);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarShuttleLaunchTest, "SUI.Hangar.BoardingShuttleLeavesThroughTheBayMouth", SUI_TEST_FLAGS)
bool FSuiHangarShuttleLaunchTest::RunTest(const FString& Parameters)
{
	// The Venator's boarding shuttle starts inside its belly bay and is flung out through the door.
	FSimWorld World(Content());
	FSimUnit* Carrier = World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Sep, FVector(700, 0, 1000), UEuler(0, 180, 0));
	FSimUnit* Target = World.SpawnUnit(Ship(TEXT("ship.battleship.dreadnought")), Rep, FVector(0, 0, -400), FQuat::Identity);
	if (!TestNotNull(TEXT("carrier"), Carrier) || !TestNotNull(TEXT("target"), Target) || !TestNotNull(TEXT("carrier hangar"), Carrier->Hangar.Get())) return false;
	Carrier->Hangar->bAutoLaunch = false;
	Carrier->SetFireStance(EFireStance::HoldFire);
	Target->SetFireStance(EFireStance::HoldFire);

	FResolvedBay Bay;
	if (!TestTrue(TEXT("the Venator has a real bay"), Carrier->Hangar->GetBay(Bay))) return false;
	FSimUnit* Shuttle = World.LaunchBoardingCraft(*Carrier, *Target);
	if (!TestNotNull(TEXT("a boarding shuttle launches"), Shuttle)) return false;

	const FVector From = Shuttle->Position - Bay.Mouth.Center;
	TestTrue(TEXT("it starts inside the bay, behind the mouth"), FVector::DotProduct(From, Bay.Mouth.Normal) < 0.0);
	const double OutOfTheMouth = FVector::DotProduct(Shuttle->Forward(), Bay.Mouth.Normal);
	const double OutOfTheBelly = FVector::DotProduct(Shuttle->Forward(), -Carrier->Up());
	TestTrue(FString::Printf(TEXT("it points straight out of the belly hangar (out of the mouth %.2f, down %.2f)"), OutOfTheMouth, OutOfTheBelly), OutOfTheMouth > 0.95 && OutOfTheBelly > 0.95);
	TestFalse(TEXT("it starts in open space inside the bay, not inside solid hull"), FSimWorld::IsInsideHull(*Carrier, Shuttle->Position));

	double Worst = 0.0;
	bool bWentOutTheMouth = false;
	for (int32 i = 0; i < 30 * 10; ++i)
	{
		const double AlongBefore = FVector::DotProduct(Shuttle->Position - Bay.Mouth.Center, Bay.Mouth.Normal);
		World.Step();
		if (!Shuttle->IsAlive()) break;
		Carrier->Hangar->GetBay(Bay);
		const FVector Now = Shuttle->Position - Bay.Mouth.Center;
		const double AlongNow = FVector::DotProduct(Now, Bay.Mouth.Normal);
		if (AlongBefore < 0.0 && AlongNow >= 0.0)
		{
			// The tick it crosses the mouth plane: it must be inside the mouth's frame.
			bWentOutTheMouth = FMath::Abs(FVector::DotProduct(Now, Bay.Mouth.TangentU)) < Bay.Mouth.HalfSize.X
				&& FMath::Abs(FVector::DotProduct(Now, Bay.Mouth.TangentV)) < Bay.Mouth.HalfSize.Y;
		}
		Worst = FMath::Max(Worst, DepthInHull(*Shuttle, *Carrier));
	}
	TestTrue(TEXT("it left through the bay mouth"), bWentOutTheMouth);
	TestTrue(FString::Printf(TEXT("it never overlapped its carrier's hull (worst %.2f m)"), Worst), Worst < Overlap);
	TestTrue(TEXT("it is alive, undamaged and flying free"), Shuttle->IsAlive() && !Shuttle->IsDockingOrDocked() && Shuttle->CurrentHull >= Shuttle->GetMaxHull());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarCarveTest, "SUI.Hangar.CarvingABayLeavesTheRestOfTheHullSolid", SUI_TEST_FLAGS)
bool FSuiHangarCarveTest::RunTest(const FString& Parameters)
{
	// A plain 100 x 60 x 40 box with a 30 x 20 x 10 bay cut into its port side.
	FShipDefinition Definition = BoxFrigate();
	Definition.Id = TEXT("ship.test.carved");
	Definition.LengthMeters = 100.f;
	Definition.WidthMeters = 60.f;
	Definition.HeightMeters = 40.f;
	Definition.CollisionBoxes.Reset();
	Definition.HangarBay.Center = FVector(0, -20, 0);
	Definition.HangarBay.HalfExtent = FVector(15, 10, 5);
	Definition.HangarBay.Open = FVector(0, -1, 0);
	Definition.CarveHangarBay();
	const int32 Boxes = Definition.CollisionBoxes.Num();
	TestTrue(FString::Printf(TEXT("the hull is now several boxes round the bay (%d)"), Boxes), Boxes >= 4 && Boxes <= 6);
	Definition.CarveHangarBay();
	TestEqual(TEXT("carving again changes nothing"), Definition.CollisionBoxes.Num(), Boxes);

	auto Solid = [&Definition](const FVector& P)
	{
		for (const FCollisionBox& Box : Definition.CollisionBoxes)
		{
			const FVector D = (P - Box.Center).GetAbs();
			if (D.X <= Box.HalfExtent.X && D.Y <= Box.HalfExtent.Y && D.Z <= Box.HalfExtent.Z) return true;
		}
		return false;
	};
	TestFalse(TEXT("the bay is hollow"), Solid(FVector(0, -20, 0)));
	TestFalse(TEXT("the mouth is cut right through the skin"), Solid(FVector(0, -29.9, 0)));
	TestTrue(TEXT("floor under the bay"), Solid(FVector(0, -20, -8)));
	TestTrue(TEXT("roof over the bay"), Solid(FVector(0, -20, 8)));
	TestTrue(TEXT("wall ahead of the bay"), Solid(FVector(20, -20, 0)));
	TestTrue(TEXT("wall astern of the bay"), Solid(FVector(-20, -20, 0)));
	TestTrue(TEXT("hull behind the bay"), Solid(FVector(0, -5, 0)));
	TestTrue(TEXT("the far side of the ship is untouched"), Solid(FVector(0, 25, 0)));
	// Nothing was added or lost: the pieces' volume is the box's minus the bay's.
	double Volume = 0.0;
	for (const FCollisionBox& Box : Definition.CollisionBoxes) Volume += 8.0 * Box.HalfExtent.X * Box.HalfExtent.Y * Box.HalfExtent.Z;
	TestEqual(TEXT("volume = hull minus bay"), Volume, 100.0 * 60.0 * 40.0 - 30.0 * 20.0 * 10.0, 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarRoomDoorTest, "SUI.Hangar.ADoorLeadsIntoARoomWithADeckAroundIt", SUI_TEST_FLAGS)
bool FSuiHangarRoomDoorTest::RunTest(const FString& Parameters)
{
	// A plain 200 x 100 x 60 box with a 80 x 60 x 30 room in its belly, behind a 20 x 24 door. The door sits off the
	// room's centre, toward the bow, so the deck runs aft of it.
	FShipDefinition Definition = BoxFrigate();
	Definition.Id = TEXT("ship.test.room");
	Definition.LengthMeters = 200.f;
	Definition.WidthMeters = 100.f;
	Definition.HeightMeters = 60.f;
	Definition.CollisionBoxes.Reset();
	Definition.HangarBay.Center = FVector(0, 0, -5);
	Definition.HangarBay.HalfExtent = FVector(40, 30, 15);
	Definition.HangarBay.Open = FVector(0, 0, -1);
	Definition.HangarBay.MouthHalfExtent = FVector(10, 12, 0);
	Definition.HangarBay.MouthOffset = FVector(25, 0, 0);
	Definition.CarveHangarBay();
	auto Solid = [&Definition](const FVector& P) { return Definition.PointInAnyPart(P); };
	TestTrue(TEXT("it is a room behind a door"), Definition.HangarBay.HasMouth());
	TestFalse(TEXT("the room is hollow"), Solid(FVector(0, 0, -5)));
	TestFalse(TEXT("the doorway is cut through the skin"), Solid(FVector(25, 0, -25)));
	TestTrue(TEXT("a deck round the door: solid under the room aft of the door"), Solid(FVector(-20, 0, -22)));
	TestTrue(TEXT("and beside it"), Solid(FVector(25, 20, -22)));
	TestTrue(TEXT("the room has a roof"), Solid(FVector(0, 0, 12)));
	TestTrue(TEXT("and walls"), Solid(FVector(0, 33, -5)));
	TestTrue(TEXT("the hull past the room is untouched"), Solid(FVector(60, 0, -5)));
	TestEqual(TEXT("the door meets the outside of the hull at its belly"), Definition.HangarBay.MouthCenterLocal(), FVector(25, 0, -30), 0.01);

	// The opening the game uses IS that door: centre, facing, size.
	FSimWorld World(Content());
	FSimUnit& Hull = *World.SpawnUnit(Definition, Rep, FVector(100, 200, 300), UEuler(10, 30, 0));
	FResolvedOpening Opening;
	if (!TestTrue(TEXT("the door resolves as the hangar opening"), World.ResolveOpening(Hull, FName(TEXT("hangar")), Opening))) return false;
	TestTrue(TEXT("at the door"), Opening.Center.Equals(Hull.TransformPoint(FVector(25, 0, -30)), 0.01));
	TestTrue(TEXT("facing out of the belly"), Opening.Normal.Equals(Hull.TransformDirection(FVector(0, 0, -1)), 1e-4));
	TestTrue(TEXT("the door's size"), FMath::IsNearlyEqual(Opening.HalfSize.X, 10.0) && FMath::IsNearlyEqual(Opening.HalfSize.Y, 12.0));

	// A craft berths ON the deck, inside the room, never over the door's hole.
	FVector SeatW;
	FQuat SeatRotationWorld;
	FSimUnit& Craft = *World.SpawnUnit(Ship(TEXT("ship.fighter.xwing")), Rep, Hull.TransformPoint(FVector(25, 0, -60)), Hull.Rotation);
	if (!TestTrue(TEXT("there is a berth"), World.FindBerth(Craft, Hull, SeatW, SeatRotationWorld))) return false;
	const FVector SeatL = Hull.InverseTransformPoint(SeatW);
	TestTrue(FString::Printf(TEXT("the berth is in the room (%.1f, %.1f, %.1f)"), SeatL.X, SeatL.Y, SeatL.Z), Definition.HangarBay.RoomContains(SeatL));
	TestTrue(TEXT("resting on the deck"), FMath::IsNearlyEqual(SeatL.Z, -20.0 + Craft.Definition->HeightMeters * 0.5 + 0.5, 0.01));
	const bool bOverHole = FMath::Abs(SeatL.X - 25.0) < 10.0 + Craft.Definition->LengthMeters * 0.5 && FMath::Abs(SeatL.Y) < 12.0 + Craft.Definition->WidthMeters * 0.5;
	TestFalse(TEXT("not over the door's hole"), bOverHole);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarEveryDeckTest, "SUI.Hangar.EveryCarrierHasADeckToLandOnInsideItsBay", SUI_TEST_FLAGS)
bool FSuiHangarEveryDeckTest::RunTest(const FString& Parameters)
{
	// "I cannot land in all hangars": every ship with a hangar has a bay ROOM with a deck a fighter can set down on,
	// fully inside the room, that is where a craft can disembark, and its door is open to space.
	int32 Checked = 0;
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || !Definition->HangarBay.IsSet()) continue;
		++Checked;
		const FString Name = Definition->Id.ToString();
		if (!TestTrue(*(Name + TEXT(": its bay is a room behind a door")), Definition->HangarBay.HasMouth())) continue;
		FSimWorld World(Content());
		FSimUnit& Carrier = *World.SpawnUnit(*Definition, Rep, FVector(0, 0, 0), UEuler(15, -40, 5));
		const FVector Door = Carrier.TransformPoint(Definition->HangarBay.MouthCenterLocal());
		const FVector Out = Carrier.TransformDirection(Definition->HangarBay.Open);
		TestFalse(*(Name + TEXT(": the door is open just outside the hull")), FSimWorld::IsInsideHull(Carrier, Door + Out * 2.0));
		TestFalse(*(Name + TEXT(": and just inside it")), FSimWorld::IsInsideHull(Carrier, Door - Out * 2.0));
		for (const TCHAR* CraftId : { TEXT("ship.fighter.xwing"), TEXT("ship.transport.shuttle") })
		{
			const FShipDefinition& CraftDefinition = Ship(CraftId);
			FSimUnit& Craft = *World.SpawnUnit(CraftDefinition, Rep, Door + Out * 80.0, Carrier.Rotation);
			FVector SeatW;
			FQuat SeatRotationWorld;
			const bool bBerth = World.FindBerth(Craft, Carrier, SeatW, SeatRotationWorld);
			const bool bFighter = FCString::Strstr(CraftId, TEXT("fighter")) != nullptr;
			if (bFighter) TestTrue(*(Name + TEXT(": a fighter can set down on its bay deck")), bBerth);
			if (!bBerth) { if (!bFighter) UE_LOG(LogTemp, Display, TEXT("SUIDECK %s: no room on the deck for the boarding shuttle"), *Name); World.DespawnUnit(Craft); continue; }
			const FVector SeatL = Carrier.InverseTransformPoint(SeatW);
			const FQuat RotationLocal = (Carrier.Rotation.Inverse() * SeatRotationWorld).GetNormalized();
			const FVector Half(CraftDefinition.LengthMeters * 0.5, CraftDefinition.WidthMeters * 0.5, CraftDefinition.HeightMeters * 0.5);
			bool bInside = true;
			for (int32 c = 0; c < 8; ++c)
			{
				const FVector Corner(c & 1 ? Half.X : -Half.X, c & 2 ? Half.Y : -Half.Y, c & 4 ? Half.Z : -Half.Z);
				bInside &= Definition->HangarBay.RoomContains(SeatL + RotationLocal.RotateVector(Corner), -0.6);
			}
			TestTrue(FString::Printf(TEXT("%s: the %s's berth is wholly inside the bay room"), *Name, CraftId), bInside);
			Craft.Position = SeatW;
			Craft.Rotation = SeatRotationWorld;
			TestTrue(FString::Printf(TEXT("%s: the %s sits on the deck without touching the hull (%.2f m)"), *Name, CraftId, DepthInHull(Craft, Carrier)), DepthInHull(Craft, Carrier) < Overlap);
			UE_LOG(LogTemp, Display, TEXT("SUIDECK %-28s %-24s berth (%.0f, %.0f, %.0f)"), *Name, CraftId, SeatL.X, SeatL.Y, SeatL.Z);
			World.DespawnUnit(Craft);
		}
	}
	TestTrue(FString::Printf(TEXT("ships with bays were checked (%d)"), Checked), Checked >= 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarBellyBoardingTest, "SUI.Hangar.ABoardingShuttleSetsDownOnABellyBaysDeckWithoutCuttingThroughIt", SUI_TEST_FLAGS)
bool FSuiHangarBellyBoardingTest::RunTest(const FString& Parameters)
{
	// The Venator's bay opens through its BELLY: a boarding shuttle has to fly up through the door into the room and
	// then across onto the deck beside the hole. The set-down path must stay in open space the whole way.
	FSimWorld World(Content());
	FSimUnit* Target = World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Rep, U(0, 0, 0), FQuat::Identity);
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.carrier.venator")), Sep, U(1400, -300, 0), FQuat::Identity);
	if (!TestNotNull(TEXT("target"), Target) || !TestNotNull(TEXT("enemy carrier"), Enemy)) return false;
	Target->FireStance = EFireStance::HoldFire;
	Enemy->FireStance = EFireStance::HoldFire;
	Target->Hangar->bAutoLaunch = false;
	Enemy->Hangar->bAutoLaunch = false;
	FSimUnit* Craft = World.LaunchBoardingCraft(*Enemy, *Target);
	if (!TestNotNull(TEXT("a boarding shuttle launched"), Craft)) return false;
	const FSimEntityId CraftId = Craft->Id;
	double WorstLanding = 0.0;
	FString Where;
	bool bLanded = false;
	for (int32 i = 0; i < 30 * 90 && !bLanded; ++i)
	{
		World.Step();
		FSimUnit* Carrier = World.FindUnit(CraftId);
		if (Carrier == nullptr) break;
		if (Carrier->DockPhase == FSimUnit::EDock::Landing || Carrier->IsDocked())
		{
			const double D = DepthInHull(*Carrier, *Target);
			if (D > WorstLanding)
			{
				WorstLanding = D;
				const FVector Local = Target->InverseTransformPoint(Carrier->Position);
				const FVector Forward = Target->InverseTransformDirection(Carrier->Forward());
				Where = FString::Printf(TEXT("phase %d, progress %.2f, at (%.1f, %.1f, %.1f) in the ship, nose (%.2f, %.2f, %.2f)"),
					static_cast<int32>(Carrier->DockPhase), Carrier->DockLandProgress, Local.X, Local.Y, Local.Z, Forward.X, Forward.Y, Forward.Z);
			}
		}
		if (Carrier->IsDocked() && Carrier->DockShipId == Target->Id) bLanded = true;
	}
	if (!TestTrue(TEXT("the shuttle set down in the Venator's bay"), bLanded)) return false;
	FSimUnit* Carrier = World.FindUnit(CraftId);
	const FVector SeatL = Target->InverseTransformPoint(Carrier->Position);
	TestTrue(TEXT("on the deck inside the bay room"), Target->Definition->HangarBay.RoomContains(SeatL, -0.6));
	TestTrue(FString::Printf(TEXT("its path never went through the deck or walls (worst %.2f m: %s)"), WorstLanding, *Where), WorstLanding < Overlap);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarParkedFlightTest, "SUI.Hangar.CarriersKeepTheirNextFlightAndATransportParkedOnTheDeck", SUI_TEST_FLAGS)
bool FSuiHangarParkedFlightTest::RunTest(const FString& Parameters)
{
	// Every carrier with a bay room has its next squadron parked on the deck, and every ship with an interior a troop
	// transport, so a player can walk up to one and fly it out.
	int32 Checked = 0;
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || !Definition->HangarBay.HasMouth() || (Definition->HangarCapacity <= 0 && Definition->Interior == nullptr)) continue;
		const FString Name = Definition->Id.ToString();
		FSimWorld World(Content());
		FSimUnit* Ship = World.SpawnUnit(*Definition, Rep, FVector::ZeroVector, FQuat::Identity);
		if (!TestNotNull(*(Name + TEXT(" spawns")), Ship)) continue;
		if (Ship->Hangar) Ship->Hangar->bAutoLaunch = false;
		const int32 PopulationBefore = World.Reinforcements.PopulationUsed(Rep);
		Step(World, 1.f);
		++Checked;
		TArray<const FSimUnit*> OnDeck;
		if (Ship->Hangar)
		{
			const FSquadronDefinition* Next = Ship->Hangar->GetNextFlightType();
			if (Next && Next->Craft && FSimWorld::FitsThroughDoor(*Next->Craft, Definition->HangarBay))
			{
				const TArray<FSimUnit*> Flight = Ship->Hangar->GetParkedCraft(Next);
				TestTrue(*FString::Printf(TEXT("%s: its next flight waits on the deck (%d of %d fit)"), *Name, Flight.Num(), Next->SquadronSize), Flight.Num() > 0 && Flight.Num() <= Next->SquadronSize);
				UE_LOG(LogTemp, Display, TEXT("SUIHANGAR %-30s %d of %d %s parked"), *Name, Flight.Num(), Next->SquadronSize, *Next->Craft->Id.ToString());
				OnDeck.Append(Flight);
			}
		}
		// A transport where the bay room and its door can take one.
		const FShipDefinition& Shuttle = SuiTest::Ship(TEXT("ship.transport.shuttle"));
		const FHangarBay& Bay = Definition->HangarBay;
		const bool bRoomForTransport = FSimWorld::FitsThroughDoor(Shuttle, Bay) && Bay.HalfExtent.Z * 2.0 >= Shuttle.HeightMeters + 1.0
			&& ((Bay.HalfExtent.X >= Shuttle.LengthMeters * 0.5 + 1.5 && Bay.HalfExtent.Y >= Shuttle.WidthMeters * 0.5 + 1.5)
				|| (Bay.HalfExtent.Y >= Shuttle.LengthMeters * 0.5 + 1.5 && Bay.HalfExtent.X >= Shuttle.WidthMeters * 0.5 + 1.5));
		if (Definition->Interior != nullptr && bRoomForTransport)
		{
			const FSimUnit* Transport = World.GetDeckTransport(*Ship);
			if (TestNotNull(*(Name + TEXT(": a troop transport is parked")), Transport))
			{
				OnDeck.Add(Transport);
				TestEqual(*(Name + TEXT(": with its squad aboard")), Transport->PassengersAboard, Transport->PassengerCapacity());
			}
		}
		for (const FSimUnit* Craft : OnDeck)
		{
			const FVector Seat = Ship->InverseTransformPoint(Craft->Position);
			TestTrue(*FString::Printf(TEXT("%s: %s sits inside the bay room"), *Name, *Craft->Definition->Id.ToString()), Definition->HangarBay.RoomContains(Seat, -0.6));
			TestTrue(*FString::Printf(TEXT("%s: %s is clear of the hull"), *Name, *Craft->Definition->Id.ToString()), DepthInHull(*Craft, *Ship) < Overlap);
			TestFalse(*FString::Printf(TEXT("%s: %s can't be targeted from outside"), *Name, *Craft->Definition->Id.ToString()), Craft->IsTargetable());
			for (const FSimUnit* Other : OnDeck)
			{
				if (Other == Craft) continue;
				FVector Direction;
				double Depth = 0.0;
				const bool bOverlap = FCraftCollision::ComputePenetration(*Craft, *Other, Direction, Depth) && Depth > Overlap;
				TestFalse(*FString::Printf(TEXT("%s: %s and %s don't overlap"), *Name, *Craft->Definition->Id.ToString(), *Other->Definition->Id.ToString()), bOverlap);
			}
		}
		TestEqual(*(Name + TEXT(": parked craft don't count against the population cap")), World.Reinforcements.PopulationUsed(Rep), PopulationBefore);
	}
	TestTrue(FString::Printf(TEXT("ships with hangars were checked (%d)"), Checked), Checked >= 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarTakeOffTest, "SUI.Hangar.TheParkedFlightTakesOffFromTheDeckThroughTheDoor", SUI_TEST_FLAGS)
bool FSuiHangarTakeOffTest::RunTest(const FString& Parameters)
{
	// What is parked on the deck is what launches: the parked craft become the squadron, lift off one after another, line up
	// with the door and fly out of it without touching the hull. Then the next flight is brought up.
	int32 Checked = 0;
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || Definition->HangarCapacity <= 0 || !Definition->HangarBay.HasMouth()) continue;
		const FString Name = Definition->Id.ToString();
		FSimWorld World(Content());
		FSimUnit* Carrier = World.SpawnUnit(*Definition, Rep, FVector::ZeroVector, FQuat::Identity);
		if (!TestNotNull(*(Name + TEXT(" spawns")), Carrier) || Carrier->Hangar == nullptr) continue;
		Carrier->Hangar->bAutoLaunch = false;
		Carrier->SetFireStance(EFireStance::HoldFire);
		Step(World, 1.f);
		const TArray<FSimUnit*> Parked = Carrier->Hangar->GetParkedCraft(Carrier->Hangar->GetNextFlightType());
		if (Parked.Num() == 0) continue; // this type doesn't fit the door. It launches the old way
		++Checked;
		TSet<FSimEntityId> ParkedIds;
		for (const FSimUnit* Craft : Parked) ParkedIds.Add(Craft->Id);
		const float HullBefore = Carrier->CurrentHull;
		FSimSquadron* Squadron = Carrier->Hangar->Launch(nullptr);
		if (!TestNotNull(*(Name + TEXT(": launches")), Squadron)) continue;
		int32 FromDeck = 0;
		for (const FSimUnit* Craft : Squadron->GetMembers()) FromDeck += ParkedIds.Contains(Craft->Id) ? 1 : 0;
		TestEqual(*(Name + TEXT(": the squadron is the flight that was parked")), FromDeck, Parked.Num());
		TestEqual(*(Name + TEXT(": and nothing else")), Squadron->AliveCount(), Parked.Num());

		double Worst = 0.0, Record = 0.0;
		FString Where = TEXT("-");
		int32 Ticks = 0, ThroughTheDoor = 0;
		TSet<FSimEntityId> Released;
		auto AllOut = [&] { return !Squadron->GetMembers().ContainsByPredicate([](const FSimUnit* Craft) { return Craft->IsDockingOrDocked(); }); };
		for (; Ticks < 30 * 25 && !AllOut(); ++Ticks)
		{
			World.Step();
			Worst = FMath::Max(Worst, WorstSquadronDepth(*Carrier, &Record, &Where));
			// The tick each craft is let go it must be just outside the door, inside its frame.
			FResolvedBay Door;
			Carrier->Hangar->GetBay(Door);
			for (const FSimUnit* Craft : Squadron->GetMembers())
			{
				if (Craft->IsDockingOrDocked() || Released.Contains(Craft->Id)) continue;
				Released.Add(Craft->Id);
				const FVector From = Craft->Position - Door.Mouth.Center;
				const bool bOutside = FVector::DotProduct(From, Door.Mouth.Normal) > 0.0;
				const bool bInFrame = FMath::Abs(FVector::DotProduct(From, Door.Mouth.TangentU)) < Door.Mouth.HalfSize.X + 2.0
					&& FMath::Abs(FVector::DotProduct(From, Door.Mouth.TangentV)) < Door.Mouth.HalfSize.Y + 2.0;
				ThroughTheDoor += bOutside && bInFrame ? 1 : 0;
			}
		}
		TestTrue(FString::Printf(TEXT("%s: every craft is out and flying (after %.1f s)"), *Name, Ticks / 30.0), AllOut());
		TestTrue(FString::Printf(TEXT("%s: none touched the hull taking off (worst %.2f m: %s)"), *Name, Worst, *Where), Worst < Overlap);
		TestEqual(*(Name + TEXT(": all survive")), Squadron->AliveCount(), Parked.Num());
		TestEqual(*(Name + TEXT(": the carrier took no knocks")), Carrier->CurrentHull, HullBefore);
		TestEqual(*(Name + TEXT(": each left through the door")), ThroughTheDoor, Squadron->AliveCount());
		UE_LOG(LogTemp, Display, TEXT("SUIHANGAR %-30s %d craft off the deck and out in %.1f s, worst hull overlap %.2f m"), *Name, Parked.Num(), Ticks / 30.0, Worst);

		Step(World, Definition->LaunchIntervalSeconds + 2.f);
		const FSquadronDefinition* Next = Carrier->Hangar->GetNextFlightType();
		TestTrue(*(Name + TEXT(": the next flight is brought up to the deck")), Next && Carrier->Hangar->GetParkedCraft(Next).Num() > 0);
	}
	TestTrue(FString::Printf(TEXT("carriers were checked (%d)"), Checked), Checked >= 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHangarParkedFacingTheDoorTest, "SUI.Hangar.ParkedCraftFaceTheWayOutAndTakeOffWithoutTurningRound", SUI_TEST_FLAGS)
bool FSuiHangarParkedFacingTheDoorTest::RunTest(const FString& Parameters)
{
	// Climb into any craft parked on any carrier's deck and the way out is in front of you: the hole for a door in the
	// floor or roof, the door itself for a side door. Taking off from there never turns the craft round.
	int32 Checked = 0;
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || !Definition->HangarBay.HasMouth() || (Definition->HangarCapacity <= 0 && Definition->Interior == nullptr)) continue;
		const FString Name = Definition->Id.ToString();
		const FHangarBay& Bay = Definition->HangarBay;
		FSimWorld World(Content());
		FSimUnit* Carrier = World.SpawnUnit(*Definition, Rep, FVector::ZeroVector, FQuat::Identity);
		if (!TestNotNull(*(Name + TEXT(" spawns")), Carrier)) continue;
		if (Carrier->Hangar) Carrier->Hangar->bAutoLaunch = false;
		Step(World, 1.f);
		// Fill the deck so berths on both sides of the door are used, not just the nearest one.
		for (int32 i = 0; i < 6; ++i) World.ParkCraft(*Carrier, SuiTest::Ship(TEXT("ship.fighter.xwing")), /*bFarFromDoor*/ (i % 2) == 1);

		TArray<FSimUnit*> Parked;
		for (FSimUnit* Unit : World.GetUnits())
		{
			if (Unit && Unit->IsAlive() && Unit->IsDocked() && Unit->DockShipId == Carrier->Id) Parked.Add(Unit);
		}
		if (Parked.Num() == 0) continue; // nothing fits this bay
		++Checked;
		const FVector Door = Bay.MouthAxisCenter();
		for (FSimUnit* Craft : Parked)
		{
			const FVector Seat = Craft->DockSeatLocal;
			const FVector Nose = Craft->DockSeatRotation.GetForwardVector();
			const FString Which = FString::Printf(TEXT("%s: %s at (%.0f, %.0f)"), *Name, *Craft->Definition->Id.ToString(), Seat.X, Seat.Y);
			if (Bay.OpenAxis() == 2)
			{
				const FVector2D ToDoor(Door.X - Seat.X, Door.Y - Seat.Y);
				if (ToDoor.Size() < 2.0) continue; // parked right over the hole, any way round is facing it
				TestTrue(*(Which + TEXT(" faces the hole in the deck")), FVector2D::DotProduct(FVector2D(Nose.X, Nose.Y), ToDoor.GetSafeNormal()) > 0.0);
			}
			else
			{
				TestTrue(*(Which + TEXT(" faces the door")), Nose[Bay.OpenAxis()] * Bay.OpenSign() > 0.9);
			}
			// Through a floor door it only has to turn if the door is too narrow for it the way it is parked.
			const FVector Footprint = Craft->DockSeatRotation.RotateVector(FVector(Craft->Definition->LengthMeters, Craft->Definition->WidthMeters, 0.0) * 0.5).GetAbs();
			const bool bFitsAsParked = Bay.OpenAxis() != 2 || (Footprint.X + 1.0 <= Bay.MouthHalfExtent.X && Footprint.Y + 1.0 <= Bay.MouthHalfExtent.Y);
			if (bFitsAsParked && World.BeginTakeOff(*Craft, *Carrier, 0, 0.f))
			{
				TestTrue(*(Which + TEXT(" takes off without turning round")), Craft->DockSeatRotation.AngularDistance(Craft->DockExitRotation) < FMath::DegreesToRadians(5.0));
			}
		}
	}
	TestTrue(TEXT("carriers checked"), Checked >= 8);
	return true;
}

#endif
