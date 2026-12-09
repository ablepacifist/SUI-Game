#include "SuiTestUtils.h"
#include "SuiRadar.h"
#include "SpaceFrame.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiRadarProjectionTest, "SUI.Radar.ProjectionAndInverseMapTheGreatCircle", SUI_TEST_FLAGS)
bool FSuiRadarProjectionTest::RunTest(const FString& Parameters)
{
	FSpaceFrame Frame;
	Frame.Configure({ Planet(3000.f) });
	FBattleSpace Space(Frame);
	Space.ConfigureShell(FVector::ZeroVector, 3000.0, 300.0, 4000.0);

	FSuiRadar Radar;
	const FVector Pivot(4500.0, 0.0, 0.0);        // above the planet +X, 1500 m up
	Radar.Configure(Frame, Space, Pivot, FVector(0.0, 1.0, 0.0), FVector2D(130.0, 130.0), 125.f);
	const float Radius = Radar.GetRadiusPx();
	const double RFromCentre = FVector::Distance(Pivot, FVector::ZeroVector); // 4500

	if (!TestTrue(TEXT("round map"), Radar.IsRound())) return false;

	// The radar centre is the point straight under the camera.
	TestTrue(TEXT("centre is under the camera"), FVector::Distance(Radar.RadarToWorld(Radar.GetCentrePx(), RFromCentre), Pivot) < 1.0);

	// Straight up on the radar is a quarter of the way round the planet, along the camera's heading +Y.
	const FVector Up90 = Radar.RadarToWorld(Radar.GetCentrePx() + FVector2D(0.f, -Radius * 0.5f), RFromCentre);
	TestEqual(TEXT("half-way to the rim is 90 degrees round"), Radar.AngleFromCamera(Up90), 90.0, 1.0);
	TestTrue(TEXT("and it is in the heading direction (+Y)"), Up90.Y > RFromCentre * 0.9);

	// The rim is the point straight through the planet, 180 degrees.
	const FVector Rim = Radar.RadarToWorld(Radar.GetCentrePx() + FVector2D(0.f, -Radius), RFromCentre);
	TestEqual(TEXT("the rim is 180 degrees round"), Radar.AngleFromCamera(Rim), 180.0, 2.0);

	// The projection and its inverse round-trip, a click maps back to where it was drawn.
	for (const FVector2D& Offset : { FVector2D(0.f, -Radius * 0.5f), FVector2D(Radius * 0.5f, 0.f), FVector2D(-Radius * 0.4f, Radius * 0.3f) })
	{
		const FVector2D Px = Radar.GetCentrePx() + Offset;
		const FVector2D Back = Radar.WorldToRadar(Radar.RadarToWorld(Px, RFromCentre));
		TestTrue(FString::Printf(TEXT("round-trips within a pixel (%.2f px)"), FVector2D::Distance(Back, Px)), FVector2D::Distance(Back, Px) < 1.0);
	}
	return true;
}

#endif
