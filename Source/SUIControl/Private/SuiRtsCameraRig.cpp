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
	Flight.bActive = false;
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
	Flight.bActive = false;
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
	Flight.bActive = false;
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

	// Any camera input of the player's own stops a flight where it is.
	if (Flight.bActive)
	{
		const bool bInput = Pan.SizeSquared() > 0.001 || FMath::Abs(Vertical) > 0.001f || Orbit.SizeSquared() > 0.001 || FMath::Abs(Zoom) > 0.001f;
		if (!bInput)
		{
			StepFlight(DeltaTime);
			return;
		}
		Flight.bActive = false;
	}

	// Pans ease in and out instead of starting and stopping dead.
	const double Catch = Easing > 0.0 ? 1.0 - FMath::Exp(-Easing * DeltaTime) : 1.0;
	PanVelocity += (Pan - PanVelocity) * Catch;
	VerticalVelocity += static_cast<float>((Vertical - VerticalVelocity) * Catch);
	if (PanVelocity.SizeSquared() < 1e-6 && Pan.IsZero()) PanVelocity = FVector2D::ZeroVector;
	if (FMath::Abs(VerticalVelocity) < 1e-3f && Vertical == 0.f) VerticalVelocity = 0.f;

	// Zoom flies the view forward or back like a throttle, toward the point under the cursor when there is one, so that
	// point stays where it is on screen. It's fully reversible, so the camera can never get stuck, and the camera-to-pivot
	// distance never changes.
	if (FMath::Abs(Zoom) > 0.001f)
	{
		const FVector Look = (Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0)).GetForwardVector();
		const FVector Along = ZoomDirection.IsNearlyZero() ? Look : ZoomDirection.GetSafeNormal();
		// Zoom speed follows the height above the nearest body's surface: far out a notch covers a lot, near the ground
		// it's fine. Zooming in at a body under the cursor it follows the distance to that spot instead, so it slows on
		// the way in and never flies through it. With no bodies it follows the camera distance.
		double Altitude = 0.0;
		if (SpaceFrame.NearestBody(Pivot, Altitude) >= 0)
		{
			double Reach = FMath::Max(50.0, FMath::Abs(Altitude));
			if (Zoom > 0.f && !ZoomDirection.IsNearlyZero())
			{
				double Nearest = TNumericLimits<double>::Max();
				for (const FCelestialBody& Body : SpaceFrame.GetBodies())
				{
					double TNear, TFar;
					if (SphereMath::RayHitSphere(CameraLocation, Along, Body.Position, Body.Radius, TNear, TFar) && TNear > 0.0) Nearest = FMath::Min(Nearest, TNear);
				}
				if (Nearest < TNumericLimits<double>::Max()) Reach = FMath::Max(0.0, Nearest - CameraClearance);
			}
			// Each notch scales the distance by the same factor, so a notch in and a notch out cancel.
			const double Exponent = FMath::Clamp(1.5 * static_cast<double>(Zoom) * DeltaTime, -3.0, 3.0);
			Pivot += Along * (Reach * (1.0 - FMath::Exp(-Exponent))); // Zoom > 0 flies in, < 0 back out
		}
		else
		{
			const double ZoomSpeed = FMath::Max(80.0, Distance * 1.5); // no bodies at all
			Pivot += Along * (Zoom * ZoomSpeed * DeltaTime);
		}
	}

	// Turn with the middle mouse. There's no fixed up to snap back to. Let go mid-turn and it glides to a stop.
	if (Orbit.SizeSquared() > 0.001)
	{
		const FVector2D Turn = Orbit * OrbitSensitivity;
		Yaw += Turn.X;
		Pitch = FMath::Clamp(Pitch - Turn.Y, -89.0, 89.0); // avoid gimbal lock at the poles
		if (DeltaTime > 0.f) OrbitVelocity = FMath::Lerp(OrbitVelocity, Turn / DeltaTime, 0.5);
		SpinVelocity = FVector2D::ZeroVector;
	}
	else if (bOrbitHeld || Easing <= 0.0)
	{
		OrbitVelocity = FVector2D::ZeroVector;
	}
	else if (!OrbitVelocity.IsNearlyZero(0.05))
	{
		OrbitVelocity *= FMath::Exp(-Glide * DeltaTime);
		Yaw += OrbitVelocity.X * DeltaTime;
		Pitch = FMath::Clamp(Pitch - OrbitVelocity.Y * DeltaTime, -89.0, 89.0);
	}
	else
	{
		OrbitVelocity = FVector2D::ZeroVector;
	}

	// Turning the globe under the camera: this frame's drag, or the glide after it.
	if (bSpunThisFrame)
	{
		ApplySpin(SpinBodyIndex, PendingSpin, DeltaTime);
		if (DeltaTime > 0.f) SpinVelocity = FMath::Lerp(SpinVelocity, PendingSpin / DeltaTime, 0.5);
		OrbitVelocity = FVector2D::ZeroVector;
	}
	else if (bOrbitHeld || Easing <= 0.0)
	{
		SpinVelocity = FVector2D::ZeroVector;
	}
	else if (!SpinVelocity.IsNearlyZero(0.5))
	{
		SpinVelocity *= FMath::Exp(-Glide * DeltaTime);
		ApplySpin(SpinBodyIndex, SpinVelocity * DeltaTime, DeltaTime);
	}
	else
	{
		SpinVelocity = FVector2D::ZeroVector;
	}
	PendingSpin = FVector2D::ZeroVector;
	bSpunThisFrame = false;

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
		const FVector MoveDirection = (Frame * SimMath::LocalEuler(0.0, Yaw, 0.0)).RotateVector(FVector(PanVelocity.Y, PanVelocity.X, 0.0));
		Pivot += MoveDirection * (Speed * DeltaTime);
		// Up and down move along the camera's own up.
		if (FMath::Abs(VerticalVelocity) > 0.001f) Pivot += Frame.GetUpVector() * (VerticalVelocity * VerticalSpeed * DeltaTime);
	}

	// Near a body the camera eases upright relative to it. Far from every body it stays free with no global up. The
	// change fades in over one body radius of the camera's altitude, not the pivot's, which can be far ahead of it, so it
	// never snaps. Bodies never block the camera.
	{
		const FVector Eye = Pivot - (Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0)).GetForwardVector() * Distance;
		double Altitude = 0.0;
		const int32 Near = SpaceFrame.NearestBody(Eye, Altitude);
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
					// Ease a fraction toward upright each tick, snappier the closer the camera is. The camera turns where it
					// is rather than swinging round the pivot, so what is under the cursor stays put.
					Frame = (FQuat::Slerp(FQuat::Identity, Full, FMath::Clamp(Closeness * 0.25, 0.0, 1.0)) * Frame).GetNormalized();
					Pivot = Eye + (Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0)).GetForwardVector() * Distance;
				}
			}
		}
	}

	UpdateCamera();
}

