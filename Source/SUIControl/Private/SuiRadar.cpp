#include "SuiRadar.h"
#include "SpaceFrame.h"
#include "SphereMath.h"

void FSuiRadar::Configure(const FSpaceFrame& Frame, const FBattleSpace& Space, const FVector& Pivot, const FVector& HeadingForward, const FVector2D& CentrePx, float RadiusPx)
{
	Centre = CentrePx;
	Radius = FMath::Max(10.f, RadiusPx);
	bRound = Frame.HasFrameBody();
	if (bRound)
	{
		const FCelestialBody& Body = Frame.GetPrimary();
		PlanetCentre = Body.Position;
		PlanetRadius = Body.Radius;
		N = Frame.LocalUp(Pivot);
		const FVector H = SimMath::ProjectOnPlane(HeadingForward, N);
		Heading = H.SizeSquared() > 1e-6 ? H.GetSafeNormal() : SphereMath::AnyPerpendicular(N);
		Right = FVector::CrossProduct(N, Heading).GetSafeNormal();
	}
	else
	{
		PlanetCentre = Space.PlanetCenter;
		PlanetRadius = Space.PlanetRadius;
		Range = Space.bHasBounds ? Space.MapRadius * 1.1 : 9000.0;
	}
}

FVector2D FSuiRadar::WorldToRadar(const FVector& World) const
{
	if (bRound)
	{
		const FVector D = World - PlanetCentre;
		if (D.SizeSquared() < 1e-6) return Centre;
		const double Theta = FMath::Acos(FMath::Clamp(FVector::DotProduct(N, D.GetSafeNormal()), -1.0, 1.0)); // 0..pi
		const double Rho = Theta / UE_DOUBLE_PI * Radius;
		const FVector T = SimMath::ProjectOnPlane(D, N).GetSafeNormal();
		const FVector2D Direction = T.SizeSquared() > 1e-6 ? FVector2D(FVector::DotProduct(T, Right), -FVector::DotProduct(T, Heading)) : FVector2D::ZeroVector;
		return Centre + Direction * Rho;
	}
	const double K = Radius / FMath::Max(1.0, Range);
	return Centre + FVector2D(World.Y, -World.X) * K; // flat map top-down: +Y right, +X up
}

FVector FSuiRadar::RadarToWorld(const FVector2D& Px, double RadiusFromCentre) const
{
	const FVector2D D = Px - Centre;
	if (bRound)
	{
		const double Rho = FMath::Min(static_cast<double>(D.Size()), static_cast<double>(Radius));
		const double Theta = Rho / FMath::Max(1.f, Radius) * UE_DOUBLE_PI;
		const FVector T = D.SizeSquared() > 1e-6 ? (Right * D.X - Heading * D.Y).GetSafeNormal() : Heading;
		const FVector Direction = (N * FMath::Cos(Theta) + T * FMath::Sin(Theta)).GetSafeNormal();
		const double R = RadiusFromCentre > 0.0 ? RadiusFromCentre : PlanetRadius;
		return PlanetCentre + Direction * R;
	}
	const double K = FMath::Max(1.0, Range) / FMath::Max(1.f, Radius);
	return FVector(-D.Y * K, D.X * K, 0.0);
}

double FSuiRadar::AngleFromCamera(const FVector& World) const
{
	if (!bRound) return 0.0;
	const FVector D = World - PlanetCentre;
	if (D.SizeSquared() < 1e-6) return 0.0;
	return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(N, D.GetSafeNormal()), -1.0, 1.0)));
}

double FSuiRadar::DropZoneRadiusPx(const FVector& ZoneCentre, double ZoneRadius) const
{
	if (bRound)
	{
		const double Distance = FMath::Max(1.0, FVector::Distance(ZoneCentre, PlanetCentre));
		return ZoneRadius / Distance / UE_DOUBLE_PI * Radius;
	}
	return ZoneRadius * (Radius / FMath::Max(1.0, Range));
}
