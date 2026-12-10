#include "SuiTestUtils.h"
#include "SimCommands.h"
#include "SuiOrders.h"
#include "SuiRtsCameraRig.h"
#include "SuiSelection.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// Camera, selection and order tests. Positions are given through U() like the other tests.

namespace
{
	const FScaleProfileDefinition* ScaleProfile() { return Content().Find<FScaleProfileDefinition>(TEXT("scale.default")); }

	FCelestialBody MakeRoundWorld(FSimWorld& World)
	{
		FCelestialBody Body = Planet(3000.f);
		World.BattleSpace.ConfigureShell(Body.Position, Body.Radius, 300.0, 4000.0);
		World.SpaceFrame.Configure({ Body });
		return Body;
	}

	double AngleDegrees(const FVector& A, const FVector& B)
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(A.GetSafeNormal(), B.GetSafeNormal()), -1.0, 1.0)));
	}

	bool IsFinite(const FVector& V) { return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z); }
}

// --- Camera ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraZoomTest, "SUI.Camera.ZoomIsAReversibleThrottleNeverStranded", SUI_TEST_FLAGS)
bool FSuiCameraZoomTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	const FVector Start = Rig.GetPivot();
	// Zoom OUT a long way, the case that used to strand the camera, then the SAME amount back IN.
	for (int32 i = 0; i < 50; ++i) Rig.ManualUpdate(1.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, -100.f);
	const FVector Out = Rig.GetPivot();
	TestTrue(TEXT("Zooming out flies the view away from where it started"), FVector::Distance(Out, Start) > 1000.0);
	for (int32 i = 0; i < 50; ++i) Rig.ManualUpdate(1.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 100.f);
	// Fully reversible: back where we started, so zooming back in always works.
	TestTrue(TEXT("Zooming the same amount back in returns to the start (never stranded)"), FVector::Distance(Rig.GetPivot(), Start) < 1.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraZoomFastFarTest, "SUI.Camera.ZoomIsFastFarOutAndFineNearASurface", SUI_TEST_FLAGS)
bool FSuiCameraZoomFastFarTest::RunTest(const FString& Parameters)
{
	// The "extremely slow" note: from 60 km out, a few dozen wheel notches reach the surface. Near the surface one notch
	// is a small step. And zooming back out returns close to where it was.
	FSimWorld World(Content());
	const FCelestialBody Planet = SuiTest::Planet(3000.f);
	World.SpaceFrame.Configure({ Planet });
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	Rig.SetCameraWorld(FVector(0, 0, 63500), FVector(0, 0, 60000)); // looking straight down at the planet from 60 km up
	const FVector Far = Rig.GetPivot();
	const float Notch = 6.f / 60.f; // one wheel notch, Zoom x DeltaTime, as the controller sends it
	int32 Notches = 0;
	while (FVector::Dist(Rig.GetPivot(), Planet.Position) - Planet.Radius > 300.0 && Notches < 400)
	{
		Rig.ManualUpdate(1.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, Notch);
		++Notches;
	}
	TestTrue(FString::Printf(TEXT("from 60 km out the surface is a few dozen notches away (%d)"), Notches), Notches <= 60);
	const double Before = FVector::Dist(Rig.GetPivot(), Planet.Position) - Planet.Radius;
	Rig.ManualUpdate(1.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, Notch);
	const double After = FVector::Dist(Rig.GetPivot(), Planet.Position) - Planet.Radius;
	TestTrue(FString::Printf(TEXT("near the surface one notch is a small step (%.0f m -> %.0f m)"), Before, After), Before - After < 200.0);
	for (int32 i = 0; i < Notches + 1; ++i) Rig.ManualUpdate(1.f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, -Notch);
	TestTrue(FString::Printf(TEXT("zooming the same number of notches back out returns near the start (%.0f m off)"), FVector::Dist(Rig.GetPivot(), Far)), FVector::Dist(Rig.GetPivot(), Far) < 0.25 * 60000.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraPanTest, "SUI.Camera.PanAndVerticalMovement", SUI_TEST_FLAGS)
bool FSuiCameraPanTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	const FVector Start = Rig.GetPivot();
	Rig.ManualUpdate(1.f, FVector2D(0, 1), 0.f, FVector2D::ZeroVector, 0.f);
	const FVector Panned = Rig.GetPivot();
	TestTrue(TEXT("Forward pan moves forward (Unity +Z = Unreal +X)."), Panned.X > Start.X);
	Rig.ManualUpdate(1.f, FVector2D::ZeroVector, 1.f, FVector2D::ZeroVector, 0.f);
	TestTrue(TEXT("Upward input rises (Unity +Y = Unreal +Z)."), Rig.GetPivot().Z > Panned.Z);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraFocusFollowTest, "SUI.Camera.FocusAndFollow", SUI_TEST_FLAGS)
bool FSuiCameraFocusFollowTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	const FVector Focus = U(500, 150, 1200);
	Rig.FocusOn(Focus);
	TestEqual(TEXT("Focus snaps the pivot to the point."), Rig.GetPivot(), Focus);

	FSimUnit& Ship = *World.SpawnUnit(SuiTest::Ship(TEXT("ship.frigate.lancer")), Rep, U(-300, 50, 400), FQuat::Identity);
	Rig.SetFollowUnit(&Ship);
	Rig.ManualUpdate(0.1f, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 0.f);
	TestEqual(TEXT("Following locks the pivot to the unit."), Rig.GetPivot(), Ship.Position);
	Ship.Kill(FSimEntityId(9999));
	Rig.ManualUpdate(0.1f, FVector2D(1, 0), 0.f, FVector2D::ZeroVector, 0.f);
	TestNull(TEXT("A dead unit is no longer followed."), Rig.GetFollowUnit());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraBookmarksTest, "SUI.Camera.BookmarksSaveAndRecall", SUI_TEST_FLAGS)
bool FSuiCameraBookmarksTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	const FVector Saved = U(250, 80, 600);
	Rig.FocusOn(Saved);
	Rig.SetBookmark(1);
	Rig.FocusOn(U(-999, 0, -999));
	TestNotEqual(TEXT("Moved away."), Rig.GetPivot(), Saved);
	TestTrue(TEXT("Recalled."), Rig.RecallBookmark(1));
	TestEqual(TEXT("Back at the saved view."), Rig.GetPivot(), Saved);
	TestFalse(TEXT("An unused bookmark recalls nothing."), Rig.RecallBookmark(3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraRoundPanTest, "SUI.Camera.FreeFlyPanMovesStraightThroughSpaceNotAlongThePlanet", SUI_TEST_FLAGS)
bool FSuiCameraRoundPanTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FCelestialBody Body = MakeRoundWorld(World);
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	const FVector Start = FSpaceFrame::SurfaceToWorld(Body, 0, 0, 1500);
	Rig.SetViewToward(Start, FSpaceFrame::SurfaceToWorld(Body, 0, 90, 1500), 35.0, 400.0);
	const FVector Direction0 = (Rig.GetPivot() - Start); // zero at start. We capture the move direction after one step
	for (int32 i = 0; i < 40; ++i) Rig.ManualUpdate(1.f, FVector2D(0, 1), 0.f, FVector2D::ZeroVector, 0.f); // 10 km of pan
	const FVector Moved = Rig.GetPivot() - Start;
	// FREE-FLY: the look-point travels in a STRAIGHT line through space, tangent to the surface, not hugging the planet
	// at constant height. So it ends markedly higher than 1500 m and has NOT wrapped round the planet.
	TestTrue(TEXT("Free-fly pan moved the look-point far"), Moved.Size() > 5000.0);
	TestTrue(TEXT("It flew out through space, not along the surface at a fixed height"), World.SpaceFrame.Altitude(Rig.GetPivot()) > 2500.0);
	TestTrue(TEXT("It did NOT wrap round the planet"), AngleDegrees(Start, Rig.GetPivot()) < 90.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraPoleTest, "SUI.Camera.FreeFlyPanNeverFlipsOrNaNsAndKeepsItsOrientation", SUI_TEST_FLAGS)
bool FSuiCameraPoleTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FCelestialBody Body = MakeRoundWorld(World);
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	// Start FAR out, well above one body radius of altitude, so we are in free-fly, not the proximity frame.
	Rig.SetViewToward(FSpaceFrame::SurfaceToWorld(Body, 80, 0, 8000), FSpaceFrame::SurfaceToWorld(Body, 89, 0, 8000), 35.0, 400.0);
	const FVector Up0 = Rig.GetFrameUp();
	FVector LastForward = Rig.GetCameraRotation().GetForwardVector();
	for (int32 i = 0; i < 20; ++i)
	{
		Rig.ManualUpdate(0.5f, FVector2D(0, 1), 0.f, FVector2D::ZeroVector, 0.f); // fly straight ahead through space
		const FVector Pv = Rig.GetPivot();
		const FVector Forward = Rig.GetCameraRotation().GetForwardVector();
		TestTrue(FString::Printf(TEXT("No NaN (step %d)."), i), IsFinite(Pv) && IsFinite(Forward));
		TestTrue(FString::Printf(TEXT("The view never flips while flying (step %d)."), i), FVector::DotProduct(Forward, LastForward) > 0.95);
		LastForward = Forward;
	}
	// Panning doesn't re-level or flip the camera. It keeps the orientation it was given anywhere in space.
	TestTrue(TEXT("The camera kept its orientation through the flight"), FVector::DotProduct(Rig.GetFrameUp(), Up0) > 0.9999);
	TestTrue(TEXT("Flying straight moved the look-point well away from the start"), FVector::Distance(Rig.GetPivot(), FSpaceFrame::SurfaceToWorld(Body, 80, 0, 8000)) > 1000.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraPlanetTest, "SUI.Camera.FreeFlyFliesThroughPlanetsNotBlockedByThem", SUI_TEST_FLAGS)
bool FSuiCameraPlanetTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FCelestialBody Body = MakeRoundWorld(World);
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	Rig.FocusOn(FSpaceFrame::SurfaceToWorld(Body, 0, 0, 1500));
	Rig.SetDistance(200.0);
	// A planet isn't a wall to the camera: flying straight down goes through the surface and on through the body.
	double MinAlt = 1e18;
	for (int32 i = 0; i < 60; ++i)
	{
		Rig.ManualUpdate(1.f, FVector2D::ZeroVector, -1.f, FVector2D::ZeroVector, 0.f);
		MinAlt = FMath::Min(MinAlt, World.SpaceFrame.Altitude(Rig.GetPivot()));
		TestTrue(FString::Printf(TEXT("No NaN (step %d)."), i), IsFinite(Rig.GetPivot()) && IsFinite(Rig.GetCameraLocation()));
	}
	TestTrue(TEXT("Q flies the look-point down THROUGH the surface -- the planet does not block the free camera"), MinAlt < 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraRidesWithBodyTest, "SUI.Camera.ZoomedIntoAMovingBodyTheCameraMovesWithIt", SUI_TEST_FLAGS)
bool FSuiCameraRidesWithBodyTest::RunTest(const FString& Parameters)
{
	const FBattleMapDefinition* Map = Content().Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
	if (!TestNotNull(TEXT("the planet02 map"), Map)) return false;
	FSimWorld World(Content());
	World.Match.Begin(*Map);
	const int32 BigPlanet = World.SpaceFrame.GetBodies().IndexOfByPredicate([](const FCelestialBody& Body) { return Body.bOrbiting; });
	if (!TestTrue(TEXT("planet02 has a body moving on an orbit"), BigPlanet != INDEX_NONE)) return false;

	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	const FCelestialBody& Body = World.SpaceFrame.GetBodies()[BigPlanet];
	Rig.FocusOn(FSpaceFrame::SurfaceToWorld(Body, 10, 30, 600));
	Rig.SetDistance(300.0);
	const FVector StartBody = Body.Position;
	const FVector Offset = Rig.GetPivot() - Body.Position;
	for (int32 Tick = 0; Tick < 300; ++Tick)
	{
		World.Step();
		Rig.ManualUpdate(FSimClock::DeltaTime, FVector2D::ZeroVector, 0.f, FVector2D::ZeroVector, 0.f);
	}
	const FCelestialBody& Moved = World.SpaceFrame.GetBodies()[BigPlanet];
	AddInfo(FString::Printf(TEXT("The body moved %.0f m."), FVector::Distance(StartBody, Moved.Position)));
	TestTrue(TEXT("the body really moved"), FVector::Distance(StartBody, Moved.Position) > 20.0);
	TestTrue(TEXT("the camera kept the same spot over the body"), (Rig.GetPivot() - Moved.Position).Equals(Offset, 1.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraGlobeTest, "SUI.Camera.RoundWorldBookmarksAndGlobeViewRestoreExactly", SUI_TEST_FLAGS)
bool FSuiCameraGlobeTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FCelestialBody Body = MakeRoundWorld(World);
	FSuiRtsCameraRig Rig(World.SpaceFrame, World.BattleSpace, ScaleProfile());
	Rig.SetViewToward(FSpaceFrame::SurfaceToWorld(Body, -30, 140, 1200), FSpaceFrame::SurfaceToWorld(Body, 0, 0, 1200), 40.0, 900.0);
	const FVector CameraPosition = Rig.GetCameraLocation();
	const FQuat CameraRotation = Rig.GetCameraRotation();
	Rig.SetBookmark(2);
	Rig.FocusOn(FSpaceFrame::SurfaceToWorld(Body, 50, -40, 2000));
	TestTrue(TEXT("Recalled."), Rig.RecallBookmark(2));
	TestTrue(TEXT("Same place."), FVector::Distance(CameraPosition, Rig.GetCameraLocation()) < 0.01);
	TestTrue(TEXT("Bookmarks keep the frame on a round map."), FMath::Abs(CameraRotation | Rig.GetCameraRotation()) > 0.99999);

	Rig.ToggleGlobeView();
	TestTrue(TEXT("Globe view on."), Rig.IsGlobeView());
	TestTrue(TEXT("Globe view looks at the whole planet from outside the battle."), FVector::Distance(Rig.GetCameraLocation(), Body.Position) > World.BattleSpace.MapRadius * 1.5);
	Rig.ToggleGlobeView();
	TestFalse(TEXT("Globe view off."), Rig.IsGlobeView());
	TestTrue(TEXT("And comes back."), FVector::Distance(CameraPosition, Rig.GetCameraLocation()) < 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCameraMoveClickTest, "SUI.Orders.RoundWorldMoveClickLandsAtTheSelectionsHeight", SUI_TEST_FLAGS)
bool FSuiCameraMoveClickTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	const FCelestialBody Body = MakeRoundWorld(World);
	FSuiOrderIssuer Orders(World);
	Orders.SetReference(FSpaceFrame::SurfaceToWorld(Body, 0, 0, 1500)); // r = 4500

	// From outside, looking down past the fleet: the near side of its altitude shell.
	const FVector Eye = FSpaceFrame::SurfaceToWorld(Body, 10, -15, 6000);
	FVector P1;
	TestTrue(TEXT("Picked from outside."), Orders.PickOnReference(Eye, (FSpaceFrame::SurfaceToWorld(Body, 5, 10, 1500) - Eye).GetSafeNormal(), P1));
	TestNearlyEqual(TEXT("Same altitude as the selection."), FVector::Distance(P1, Body.Position), 4500.0, 1.0);

	// From low down, a ray that hits the planet: lifted to the shell above that spot.
	const FVector Low = FSpaceFrame::SurfaceToWorld(Body, 0, 0, 500);
	const FVector Ground = FSpaceFrame::SurfaceToWorld(Body, 0, 25, 0);
	FVector P2;
	TestTrue(TEXT("Picked through the ground."), Orders.PickOnReference(Low, (Ground - Low).GetSafeNormal(), P2));
	TestNearlyEqual(TEXT("On the shell."), FVector::Distance(P2, Body.Position), 4500.0, 1.0);
	TestTrue(TEXT("Straight above where the click hit the ground."), AngleDegrees(P2, Ground) < 0.5);

	// Just above the fleet, looking a little down: the ray misses the shell, so it lands on the tangent plane.
	FVector P3;
	TestTrue(TEXT("Picked on the tangent plane."), Orders.PickOnReference(U(0, 0, 4600), U(1, 0, -0.18).GetSafeNormal(), P3));
	TestNearlyEqual(TEXT("On the tangent plane at the selection (Unity z)."), P3.X, 4500.0, 1.0);

	// Looking almost level, the plane is met far outside the battle, so the point is pulled back inside it.
	FVector P4;
	TestTrue(TEXT("Picked far out."), Orders.PickOnReference(U(0, 0, 4600), U(1, 0, -0.01).GetSafeNormal(), P4));
	TestTrue(TEXT("Kept inside the battle space."), FVector::Distance(P4, Body.Position) <= World.BattleSpace.OuterRadius() + 1.0);
	return true;
}

// --- Selection and orders ---

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSelectionBasicsTest, "SUI.Selection.SingleAndMultiSelect", SUI_TEST_FLAGS)
bool FSuiSelectionBasicsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiSelection Sel(World);
	FSimUnit* U1 = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit* U2 = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, U(300, 0, 0), FQuat::Identity);
	int32 Changes = 0;
	Sel.OnChanged.AddLambda([&Changes] { ++Changes; });
	Sel.Select(U1);
	TestEqual(TEXT("One selected."), Sel.Num(), 1);
	TestTrue(TEXT("It is U1."), Sel.GetUnits()[0] == U1);
	Sel.Select(U2, true);
	TestEqual(TEXT("Two selected."), Sel.Num(), 2);
	Sel.Deselect(U1);
	TestEqual(TEXT("One left."), Sel.Num(), 1);
	TestTrue(TEXT("It is U2."), Sel.GetUnits()[0] == U2);
	U2->Kill(FSimEntityId(9999));
	TestEqual(TEXT("Dead units drop out."), Sel.Num(), 0);
	Sel.Select(U1);
	Sel.Clear();
	TestEqual(TEXT("Cleared."), Sel.Num(), 0);
	TestTrue(TEXT("Changes are announced (the HUD listens)."), Changes >= 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSelectionSameTypeTest, "SUI.Selection.SelectSameType", SUI_TEST_FLAGS)
bool FSuiSelectionSameTypeTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiSelection Sel(World);
	const FShipDefinition& Frigate = Ship(TEXT("ship.frigate.lancer"));
	const FShipDefinition& Fighter = Ship(TEXT("ship.fighter.dagger"));
	for (int32 i = 0; i < 3; ++i) World.SpawnUnit(Frigate, Rep, U(i * 300, 0, 0), FQuat::Identity);
	for (int32 i = 0; i < 2; ++i) World.SpawnUnit(Fighter, Rep, U(i * 50, 100, 0), FQuat::Identity);
	World.SpawnUnit(Frigate, Sep, U(0, 0, 3000), FQuat::Identity); // an enemy of the same type is not added
	Sel.SelectSameType(&Frigate, Rep);
	TestEqual(TEXT("All 3 of our frigates."), Sel.Num(), 3);
	for (const FSimUnit* Unit : Sel.GetUnits()) TestTrue(TEXT("Each is a frigate."), Unit->Definition == &Frigate);
	Sel.SelectSameType(&Fighter, Rep);
	TestEqual(TEXT("All 2 fighters."), Sel.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSelectionGroupsTest, "SUI.Selection.ControlGroups", SUI_TEST_FLAGS)
bool FSuiSelectionGroupsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiSelection Sel(World);
	FSimUnit* U1 = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit* U2 = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, U(300, 0, 0), FQuat::Identity);
	Sel.Select(U1);
	Sel.Select(U2, true);
	Sel.AssignControlGroup(1);
	Sel.Clear();
	TestTrue(TEXT("Group 1 recalled."), Sel.SelectControlGroup(1));
	TestEqual(TEXT("Both back."), Sel.Num(), 2);
	U2->Kill(FSimEntityId(9999));
	TestEqual(TEXT("Group size counts the living."), Sel.ControlGroupSize(1), 1);
	TestFalse(TEXT("An unused group selects nothing."), Sel.SelectControlGroup(7));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiOrdersMoveTest, "SUI.Orders.Dispatches3DMoveCommandWithQueued", SUI_TEST_FLAGS)
