#include "SpaceFrame.h"
#include "SphereMath.h"

namespace
{
	// How far ahead, degrees of arc, a ship aims while flying around a body.
	constexpr double PursuitLeadDegrees = 20.0;
}

void FSpaceFrame::Reset()
{
	Bodies.Reset();
	PrimaryIndex = -1;
}

void FSpaceFrame::Configure(const TArray<FCelestialBody>& InBodies)
{
	Reset();
	for (const FCelestialBody& Body : InBodies)
	{
		AddBody(Body);
	}
}

void FSpaceFrame::AddBody(const FCelestialBody& Body)
{
	if (Body.Radius <= 0.f) return;
	Bodies.Add(Body);
	if (PrimaryIndex < 0 && Body.bDefinesLocalFrame) PrimaryIndex = Bodies.Num() - 1;
}

void FSpaceFrame::SetupOrbits(TFunctionRef<double(const FCelestialBody&)> SurfaceGravityOf, double GlobalTimeScale)
{
	for (FCelestialBody& Body : Bodies)
	{
		Body.bOrbiting = false;
		if (Body.OrbitParentId.IsNone() || Body.OrbitSpeedScale <= 0.f) continue;
		const FCelestialBody* Parent = nullptr;
		for (const FCelestialBody& OtherBody : Bodies) { if (OtherBody.Id == Body.OrbitParentId) { Parent = &OtherBody; break; } }
		if (Parent == nullptr || Parent == &Body) continue;
		const FVector Rel = Body.Position - Parent->Position;
		const double r = Rel.Size();
		if (r < 1.0) continue;
		const FVector U = Rel / r;
		// A tangent direction perpendicular to the radius, giving the orbit plane span(U, V).
		FVector Ref = FMath::Abs(U.Z) < 0.9 ? FVector::ZAxisVector : FVector::XAxisVector;
		FVector V = FVector::CrossProduct(Ref, U).GetSafeNormal();
		if (V.IsNearlyZero()) V = FVector::CrossProduct(FVector::XAxisVector, U).GetSafeNormal();
		// The orbital rate uses the combined mass: mu = G (M_parent + M_self), with each body's G M = g_surface R^2, the same
		// as GravityAt.
		const double Mu = SurfaceGravityOf(*Parent) * static_cast<double>(Parent->Radius) * Parent->Radius
		                + SurfaceGravityOf(Body) * static_cast<double>(Body.Radius) * Body.Radius;
		const double Omega = (Mu > 0.0 ? FMath::Sqrt(Mu / (r * r * r)) : 0.0) * Body.OrbitSpeedScale * GlobalTimeScale;
		Body.bOrbiting = Omega > 0.0;
		Body.OrbitRadius = r;
		Body.OrbitU = U;
		Body.OrbitV = V;
		Body.OrbitAngle = 0.0;
		Body.OrbitOmega = Omega;
		Body.OrbitCenterPosition = Parent->Position;
		Body.OrbitVelocity = V * (Omega * r);
	}
}

void FSpaceFrame::StepBodies(double DeltaTime)
{
	for (FCelestialBody& Body : Bodies)
	{
		if (!Body.bOrbiting) continue;
		Body.OrbitAngle += Body.OrbitOmega * DeltaTime;
		const double c = FMath::Cos(Body.OrbitAngle), s = FMath::Sin(Body.OrbitAngle);
		Body.Position = Body.OrbitCenterPosition + (Body.OrbitU * c + Body.OrbitV * s) * Body.OrbitRadius;
		Body.OrbitVelocity = (Body.OrbitV * c - Body.OrbitU * s) * (Body.OrbitOmega * Body.OrbitRadius);
	}
}

int32 FSpaceFrame::NearestBody(const FVector& P, double& OutAltitude) const
{
	int32 Best = -1;
	double BestAlt = TNumericLimits<double>::Max();
	for (int32 i = 0; i < Bodies.Num(); ++i)
	{
		const double Altitude = FVector::Distance(P, Bodies[i].Position) - Bodies[i].Radius;
		if (Altitude < BestAlt) { BestAlt = Altitude; Best = i; }
	}
	OutAltitude = BestAlt;
	return Best;
}

