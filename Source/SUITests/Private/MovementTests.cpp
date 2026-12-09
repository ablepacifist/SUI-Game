#include "SuiTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCapitalMotorNoAutoLevelTest, "SUI.Movement.CapitalMotorDoesNotAutoLevel", SUI_TEST_FLAGS)
bool FSuiCapitalMotorNoAutoLevelTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, UEuler(20, 0, 40)); // pitched and rolled
	const FQuat Start = Unit.Rotation;
	FControlIntent Intent;
	Intent.Throttle = 0.5f;
	Unit.Motor.SetIntent(Intent);
	for (int32 i = 0; i < 300; ++i) Unit.Motor.SimStep(FSimClock::DeltaTime);
	TestTrue(FString::Printf(TEXT("keeps its orientation (drift %.4f deg)"), SimMath::QuatAngleDegrees(Start, Unit.Rotation)), SimMath::QuatAngleDegrees(Start, Unit.Rotation) < 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCapitalMotorRatesTest, "SUI.Movement.CapitalMotorRollAndPitchAtDataRates", SUI_TEST_FLAGS)
bool FSuiCapitalMotorRatesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FShipDefinition& Definition = Ship(TEXT("ship.frigate.lancer"));

	FSimUnit& Unit = *World.SpawnUnit(Definition, Rep, FVector::ZeroVector, FQuat::Identity);
	FControlIntent Roll;
	Roll.Roll = 1.f;
	Unit.Motor.SetIntent(Roll);
	for (int32 i = 0; i < 30; ++i) Unit.Motor.SimStep(FSimClock::DeltaTime);
	const double Rolled = SimMath::AngleDegrees(FVector::UpVector, Unit.Up());
	TestEqual(TEXT("roll input rolls at the data rate"), Rolled, static_cast<double>(Definition.RollRateDeg), Definition.RollRateDeg * 0.05);
	TestTrue(TEXT("roll keeps the heading"), FVector::DotProduct(Unit.Forward(), FVector::ForwardVector) > 0.999);

	FSimUnit& Other = *World.SpawnUnit(Definition, Rep, U(500, 0, 0), FQuat::Identity);
	FControlIntent Pitch;
	Pitch.Pitch = 1.f;
	Other.Motor.SetIntent(Pitch);
	for (int32 i = 0; i < 30; ++i) Other.Motor.SimStep(FSimClock::DeltaTime);
	const double Expected = Definition.PitchRateDeg > 0.f ? Definition.PitchRateDeg : Definition.TurnRateDeg * World.Rules().CapitalPitchRateFactor;
	TestEqual(TEXT("pitch rate comes from data"), SimMath::AngleDegrees(FVector::ForwardVector, Other.Forward()), Expected, Expected * 0.05);
	TestTrue(TEXT("motor +pitch is nose down"), Other.Forward().Z < 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavigatorBehindTest, "SUI.Movement.NavigatorTargetBehindTurnsOneWayAndArrives", SUI_TEST_FLAGS)
bool FSuiNavigatorBehindTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);
	const FVector Dest = U(0, 0, -800);
	Unit.Navigator.SetDestination(Dest);
	int32 Flips = 0, LastSign = 0;
	Fly(Unit, 90.f, [&]
	{
		const float Yaw = Unit.Motor.GetIntent().Yaw;
		const bool bBehind = Unit.InverseTransformPoint(Dest).X < 0.0;
		const int32 Sign = bBehind && FMath::Abs(Yaw) > 0.5f ? (Yaw > 0.f ? 1 : -1) : 0;
		if (Sign != 0 && LastSign != 0 && Sign != LastSign) ++Flips;
		if (Sign != 0) LastSign = Sign;
	});
	TestEqual(TEXT("commits to one turn direction"), Flips, 0);
	TestTrue(FString::Printf(TEXT("arrives (%.0f m away)"), FVector::Distance(Unit.Position, Dest)), FVector::Distance(Unit.Position, Dest) < 80.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavigatorUpsideDownTest, "SUI.Movement.NavigatorUpsideDownStartArrivesUpsideDown", SUI_TEST_FLAGS)
bool FSuiNavigatorUpsideDownTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, UEuler(0, 0, 180));
	const FVector Dest = U(300, 100, 900);
	Unit.Navigator.SetDestination(Dest);
	Fly(Unit, 40.f);
	TestTrue(TEXT("nothing levels the ship: still upside down"), FVector::DotProduct(Unit.Up(), FVector::UpVector) < -0.8);
	TestTrue(TEXT("arrives"), FVector::Distance(Unit.Position, Dest) < 80.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavigatorDesiredUpTest, "SUI.Movement.NavigatorRollsToMatchADesiredUp", SUI_TEST_FLAGS)
bool FSuiNavigatorDesiredUpTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);
	Unit.Navigator.SetDestination(U(0, 0, 3000));
	Unit.Navigator.SetDesiredUp(U(1, 0, 0));
	Fly(Unit, 20.f);
	TestTrue(TEXT("rolled to the requested up"), FVector::DotProduct(Unit.Up(), U(1, 0, 0)) > 0.95);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavigatorPlanetRouteTest, "SUI.Movement.NavigatorRoutesAroundThePlanetToTheFarSide", SUI_TEST_FLAGS)
bool FSuiNavigatorPlanetRouteTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	World.SpaceFrame.Configure({ Planet(3000.f) });
	FSimUnit& Unit = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, U(0, 0, -4500), FQuat::Identity); // facing the planet
	const FVector Dest = U(0, 0, 4500);
	Unit.Navigator.SetDestination(Dest);
	double Lowest = TNumericLimits<double>::Max();
	Fly(Unit, 6.f * 60.f, [&] { Lowest = FMath::Min(Lowest, Unit.Position.Size()); });
	TestTrue(FString::Printf(TEXT("never below the surface (lowest %.0f m above it)"), Lowest - 3000.0), Lowest > 3100.0);
	TestTrue(FString::Printf(TEXT("reaches the far side (%.0f m away)"), FVector::Distance(Unit.Position, Dest)), FVector::Distance(Unit.Position, Dest) < 80.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCapitalSpeedTest, "SUI.Movement.CapitalShipAcceleratesAndLimitsSpeed", SUI_TEST_FLAGS)
bool FSuiCapitalSpeedTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FShipDefinition& Definition = Ship(TEXT("ship.frigate.lancer"));
	FSimUnit& Unit = *World.SpawnUnit(Definition, Rep, FVector::ZeroVector, FQuat::Identity);
	FControlIntent Intent;
	Intent.Throttle = 1.f;
	Unit.Motor.SetIntent(Intent);
	for (int32 i = 0; i < 300; ++i) Unit.Motor.SimStep(FSimClock::DeltaTime);
	TestTrue(TEXT("moving"), Unit.Motor.GetCurrentSpeed() > 0.f);
	TestTrue(TEXT("never above max speed"), Unit.Motor.GetCurrentSpeed() <= Definition.MaxSpeed + 0.01f);
	TestEqual(TEXT("reaches max speed in 10 s"), Unit.Motor.GetCurrentSpeed(), Definition.MaxSpeed, 0.5f);
	TestTrue(TEXT("moves along its forward (+X)"), Unit.Position.X > 100.0 && FMath::Abs(Unit.Position.Y) < 1e-6 && FMath::Abs(Unit.Position.Z) < 1e-6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFighterBoostTest, "SUI.Movement.FighterBoostMultiplier", SUI_TEST_FLAGS)
bool FSuiFighterBoostTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FShipDefinition& Definition = Ship(TEXT("ship.fighter.dagger"));
	FSimUnit& Unit = *World.SpawnUnit(Definition, Rep, FVector::ZeroVector, FQuat::Identity);
	FControlIntent Intent;
	Intent.Throttle = 1.f;
	Unit.Motor.SetIntent(Intent);
	for (int32 i = 0; i < 200; ++i) Unit.Motor.SimStep(FSimClock::DeltaTime);
	const float Normal = Unit.Motor.GetCurrentSpeed();
	TestEqual(TEXT("full throttle = max speed"), Normal, Definition.MaxSpeed, 1.f);
	Intent.bBoost = true;
	Unit.Motor.SetIntent(Intent);
	for (int32 i = 0; i < 200; ++i) Unit.Motor.SimStep(FSimClock::DeltaTime);
	TestTrue(TEXT("boost exceeds max speed"), Unit.Motor.GetCurrentSpeed() > Normal * 1.3f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNavigatorArrivesTest, "SUI.Movement.NavigatorNavigatesToDestinationAndArrives", SUI_TEST_FLAGS)
bool FSuiNavigatorArrivesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);
	const FVector Target = U(0, 0, 300);
	Unit.Navigator.SetDestination(Target);
	TestTrue(TEXT("has a destination"), Unit.Navigator.HasDestination());
	for (int32 i = 0; i < 750 && Unit.Navigator.HasDestination(); ++i)
	{
		Unit.Navigator.SimStep(FSimClock::DeltaTime);
		Unit.Motor.SimStep(FSimClock::DeltaTime);
	}
	TestTrue(FString::Printf(TEXT("arrives near the destination (%.0f m)"), FVector::Distance(Unit.Position, Target)), FVector::Distance(Unit.Position, Target) < 70.0);
	return true;
}

#endif
