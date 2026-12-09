#include "SpatialGrid.h"
#include "SimUnit.h"

void FSpatialGrid::Reset()
{
	// Keep the per-cell arrays' memory: emptied, not freed.
	for (auto& Pair : Cells) Pair.Value.Reset();
	Cells.Reset();
	Ships.Reset();
	ShipPositions.Reset();
	ShipRadii.Reset();
	BuiltTick = MAX_uint32;
	MaxSmallCraftRadius = 0.f;
	MaxUnitRadius = 0.f;
}

void FSpatialGrid::Rebuild(const TArray<FSimUnit*>& Units, float InCellSize, uint32 Tick)
{
	Reset();
	CellSize = InCellSize;
	for (FSimUnit* Unit : Units)
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->Definition == nullptr) continue;
		const float Radius = Unit->BoundingRadius();
		MaxUnitRadius = FMath::Max(MaxUnitRadius, Radius);
		if (!SuiSim::IsSmallCraft(Unit->Definition->ShipClass))
		{
			Ships.Add(Unit);
			ShipPositions.Add(Unit->Position);
			ShipRadii.Add(Radius);
			continue;
		}
		Cells.FindOrAdd(KeyFor(Unit->Position)).Add(Unit);
		MaxSmallCraftRadius = FMath::Max(MaxSmallCraftRadius, Radius);
	}
	BuiltTick = Tick;
}

void FSpatialGrid::Query(const FVector& Center, double Radius, TArray<FSimUnit*>& Results) const
{
	Results.Reset();
	const double R = Radius + MaxSmallCraftRadius;
	const int32 MinX = FMath::FloorToInt32((Center.X - R) / CellSize), MaxX = FMath::FloorToInt32((Center.X + R) / CellSize);
	const int32 MinY = FMath::FloorToInt32((Center.Y - R) / CellSize), MaxY = FMath::FloorToInt32((Center.Y + R) / CellSize);
	const int32 MinZ = FMath::FloorToInt32((Center.Z - R) / CellSize), MaxZ = FMath::FloorToInt32((Center.Z + R) / CellSize);
	for (int32 X = MinX; X <= MaxX; ++X)
	{
		for (int32 Y = MinY; Y <= MaxY; ++Y)
		{
			for (int32 Z = MinZ; Z <= MaxZ; ++Z)
			{
				if (const TArray<FSimUnit*>* List = Cells.Find(Pack(X, Y, Z))) Results.Append(*List);
			}
		}
	}
	AddShips(Center, Radius, Results);
}

void FSpatialGrid::QueryShips(const FVector& Center, double Radius, TArray<FSimUnit*>& Results) const
{
	Results.Reset();
	AddShips(Center, Radius, Results);
}

void FSpatialGrid::AddShips(const FVector& Center, double Radius, TArray<FSimUnit*>& Results) const
{
	for (int32 i = 0; i < Ships.Num(); ++i)
	{
		const double Reach = Radius + ShipRadii[i] + ShipMoveMargin;
		if (FVector::DistSquared(ShipPositions[i], Center) <= Reach * Reach) Results.Add(Ships[i]);
	}
}

int64 FSpatialGrid::KeyFor(const FVector& P) const
{
	return Pack(FMath::FloorToInt32(P.X / CellSize), FMath::FloorToInt32(P.Y / CellSize), FMath::FloorToInt32(P.Z / CellSize));
}

int64 FSpatialGrid::Pack(int32 X, int32 Y, int32 Z)
{
	// 21 bits per axis, about +-1M cells: plenty for one battle space.
	constexpr int64 Mask = (1ll << 21) - 1;
	return ((static_cast<int64>(X) & Mask) << 42) | ((static_cast<int64>(Y) & Mask) << 21) | (static_cast<int64>(Z) & Mask);
}