bool FSuiOrdersMoveTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiOrderIssuer Orders(World);
	FSimUnit* U1 = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);
	const FVector Target = U(350, 180, 750);
	Orders.IssueMove({ U1 }, Target, true);
	TestEqual(TEXT("One command pending."), World.Commands.PendingCount(), 1);
	const FMoveCommand* Got = nullptr;
	FSimCommandRef Keep = MakeShared<FStopCommand>(0, FSimEntityId());
	World.Commands.OnCommandDispatched.AddLambda([&](const FSimCommandRef& C) { if (C->As<FMoveCommand>()) { Keep = C; Got = C->As<FMoveCommand>(); } });
	World.Clock.AdvanceTick();
	World.Commands.ProcessTick(World.Clock.CurrentTick);
	TestNotNull(TEXT("Dispatched next tick."), Got);
	if (Got)
	{
		TestEqual(TEXT("From U1."), Got->IssuerId, U1->Id);
		TestEqual(TEXT("To the 3D target."), Got->TargetPosition, Target);
		TestTrue(TEXT("Queued."), Got->bQueued);
	}

	// Two or more ships: one formation move. Squadron-less fighters each get their own move.
	FSimUnit* U2 = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, U(300, 0, 0), FQuat::Identity);
	FSimUnit* F1 = World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Rep, U(0, 100, 0), FQuat::Identity);
	int32 Moves = 0, Formations = 0;
	World.Commands.OnCommandDispatched.AddLambda([&](const FSimCommandRef& C)
	{
		Moves += C->As<FMoveCommand>() ? 1 : 0;
		if (const FFormationMoveCommand* F = C->As<FFormationMoveCommand>()) Formations += F->Members.Num() == 2 ? 1 : 0;
	});
	Orders.IssueMove({ U1, U2, F1 }, Target, false);
	World.Clock.AdvanceTick();
	World.Commands.ProcessTick(World.Clock.CurrentTick);
	TestEqual(TEXT("One formation move for the two frigates."), Formations, 1);
	TestEqual(TEXT("The fighter moves on its own."), Moves, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiOrdersAttackTest, "SUI.Orders.DispatchesSpecificHardpointAttackOrder", SUI_TEST_FLAGS)