void FSuiRtsCameraRig::SpinBody(int32 BodyIndex, const FVector2D& Drag)
{
	if (!SpaceFrame.GetBodies().IsValidIndex(BodyIndex)) return;
	Flight.bActive = false;
	FollowUnit = nullptr;
	bGlobeView = false;
	if (SpinBodyIndex != BodyIndex) SpinVelocity = FVector2D::ZeroVector;
	SpinBodyIndex = BodyIndex;
	PendingSpin += Drag;
	bSpunThisFrame = true;
}

void FSuiRtsCameraRig::ApplySpin(int32 BodyIndex, const FVector2D& Pixels, float DeltaTime)
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	if (!Bodies.IsValidIndex(BodyIndex) || Pixels.IsNearlyZero()) return;
	const FCelestialBody& Body = Bodies[BodyIndex];
	const FVector North = Body.GetOrientation().RotateVector(FVector::ZAxisVector);
	const FVector Eye = Pivot - (Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0)).GetForwardVector() * Distance;
	const FVector FromCentre = Eye - Body.Position;
	if (FromCentre.IsNearlyZero() || Body.Radius <= 0.f) return;
	// The ground in the middle of the screen moves about as fast as the mouse: further out, each pixel turns it more.
	const double CameraAltitude = FMath::Max(20.0, FromCentre.Size() - Body.Radius);
	const double RadiansPerPixel = 0.0015 * CameraAltitude / Body.Radius;
	const FVector Normal = FromCentre.GetSafeNormal();
	// The camera moves against the drag along the surface, as if the globe were grabbed and pulled.
	FVector Move = -(CameraRotation.GetRightVector() * Pixels.X + CameraRotation.GetUpVector() * Pixels.Y);
	Move = (Move - Normal * FVector::DotProduct(Move, Normal)).GetSafeNormal() * Pixels.Size();
	auto TurnAlong = [&](const FVector& Along)
	{
		const FVector Axis = FVector::CrossProduct(Normal, Along).GetSafeNormal();
		return Axis.IsNearlyZero() ? FQuat::Identity : FQuat(Axis, Along.Size() * RadiansPerPixel);
	};
	FQuat Turn = TurnAlong(Move);
	// Near a pole only the east-west part is kept, so it stops short of the pole and north stays defined.
	const double OldLatitude = FMath::Asin(FMath::Clamp(FVector::DotProduct(Normal, North), -1.0, 1.0));
	const double NewLatitude = FMath::Asin(FMath::Clamp(FVector::DotProduct(Turn.RotateVector(Normal), North), -1.0, 1.0));
	if (FMath::Abs(NewLatitude) > FMath::DegreesToRadians(85.0) && FMath::Abs(NewLatitude) > FMath::Abs(OldLatitude))
	{
		const FVector East = FVector::CrossProduct(North, Normal).GetSafeNormal();
		Turn = TurnAlong(East * FVector::DotProduct(Move, East));
	}
	// The camera goes round the body at the same height, turning with it.
	const FVector NewEye = Body.Position + Turn.RotateVector(FromCentre);
	Frame = (Turn * Frame).GetNormalized();
	Pivot = NewEye + (Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0)).GetForwardVector() * Distance;
	EaseNorthUp(Body, 1.0 - FMath::Exp(-6.0 * DeltaTime));
	UpdateCamera();
}

