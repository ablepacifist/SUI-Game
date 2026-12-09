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
	/** The body that defines up, only valid when HasFrameBody. */
	const FCelestialBody& GetPrimary() const { return Bodies[PrimaryIndex]; }

	// Orbits: bodies on rails

	/** Puts every body with an OrbitParentId on a circular orbit at the Keplerian rate. Call once after Configure. */
	void SetupOrbits(TFunctionRef<double(const FCelestialBody&)> SurfaceGravityOf, double GlobalTimeScale);
	/** Advance every orbiting body one deterministic step along its rail. */
	void StepBodies(double DeltaTime);
	/** The primary body's orbital velocity. Ships spawned near it ride along. */
	FVector PrimaryOrbitVelocity() const { return HasFrameBody() ? Bodies[PrimaryIndex].OrbitVelocity : FVector::ZeroVector; }
	/** The primary, frame, body's current centre, or origin if none. */
	FVector PrimaryCenter() const { return HasFrameBody() ? Bodies[PrimaryIndex].Position : FVector::ZeroVector; }
	/** Nearest body to P by surface distance. Returns its index, -1 if none, and sets OutAltitude. */
	int32 NearestBody(const FVector& P, double& OutAltitude) const;

	// Local frame

	/** Unit up at a point: straight away from the primary body, or +Z without one. */
	FVector LocalUp(const FVector& P) const;
	/** Height above the primary body's surface, or Z without one. */
	double Altitude(const FVector& P) const;
	/** A rotation whose up is the local up and whose forward is ForwardHint flattened onto the tangent plane. */
	FQuat TangentFrame(const FVector& P, const FVector& ForwardHint) const;
	/** The direction to head from From toward To along the surface, great circle, flattened onto the tangent plane. */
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

/** The battle's limits: a planet nothing may enter, and soft bounds. Flat maps use a radius and a height limit, round
 *  maps an altitude band around the planet. Unconfigured - sandboxes, tests: no planet and no bounds. */
class SUISIM_API FBattleSpace
{
public:
	explicit FBattleSpace(FSpaceFrame& InSpaceFrame) : SpaceFrame(InSpaceFrame) {}

	void Reset();
	/** Flat-map bounds. The planet becomes an obstacle, shots and sight lines stop at it, that does not define up. */
	void Configure(const FVector& PlanetCenter, double PlanetRadius, double MapRadius, double MaxAltitude);
	/** Round-map bounds: ships keep between MinAltitude and MaxAltitude above the planet. */
	void ConfigureShell(const FVector& PlanetCenter, double PlanetRadius, double MinAltitude, double MaxAltitude);

	/** Direction back toward the battlespace when near or past its edge, scaled 0..1 by how far out. */
	FVector InwardPull(const FVector& Position) const;
	/** Moves a point into the battlespace: into the altitude band, round maps, out of the planet, flat maps. */
	FVector ClampToShell(const FVector& P) const;

	bool bHasPlanet = false;
	FVector PlanetCenter = FVector::ZeroVector;
	double PlanetRadius = 0.0;
	bool bHasBounds = false;
	/** Flat map: horizontal radius. Shell: outer radius from the planet centre, radar and camera ranges. */
	double MapRadius = 0.0;
	double MaxAltitude = 0.0;
	bool bIsShell = false;
	double ShellMinAltitude = 0.0;

private:
	FSpaceFrame& SpaceFrame;
};
