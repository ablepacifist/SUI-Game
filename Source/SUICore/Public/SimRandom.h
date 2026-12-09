#pragma once

#include "CoreMinimal.h"

/** Seeded xorshift32 random numbers. The simulation never uses FMath::Rand. One per simulation world. */
struct FSimRandom
{
	static constexpr uint32 DefaultSeed = 1337;

	uint32 State = DefaultSeed;

	void SetSeed(uint32 Seed) { State = Seed == 0 ? 0x12345678u : Seed; }
	void Reset() { SetSeed(DefaultSeed); }

	uint32 NextUInt()
	{
		uint32 X = State;
		X ^= X << 13;
		X ^= X >> 17;
		X ^= X << 5;
		State = X;
		return X;
	}

	/** [0, 1) */
	float NextFloat() { return (NextUInt() & 0x00FFFFFFu) / 16777216.f; }

	/** [Min, Max) */
	float Range(float Min, float Max) { return Min + (Max - Min) * NextFloat(); }

	/** [Min, Max). Returns Min when the range is empty. */
	int32 RangeInt(int32 Min, int32 Max)
	{
		if (Min >= Max) return Min;
		const uint32 Diff = static_cast<uint32>(Max - Min);
		return Min + static_cast<int32>(NextUInt() % Diff);
	}
};