void FSuiRtsCameraRig::EaseNorthUp(const FCelestialBody& Body, double Amount)
{
	// Fold the yaw into the frame so the view doesn't move, then turn the frame toward up away from the body and
	// forward to its north. The camera turns where it is, so its height doesn't change.
	const FVector Eye = Pivot - (Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0)).GetForwardVector() * Distance;
	Frame = (Frame * SimMath::LocalEuler(0.0, Yaw, 0.0)).GetNormalized();
	Yaw = 0.0;
	const FVector North = Body.GetOrientation().RotateVector(FVector::ZAxisVector);
	const FVector Up = (Eye - Body.Position).GetSafeNormal();
	const FVector NorthAlong = (North - Up * FVector::DotProduct(North, Up)).GetSafeNormal();
	if (!Up.IsNearlyZero() && !NorthAlong.IsNearlyZero())
	{
		const FQuat NorthUp = FRotationMatrix::MakeFromXZ(NorthAlong, Up).ToQuat();
		Frame = FQuat::Slerp(Frame, NorthUp, FMath::Clamp(Amount, 0.0, 1.0)).GetNormalized();
	}
	Pivot = Eye + (Frame * SimMath::LocalEuler(Pitch, Yaw, 0.0)).GetForwardVector() * Distance;
}

void FSuiRtsCameraRig::FlyToBody(int32 BodyIndex, const FVector& SurfacePoint, double Seconds)
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	if (!Bodies.IsValidIndex(BodyIndex)) return;
	const FCelestialBody& Body = Bodies[BodyIndex];
	FVector Up = (SurfacePoint - Body.Position).GetSafeNormal();
	if (Up.IsNearlyZero()) Up = (CameraLocation - Body.Position).GetSafeNormal();
	const FVector North = Body.GetOrientation().RotateVector(FVector::ZAxisVector);
	FVector NorthAlong = (North - Up * FVector::DotProduct(North, Up)).GetSafeNormal();
	if (NorthAlong.IsNearlyZero()) NorthAlong = SphereMath::ProjectOnPlaneSafe(CameraRotation.GetForwardVector(), Up);
	// Looking down on the spot from about one radius up, north at the top of the screen.
	FSuiCameraBookmark End;
	End.Pivot = Body.Position + Up * (Body.Radius + PivotClearance);
	End.Frame = FRotationMatrix::MakeFromXZ(NorthAlong, Up).ToQuat();
	End.Yaw = 0.0;
	End.Pitch = 55.0;
	End.Distance = FMath::Max(MinDistance(), Body.Radius * 0.9);
	bSystemView = false;
	StartFlight(End, BodyIndex, Seconds);
}

