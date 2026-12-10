#pragma once

#include "CoreMinimal.h"

class FSpaceFrame;
class FBattleSpace;

/**
 * The radar's projection. On a round map the planet is unrolled around the point under the camera, azimuthal
 * equidistant with the camera heading up: the centre is under the camera, the middle ring is the horizon and the rim is straight
 * through the planet. On a flat map it's a top-down view of the bounds.
 */
class SUICONTROL_API FSuiRadar
{
public:
	/** Set up the projection for this frame from the camera's pivot and heading and the radar's on-screen circle. */
	void Configure(const FSpaceFrame& Frame, const FBattleSpace& Space, const FVector& Pivot, const FVector& HeadingForward, const FVector2D& CentrePx, float RadiusPx);

	bool IsRound() const { return bRound; }
	FVector2D GetCentrePx() const { return Centre; }
	float GetRadiusPx() const { return Radius; }
	bool ContainsPx(const FVector2D& Px) const { return FVector2D::Distance(Px, Centre) <= Radius; }
	FVector GetPlanetCentre() const { return PlanetCentre; }
	double GetPlanetRadius() const { return PlanetRadius; }

	/** World point, sim metres, to a radar screen position. */
	FVector2D WorldToRadar(const FVector& World) const;
	/** The world point under a radar position: on the sphere at RadiusFromCentre - round, 0 = the surface, or the plane, flat. */
	FVector RadarToWorld(const FVector2D& Px, double RadiusFromCentre = 0.0) const;
	/** Angle round the planet from the point under the camera, degrees: 0 straight below, 180 straight through. */
	double AngleFromCamera(const FVector& World) const;
	/** A sphere's radius, such as a jump point's, in radar pixels. */
	double SphereRadiusPx(const FVector& ZoneCentre, double ZoneRadius) const;

private:
	bool bRound = false;
	FVector PlanetCentre = FVector::ZeroVector;
	double PlanetRadius = 0.0;
	FVector N = FVector::ZeroVector;       // up under the camera, round
	FVector Heading = FVector::ZeroVector;  // radar "up" direction, flattened onto the tangent plane
	FVector Right = FVector::ZeroVector;
	FVector2D Centre = FVector2D::ZeroVector;
	float Radius = 125.f;
	double Range = 9000.0; // flat maps: world distance from the centre to the rim
};
