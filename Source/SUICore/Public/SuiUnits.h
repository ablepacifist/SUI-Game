#pragma once

#include "CoreMinimal.h"

/**
 * The one place simulation metres and Unreal world units, centimetres, meet.
 * Simulation: metres, double precision, Unreal axes - +X forward, +Y right, +Z up.
 * World - actors, cameras, traces: centimetres. Never multiply by 100 anywhere else.
 */
namespace SUI
{
	inline constexpr double WorldUnitsPerMeter = 100.0;

	FORCEINLINE double ToWorld(double Meters) { return Meters * WorldUnitsPerMeter; }
	FORCEINLINE FVector ToWorld(const FVector& Meters) { return Meters * WorldUnitsPerMeter; }
	FORCEINLINE double ToSim(double WorldUnits) { return WorldUnits / WorldUnitsPerMeter; }
	FORCEINLINE FVector ToSim(const FVector& WorldUnits) { return WorldUnits / WorldUnitsPerMeter; }

	/** Simulation transform, metres, to world transform, centimetres. Rotation and scale are unchanged. */
	FORCEINLINE FTransform ToWorld(const FTransform& Sim)
	{
		return FTransform(Sim.GetRotation(), ToWorld(Sim.GetLocation()), Sim.GetScale3D());
	}
}
