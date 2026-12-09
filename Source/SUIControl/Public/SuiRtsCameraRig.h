#pragma once

#include "CoreMinimal.h"

class FSpaceFrame;
class FBattleSpace;
class FSimUnit;
struct FScaleProfileDefinition;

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
};