FVector FSpaceFrame::LocalUp(const FVector& P) const
{
	if (!HasFrameBody()) return FVector::UpVector;
	const FVector D = P - Bodies[PrimaryIndex].Position;
	return D.SizeSquared() > 1e-6 ? D.GetSafeNormal() : FVector::UpVector;
}

double FSpaceFrame::Altitude(const FVector& P) const
{
	if (!HasFrameBody()) return P.Z;
	const FCelestialBody& Body = Bodies[PrimaryIndex];
	return FVector::Distance(P, Body.Position) - Body.Radius;
}

FQuat FSpaceFrame::TangentFrame(const FVector& P, const FVector& ForwardHint) const
{
	const FVector Up = LocalUp(P);
	return SphereMath::SafeLookRotation(SphereMath::ProjectOnPlaneSafe(ForwardHint, Up), Up);
}

FVector FSpaceFrame::TangentToward(const FVector& From, const FVector& To) const
{
	if (!HasFrameBody()) return SphereMath::ProjectOnPlaneSafe(To - From, FVector::UpVector);
	return SphereMath::GreatCircleTangent(From, To, Bodies[PrimaryIndex].Position);
}

FVector FSpaceFrame::MoveAlong(const FVector& From, const FVector& TangentDirection, double Metres) const
{
	if (!HasFrameBody()) return From + SphereMath::ProjectOnPlaneSafe(TangentDirection, FVector::UpVector) * Metres;
	const FVector C = Bodies[PrimaryIndex].Position;
	const FVector Radial = From - C;
	const double R = Radial.Size();
	if (R < 1e-3) return From;
	const FVector Up = Radial / R;
	const FVector Direction = SphereMath::ProjectOnPlaneSafe(TangentDirection, Up);
	const FVector Axis = FVector::CrossProduct(Up, Direction);
	return SphereMath::RotateAbout(From, C, Axis, FMath::RadiansToDegrees(Metres / R));
}

FVector FSpaceFrame::OffsetInTangentPlane(const FVector& P, double AngleRadians, double Radius, const FVector& ForwardHint) const
{
	const FQuat Frame = TangentFrame(P, ForwardHint);
	const FVector Direction = Frame.RotateVector(FVector(FMath::Cos(AngleRadians), FMath::Sin(AngleRadians), 0.0));
	return MoveAlong(P, Direction, Radius);
}

FVector FSpaceFrame::SurfaceToWorld(const FCelestialBody& Body, double LatitudeDeg, double LongitudeDeg, double Altitude)
{
	const double Latitude = FMath::DegreesToRadians(LatitudeDeg);
	const double Longitude = FMath::DegreesToRadians(LongitudeDeg);
	const FVector Direction(FMath::Cos(Latitude) * FMath::Cos(Longitude), FMath::Cos(Latitude) * FMath::Sin(Longitude), FMath::Sin(Latitude));
	return Body.Position + Body.GetOrientation().RotateVector(Direction) * (Body.Radius + Altitude);
}

void FSpaceFrame::WorldToSurface(const FCelestialBody& Body, const FVector& World, double& OutLatitudeDegrees, double& OutLongitudeDegrees, double& OutAltitude)
{
	const FVector Local = Body.GetOrientation().UnrotateVector(World - Body.Position);
	const double R = Local.Size();
	OutAltitude = R - Body.Radius;
	if (R < 1e-6)
	{
		OutLatitudeDegrees = 0.0;
		OutLongitudeDegrees = 0.0;
		return;
	}
	const FVector D = Local / R;
	OutLatitudeDegrees = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(D.Z, -1.0, 1.0)));
	OutLongitudeDegrees = FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
}

bool FSpaceFrame::SegmentHitsBody(const FVector& A, const FVector& B, double Clearance, int32& OutIndex) const
{
	for (int32 i = 0; i < Bodies.Num(); ++i)
	{
		if (SphereMath::SegmentIntersectsSphere(A, B, Bodies[i].Position, Bodies[i].Radius + Clearance))
		{
			OutIndex = i;
			return true;
		}
	}
	OutIndex = INDEX_NONE;
	return false;
}