bool FSuiOrdersAttackTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSuiOrderIssuer Orders(World);
	FSimUnit* U1 = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);
	const FSimEntityId Target(999);
	Orders.IssueAttack({ U1 }, Target, TEXT("shield_gen"), false);
	const FAttackCommand* Got = nullptr;
	FSimCommandRef Keep = MakeShared<FStopCommand>(0, FSimEntityId());
	World.Commands.OnCommandDispatched.AddLambda([&](const FSimCommandRef& C) { if (C->As<FAttackCommand>()) { Keep = C; Got = C->As<FAttackCommand>(); } });
	World.Clock.AdvanceTick();
	World.Commands.ProcessTick(World.Clock.CurrentTick);
	TestNotNull(TEXT("Dispatched."), Got);
	if (Got)
	{
		TestEqual(TEXT("From U1."), Got->IssuerId, U1->Id);
		TestEqual(TEXT("At the target."), Got->TargetEntityId, Target);
		TestEqual(TEXT("At the shield generator."), Got->TargetHardpointSlotId, FName(TEXT("shield_gen")));
	}

	// A click near a hardpoint picks it. Far from every hardpoint picks none.
	FSimUnit* Enemy = World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Sep, U(0, 0, 2000), FQuat::Identity);
	const FSimHardpoint* First = Enemy->Hardpoints.Num() > 0 ? &Enemy->Hardpoints[0] : nullptr;
	if (TestNotNull(TEXT("The frigate has hardpoints."), First))
	{
		// Several hardpoints can share a spot, two guns on one mount. A click there picks one of them, right where we
		// clicked.
		const FName Picked = Orders.PickHardpoint(*Enemy, Enemy->GetHardpointWorldPosition(*First));
		const FSimHardpoint* PickedHardpoint = Enemy->FindHardpoint(Picked);
		if (TestNotNull(TEXT("Near a hardpoint: picks one."), PickedHardpoint))
		{
			TestEqual(TEXT("...and it is at the spot we clicked."), Enemy->GetHardpointWorldPosition(*PickedHardpoint), Enemy->GetHardpointWorldPosition(*First), 0.5);
		}
		TestEqual(TEXT("Far away: none."), Orders.PickHardpoint(*Enemy, Enemy->Position + FVector(0, 0, 5000)), FName());
	}
	TestEqual(TEXT("Stances cycle."), FSuiOrderIssuer::NextStance(EFireStance::HoldFire), EFireStance::FireAtWill);
	return true;
}

