#pragma once

#include "CoreMinimal.h"
#include "SuiDefinitions.h"

/**
 * Where "up" comes from without a global up: the local up away from the planet, altitude, tangent directions,
 * sight lines blocked by bodies and routes around them. Without a body that sets the frame - flat maps, tests - up is
 * +Z and altitude is Z.
 */
class SUISIM_API FSpaceFrame
{
public:
	void Reset();
	void Configure(const TArray<FCelestialBody>& InBodies);
	/** Adds one body - for example a flat map's backdrop planet, as an obstacle only. */
	void AddBody(const FCelestialBody& Body);

	/** Any body - planet, moon, asteroid - in the battle. */
	bool HasBodies() const { return Bodies.Num() > 0; }
	/** A body defines the local up, round maps. False on flat maps. */
	bool HasFrameBody() const { return PrimaryIndex >= 0; }
	const TArray<FCelestialBody>& GetBodies() const { return Bodies; }
	/** The first body that defines up, the one the battle starts round. Only valid when HasFrameBody. */
	const FCelestialBody& GetPrimary() const { return Bodies[PrimaryIndex]; }
	/** The planet or moon closest to P by surface distance, the one P's surface directions are measured on. INDEX_NONE
	 *  on flat maps. */
	int32 FrameBodyAt(const FVector& P) const;

	// Orbits: bodies on rails

	/** Puts every body with an OrbitParentId on a circular orbit at the Keplerian rate. Call once after Configure. */
	void SetupOrbits(TFunctionRef<double(const FCelestialBody&)> SurfaceGravityOf, double GlobalTimeScale);
	/** Advance every orbiting body one deterministic step along its rail. */
	void StepBodies(double DeltaTime);
	/** The primary, frame, body's current centre, or origin if none. */
	FVector PrimaryCenter() const { return HasFrameBody() ? Bodies[PrimaryIndex].Position : FVector::ZeroVector; }
	/** Nearest body to P by surface distance. Returns its index, -1 if none, and sets OutAltitude. */
	int32 NearestBody(const FVector& P, double& OutAltitude) const;

	// Local frame

	/** Unit up at a point: away from the nearby planets, the closest counting most, or +Z without any. */
	FVector LocalUp(const FVector& P) const;
	/** Height above the nearest planet's surface, or Z without one. */
	double Altitude(const FVector& P) const;
	/** A rotation whose up is the local up and whose forward is ForwardHint flattened onto the tangent plane. */
	FQuat TangentFrame(const FVector& P, const FVector& ForwardHint) const;
	/** The direction to head from From toward To along the surface of From's planet, flattened onto the tangent plane. */
	FVector TangentToward(const FVector& From, const FVector& To) const;
	/** Moves a point the given distance along the surface in a tangent direction, keeping its altitude. */
	FVector MoveAlong(const FVector& From, const FVector& TangentDirection, double Metres) const;
	/** A point Radius metres from P along the surface, at an angle round P's local up - 0 = ForwardHint, positive toward the right. */
	FVector OffsetInTangentPlane(const FVector& P, double AngleRadians, double Radius, const FVector& ForwardHint) const;

	// Surface coordinates

	/** Position at a latitude, longitude and altitude. Latitude 90 is the body's +Z, longitude 0 its +X. */
	static FVector SurfaceToWorld(const FCelestialBody& Body, double LatitudeDeg, double LongitudeDeg, double Altitude);
	static void WorldToSurface(const FCelestialBody& Body, const FVector& World, double& OutLatitudeDegrees, double& OutLongitudeDegrees, double& OutAltitude);

	// Obstacles, sight lines and routes

	/** True when the segment passes through any body, grown by Clearance. OutIndex = the first such body. */
	bool SegmentHitsBody(const FVector& A, const FVector& B, double Clearance, int32& OutIndex) const;
	/** True when a body blocks the straight line between A and B, shots and sensors cannot pass. */
	bool IsOccluded(const FVector& A, const FVector& B) const;

	/** The next point to fly to: To when the line is clear, otherwise a point a little further along the great circle
	 *  around the body in the way. Recomputed every tick. */
	FVector NextWaypoint(const FVector& From, const FVector& To, double Clearance) const;

	/** The whole route as points - previews, queued orders, ending with To. Every leg clears the body. */
	void BuildRoute(const FVector& From, const FVector& To, double Clearance, TArray<FVector>& Into, int32 MaxPoints = 32) const;

private:
	static FVector ArcAxis(const FVector& PA, const FVector& PB);
	bool SegmentHitsRouteBody(const FVector& A, const FVector& B, double Clearance, int32& OutIndex) const;

	TArray<FCelestialBody> Bodies;
	int32 PrimaryIndex = -1;
};

/** The battle's limits: bodies nothing may enter, and soft bounds. Flat maps use a radius and a height limit. Round maps
 *  keep ships a little above every body and within a margin past the outermost one, so fleets can fly from planet to
 *  planet. Unconfigured - sandboxes, tests: no planet and no bounds. */
class SUISIM_API FBattleSpace
{
public:
	explicit FBattleSpace(FSpaceFrame& InSpaceFrame) : SpaceFrame(InSpaceFrame) {}

	void Reset();
	/** Flat-map bounds. The planet becomes an obstacle, shots and sight lines stop at it, that does not define up. */
	void Configure(const FVector& PlanetCenter, double PlanetRadius, double MapRadius, double MaxAltitude);
	/** Round-map bounds: ships keep at least MinAltitude above every body, and no further out than MaxAltitude past the
	 *  first planet or the outermost reach of any other body. */
	void ConfigureShell(const FVector& PlanetCenter, double PlanetRadius, double MinAltitude, double MaxAltitude);
	/** Copies the bounds, not the space frame. */
	void CopySettingsFrom(const FBattleSpace& Other);

	/** Direction back toward the battlespace when near or past its edge, scaled 0..1 by how far out. */
	FVector InwardPull(const FVector& Position) const;
	/** Moves a point into the battlespace: above every body and inside the outer edge on round maps, out of the planet on
	 *  flat maps. */
	FVector ClampInside(const FVector& P) const;
	/** Round maps: how far from the first planet's centre ships may go, reaching past every body and its orbit. */
	double OuterRadius() const;

	bool bHasPlanet = false;
	FVector PlanetCenter = FVector::ZeroVector;
	double PlanetRadius = 0.0;
	bool bHasBounds = false;
	/** Flat map: horizontal radius. Round map: the first planet's radius plus MaxAltitude, the radar and camera range. */
	double MapRadius = 0.0;
	double MaxAltitude = 0.0;
	bool bIsShell = false;
	double ShellMinAltitude = 0.0;

private:
	FSpaceFrame& SpaceFrame;
};