bool FSpaceFrame::IsOccluded(const FVector& A, const FVector& B) const
{
	int32 Ignored;
	return Bodies.Num() > 0 && SegmentHitsBody(A, B, 0.0, Ignored);
}

FVector FSpaceFrame::NextWaypoint(const FVector& From, const FVector& To, double Clearance) const
{
	for (const FCelestialBody& Body : Bodies)
	{
		if (!Body.bRouteAround) continue;
		const FVector C = Body.Position;
		const double Rs = Body.Radius + Clearance;
		if (!SphereMath::SegmentIntersectsSphere(From, To, C, Rs)) continue;

		const FVector PA = From - C, PB = To - C;
		const double R = FMath::Max(PA.Size(), FMath::Max(PB.Size(), Rs * 1.05));
		const FVector Axis = ArcAxis(PA, PB);
		const double Remaining = SimMath::AngleDegrees(PA, PB);
		const double Step = FMath::Clamp(FMath::Min(PursuitLeadDegrees, Remaining), 1.0, 179.0);
		const FVector Direction = PA.SizeSquared() > 1e-6 ? PA.GetSafeNormal() : SphereMath::AnyPerpendicular(Axis);
		return C + SimMath::AngleAxis(Step, Axis).RotateVector(Direction) * (R / FMath::Cos(FMath::DegreesToRadians(Step)));
	}
	return To;
}

void FSpaceFrame::BuildRoute(const FVector& From, const FVector& To, double Clearance, TArray<FVector>& Into, int32 MaxPoints) const
{
	Into.Reset();
	FVector P = From;
	for (int32 N = 0; N < MaxPoints; ++N)
	{
		int32 Index;
		if (!SegmentHitsRouteBody(P, To, Clearance, Index))
		{
			Into.Add(To);
			return;
		}
		const FCelestialBody& Body = Bodies[Index];
		const FVector C = Body.Position;
		const double Rs = Body.Radius + Clearance;
		const FVector PA = P - C, PB = To - C;
		const double R = FMath::Max((From - C).Size(), FMath::Max(PB.Size(), Rs * 1.05));
		const double MaxStep = 2.0 * FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Rs / R, -1.0, 1.0))) * 0.85;
		const double Step = FMath::Clamp(FMath::Min(MaxStep, SimMath::AngleDegrees(PA, PB)), 1.0, 179.0);
		const FVector Axis = ArcAxis(PA, PB);
		const FVector Direction = PA.SizeSquared() > 1e-6 ? PA.GetSafeNormal() : SphereMath::AnyPerpendicular(Axis);
		P = C + SimMath::AngleAxis(Step, Axis).RotateVector(Direction) * R;
		Into.Add(P);
	}
	Into.Add(To);
}

FVector FSpaceFrame::ArcAxis(const FVector& PA, const FVector& PB)
{
	FVector Axis = FVector::CrossProduct(PA, PB);
	if (Axis.SizeSquared() < 1e-6 * PA.SizeSquared() * FMath::Max(1.0, PB.SizeSquared()))
	{
		Axis = SphereMath::AnyPerpendicular(PA); // directly opposite: pick a side
	}
	return Axis.GetSafeNormal();
}

bool FSpaceFrame::SegmentHitsRouteBody(const FVector& A, const FVector& B, double Clearance, int32& OutIndex) const
{
	for (int32 i = 0; i < Bodies.Num(); ++i)
	{
		if (Bodies[i].bRouteAround && SphereMath::SegmentIntersectsSphere(A, B, Bodies[i].Position, Bodies[i].Radius + Clearance))
		{
			OutIndex = i;
			return true;
		}
	}
	OutIndex = INDEX_NONE;
	return false;
}

// --- Battle space ---

void FBattleSpace::Reset()
{
	bHasPlanet = false;
	bHasBounds = false;
	bIsShell = false;
	PlanetCenter = FVector::ZeroVector;
	PlanetRadius = 0.0;
	MapRadius = 0.0;
	MaxAltitude = 0.0;
	ShellMinAltitude = 0.0;
	SpaceFrame.Reset();
}

