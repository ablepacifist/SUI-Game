#include "SuiTestUtils.h"
#include "SuiRtsCameraRig.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// The command camera's mouse moves: zoom toward the cursor, flying to a planet, easing and glide, turning the globe
// and the system view.

namespace
{
	const FScaleProfileDefinition* CameraScale() { return Content().Find<FScaleProfileDefinition>(TEXT("scale.default")); }

		/** A 3 km moon at the origin and, unless bAlone, an 18 km planet 60 km away. */
	TArray<FCelestialBody> MakeSystem(FSimWorld& World, bool bAlone = false)
	{
		TArray<FCelestialBody> Bodies;
		FCelestialBody Moon = Planet(3000.f);
		Moon.Id = TEXT("moon");
		Bodies.Add(Moon);
		if (!bAlone)
		{
			FCelestialBody Big = Planet(18000.f);
			Big.Id = TEXT("bigplanet");
			Big.Position = FVector(60000.0, 0.0, 0.0);
			Bodies.Add(Big);
		}
		World.BattleSpace.ConfigureShell(Moon.Position, Moon.Radius, 300.0, 4000.0);
		World.SpaceFrame.Configure(Bodies);
		return Bodies;
	}

	void Idle(FSuiRtsCameraRig& Rig, float Seconds, float Step = 1.f / 60.f)
	{
		for (float T = 0.f; T < Seconds; T += Step) Rig.ManualUpdate(Step, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 0.f);
	}

	double Latitude(const FVector& P, const FCelestialBody& Body)
	{
		return FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp((P - Body.Position).GetSafeNormal().Z, -1.0, 1.0)));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraZoomToCursorTest, "SUI.Camera.ZoomGoesTowardTheCursorAndStopsShortOfTheGround", SUI_TEST_FLAGS)
bool FSuiCameraZoomToCursorTest::RunTest(const FString& Parameters)
{
	// Scrolling with the cursor on a spot off to one side flies toward that spot: it stays under the cursor, the camera
	// gets closer, and however much you scroll it never reaches the ground.
	FSimWorld World(Content());
	const TArray<FCelestialBody> Bodies = MakeSystem(World, true);
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, CameraScale());
	Rig.SetView(FSpaceFrame::SurfaceToWorld(Bodies[0], 0, 0, 0), 0.0, 50.0, 2500.0);
	const FVector Spot = FSpaceFrame::SurfaceToWorld(Bodies[0], 4, 10, 0); // well off the middle of the screen
	const FVector Start = Rig.GetCameraLocation();
	const FVector Toward = (Spot - Start).GetSafeNormal();
	TestTrue(TEXT("the spot is off to the side, not straight ahead"), FVector::DotProduct(Toward, Rig.GetCameraRotation().GetForwardVector()) < 0.98);

	Rig.SetZoomDirection(Toward);
	// One notch of the wheel is a zoom of 6 for one 60th of a second, as the controller sends it.
	for (int32 Notch = 0; Notch < 5; ++Notch) Rig.ManualUpdate(1.f / 60.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 6.f);
	const FVector Closer = Rig.GetCameraLocation();
	TestTrue(FString::Printf(TEXT("closer to the spot (%.0f m -> %.0f m)"), FVector::Dist(Start, Spot), FVector::Dist(Closer, Spot)), FVector::Dist(Closer, Spot) < FVector::Dist(Start, Spot) * 0.8);
	TestTrue(TEXT("and the spot is still in the same place on screen"), FVector::DotProduct((Spot - Closer).GetSafeNormal(), Toward) > 0.99999);

	for (int32 Notch = 0; Notch < 400; ++Notch)
	{
		Rig.SetZoomDirection((Spot - Rig.GetCameraLocation()).GetSafeNormal());
		Rig.ManualUpdate(1.f / 60.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 6.f);
	}
	const double Above = FVector::Dist(Rig.GetCameraLocation(), Bodies[0].Position) - Bodies[0].Radius;
	TestTrue(FString::Printf(TEXT("scrolling in for ever stops above the ground (%.1f m up)"), Above), Above > 0.0);

	// Zooming out along the same ray goes back the way it came.
	const FVector Near = Rig.GetCameraLocation();
	Rig.SetZoomDirection(Toward);
	for (int32 Notch = 0; Notch < 30; ++Notch) Rig.ManualUpdate(1.f / 60.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, -6.f);
	TestTrue(TEXT("zooming out backs away from the spot"), FVector::Dist(Rig.GetCameraLocation(), Spot) > FVector::Dist(Near, Spot) * 2.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraFlyToBodyTest, "SUI.Camera.FlyingToAPlanetArcsThereSmoothlyAndLooksDownOnTheSpot", SUI_TEST_FLAGS)
