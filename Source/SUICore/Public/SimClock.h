#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"

/** The fixed simulation tick, 30 Hz, decoupled from the rendered frame rate. One per simulation world. */
struct FSimClock
{
	static constexpr float TickRate = 30.f;
	static constexpr float DeltaTime = 1.f / TickRate;

	uint32 CurrentTick = 0;

	/** How far (0..1) the frame is between the last tick and the next, for interpolation. */
	float InterpolationAlpha = 0.f;

	/** CPU time of the last tick and a smoothed average, in milliseconds. */
	float LastStepMilliseconds = 0.f;
	float AverageStepMilliseconds = 0.f;

	TMulticastDelegate<void(uint32)> OnTick;

	float SimTime() const { return CurrentTick * DeltaTime; }

	void AdvanceTick()
	{
		++CurrentTick;
		OnTick.Broadcast(CurrentTick);
	}

	void Reset()
	{
		CurrentTick = 0;
		InterpolationAlpha = 0.f;
		LastStepMilliseconds = 0.f;
		AverageStepMilliseconds = 0.f;
		OnTick.Clear();
	}
};