void FSuiRtsCameraRig::StartFlight(const FSuiCameraBookmark& End, int32 BodyIndex, double Seconds)
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	FollowUnit = nullptr;
	bGlobeView = false;
	Flight.bActive = true;
	Flight.Time = 0.0;
	Flight.Seconds = FMath::Max(0.1, Seconds);
	Flight.BodyIndex = Bodies.IsValidIndex(BodyIndex) ? BodyIndex : INDEX_NONE;
	Flight.StartBody = Bodies.IsValidIndex(BodyIndex) ? Bodies[BodyIndex].Position : FVector::ZeroVector;
	Flight.StartCamera = CameraLocation;
	Flight.StartRotation = CameraRotation;
	Flight.StartDistance = Distance;
	Flight.End = End;
	PanVelocity = OrbitVelocity = SpinVelocity = FVector2D::ZeroVector;
	VerticalVelocity = 0.f;
}

void FSuiRtsCameraRig::StepFlight(float DeltaTime)
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	Flight.Time += DeltaTime;
	const double T = FMath::Clamp(Flight.Time / Flight.Seconds, 0.0, 1.0);
	const double S = T * T * T * (T * (T * 6.0 - 15.0) + 10.0); // eases out of the start and into the end
	FSuiCameraBookmark End = Flight.End;
	const bool bBody = Bodies.IsValidIndex(Flight.BodyIndex);
	if (bBody) End.Pivot += Bodies[Flight.BodyIndex].Position - Flight.StartBody; // the body moved on its orbit meanwhile
	if (T >= 1.0)
	{
		Flight.bActive = false;
		Restore(End);
		return;
	}
	const FQuat EndRotation = End.Frame * SimMath::LocalEuler(End.Pitch, End.Yaw, 0.0);
	const FVector EndCamera = End.Pivot - EndRotation.GetForwardVector() * End.Distance;
	// A straight line bowed out into an arc, away from the body flown to so it never cuts through it.
	const FVector Mid = (Flight.StartCamera + EndCamera) * 0.5;
	double Bow = 0.25 * FVector::Dist(Flight.StartCamera, EndCamera);
	FVector Outward = EndRotation.GetUpVector();
	if (bBody)
	{
		const FCelestialBody& Body = Bodies[Flight.BodyIndex];
		Outward = (Mid - Body.Position).GetSafeNormal();
		if (Outward.IsNearlyZero()) Outward = EndRotation.GetUpVector();
		Bow = FMath::Max(Bow, Body.Radius * 1.2 - FVector::Dist(Mid, Body.Position));
	}
	// Bodies on the way it skims over rather than going through, the one it set off from too.
	const FVector Camera = KeepOutOfBodies(FMath::Lerp(Flight.StartCamera, EndCamera, S) + Outward * (FMath::Sin(PI * S) * Bow), 200.0);
	const FQuat Rotation = FQuat::Slerp(Flight.StartRotation, EndRotation, S).GetNormalized();
	Distance = FMath::Lerp(Flight.StartDistance, End.Distance, S);
	Frame = Rotation;
	Yaw = 0.0;
	Pitch = 0.0;
	Pivot = Camera + Rotation.GetForwardVector() * Distance;
	UpdateCamera();
}