bool FSuiCameraFlyToBodyTest::RunTest(const FString& Parameters)
{
	// Double-click the big planet from over the moon: the camera flies there in a smooth arc, never through either body,
	// and ends looking down on the spot clicked with north at the top of the screen.
	FSimWorld World(Content());
	const TArray<FCelestialBody> Bodies = MakeSystem(World);
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, CameraScale());
	Rig.SetView(FSpaceFrame::SurfaceToWorld(Bodies[0], 10, 180, 800), 0.0, 40.0, 1500.0); // the far side of the moon
	const FVector Spot = FSpaceFrame::SurfaceToWorld(Bodies[1], 20, 160, 0);
	Rig.FlyToBody(1, Spot);
	TestTrue(TEXT("flying"), Rig.IsFlying());
	double Inside = 0.0, BiggestJump = 0.0;
	FVector Last = Rig.GetCameraLocation();
	int32 Frames = 0;
	while (Rig.IsFlying() && Frames < 600)
	{
		Idle(Rig, 1.f / 60.f);
		++Frames;
		for (const FCelestialBody& Body : Bodies) Inside = FMath::Max(Inside, Body.Radius - FVector::Dist(Rig.GetCameraLocation(), Body.Position));
		BiggestJump = FMath::Max(BiggestJump, FVector::Dist(Last, Rig.GetCameraLocation()));
		Last = Rig.GetCameraLocation();
	}
	const double Trip = FVector::Dist(FSpaceFrame::SurfaceToWorld(Bodies[0], 10, 180, 800), Spot);
	TestFalse(TEXT("it arrives"), Rig.IsFlying());
	TestTrue(FString::Printf(TEXT("in about two and a half seconds (%d frames)"), Frames), Frames > 120 && Frames < 180);
	TestTrue(FString::Printf(TEXT("never inside a body (%.0f m in at worst)"), Inside), Inside <= 0.0);
	TestTrue(FString::Printf(TEXT("smoothly: no frame jumps more than 3%% of the trip (%.0f of %.0f m)"), BiggestJump, Trip), BiggestJump < Trip * 0.03);
	const FVector Look = Rig.GetCameraRotation().GetForwardVector();
	TestTrue(TEXT("looking at the spot"), FVector::DotProduct(Look, (Spot - Rig.GetCameraLocation()).GetSafeNormal()) > 0.999);
	TestTrue(TEXT("looking down on it"), FVector::DotProduct(Look, -(Spot - Bodies[1].Position).GetSafeNormal()) > 0.5);
	TestTrue(TEXT("north at the top of the screen"), Rig.GetCameraRotation().GetUpVector().Z > 0.3);

	// Any input stops a flight where it is.
	Rig.FlyToBody(0, FSpaceFrame::SurfaceToWorld(Bodies[0], 0, 0, 0));
	Idle(Rig, 0.5f);
	Rig.ManualUpdate(1.f / 60.f, FVector2D(1, 0), 0.f, FVector2D::ZeroVector, 0.f);
	TestFalse(TEXT("a pan stops the flight"), Rig.IsFlying());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraEasingTest, "SUI.Camera.PansEaseInAndOutAndTurnsGlideAfterLettingGo", SUI_TEST_FLAGS)
