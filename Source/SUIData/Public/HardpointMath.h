#pragma once

#include "CoreMinimal.h"
#include "Math/RotationMatrix.h"
#include "SuiDefinitions.h"

/** Hardpoint geometry in ship-local metres, shared by the simulation and presentation so both agree. */
namespace HardpointMath
{
	inline FVector LocalPosition(const FHardpointSlot& Slot, float LengthMeters)
	{
		return Slot.NormalizedPosition * LengthMeters;
	}

	/** Mount rotation from the slot's mountForward. Stays valid when the mount points straight up or down. */
	inline FQuat LocalRotation(const FHardpointSlot& Slot)
	{
		const FVector Forward = Slot.MountForward.SizeSquared() > 1e-6 ? Slot.MountForward.GetSafeNormal() : FVector::ForwardVector;
		if (Slot.MountUp.SizeSquared() > 1e-6)
		{
			// A mount on a sloped surface: its up is the surface normal and its forward is mountForward laid onto the surface.
			const FVector Up = Slot.MountUp.GetSafeNormal();
			FVector Along = Forward - Up * FVector::DotProduct(Forward, Up);
			if (Along.SizeSquared() < 1e-6) Along = FVector::CrossProduct(Up, FMath::Abs(Up.X) < 0.9 ? FVector::XAxisVector : FVector::YAxisVector);
			return FRotationMatrix::MakeFromZX(Up, Along.GetSafeNormal()).ToQuat();
		}
		const FVector UpHint = FMath::Abs(FVector::DotProduct(Forward, FVector::UpVector)) > 0.999 ? FVector::ForwardVector : FVector::UpVector;
		return FRotationMatrix::MakeFromXZ(Forward, UpHint).ToQuat();
	}
}
