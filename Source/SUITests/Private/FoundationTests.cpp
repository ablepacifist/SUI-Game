#include "SuiTestUtils.h"
#include "Modules/ModuleManager.h"
#include "SimClock.h"
#include "SimEntityId.h"
#include "SimRandom.h"
#include "SuiUnits.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFoundationModulesLoadTest, "SUI.Foundation.AllModulesLoad", SUI_TEST_FLAGS)
bool FSuiFoundationModulesLoadTest::RunTest(const FString& Parameters)
{
	static const TCHAR* Modules[] = {
		TEXT("SUICore"), TEXT("SUIData"), TEXT("SUISim"), TEXT("SUIPresentation"),
		TEXT("SUIControl"), TEXT("SUIUI"), TEXT("SUIGame"), TEXT("SUIEditor"), TEXT("SUITests") };
	for (const TCHAR* Name : Modules)
	{
		TestTrue(FString::Printf(TEXT("%s is loaded"), Name), FModuleManager::Get().IsModuleLoaded(Name));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSimClockTest, "SUI.Foundation.SimClockTicksAndResets", SUI_TEST_FLAGS)
bool FSuiSimClockTest::RunTest(const FString& Parameters)
{
	FSimClock Clock;
	TestEqual(TEXT("starts at tick 0"), Clock.CurrentTick, 0u);
	TestEqual(TEXT("starts at time 0"), Clock.SimTime(), 0.f);

	int32 Fired = 0;
	Clock.OnTick.AddLambda([&Fired](uint32) { ++Fired; });
	Clock.AdvanceTick();
	TestEqual(TEXT("tick 1"), Clock.CurrentTick, 1u);
	TestEqual(TEXT("time is one 30 Hz step"), Clock.SimTime(), 1.f / 30.f, 0.0001f);
	TestEqual(TEXT("OnTick fired"), Fired, 1);

	Clock.Reset();
	TestEqual(TEXT("reset to tick 0"), Clock.CurrentTick, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSimRandomTest, "SUI.Foundation.SimRandomIsDeterministic", SUI_TEST_FLAGS)
bool FSuiSimRandomTest::RunTest(const FString& Parameters)
{
	FSimRandom Random;
	Random.SetSeed(42);
	const uint32 A = Random.NextUInt();
	const uint32 B = Random.NextUInt();
	Random.SetSeed(42);
	TestEqual(TEXT("first value repeats"), Random.NextUInt(), A);
	TestEqual(TEXT("second value repeats"), Random.NextUInt(), B);

	// The xorshift32 stream for seed 42.
	Random.SetSeed(42);
	TestEqual(TEXT("matches Unity's first value"), Random.NextUInt(), 11355432u);
	TestEqual(TEXT("matches Unity's second value"), Random.NextUInt(), 2836018348u);

	for (int32 i = 0; i < 1000; ++i)
	{
		const float F = Random.NextFloat();
		if (F < 0.f || F >= 1.f)
		{
			AddError(FString::Printf(TEXT("NextFloat out of [0,1): %f"), F));
			break;
		}
		const int32 I = Random.RangeInt(3, 7);
		if (I < 3 || I >= 7)
		{
			AddError(FString::Printf(TEXT("RangeInt out of [3,7): %d"), I));
			break;
		}
	}
	TestEqual(TEXT("empty range returns min"), Random.RangeInt(5, 5), 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEntityRegistryTest, "SUI.Foundation.EntityRegistryAllocatesUniqueIds", SUI_TEST_FLAGS)
bool FSuiEntityRegistryTest::RunTest(const FString& Parameters)
{
	FEntityRegistry Registry;
	const FSimEntityId Id1 = Registry.Allocate();
	const FSimEntityId Id2 = Registry.Allocate();
	TestTrue(TEXT("id1 valid"), Id1.IsValid());
	TestTrue(TEXT("id2 valid"), Id2.IsValid());
	TestNotEqual(TEXT("ids differ"), Id1.Value, Id2.Value);
	TestEqual(TEXT("first id is 1"), Id1.Value, 1);
	TestEqual(TEXT("second id is 2"), Id2.Value, 2);
	TestFalse(TEXT("default id is invalid"), FSimEntityId().IsValid());

	Registry.Reset();
	TestEqual(TEXT("reset starts at 1 again"), Registry.Allocate().Value, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiUnitsTest, "SUI.Foundation.UnitsConvertMetresToCentimetres", SUI_TEST_FLAGS)
bool FSuiUnitsTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("1 m is 100 world units"), SUI::ToWorld(1.0), 100.0);
	TestEqual(TEXT("round trip"), SUI::ToSim(SUI::ToWorld(FVector(1, 2, 3))), FVector(1, 2, 3));
	// Large World Coordinates: a point 1,000,000 km out still resolves to the millimetre.
	const FVector Far(1.0e9, 0.0, 0.0);
	TestEqual(TEXT("double precision far out"), SUI::ToSim(SUI::ToWorld(Far + FVector(0.001, 0, 0))).X - Far.X, 0.001, 1e-6);
	return true;
}

#endif