bool FSuiCameraEasingTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, CameraScale());
	const float Dt = 1.f / 60.f;

	// A pan builds up over a few frames instead of jumping to full speed, and carries on a little after the key is let go.
	FVector Before = Rig.GetPivot();
	Rig.ManualUpdate(Dt, FVector2D(0, 1), 0.f, FVector2D::ZeroVector, 0.f);
	const double FirstFrame = FVector::Dist(Before, Rig.GetPivot());
	for (int32 i = 0; i < 60; ++i) Rig.ManualUpdate(Dt, FVector2D(0, 1), 0.f, FVector2D::ZeroVector, 0.f);
	Before = Rig.GetPivot();
	Rig.ManualUpdate(Dt, FVector2D(0, 1), 0.f, FVector2D::ZeroVector, 0.f);
	const double FullSpeed = FVector::Dist(Before, Rig.GetPivot());
	TestTrue(FString::Printf(TEXT("the first frame is slower than full speed (%.2f vs %.2f m)"), FirstFrame, FullSpeed), FirstFrame < FullSpeed * 0.3);
	Before = Rig.GetPivot();
	Rig.ManualUpdate(Dt, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 0.f);
	TestTrue(TEXT("let go, it slides on for a moment"), FVector::Dist(Before, Rig.GetPivot()) > FullSpeed * 0.5);
	Idle(Rig, 1.f);
	Before = Rig.GetPivot();
	Idle(Rig, 0.5f);
	TestTrue(TEXT("and then stops"), FVector::Dist(Before, Rig.GetPivot()) < 0.01);

	// A turn with the middle mouse glides on when the button is let go mid-turn...
	for (int32 i = 0; i < 20; ++i) { Rig.SetOrbitHeld(true); Rig.ManualUpdate(Dt, FVector2D::ZeroVector, 0.f, FVector2D(10, 0), 0.f); }
	Rig.SetOrbitHeld(false);
	double Yaw = Rig.GetYaw();
	Idle(Rig, 0.25f);
	TestTrue(FString::Printf(TEXT("let go mid-turn, it keeps turning (%.1f degrees)"), Rig.GetYaw() - Yaw), Rig.GetYaw() - Yaw > 2.0);
	Idle(Rig, 3.f);
	Yaw = Rig.GetYaw();
	Idle(Rig, 0.5f);
	TestTrue(TEXT("and comes to a stop"), FMath::Abs(Rig.GetYaw() - Yaw) < 0.01);

	// ...but holding the button with the mouse still stops it dead.
	for (int32 i = 0; i < 20; ++i) { Rig.SetOrbitHeld(true); Rig.ManualUpdate(Dt, FVector2D::ZeroVector, 0.f, FVector2D(10, 0), 0.f); }
	Yaw = Rig.GetYaw();
	for (int32 i = 0; i < 15; ++i) { Rig.SetOrbitHeld(true); Rig.ManualUpdate(Dt, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 0.f); }
	TestTrue(TEXT("held still, no glide"), FMath::Abs(Rig.GetYaw() - Yaw) < 0.01);

	// Easing off: it starts and stops dead, as before.
	Rig.Easing = 0.0;
	Before = Rig.GetPivot();
	Rig.ManualUpdate(Dt, FVector2D(0, 1), 0.f, FVector2D::ZeroVector, 0.f);
	const double Instant = FVector::Dist(Before, Rig.GetPivot());
	TestTrue(TEXT("with easing off a pan starts at full speed"), FMath::IsNearlyEqual(Instant, FullSpeed, FullSpeed * 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraSpinGlobeTest, "SUI.Camera.MiddleDragTurnsTheGlobeWithNorthKeptUp", SUI_TEST_FLAGS)
bool FSuiCameraSpinGlobeTest::RunTest(const FString& Parameters)
{
	// Dragging the moon turns it under the camera as if grabbed: the camera moves round it against the drag at the same
	// height, screen up turns to north, and dragging up and up stops short of the pole.
	FSimWorld World(Content());
	const TArray<FCelestialBody> Bodies = MakeSystem(World, true);
	const FCelestialBody& Moon = Bodies[0];
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, CameraScale());
	Rig.SetViewToward(FSpaceFrame::SurfaceToWorld(Moon, 0, 0, 0), FSpaceFrame::SurfaceToWorld(Moon, 0, 40, 0), 45.0, 2000.0); // heading east
	const double Height = FVector::Dist(Rig.GetCameraLocation(), Moon.Position);
	const FVector Start = Rig.GetCameraLocation();
	for (int32 i = 0; i < 30; ++i)
	{
		Rig.SetOrbitHeld(true);
		Rig.SpinBody(0, FVector2D(20, 0)); // drag right
		Rig.ManualUpdate(1.f / 60.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 0.f);
	}
	const FVector Moved = Rig.GetCameraLocation() - Start;
	TestTrue(FString::Printf(TEXT("the camera went round the moon (%.0f m)"), Moved.Size()), Moved.Size() > 200.0);
	TestTrue(TEXT("against the drag, as if the ground were pulled right"), FVector::DotProduct(Moved, -Rig.GetCameraRotation().GetRightVector()) > Moved.Size() * 0.5);
	TestTrue(FString::Printf(TEXT("at the same height (%.0f -> %.0f m)"), Height, FVector::Dist(Rig.GetCameraLocation(), Moon.Position)),
		FMath::Abs(FVector::Dist(Rig.GetCameraLocation(), Moon.Position) - Height) < Height * 0.05);
	const FVector Up = (Rig.GetCameraLocation() - Moon.Position).GetSafeNormal();
	const FVector North = (FVector::ZAxisVector - Up * Up.Z).GetSafeNormal();
	const FVector Heading = (Rig.GetCameraRotation().GetForwardVector() - Up * FVector::DotProduct(Rig.GetCameraRotation().GetForwardVector(), Up)).GetSafeNormal();
	TestTrue(FString::Printf(TEXT("screen up turned to north (%.2f)"), FVector::DotProduct(Heading, North)), FVector::DotProduct(Heading, North) > 0.95);

	// Let go and it glides a little further, then stops.
	Rig.SetOrbitHeld(false);
	const FVector AtRelease = Rig.GetCameraLocation();
	Idle(Rig, 2.f);
	TestTrue(TEXT("let go, the globe glides on a little"), FVector::Dist(AtRelease, Rig.GetCameraLocation()) > 5.0);

	// Drag down and down: the camera heads for the north pole but never goes over it.
	for (int32 i = 0; i < 600; ++i)
	{
		Rig.SetOrbitHeld(true);
		Rig.SpinBody(0, FVector2D(0, -40));
		Rig.ManualUpdate(1.f / 60.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 0.f);
	}
	const double Lat = Latitude(Rig.GetCameraLocation(), Moon);
	TestTrue(FString::Printf(TEXT("dragging down heads north (latitude %.1f)"), Lat), Lat > 60.0);
	TestTrue(TEXT("and stops short of the pole"), Lat < 85.5);
	TestTrue(TEXT("nothing broke at the pole"), !Rig.GetCameraRotation().ContainsNaN() && !Rig.GetPivot().ContainsNaN());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraSystemViewTest, "SUI.Camera.SystemViewShowsEveryBodyAndFliesBack", SUI_TEST_FLAGS)
bool FSuiCameraSystemViewTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const TArray<FCelestialBody> Bodies = MakeSystem(World);
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, CameraScale());
	Rig.SetView(FSpaceFrame::SurfaceToWorld(Bodies[0], 20, 110, 1000), 30.0, 40.0, 1200.0);
	TestFalse(TEXT("close to the moon it isn't the system view"), Rig.IsSystemView());

	Rig.ToggleSystemView();
	Idle(Rig, 3.f);
	TestFalse(TEXT("the flight out has finished"), Rig.IsFlying());
	TestTrue(TEXT("far out, it is the system view"), Rig.IsSystemView());
	for (const FCelestialBody& Body : Bodies)
	{
		const double Off = FMath::RadiansToDegrees(FMath::Acos(FVector::DotProduct(Rig.GetCameraRotation().GetForwardVector(), (Body.Position - Rig.GetCameraLocation()).GetSafeNormal())));
		TestTrue(FString::Printf(TEXT("%s is on screen (%.0f degrees off centre)"), *Body.Id.ToString(), Off), Off < 25.0);
	}

	// Zooming in on a planet from the system view: double-click it.
	Rig.FlyToBody(1, FSpaceFrame::SurfaceToWorld(Bodies[1], 0, 0, 0));
	Idle(Rig, 3.f);
	TestFalse(TEXT("over the big planet it isn't the system view any more"), Rig.IsSystemView());

	// From there, M twice: out, and back to over the big planet.
	const FVector OverPlanet = Rig.GetCameraLocation();
	Rig.ToggleSystemView();
	Idle(Rig, 3.f);
	Rig.ToggleSystemView();
	Idle(Rig, 3.f);
	TestTrue(FString::Printf(TEXT("back where it was (%.1f m off)"), FVector::Dist(OverPlanet, Rig.GetCameraLocation())), FVector::Dist(OverPlanet, Rig.GetCameraLocation()) < 1.0);

	// Pressed again while flying out, it turns round and comes back.
	Rig.SetView(FSpaceFrame::SurfaceToWorld(Bodies[0], 20, 110, 1000), 30.0, 40.0, 1200.0);
	const FVector Camera2 = Rig.GetCameraLocation();
	const FQuat Rotation2 = Rig.GetCameraRotation();
	Rig.ToggleSystemView();
	Idle(Rig, 1.f);
	Rig.ToggleSystemView();
	Idle(Rig, 3.f);
	TestTrue(FString::Printf(TEXT("pressed twice quickly, it comes back to the moon (%.1f m off)"), FVector::Dist(Camera2, Rig.GetCameraLocation())), FVector::Dist(Camera2, Rig.GetCameraLocation()) < 1.0);
	TestTrue(TEXT("facing the same way"), FMath::Abs(Rotation2 | Rig.GetCameraRotation()) > 0.9999);
	return true;
}

#endif
