#include "SpacePlanner.h"
#include "SimWorld.h"
#include "SimUnit.h"
#include "SphereMath.h"

namespace
{
	// Does segment A-B, in a box's local frame, cross a box of these half-extents centred at the origin? Slab test.
	bool SegmentAABB(const FVector& A, const FVector& B, const FVector& Half)
	{
		const FVector D = B - A;
		double TMin = 0.0, TMax = 1.0;
		for (int32 i = 0; i < 3; ++i)
		{
			const double Ai = A[i], Di = D[i], H = Half[i];
			if (FMath::Abs(Di) < 1e-9)
			{
				if (Ai < -H || Ai > H) return false; // parallel to this slab and outside it
			}
			else
			{
				const double Inv = 1.0 / Di;
				double T1 = (-H - Ai) * Inv;
				double T2 = (H - Ai) * Inv;
				if (T1 > T2) Swap(T1, T2);
				TMin = FMath::Max(TMin, T1);
				TMax = FMath::Min(TMax, T2);
				if (TMin > TMax) return false;
			}
		}
		return true;
	}

	// Does segment A-B come within Clearance of the ship's hull? The segment is moved into the ship's frame once.
	bool SegmentHitsShip(const FSimUnit& Ship, const FVector& A, const FVector& B, double Clearance)
	{
		const FShipDefinition& Definition = *Ship.Definition;
		const FVector La = Ship.InverseTransformPoint(A);
		const FVector Lb = Ship.InverseTransformPoint(B);
		const FVector Pad(Clearance);
		bool bHit = false;
		Definition.ForEachPart(
			[&](const FVector& GMin, const FVector& GMax)
			{
				const FVector C = (GMin + GMax) * 0.5;
				return SegmentAABB(La - C, Lb - C, (GMax - GMin) * 0.5 + Pad);
			},
			[&](const FVector& C, const FVector& Half)
			{
				if (SegmentAABB(La - C, Lb - C, Half + Pad)) { bHit = true; return false; }
				return true;
			});
		return bHit;
	}

	// Capital hulls whose bounding sphere could touch the segment, from the grid when it's fresh, else all units.
	void GatherShipsNearSegment(const FSimWorld& World, const FVector& A, const FVector& B, double Clearance, TArray<FSimUnit*>& Out)
	{
		Out.Reset();
		const FVector Midpoint = (A + B) * 0.5;
		const double QueryRadius = FVector::Distance(A, B) * 0.5 + Clearance;
		if (World.Grid.IsFresh(World.Clock.CurrentTick))
		{
			World.Grid.QueryShips(Midpoint, QueryRadius, Out);
		}
		else
		{
			for (FSimUnit* Unit : World.GetUnits()) Out.Add(Unit);
		}
		// A stable order so the graph and the search's tie-breaks never depend on query order.
		Out.Sort([](const FSimUnit& A, const FSimUnit& B) { return A.Id.Value < B.Id.Value; });
	}

	struct FBlocker { FVector Center; double Radius; };
}

bool FSpacePlanner::SegmentClear(const FSimWorld& World, FSimEntityId IgnoreId, const FVector& A, const FVector& B, double Clearance, FSimEntityId& OutBlocker)
{
	OutBlocker = FSimEntityId::Invalid();

	// The planet isn't an obstacle here: the navigator already routes around it on a great circle.

	// Capital hulls only. Avoidance and contacts handle small craft.
	TArray<FSimUnit*> Ships;
	GatherShipsNearSegment(World, A, B, Clearance, Ships);
	for (FSimUnit* Ship : Ships)
	{
		if (Ship == nullptr || Ship->Id == IgnoreId || !Ship->IsAlive() || Ship->Definition == nullptr) continue;
		if (!Ship->IsCapitalShip()) continue;
		if (SegmentHitsShip(*Ship, A, B, Clearance)) { OutBlocker = Ship->Id; return false; }
	}
	return true;
}

