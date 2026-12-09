#include "SuiHangarShell.h"
#include "SuiDefinitions.h"

namespace
{
	constexpr double PanelThickness = 0.4;

	// A rectangle with a hole taken out of it, as up to four rectangles.
	void Subtract(const FBox2D& Rect, const FBox2D& Hole, TArray<FBox2D>& Out)
	{
		const FVector2D CutMin = Rect.Min.ComponentMax(Hole.Min), CutMax = Rect.Max.ComponentMin(Hole.Max);
		if (CutMin.X >= CutMax.X || CutMin.Y >= CutMax.Y)
		{
			Out.Add(Rect);
			return;
		}
		if (CutMin.X > Rect.Min.X) Out.Add(FBox2D(Rect.Min, FVector2D(CutMin.X, Rect.Max.Y)));
		if (CutMax.X < Rect.Max.X) Out.Add(FBox2D(FVector2D(CutMax.X, Rect.Min.Y), Rect.Max));
		if (CutMin.Y > Rect.Min.Y) Out.Add(FBox2D(FVector2D(CutMin.X, Rect.Min.Y), FVector2D(CutMax.X, CutMin.Y)));
		if (CutMax.Y < Rect.Max.Y) Out.Add(FBox2D(FVector2D(CutMin.X, CutMax.Y), FVector2D(CutMax.X, Rect.Max.Y)));
	}
}

void SuiHangarShell::Build(const FHangarBay& Bay, bool bRoom, bool bShaft, TArray<FSuiHangarPanel>& Out)
{
	if (!Bay.IsSet()) return;
	const int32 OpenAxis = Bay.OpenAxis();
	const double Sign = Bay.OpenSign();
	const FVector Min = Bay.Center - Bay.HalfExtent, Max = Bay.Center + Bay.HalfExtent;
	const FVector Door = Bay.MouthAxisCenter();

	if (bRoom)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int32 A = (Axis + 1) % 3, B = (Axis + 2) % 3;
			for (const double Side : { -1.0, 1.0 })
			{
				const bool bOpenSide = Axis == OpenAxis && Side == Sign;
				if (bOpenSide && !Bay.HasMouth()) continue; // the whole side is open
				const FBox2D Face(FVector2D(Min[A], Min[B]), FVector2D(Max[A], Max[B]));
				TArray<FBox2D> Pieces;
				if (bOpenSide)
				{
					const FBox2D Hole(FVector2D(Door[A] - Bay.MouthHalfExtent[A], Door[B] - Bay.MouthHalfExtent[B]),
					                  FVector2D(Door[A] + Bay.MouthHalfExtent[A], Door[B] + Bay.MouthHalfExtent[B]));
					Subtract(Face, Hole, Pieces);
				}
				else
				{
					Pieces.Add(Face);
				}
				const double Plane = (Side > 0.0 ? Max[Axis] : Min[Axis]) + Side * PanelThickness * 0.5;
				for (const FBox2D& Piece : Pieces)
				{
					FSuiHangarPanel Panel;
					Panel.Center[Axis] = Plane;
					Panel.Center[A] = 0.5 * (Piece.Min.X + Piece.Max.X);
					Panel.Center[B] = 0.5 * (Piece.Min.Y + Piece.Max.Y);
					Panel.Size[Axis] = PanelThickness;
					Panel.Size[A] = Piece.Max.X - Piece.Min.X;
					Panel.Size[B] = Piece.Max.Y - Piece.Min.Y;
					Panel.bFloor = Axis == 2 && Side < 0.0;
					if (Panel.Size[A] > 0.05 && Panel.Size[B] > 0.05) Out.Add(Panel);
				}
			}
		}
	}

	if (bShaft && Bay.HasMouth())
	{
		// The door's four sides, from the room out to just past the hull.
		const double Face = Sign > 0.0 ? Max[OpenAxis] : Min[OpenAxis];
		const double Surface = Bay.MouthCenterLocal()[OpenAxis] + Sign * 0.5;
		const double Length = FMath::Abs(Surface - Face);
		if (Length > 0.1)
		{
			const int32 A = (OpenAxis + 1) % 3, B = (OpenAxis + 2) % 3;
			for (const int32 Across : { A, B })
			{
				const int32 Along = Across == A ? B : A;
				for (const double Side : { -1.0, 1.0 })
				{
					FSuiHangarPanel Panel;
					Panel.Center[OpenAxis] = 0.5 * (Face + Surface);
					Panel.Center[Across] = Door[Across] + Side * (Bay.MouthHalfExtent[Across] + PanelThickness * 0.5);
					Panel.Center[Along] = Door[Along];
					Panel.Size[OpenAxis] = Length;
					Panel.Size[Across] = PanelThickness;
					Panel.Size[Along] = 2.0 * (Bay.MouthHalfExtent[Along] + PanelThickness);
					Out.Add(Panel);
				}
			}
		}
	}
}

void SuiHangarShell::CutBoxes(const FHangarBay& Bay, FBox& OutRoom, FBox& OutShaft)
{
	OutRoom = FBox(Bay.Center - Bay.HalfExtent, Bay.Center + Bay.HalfExtent);
	OutShaft = FBox(ForceInit);
	if (!Bay.HasMouth()) return;
	const int32 OpenAxis = Bay.OpenAxis();
	const double Sign = Bay.OpenSign();
	const FVector Door = Bay.MouthAxisCenter();
	FVector Min = Door - Bay.MouthHalfExtent, Max = Door + Bay.MouthHalfExtent;
	const double Face = Bay.Center[OpenAxis] + Sign * Bay.HalfExtent[OpenAxis];
	const double Beyond = Bay.MouthCenterLocal()[OpenAxis] + Sign * 3.0;
	Min[OpenAxis] = FMath::Min(Face, Beyond);
	Max[OpenAxis] = FMath::Max(Face, Beyond);
	OutShaft = FBox(Min, Max);
}
