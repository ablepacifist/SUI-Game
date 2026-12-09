#include "SuiRtsCameraRig.h"
#include "SimUnit.h"
#include "SpaceFrame.h"
#include "SphereMath.h"
#include "SuiDefinitions.h"

FSuiRtsCameraRig::FSuiRtsCameraRig(const FSpaceFrame& InSpaceFrame, const FBattleSpace& InBattleSpace, const FScaleProfileDefinition* InScale)
	: SpaceFrame(InSpaceFrame), BattleSpace(InBattleSpace), Scale(InScale)
{
	UpdateCamera();
}

bool FSuiRtsCameraRig::IsRoundWorld() const
{
	return SpaceFrame.HasFrameBody();
}

double FSuiRtsCameraRig::MinDistance() const
{
	return Scale ? Scale->MinCameraDistance : 20.0;
}

double FSuiRtsCameraRig::MaxDistance() const
{
	double Max = Scale ? Scale->MaxCameraDistance : 12000.0;
	// Far enough to see the whole battle shell from outside it.
	if (BattleSpace.bIsShell) Max = FMath::Max(Max, BattleSpace.MapRadius * 3.0);
	return Max;
}

FVector FSuiRtsCameraRig::GetHeadingForward() const
{
	return (Frame * SimMath::LocalEuler(0.0, Yaw, 0.0)).GetForwardVector();
}

void FSuiRtsCameraRig::FocusOn(const FVector& Point)
{
	FollowUnit = nullptr;
	Pivot = KeepOutOfBodies(Point, PivotClearance);
	RealignFrame();
	UpdateCamera();
}

void FSuiRtsCameraRig::SetDistance(double InDistance)
{
	if (Scale || BattleSpace.bIsShell) InDistance = FMath::Clamp(InDistance, MinDistance(), MaxDistance());
	Distance = InDistance;
	UpdateCamera();
}

void FSuiRtsCameraRig::SetCameraWorld(const FVector& CameraPosition, const FVector& LookTarget)
{
	// Free placement: no re-levelling and no distance clamp, the camera ends up exactly at CameraPosition looking at
	// LookTarget.
	FollowUnit = nullptr;
	bGlobeView = false;
	Frame = FQuat::Identity;
	Pivot = LookTarget;
	const FVector Direction = (LookTarget - CameraPosition).GetSafeNormal();
	Yaw = FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X));
	Pitch = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(-Direction.Z, -1.0, 1.0)));
	Distance = FVector::Dist(CameraPosition, LookTarget);
	UpdateCamera();
}

void FSuiRtsCameraRig::SetView(const FVector& InPivot, double InYaw, double InPitch, double InDistance)
{
	Yaw = InYaw;
	Pitch = InPitch;
	FocusOn(InPivot);
	SetDistance(InDistance);
}

void FSuiRtsCameraRig::SetViewToward(const FVector& InPivot, const FVector& LookToward, double InPitch, double InDistance)
{
	const FVector P = KeepOutOfBodies(InPivot, PivotClearance);
	const FVector Heading = SpaceFrame.TangentToward(P, LookToward);
	if (IsRoundWorld())
	{
		Frame = SpaceFrame.TangentFrame(P, Heading);
		SetView(P, 0.0, InPitch, InDistance);
	}
	else
	{
		Frame = FQuat::Identity;
		SetView(P, FMath::RadiansToDegrees(FMath::Atan2(Heading.Y, Heading.X)), InPitch, InDistance);
	}
}

void FSuiRtsCameraRig::SetBookmark(int32 Index)
{
	Bookmarks.Add(Index, Capture());
}

bool FSuiRtsCameraRig::RecallBookmark(int32 Index)
{
	if (const FSuiCameraBookmark* B = Bookmarks.Find(Index))
	{
		bGlobeView = false;
		Restore(*B);
		return true;
	}
	return false;
}

FSuiCameraBookmark FSuiRtsCameraRig::Capture() const
{
	return FSuiCameraBookmark{ Pivot, Yaw, Pitch, Distance, Frame };
}

void FSuiRtsCameraRig::Restore(const FSuiCameraBookmark& B)
{
	FollowUnit = nullptr;
	Pivot = B.Pivot;
	Yaw = B.Yaw;
	Pitch = B.Pitch;
	Distance = B.Distance;
	Frame = B.Frame;
	UpdateCamera();
}

void FSuiRtsCameraRig::ToggleGlobeView()
{
	if (!IsRoundWorld()) return;
	if (bGlobeView)
	{
		bGlobeView = false;
		Restore(BeforeGlobe);
		return;
	}
	BeforeGlobe = Capture();
	bGlobeView = true;
	const FCelestialBody& Body = SpaceFrame.GetPrimary();
	FollowUnit = nullptr;
	Pivot = Body.Position + SpaceFrame.LocalUp(Pivot) * (Body.Radius + PivotClearance);
	RealignFrame();
	Pitch = 89.0;
	Distance = FMath::Clamp(BattleSpace.MapRadius * 2.6, MinDistance(), MaxDistance());
	UpdateCamera();
}

