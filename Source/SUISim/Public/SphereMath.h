#pragma once

#include "CoreMinimal.h"
#include "Math/RotationMatrix.h"

/** Vector helpers in double precision: angles, signed angles, look rotations. */
namespace SimMath
{
	/** Unsigned angle between two vectors, degrees, 0 when either is zero. */
	inline double AngleDegrees(const FVector& A, const FVector& B)
	{
		const double Denom = FMath::Sqrt(A.SizeSquared() * B.SizeSquared());
		if (Denom < 1e-15) return 0.0;
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(A, B) / Denom, -1.0, 1.0)));
	}

	/** Signed angle from From to To round Axis, degrees - sign from the axis; 0 counts as positive. */
	inline double SignedAngleDegrees(const FVector& From, const FVector& To, const FVector& Axis)
	{
		const double Unsigned = AngleDegrees(From, To);
		return FVector::DotProduct(Axis, FVector::CrossProduct(From, To)) < 0.0 ? -Unsigned : Unsigned;
	}

	inline FVector ProjectOnPlane(const FVector& V, const FVector& Normal)
	{
		const double Squadron = Normal.SizeSquared();
		return Squadron < 1e-15 ? V : V - Normal * (FVector::DotProduct(V, Normal) / Squadron);
	}

	inline float MoveTowards(float Current, float Target, float MaxDelta)
	{
		return FMath::Abs(Target - Current) <= MaxDelta ? Target : Current + FMath::Sign(Target - Current) * MaxDelta;
	}

	inline FVector MoveTowards(const FVector& Current, const FVector& Target, double MaxDelta)
	{
		const FVector Delta = Target - Current;
		const double Distance = Delta.Size();
		return (Distance <= MaxDelta || Distance < 1e-12) ? Target : Current + Delta / Distance * MaxDelta;
	}

	/** Rotation by Degrees round Axis - positive = right-hand rule on Unreal's axes. Zero axis = identity. */
	inline FQuat AngleAxis(double Degrees, const FVector& Axis)
	{
		const FVector N = Axis.GetSafeNormal();
		return N.IsZero() ? FQuat::Identity : FQuat(N, FMath::DegreesToRadians(Degrees));
	}

	/** The smallest rotation between two orientations, in degrees. */
	inline double QuatAngleDegrees(const FQuat& A, const FQuat& B)
	{
		const double Dot = FMath::Min(FMath::Abs(A | B), 1.0);
		return Dot > 1.0 - 1e-12 ? 0.0 : FMath::RadiansToDegrees(2.0 * FMath::Acos(Dot));
	}

	/** Forward exact, up as close as possible. See SafeLookRotation for degenerate inputs. */
	inline FQuat LookRotation(const FVector& Forward, const FVector& Up)
	{
		return FRotationMatrix::MakeFromXZ(Forward, Up).ToQuat();
	}

	/** A small local rotation: roll around X first, then pitch around Y, then yaw around Z. +pitch = nose down,
	 *  +roll = right wing up. */
	inline FQuat LocalEuler(double PitchDegrees, double YawDegrees, double RollDegrees)
	{
		return AngleAxis(YawDegrees, FVector::ZAxisVector) * AngleAxis(PitchDegrees, FVector::YAxisVector) * AngleAxis(RollDegrees, FVector::XAxisVector);
	}
}

/** Geometry for a world without a global up: spheres, great circles and rotations that never degenerate. */
namespace SphereMath
{
	inline double SqrDistancePointSegment(const FVector& P, const FVector& A, const FVector& B)
	{
		const FVector AB = B - A;
		const double Length2 = AB.SizeSquared();
		const double T = Length2 > 1e-8 ? FMath::Clamp(FVector::DotProduct(P - A, AB) / Length2, 0.0, 1.0) : 0.0;
		return (A + AB * T - P).SizeSquared();
	}

	/** True when the segment A-B passes within Radius of Centre, either end inside counts. */
	inline bool SegmentIntersectsSphere(const FVector& A, const FVector& B, const FVector& Centre, double Radius)
	{
		return SqrDistancePointSegment(Centre, A, B) < Radius * Radius;
	}

	/** Ray against a sphere; TNear/TFar are distances along the normalised ray. False when it misses. */
	inline bool RayHitSphere(const FVector& Origin, const FVector& Direction, const FVector& Centre, double Radius, double& OutTNear, double& OutTFar)
	{
		OutTNear = OutTFar = 0.0;
		const FVector D = Direction.GetSafeNormal();
		const FVector OC = Origin - Centre;
		const double B = FVector::DotProduct(OC, D);
		const double C = OC.SizeSquared() - Radius * Radius;
		const double Disc = B * B - C;
		if (Disc < 0.0) return false;
		const double Squadron = FMath::Sqrt(Disc);
		OutTNear = -B - Squadron;
		OutTFar = -B + Squadron;
		return OutTFar >= 0.0;
	}

	/** A vector perpendicular to V, chosen deterministically. */
	inline FVector AnyPerpendicular(const FVector& V)
	{
		FVector P = FVector::CrossProduct(V, FVector::RightVector);
		if (P.SizeSquared() < 1e-6) P = FVector::CrossProduct(V, FVector::ForwardVector);
		return P.GetSafeNormal();
	}

	/** V projected onto the plane with this normal. If that leaves, almost, nothing, a deterministic perpendicular. */
	inline FVector ProjectOnPlaneSafe(const FVector& V, const FVector& Normal)
	{
		const FVector P = SimMath::ProjectOnPlane(V, Normal);
		// Relative threshold: for a long V along the normal the leftover is rounding noise.
		return P.SizeSquared() > 1e-6 * FMath::Max(1e-6, V.SizeSquared()) ? P.GetSafeNormal() : AnyPerpendicular(Normal);
	}

	/** LookRotation that never degenerates when forward is parallel to the up hint, or zero. */
	inline FQuat SafeLookRotation(const FVector& Forward, FVector UpHint)
	{
		if (Forward.SizeSquared() < 1e-10) return FQuat::Identity;
		const FVector F = Forward.GetSafeNormal();
		if (UpHint.SizeSquared() < 1e-10 || FVector::CrossProduct(F, UpHint.GetSafeNormal()).SizeSquared() < 1e-6)
		{
			UpHint = AnyPerpendicular(F);
		}
		return SimMath::LookRotation(F, UpHint);
	}

	/** Signed angle, degrees, from From to To measured round Axis. */
	inline double SignedAngleAround(const FVector& From, const FVector& To, const FVector& Axis)
	{
		return SimMath::SignedAngleDegrees(SimMath::ProjectOnPlane(From, Axis), SimMath::ProjectOnPlane(To, Axis), Axis);
	}

	/** Rotates point P round an axis through Centre. */
	inline FVector RotateAbout(const FVector& P, const FVector& Centre, const FVector& Axis, double Degrees)
	{
		return Centre + SimMath::AngleAxis(Degrees, Axis).RotateVector(P - Centre);
	}

	/** The heading along the great circle from From toward To around Centre. */
	inline FVector GreatCircleTangent(const FVector& From, const FVector& To, const FVector& Centre)
	{
		const FVector Up = From - Centre;
		if (Up.SizeSquared() < 1e-8) return AnyPerpendicular(FVector::UpVector);
		return ProjectOnPlaneSafe(To - From, Up.GetSafeNormal());
	}
}