#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiRouteDumpTest, "SUI.Orders.RouteToTheFarSideStaysAtHeightAndGoesTheShortWay", SUI_TEST_FLAGS)
bool FSuiRouteDumpTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FCelestialBody Body = SuiTest::Planet(3000.f);
	World.BattleSpace.ConfigureShell(Body.Position, Body.Radius, 300.0, 4000.0);
	World.SpaceFrame.Configure({ Body });
	TArray<FVector> Route;
	World.SpaceFrame.BuildRoute(FSpaceFrame::SurfaceToWorld(Body, 0, 0, 1500), FSpaceFrame::SurfaceToWorld(Body, 0, 160, 1500), World.Rules().PlanetRouteClearanceMeters, Route);
	for (const FVector& Pt : Route)
	{
		double Latitude, Longitude, Altitude;
		FSpaceFrame::WorldToSurface(Body, Pt, Latitude, Longitude, Altitude);
		AddInfo(FString::Printf(TEXT("route point lat %.1f lon %.1f alt %.0f"), Latitude, Longitude, Altitude));
		TestTrue(TEXT("Keeps its height (within the band)."), Altitude > 1000.0 && Altitude < 2500.0);
		TestTrue(TEXT("Goes the short way (eastward)."), Longitude >= -1.0 && Longitude <= 161.0);
	}
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "SimPathPredictor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPathPredictionTest, "SUI.Orders.PredictedPathIsTheShipsRealPathIncludingTurnsAndClimbs", SUI_TEST_FLAGS)
bool FSuiPathPredictionTest::RunTest(const FString& Parameters)
{
	FSimWorld World(SuiTest::Content());
	FCelestialBody Body = SuiTest::Planet(3000.f);
	World.BattleSpace.ConfigureShell(Body.Position, Body.Radius, 300.0, 4000.0);
	World.SpaceFrame.Configure({ Body });
	const FVector Start = FSpaceFrame::SurfaceToWorld(Body, 0, 0, 1500);
	// Facing away from the destination, so the ship has to turn round, climb 1 km and go a third of the way round.
	FSimUnit& Ship = *World.SpawnUnit(SuiTest::Ship(TEXT("ship.frigate.lancer")), SuiTest::Rep, Start,
		World.SpaceFrame.TangentFrame(Start, World.SpaceFrame.TangentToward(Start, FSpaceFrame::SurfaceToWorld(Body, 0, -30, 1500))));
	const FVector Destination = FSpaceFrame::SurfaceToWorld(Body, 15, 120, 2500);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Ship.Id, Destination));
	World.Step();

	FSimPathPredictor Predictor(World.Content);
	TArray<FVector> Predicted;
	TestTrue(TEXT("A path was predicted."), Predictor.Predict(World, Ship, Predicted, 300.f));

	// Now fly the real ship and sample it the same way.
	TArray<FVector> Actual;
	Actual.Add(Ship.Position);
	for (int32 Tick = 1; Tick <= 300 * 30 && Ship.Navigator.HasDestination(); ++Tick)
	{
		World.Step();
		if (Tick % Predictor.SampleEveryTicks == 0) Actual.Add(Ship.Position);
	}
	const int32 Count = FMath::Min(Predicted.Num(), Actual.Num());
	double MaxGap = 0.0, MinAltitude = 1e9;
	for (int32 i = 0; i < Count; ++i)
	{
		MaxGap = FMath::Max(MaxGap, FVector::Distance(Predicted[i], Actual[i]));
		MinAltitude = FMath::Min(MinAltitude, World.SpaceFrame.Altitude(Predicted[i]));
	}
	AddInfo(FString::Printf(TEXT("%d predicted points, %d flown; largest gap %.2f m; lowest %.0f m above the surface."), Predicted.Num(), Actual.Num(), MaxGap, MinAltitude));
	TestTrue(TEXT("The line is the path the ship really flies (within 5 m all the way)."), MaxGap < 5.0);
	TestTrue(TEXT("It ends at the destination."), FVector::Distance(Predicted.Last(), Destination) < 100.0);
	TestTrue(TEXT("It never goes into the planet."), MinAltitude > 0.0);
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "SimCommands.h"
// A ship moving on the player's order keeps that order when an enemy rams and shoots it. It fires back on the way
// but never turns to attack.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiMoveOrderHoldsTest, "SUI.Control.AMoveOrderHoldsWhenAnEnemyRamsAndShootsTheShip", SUI_TEST_FLAGS)
bool FSuiMoveOrderHoldsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(SuiTest::Content());
	FSimUnit* Mine = World.SpawnUnit(SuiTest::Ship(TEXT("ship.battleship.dreadnought")), SuiTest::Rep, FVector::ZeroVector, FQuat::Identity);
	Mine->SetFireStance(EFireStance::FireAtWill);
	const FVector Destination(6000.0, 0.0, 0.0);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Mine->Id, Destination));
	// An enemy frigate parked across its path, guns free, and another charging straight into it.
	FSimUnit* Blocker = World.SpawnUnit(SuiTest::Ship(TEXT("ship.frigate.lancer")), SuiTest::Sep, FVector(1500.0, 60.0, 0.0), FQuat::Identity);
	Blocker->SetFireStance(EFireStance::FireAtWill);
	FSimUnit* Rammer = World.SpawnUnit(SuiTest::Ship(TEXT("ship.frigate.lancer")), SuiTest::Sep, FVector(2500.0, 900.0, 0.0), FQuat::Identity);
	Rammer->SetFireStance(EFireStance::FireAtWill);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Rammer->Id, FVector(2500.0, -900.0, 0.0)));
	bool bEverRetargeted = false, bWasHit = false;
	double Closest = TNumericLimits<double>::Max();
	const float Hull0 = Mine->CurrentHull + Mine->CurrentShields;
	for (int32 i = 0; i < 30 * 240 && Mine->IsAlive(); ++i)
	{
		World.Step();
		bEverRetargeted |= Mine->GetOrderedTarget() != nullptr;
		bWasHit |= Mine->CurrentHull + Mine->CurrentShields < Hull0;
		Closest = FMath::Min(Closest, FVector::Dist(Mine->Position, Destination));
		if (Closest < 120.0) break;
	}
	TestTrue(TEXT("the enemy did hit it on the way (the test proves something)"), bWasHit);
	TestFalse(TEXT("its move order was never turned into an attack"), bEverRetargeted);
	TestTrue(FString::Printf(TEXT("and it got where it was sent (closest %.0f m; a 750 m ship arrives within a few hundred)"), Closest), Closest < 400.0);
	return true;
}
#endif
