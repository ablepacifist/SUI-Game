#pragma once

#include "CoreMinimal.h"

class FSpaceFrame;
class FBattleSpace;
class FSimUnit;
struct FScaleProfileDefinition;
struct FCelestialBody;

/** A saved camera view - Ctrl+F5..F7 saves, F5..F7 recalls. */
struct FSuiCameraBookmark
{
	FVector Pivot = FVector::ZeroVector;
	double Yaw = 0.0;
	double Pitch = 35.0;
	double Distance = 400.0;
	/** The camera's frame, its "up" on a round map. */
	FQuat Frame = FQuat::Identity;
};

/**
 * The command camera, in sim metres and without engine objects. It orbits a pivot - yaw, pitch, distance, pans,
 * rises and sinks, focuses, follows a unit and keeps bookmarks. On round maps yaw and pitch are relative to a frame
 * whose up is the local up under the pivot, carried along while panning. Positive pitch looks down.
 */
class SUICONTROL_API FSuiRtsCameraRig
{
public:
	FSuiRtsCameraRig(const FSpaceFrame& InSpaceFrame, const FBattleSpace& InBattleSpace, const FScaleProfileDefinition* InScale = nullptr);

	/** One frame of input. Pan: x right, y forward (-1..1). Vertical: +1 up. Orbit: mouse pixels - x right, y up. Zoom: + in. */
	void ManualUpdate(float DeltaTime, const FVector2D& Pan, float Vertical, const FVector2D& Orbit, float Zoom);

	void FocusOn(const FVector& Point);
	void SetDistance(double InDistance);
	/** Frames a point: yaw and pitch in degrees relative to the local frame, yaw 0 = the frame's forward. */
	void SetView(const FVector& Pivot, double InYaw, double InPitch, double InDistance);
	/** Absolute free placement: camera exactly at CameraPosition looking at LookTarget, no re-level, no distance clamp. */
	void SetCameraWorld(const FVector& CameraPosition, const FVector& LookTarget);
	/** Frames a point looking toward another - along the surface on a round map, upright for that spot. */
	void SetViewToward(const FVector& Pivot, const FVector& LookToward, double InPitch, double InDistance);
	/** Keeps the pivot on a unit until it dies or another view is chosen. Null stops following. */
	void SetFollowUnit(const FSimUnit* Unit) { FollowUnit = Unit; }

	void SetBookmark(int32 Index);
	bool RecallBookmark(int32 Index);
	/** Round maps: the whole planet from straight above the point under the camera, or back to the view before. */
	void ToggleGlobeView();

	/** Scroll zoom flies along this direction, the ray under the cursor, so the point under it stays put. Zero = ahead. */
	void SetZoomDirection(const FVector& Direction) { ZoomDirection = Direction; }
	/** The middle mouse is held this frame: a still mouse stops the turn instead of letting it glide on. */
	void SetOrbitHeld(bool bHeld) { bOrbitHeld = bHeld; }
	/** Turns the globe under the camera, as if grabbing it: drag in mouse pixels, x right, y up. Screen up eases to the
	 *  body's north. Glides to a stop when the drag ends, like the other moves. */
	void SpinBody(int32 BodyIndex, const FVector2D& Drag);
	/** Flies the camera in a smooth arc to look down on a point of a body, riding along with it as it orbits. Any camera
	 *  input stops the flight where it is. */
	void FlyToBody(int32 BodyIndex, const FVector& SurfacePoint, double Seconds = 2.5);
	bool IsFlying() const { return Flight.bActive; }
	/** Flies far out to see the whole system, or back to the view before. */
	void ToggleSystemView();
	/** Far enough from every body that it is drawn as an icon: more than SystemViewRadii of its radius above the nearest. */
	bool IsSystemView() const;
	/** Where the system view looks from and at, framing every body. */
	void GetSystemViewpoint(FVector& OutCamera, FVector& OutCentre) const;

	FVector GetPivot() const { return Pivot; }
	double GetYaw() const { return Yaw; }
	double GetPitch() const { return Pitch; }
	double GetDistance() const { return Distance; }
	FQuat GetFrame() const { return Frame; }
	FVector GetFrameUp() const { return Frame.GetUpVector(); }
	/** The direction the camera heads, flattened onto the frame, pans move this way. */
	FVector GetHeadingForward() const;
	bool IsGlobeView() const { return bGlobeView; }
	const FSimUnit* GetFollowUnit() const { return FollowUnit; }