void FBattleSpace::Configure(const FVector& InPlanetCenter, double InPlanetRadius, double InMapRadius, double InMaxAltitude)
{
	bHasPlanet = InPlanetRadius > 0.0;
	PlanetCenter = InPlanetCenter;
	PlanetRadius = InPlanetRadius;
	bHasBounds = InMapRadius > 0.0;
	bIsShell = false;
	MapRadius = InMapRadius;
	MaxAltitude = InMaxAltitude > 0.0 ? InMaxAltitude : TNumericLimits<double>::Max();

	SpaceFrame.Reset();
	if (bHasPlanet)
	{
		FCelestialBody Planet;
		Planet.Id = TEXT("planet");
		Planet.Kind = ECelestialBodyKind::Planet;
		Planet.Position = InPlanetCenter;
		Planet.Radius = static_cast<float>(InPlanetRadius);
		Planet.bDefinesLocalFrame = false;
		Planet.bRouteAround = true;
		SpaceFrame.AddBody(Planet);
	}
}

void FBattleSpace::ConfigureShell(const FVector& InPlanetCenter, double InPlanetRadius, double InMinAltitude, double InMaxAltitude)
{
	bHasPlanet = InPlanetRadius > 0.0;
	PlanetCenter = InPlanetCenter;
	PlanetRadius = InPlanetRadius;
	bHasBounds = true;
	bIsShell = true;
	ShellMinAltitude = FMath::Max(0.0, InMinAltitude);
	MaxAltitude = FMath::Max(ShellMinAltitude + 1.0, InMaxAltitude);
	MapRadius = InPlanetRadius + MaxAltitude;
}

FVector FBattleSpace::InwardPull(const FVector& Position) const
{
	if (!bHasBounds) return FVector::ZeroVector;

	if (bIsShell)
	{
		const FVector Radial = Position - PlanetCenter;
		const double Distance = Radial.Size();
		if (Distance < 1e-3) return FVector::UpVector;
		const FVector Up = Radial / Distance;
		const double Inner = PlanetRadius + ShellMinAltitude;
		const double Outer = PlanetRadius + MaxAltitude;
		const double SoftOuter = Outer - (MaxAltitude - ShellMinAltitude) * 0.1;
		if (Distance > SoftOuter) return -Up * FMath::Clamp((Distance - SoftOuter) / FMath::Max(1.0, Outer - SoftOuter), 0.0, 1.0);
		if (Distance < Inner) return Up * FMath::Clamp((Inner - Distance) / FMath::Max(1.0, ShellMinAltitude), 0.0, 1.0);
		return FVector::ZeroVector;
	}

	FVector Pull = FVector::ZeroVector;
	const FVector Flat(Position.X, Position.Y, 0.0);
	const double Soft = MapRadius * 0.9;
	const double R = Flat.Size();
	if (R > Soft) Pull += -Flat / FMath::Max(1.0, R) * FMath::Clamp((R - Soft) / (MapRadius - Soft), 0.0, 1.0);

	const double AltSoft = MaxAltitude * 0.9;
	const double Altitude = FMath::Abs(Position.Z);
	if (Altitude > AltSoft && MaxAltitude < TNumericLimits<double>::Max())
	{
		Pull += FVector(0.0, 0.0, -FMath::Sign(Position.Z)) * FMath::Clamp((Altitude - AltSoft) / (MaxAltitude - AltSoft), 0.0, 1.0);
	}
	return Pull;
}

FVector FBattleSpace::ClampToShell(const FVector& P) const
{
	if (!bHasPlanet) return P;
	const FVector Radial = P - PlanetCenter;
	const double Distance = Radial.Size();
	const FVector Up = Distance > 1e-3 ? Radial / Distance : FVector::UpVector;
	if (bIsShell)
	{
		return PlanetCenter + Up * FMath::Clamp(Distance, PlanetRadius + ShellMinAltitude, PlanetRadius + MaxAltitude);
	}
	const double MinD = PlanetRadius * 1.02;
	return Distance < MinD ? PlanetCenter + Up * MinD : P;
}