void FSuiRtsCameraRig::ToggleSystemView()
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	if (Bodies.Num() == 0) return;
	if (bSystemView)
	{
		// Back to the view before, carried along with the body it was over.
		bSystemView = false;
		FSuiCameraBookmark Back = BeforeSystem;
		if (Bodies.IsValidIndex(BeforeSystemBody)) Back.Pivot += Bodies[BeforeSystemBody].Position - BeforeSystemBodyPosition;
		StartFlight(Back, BeforeSystemBody, 2.5);
		return;
	}
	BeforeSystem = Flight.bActive ? Flight.End : Capture();
	BeforeSystemBody = RiddenBody;
	BeforeSystemBodyPosition = Bodies.IsValidIndex(RiddenBody) ? Bodies[RiddenBody].Position : FVector::ZeroVector;
	FVector CameraAt, Centre;
	GetSystemViewpoint(CameraAt, Centre);
	FSuiCameraBookmark End;
	End.Pivot = Centre;
	End.Frame = FRotationMatrix::MakeFromXZ(Centre - CameraAt, SystemUp()).ToQuat();
	End.Yaw = 0.0;
	End.Pitch = 0.0;
	End.Distance = FVector::Dist(Centre, CameraAt);
	bSystemView = true;
	StartFlight(End, INDEX_NONE, 2.5);
}

FVector FSuiRtsCameraRig::SystemUp() const
{
	// Square to the plane the bodies orbit in, on the side of the first body's north.
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	const FVector North = Bodies.Num() > 0 ? Bodies[0].GetOrientation().RotateVector(FVector::ZAxisVector) : FVector::ZAxisVector;
	for (const FCelestialBody& Body : Bodies)
	{
		if (!Body.bOrbiting) continue;
		FVector Normal = FVector::CrossProduct(Body.OrbitU, Body.OrbitV).GetSafeNormal();
		if (Normal.IsNearlyZero()) continue;
		return FVector::DotProduct(Normal, North) < 0.0 ? -Normal : Normal;
	}
	return North;
}

void FSuiRtsCameraRig::GetSystemViewpoint(FVector& OutCamera, FVector& OutCentre) const
{
	const TArray<FCelestialBody>& Bodies = SpaceFrame.GetBodies();
	FBox Box(ForceInit);
	for (const FCelestialBody& Body : Bodies) Box += FBox::BuildAABB(Body.Position, FVector(Body.Radius));
	OutCentre = Box.IsValid ? Box.GetCenter() : Pivot;
	double Radius = 1000.0;
	for (const FCelestialBody& Body : Bodies) Radius = FMath::Max(Radius, FVector::Dist(Body.Position, OutCentre) + Body.Radius);
	// From above the orbit plane and a little to one side, keeping the heading the camera has now, far enough to fit it all.
	const FVector Up = SystemUp();
	const FVector Side = SphereMath::ProjectOnPlaneSafe(-CameraRotation.GetForwardVector(), Up);
	const FVector From = (Up * 0.8 + Side * 0.6).GetSafeNormal();
	OutCamera = OutCentre + From * (Radius * 2.4);
}

bool FSuiRtsCameraRig::IsSystemView() const
{
	double Altitude = 0.0;
	const int32 Near = SpaceFrame.NearestBody(CameraLocation, Altitude);
	if (Near < 0) return false;
	return Altitude > SystemViewRadii * SpaceFrame.GetBodies()[Near].Radius;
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
