#pragma once

#include "CoreMinimal.h"

class FSimUnit;

/** Finds what's near a point without scanning every ship. Small craft go in a hash grid, ships in a list with their
 *  bounds. Rebuilt every tick. Results come back in a deterministic order. */
class SUISIM_API FSpatialGrid
{
public:
	void Reset();
	void Rebuild(const TArray<FSimUnit*>& Units, float CellSize, uint32 Tick);

	/** Fills Results, cleared first, with small craft whose cell overlaps the sphere, then ships whose bounds touch it. */
	void Query(const FVector& Center, double Radius, TArray<FSimUnit*>& Results) const;
	/** Fills Results, cleared first, with only the ships whose bounding sphere touches the sphere. */
	void QueryShips(const FVector& Center, double Radius, TArray<FSimUnit*>& Results) const;

	bool IsFresh(uint32 CurrentTick) const { return BuiltTick == CurrentTick; }
	const TArray<FSimUnit*>& GetShips() const { return Ships; }
	float GetMaxUnitRadius() const { return MaxUnitRadius; }

	/** Ship positions are cached at the start of the tick. They move a few metres before late queries, contacts. */
	static constexpr double ShipMoveMargin = 50.0;

private:
	void AddShips(const FVector& Center, double Radius, TArray<FSimUnit*>& Results) const;
	int64 KeyFor(const FVector& P) const;
	static int64 Pack(int32 X, int32 Y, int32 Z);

	TMap<int64, TArray<FSimUnit*>> Cells;
	TArray<FSimUnit*> Ships;
	TArray<FVector> ShipPositions;
	TArray<float> ShipRadii;
	double CellSize = 500.0;
	uint32 BuiltTick = MAX_uint32;
	float MaxSmallCraftRadius = 0.f;
	float MaxUnitRadius = 0.f;
};
