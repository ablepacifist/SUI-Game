#include "SuiTestUtils.h"
#include "SuiDefinitions.h"
#include "SuiTroopAnim.h"

#if WITH_DEV_AUTOMATION_TESTS

// The motion to animation mapping is pure maths, so it is checked here. Ship-local metres, yaw in degrees.

namespace
{
	constexpr float Tick = 1.f / 30.f; // one sim step

	// Params for a unit that moved by Delta, metres, and turned to YawDegrees this tick, with the given combat flags.
	FSuiTroopAnimParams Moved(const FVector& Delta, double YawDegrees, bool bFiring, bool bTarget, bool bAlive = true, float dHealth = 0.f)
	{
		const FVector Start(0, 0, 0);
		return SuiTroopAnim::Compute(Start, Start + Delta, YawDegrees, YawDegrees, 100.f, 100.f - dHealth, bFiring, bTarget, bAlive, Tick);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTroopAnimParamsTest, "SUI.TroopAnim.ParamsAndStatesFromMotion", SUI_TEST_FLAGS)
bool FSuiTroopAnimParamsTest::RunTest(const FString& Parameters)
{
	const float Walk = 4.f, Run = 7.f;

	auto StateIs = [&](const FSuiTroopAnimParams& P, ESuiTroopAnimState Want) { return SuiTroopAnim::SelectState(P, Walk, Run) == Want; };

	// Standing still: no speed, idles.
	{
		const FSuiTroopAnimParams P = Moved(FVector::ZeroVector, 0.0, false, false);
		TestTrue(TEXT("idle: ~zero speed"), P.Speed < 0.01f);
		TestTrue(TEXT("idle state"), StateIs(P, ESuiTroopAnimState::Idle));
	}
	// Walking forward, +X at yaw 0, at 4 m/s: forward-dominant, walk state.
	{
		const FSuiTroopAnimParams P = Moved(FVector(Walk * Tick, 0, 0), 0.0, false, false);
		TestTrue(TEXT("walk: speed ~4"), FMath::IsNearlyEqual(P.Speed, Walk, 0.05f));
		TestTrue(TEXT("walk: forward ~4"), FMath::IsNearlyEqual(P.ForwardSpeed, Walk, 0.05f));
		TestTrue(TEXT("walk: little strafe"), FMath::Abs(P.StrafeSpeed) < 0.05f);
		TestTrue(TEXT("walk state"), StateIs(P, ESuiTroopAnimState::Walk));
	}
	// Running at 7 m/s: run state, past the walk/run midpoint 5.5.
	{
		const FSuiTroopAnimParams P = Moved(FVector(Run * Tick, 0, 0), 0.0, false, false);
		TestTrue(TEXT("run state"), StateIs(P, ESuiTroopAnimState::Run));
	}
	// Strafing right, +Y at yaw 0: strafe-dominant.
	{
		const FSuiTroopAnimParams P = Moved(FVector(0, Walk * Tick, 0), 0.0, false, false);
		TestTrue(TEXT("strafe: strafe ~4"), FMath::IsNearlyEqual(P.StrafeSpeed, Walk, 0.05f));
		TestTrue(TEXT("strafe: little forward"), FMath::Abs(P.ForwardSpeed) < 0.05f);
	}
	// Firing while stationary: fire state. Moving-and-firing keeps the locomotion state.
	{
		const FSuiTroopAnimParams Still = Moved(FVector::ZeroVector, 0.0, true, true);
		TestTrue(TEXT("stationary fire -> Fire"), StateIs(Still, ESuiTroopAnimState::Fire));
		const FSuiTroopAnimParams Advancing = Moved(FVector(Run * Tick, 0, 0), 0.0, true, true);
		TestTrue(TEXT("advancing under fire -> Run"), StateIs(Advancing, ESuiTroopAnimState::Run));
	}
	// Dead: always death, whatever the motion.
	{
		const FSuiTroopAnimParams P = Moved(FVector(Run * Tick, 0, 0), 0.0, false, false, /*alive*/ false);
		TestTrue(TEXT("dead -> Death"), StateIs(P, ESuiTroopAnimState::Death));
	}
	// Took damage this tick: the hit flag fires, and not when health is steady.
	{
		TestTrue(TEXT("hit detected"), Moved(FVector::ZeroVector, 0.0, false, true, true, /*dHealth*/ 15.f).bJustHit);
		TestFalse(TEXT("no hit when steady"), Moved(FVector::ZeroVector, 0.0, false, true).bJustHit);
	}
	// Turning right raises the turn rate: 0 to 30 deg over one tick is +900 deg/s.
	{
		const FSuiTroopAnimParams P = SuiTroopAnim::Compute(FVector::ZeroVector, FVector::ZeroVector, 0.0, 30.0, 100.f, 100.f, false, false, true, Tick);
		TestTrue(TEXT("turn rate positive and large"), P.TurnRateDeg > 800.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTroopCatalogTest, "SUI.Content.TroopCatalogResolves", SUI_TEST_FLAGS)
bool FSuiTroopCatalogTest::RunTest(const FString& Parameters)
{
	const FContentRegistry& Content = SuiTest::Content();
	const FTroopVisualCatalogDefinition* Cat = Content.Find<FTroopVisualCatalogDefinition>(FTroopVisualCatalogDefinition::DefaultId);
	if (!TestNotNull(TEXT("troop visual catalog"), Cat)) return false;

	for (const TCHAR* K : { TEXT("crew"), TEXT("marine") })
	{
		const FTroopVisualEntry& E = Cat->Find(FName(K));
		TestEqual(*FString::Printf(TEXT("%s resolves to its own entry"), K), E.VisualKey, FName(K));
		TestTrue(*FString::Printf(TEXT("%s has a sensible height"), K), E.HeightMeters > 0.5f && E.HeightMeters < 3.f);
	}
	TestEqual(TEXT("unknown troop falls back"), Cat->Find(FName(TEXT("no_such_troop"))).VisualKey, FName(TEXT("default")));

	// Each starting troop points at a visual key the catalog knows, so no trooper silently loses its look.
	for (const TCHAR* Id : { TEXT("crew.standard"), TEXT("troop.marine") })
	{
		const FTroopDefinition* TroopDefinition = Content.Find<FTroopDefinition>(FName(Id));
		if (!TestNotNull(*FString::Printf(TEXT("troop %s"), Id), TroopDefinition)) continue;
		TestFalse(*FString::Printf(TEXT("%s has a visual key"), Id), TroopDefinition->VisualKey.IsNone());
	}
	return true;
}

#endif
