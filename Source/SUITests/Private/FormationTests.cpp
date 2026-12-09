#include "SuiTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	/** Four frigates. The leader - lowest id, equal size - lies on its side. */
	TArray<FSimUnit*> SpawnGroup(FSimWorld& World)
	{
		const FShipDefinition& Frigate = Ship(TEXT("ship.frigate.lancer"));
		TArray<FSimUnit*> List = {
			World.SpawnUnit(Frigate, Rep, FVector::ZeroVector, UEuler(0, 0, 90)),
			World.SpawnUnit(Frigate, Rep, U(600, 0, -300), FQuat::Identity),
			World.SpawnUnit(Frigate, Rep, U(-600, 50, -300), UEuler(0, 30, 0)),
			World.SpawnUnit(Frigate, Rep, U(0, -80, -800), UEuler(-10, 0, 0)),
		};
		for (FSimUnit* Unit : List) Unit->SetFireStance(EFireStance::HoldFire);
		return List;
	}

	TArray<FSimEntityId> Ids(const TArray<FSimUnit*>& Units)
	{
		TArray<FSimEntityId> Out;
		for (const FSimUnit* Ship : Units) Out.Add(Ship->Id);
		return Out;
	}

	bool Busy(const FSimUnit& S) { return S.Navigator.HasDestination() || S.Navigator.IsAligning(); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFormationArrivesTest, "SUI.Formation.GroupArrivesInFormationMatchingTheLeader", SUI_TEST_FLAGS)
bool FSuiFormationArrivesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const TArray<FSimUnit*> Ships = SpawnGroup(World);
	FSimUnit* Leader = Ships[0];
	const FVector LeaderUpAtOrder = Leader->Up();
	World.Commands.Enqueue(MakeShared<FFormationMoveCommand>(World.Clock.CurrentTick + 1, Ids(Ships), U(0, 0, 3500)));

	TMap<FSimUnit*, float> ArrivedAt;
	int32 WorstOverlaps = 0;
	for (int32 i = 0; i < 240 * 30; ++i)
	{
		World.Step();
		WorstOverlaps = FMath::Max(WorstOverlaps, World.Collision.CountOverlaps(World.GetUnits()));
		for (FSimUnit* Ship : Ships)
		{
			if (!Busy(*Ship) && !ArrivedAt.Contains(Ship)) ArrivedAt.Add(Ship, i / 30.f);
		}
		if (ArrivedAt.Num() == Ships.Num()) break;
	}

	TestEqual(TEXT("every ship arrives and finishes turning"), ArrivedAt.Num(), Ships.Num());
	for (FSimUnit* Ship : Ships)
	{
		TestTrue(FString::Printf(TEXT("%d matches the leader's up"), Ship->Id.Value), FVector::DotProduct(Ship->Up(), LeaderUpAtOrder) > 0.98);
		TestTrue(FString::Printf(TEXT("%d faces the leader's way"), Ship->Id.Value), FVector::DotProduct(Ship->Forward(), Leader->Forward()) > 0.98);
	}
	TestEqual(TEXT("ships never overlap on the way"), WorstOverlaps, 0);

	float First = TNumericLimits<float>::Max(), Last = 0.f;
	for (const auto& Pair : ArrivedAt)
	{
		First = FMath::Min(First, Pair.Value);
		Last = FMath::Max(Last, Pair.Value);
	}
	AddInfo(FString::Printf(TEXT("arrival spread %.1f s (first %.0f s, last %.0f s)"), Last - First, First, Last));
	TestTrue(TEXT("speeds matched: the group arrives together"), Last - First < 25.f);
	World.Step(); // the group system notices on its next tick
	TestEqual(TEXT("the finished group dissolves"), World.Groups.GetGroups().Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFormationLeaveTest, "SUI.Formation.OwnOrderLeavesGroupAndDeadLeaderIsReplaced", SUI_TEST_FLAGS)
bool FSuiFormationLeaveTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const TArray<FSimUnit*> Ships = SpawnGroup(World);
	World.Commands.Enqueue(MakeShared<FFormationMoveCommand>(World.Clock.CurrentTick + 1, Ids(Ships), U(0, 0, 3500)));
	Step(World, 2.f);
	FFleetGroupSystem::FGroup* Group = World.Groups.GroupOf(Ships[1]);
	if (!TestNotNull(TEXT("grouped"), Group)) return false;
	TestTrue(TEXT("lowest id leads"), Group->Leader() == Ships[0]);

	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Ships[3]->Id, U(2000, 0, 0)));
	World.Step();
	World.Step();
	TestNull(TEXT("own order: out of the group"), World.Groups.GroupOf(Ships[3]));
	TestEqual(TEXT("three left"), Group->Members.Num(), 3);
	TestTrue(TEXT("no longer follows the leader's up"), Ships[3]->Navigator.GetDesiredUpSource() == FShipNavigator::EUpSource::None);

	Ships[0]->Kill(FSimEntityId(9999));
	World.Step();
	TestTrue(TEXT("next ship (lowest id) leads"), Group->Leader() == Ships[1]);
	TestTrue(TEXT("followers follow the new leader's up"), Ships[2]->Navigator.GetDesiredUpSource() == FShipNavigator::EUpSource::FollowUnit);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFormationDeterminismTest, "SUI.Formation.SameGroupMoveTwiceGivesTheSameResult", SUI_TEST_FLAGS)
bool FSuiFormationDeterminismTest::RunTest(const FString& Parameters)
{
	auto Run = []()
	{
		FSimWorld World(Content());
		const TArray<FSimUnit*> Ships = SpawnGroup(World);
		World.Commands.Enqueue(MakeShared<FFormationMoveCommand>(World.Clock.CurrentTick + 1, Ids(Ships), U(400, 200, 3000)));
		Step(World, 60.f);
		FString Out;
		for (const FSimUnit* Ship : Ships)
		{
			Out += FString::Printf(TEXT("%.17g,%.17g,%.17g/%.17g,%.17g,%.17g,%.17g|"), Ship->Position.X, Ship->Position.Y, Ship->Position.Z,
				Ship->Rotation.X, Ship->Rotation.Y, Ship->Rotation.Z, Ship->Rotation.W);
		}
		return Out;
	};
	TestEqual(TEXT("bit-identical runs"), Run(), Run());
	return true;
}

#endif