void FSuiRtsCameraRig::ManualUpdate(float DeltaTime, const FVector2D& Pan, float Vertical, const FVector2D& Orbit, float Zoom)
{
	FollowRiddenBody();

	// Zoom flies the view forward or back along the look direction like a throttle. It's fully reversible, so the camera can
	// never get stuck, and the camera-to-pivot distance never changes.
	if (FMath::Abs(Zoom) > 0.001f)
	{
		// Zoom speed follows the height above the nearest body's surface: far out a notch covers a lot, near the ground
		// it's fine. With no bodies it follows the camera distance. It never drops below a floor.
		const FVector Look = (Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0)).GetForwardVector();
		double Altitude = 0.0;
		if (SpaceFrame.NearestBody(Pivot, Altitude) >= 0)
		{
			// Each notch scales the height above the surface by the same factor, so a notch in and a notch out cancel.
			const double Reach = FMath::Max(50.0, FMath::Abs(Altitude));
			const double Exponent = FMath::Clamp(1.5 * static_cast<double>(Zoom) * DeltaTime, -3.0, 3.0);
			Pivot += Look * (Reach * (1.0 - FMath::Exp(-Exponent))); // Zoom > 0 flies in, < 0 back out
		}
		else
		{
			const double ZoomSpeed = FMath::Max(80.0, Distance * 1.5); // no bodies at all
			Pivot += Look * (Zoom * ZoomSpeed * DeltaTime);
		}
	}

	// Orbit with the middle mouse. There's no fixed up to snap back to.
	if (Orbit.SizeSquared() > 0.001)
	{
		Yaw += Orbit.X * OrbitSensitivity;
		Pitch = FMath::Clamp(Pitch - Orbit.Y * OrbitSensitivity, -89.0, 89.0); // avoid gimbal lock at the poles
	}

	// Follow a unit, or pan freely.
	if (FollowUnit && !FollowUnit->IsAlive()) FollowUnit = nullptr;
	if (FollowUnit)
	{
		Pivot = FollowUnit->Position;
	}
	else
	{
		const double Speed = FMath::Max(PanSpeed, Distance * 0.45);
		// Pan in the plane of the view. The camera isn't bound to a body, so this is a straight line.
		const FVector MoveDirection = (Frame * SimMath::LocalEuler(0.0, Yaw, 0.0)).RotateVector(FVector(Pan.Y, Pan.X, 0.0));
		Pivot += MoveDirection * (Speed * DeltaTime);
		// Up and down move along the camera's own up.
		if (FMath::Abs(Vertical) > 0.001f) Pivot += Frame.GetUpVector() * (Vertical * VerticalSpeed * DeltaTime);
	}

	// Near a body the camera eases upright relative to it. Far from every body it stays free with no global up. The
	// change fades in over one body radius of altitude so it never snaps. Bodies never block the camera.
	{
		double Altitude = 0.0;
		const int32 Near = SpaceFrame.NearestBody(Pivot, Altitude);
		if (Near >= 0)
		{
			const FCelestialBody& Body = SpaceFrame.GetBodies()[Near];
			const double Band = FMath::Max(2000.0, static_cast<double>(Body.Radius));
			const double Closeness = FMath::Clamp(1.0 - Altitude / Band, 0.0, 1.0);
			if (Closeness > 0.0)
			{
				const FVector Want = (Pivot - Body.Position).GetSafeNormal();
				const FVector Have = Frame.GetUpVector();
				if (!Want.IsNearlyZero() && FVector::DotProduct(Want, Have) < 0.99999)
				{
					const FQuat Full = FQuat::FindBetweenNormals(Have, Want);
					// Ease a fraction toward upright each tick, snappier the closer the camera is.
					Frame = (FQuat::Slerp(FQuat::Identity, Full, FMath::Clamp(Closeness * 0.25, 0.0, 1.0)) * Frame).GetNormalized();
				}
			}
		}
	}

	UpdateCamera();
}

void FSuiRtsCameraRig::FollowRiddenBody()
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	if (Bodies.IsValidIndex(RiddenBody)) Pivot += Bodies[RiddenBody].Position - RiddenBodyPosition;
}

void FSuiRtsCameraRig::RememberRiddenBody()
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	double Altitude = 0.0;
	const int32 Near = SpaceFrame.NearestBody(Pivot, Altitude);
	const bool bClose = Near >= 0 && Altitude < FMath::Max(2000.0, static_cast<double>(Bodies[Near].Radius));
	RiddenBody = bClose ? Near : INDEX_NONE;
	RiddenBodyPosition = bClose ? Bodies[Near].Position : FVector::ZeroVector;
}

void FSuiRtsCameraRig::RealignFrame()
{
	// The smallest rotation turning the frame's up into the local up, so the heading never snaps at the poles.
	const FVector Want = SpaceFrame.LocalUp(Pivot);
	const FVector Have = Frame.GetUpVector();
	if (FVector::DotProduct(Want, Have) > 0.9999999) return;
	Frame = (FQuat::FindBetweenNormals(Have, Want) * Frame).GetNormalized();
}

FVector FSuiRtsCameraRig::KeepOutOfBodies(const FVector& InP, double Clearance) const
{
	FVector P = InP;
	for (const FCelestialBody& Body : SpaceFrame.GetBodies())
	{
		const FVector D = P - Body.Position;
		const double Min = Body.Radius + Clearance;
		if (D.SizeSquared() >= Min * Min) continue;
		P = Body.Position + (D.SizeSquared() > 1e-6 ? D.GetSafeNormal() : SpaceFrame.LocalUp(P)) * Min;
	}
	return P;
}

void FSuiRtsCameraRig::UpdateCamera()
{
	// The camera sits exactly at its distance behind the pivot, even inside a body, so it can fly through planets.
	const FQuat Rotation = Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0);
	const FVector Back = -Rotation.GetForwardVector();
	CameraLocation = Pivot + Back * Distance;
	CameraRotation = Rotation;
	RememberRiddenBody();
}