	/** Where the camera is, metres, and where it looks, after keeping it out of bodies. */
	FVector GetCameraLocation() const { return CameraLocation; }
	FQuat GetCameraRotation() const { return CameraRotation; }

	double MinDistance() const;
	double MaxDistance() const;

	double PanSpeed = 250.0;
	double VerticalSpeed = 200.0;
	double OrbitSensitivity = 0.2;
	/** How quickly pans and turns catch up with the keys and mouse, per second. Higher is snappier; 0 turns easing off. */
	double Easing = 8.0;
	/** How quickly a turn or a globe spin glides to a stop after the mouse is let go, per second. */
	double Glide = 4.0;
	/** The system view starts this many radii above the nearest body. */
	double SystemViewRadii = 3.0;

	/** How far above a body's surface the pivot and camera stay. Small so the camera can come down to the ground. */
	static constexpr double PivotClearance = 3.0;
	static constexpr double CameraClearance = 2.5;

private:
	bool IsRoundWorld() const;
	void RealignFrame();
	/** Moves the pivot along with the body it is close to, so a moving planet stays put under the camera. */
	void FollowRiddenBody();
	/** Notes the body the pivot is close to, within one radius of its surface, and where that body is now. */
	void RememberRiddenBody();
	FVector KeepOutOfBodies(const FVector& P, double Clearance) const;
	void UpdateCamera();
	FSuiCameraBookmark Capture() const;
	void Restore(const FSuiCameraBookmark& B);
	/** Starts a flight from the current view to End. With a body, End is kept relative to it while it moves. */
	void StartFlight(const FSuiCameraBookmark& End, int32 BodyIndex, double Seconds);
	void StepFlight(float DeltaTime);
	void ApplySpin(int32 BodyIndex, const FVector2D& Pixels, float DeltaTime);
	/** Square to the plane the bodies orbit in. */
	FVector SystemUp() const;
	/** Turns the frame toward screen up on the body's north, a fraction Amount of the way. */
	void EaseNorthUp(const FCelestialBody& Body, double Amount);

	const FSpaceFrame& SpaceFrame;
	const FBattleSpace& BattleSpace;
	const FScaleProfileDefinition* Scale = nullptr;

	FVector Pivot = FVector::ZeroVector;
	double Yaw = 0.0;
	double Pitch = 35.0;
	double Distance = 400.0;
	FQuat Frame = FQuat::Identity;
	const FSimUnit* FollowUnit = nullptr;
	TMap<int32, FSuiCameraBookmark> Bookmarks;
	bool bGlobeView = false;
	FSuiCameraBookmark BeforeGlobe;
	int32 RiddenBody = INDEX_NONE;
	FVector RiddenBodyPosition = FVector::ZeroVector;

	FVector CameraLocation = FVector::ZeroVector;
	FQuat CameraRotation = FQuat::Identity;

	// Easing and glide
	FVector2D PanVelocity = FVector2D::ZeroVector;
	float VerticalVelocity = 0.f;
	FVector2D OrbitVelocity = FVector2D::ZeroVector; // degrees a second
	FVector2D SpinVelocity = FVector2D::ZeroVector;  // pixels a second
	FVector2D PendingSpin = FVector2D::ZeroVector;
	int32 SpinBodyIndex = INDEX_NONE;
	bool bSpunThisFrame = false;
	bool bOrbitHeld = false;
	FVector ZoomDirection = FVector::ZeroVector;

	struct FFlight
	{
		bool bActive = false;
		double Time = 0.0;
		double Seconds = 1.0;
		int32 BodyIndex = INDEX_NONE;
		FVector StartBody = FVector::ZeroVector; // where the body was when the flight started
		FVector StartCamera = FVector::ZeroVector;
		FQuat StartRotation = FQuat::Identity;
		double StartDistance = 0.0;
		FSuiCameraBookmark End;
	};
	FFlight Flight;
	bool bSystemView = false;
	FSuiCameraBookmark BeforeSystem;
	int32 BeforeSystemBody = INDEX_NONE;
	FVector BeforeSystemBodyPosition = FVector::ZeroVector;
};