void FSpacePlanner::PlanPath(const FSimWorld& World, const FSimUnit& Unit, const FVector& Goal, double Clearance, TArray<FVector>& OutWaypoints)
{
	OutWaypoints.Reset();
	const FVector Start = Unit.Position;

	FSimEntityId Blocker;
	if (SegmentClear(World, Unit.Id, Start, Goal, Clearance, Blocker))
	{
		OutWaypoints.Add(Goal); // the common case: a clear straight line
		return;
	}

	// The hulls the straight line actually crosses, to build waypoints around.
	TArray<FBlocker> Blockers;
	{
		TArray<FSimUnit*> Ships;
		GatherShipsNearSegment(World, Start, Goal, Clearance, Ships);
		constexpr int32 MaxBlockerShips = 4; // keeps the graph small in a crowd
		for (FSimUnit* Ship : Ships)
		{
			if (Blockers.Num() >= MaxBlockerShips + 1) break;
			if (Ship == nullptr || Ship->Id == Unit.Id || !Ship->IsAlive() || Ship->Definition == nullptr || !Ship->IsCapitalShip()) continue;
			if (SegmentHitsShip(*Ship, Start, Goal, Clearance)) Blockers.Add({ Ship->Position, static_cast<double>(Ship->BoundingRadius()) });
		}
	}

	// Nodes: 0 = start, 1 = goal, then a ring of candidates around each blocker, in the plane square to the straight
	// line.
	TArray<FVector> Nodes;
	Nodes.Add(Start);
	Nodes.Add(Goal);
	const FVector Direction = (Goal - Start).GetSafeNormal();
	const FVector UAxis = SphereMath::AnyPerpendicular(Direction);
	const FVector VAxis = FVector::CrossProduct(Direction, UAxis).GetSafeNormal();
	constexpr int32 K = 8;
	for (const FBlocker& Bk : Blockers)
	{
		const double Rr = Bk.Radius + Clearance + 10.0;
		for (int32 k = 0; k < K; ++k)
		{
			const double Ang = 2.0 * PI * k / K;
			Nodes.Add(Bk.Center + (UAxis * FMath::Cos(Ang) + VAxis * FMath::Sin(Ang)) * Rr);
		}
	}

	// Visibility graph edges: length when the leg is clear, -1 when blocked.
	const int32 Count = Nodes.Num();
	TArray<double> Distance;
	Distance.Init(-1.0, Count * Count);
	for (int32 i = 0; i < Count; ++i)
	{
		for (int32 j = i + 1; j < Count; ++j)
		{
			FSimEntityId Ignore;
			if (SegmentClear(World, Unit.Id, Nodes[i], Nodes[j], Clearance, Ignore))
			{
				const double Gap = FVector::Distance(Nodes[i], Nodes[j]);
				Distance[i * Count + j] = Gap;
				Distance[j * Count + i] = Gap;
			}
		}
	}

	// A* from start (0) to goal (1). Ties go to the lowest index.
	constexpr double Big = TNumericLimits<double>::Max();
	TArray<double> G; G.Init(Big, Count); G[0] = 0.0;
	TArray<int32> CameFrom; CameFrom.Init(-1, Count);
	TArray<bool> Closed; Closed.Init(false, Count);
	auto Heur = [&](int32 i) { return FVector::Distance(Nodes[i], Nodes[1]); };
	for (;;)
	{
		int32 Current = -1;
		double BestF = Big;
		for (int32 i = 0; i < Count; ++i)
		{
			if (Closed[i] || G[i] >= Big) continue;
			const double F = G[i] + Heur(i);
			if (F < BestF - 1e-9) { BestF = F; Current = i; } // strict < over an ordered scan: the lowest index wins a tie
		}
		if (Current < 0 || Current == 1) break;
		Closed[Current] = true;
		for (int32 j = 0; j < Count; ++j)
		{
			if (j == Current || Closed[j]) continue;
			const double Edge = Distance[Current * Count + j];
			if (Edge < 0.0) continue;
			const double NewDistance = G[Current] + Edge;
			if (NewDistance < G[j] - 1e-9) { G[j] = NewDistance; CameFrom[j] = Current; }
		}
	}

	if (G[1] < Big)
	{
		TArray<int32> Reversed;
		for (int32 at = 1; at != -1; at = CameFrom[at]) Reversed.Add(at);
		// Reversed runs goal to start. Emit it in travel order without the start.
		for (int32 i = Reversed.Num() - 2; i >= 0; --i) OutWaypoints.Add(Nodes[Reversed[i]]);
		if (OutWaypoints.Num() > 0) return;
	}

	// No route found: fly straight. Contacts still keep it out of the hull.
	OutWaypoints.Add(Goal);
}
