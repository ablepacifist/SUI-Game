#include "SuiDefinitions.h"
#include "Algo/StableSort.h"

void FBattleMapDefinition::ResolveBodies()
{
	ResolvedBodies.Reset();
	if (Bodies.Num() > 0)
	{
		ResolvedBodies = Bodies;
		return;
	}
	if (PlanetRadius <= 0.f)
	{
		return;
	}

	// Old maps without bodies: the backdrop planet is an obstacle, and sets the up only on round maps.
	FCelestialBody Planet;
	Planet.Id = TEXT("planet");
	Planet.Kind = ECelestialBodyKind::Planet;
	Planet.Position = PlanetPosition;
	Planet.Radius = PlanetRadius;
	Planet.bDefinesLocalFrame = BoundsMode == EBattleBoundsMode::PlanetShell;
	Planet.bRouteAround = true;
	Planet.AtmosphereColor = PlanetAtmosphereColor;
	ResolvedBodies.Add(Planet);
}

namespace
{
	// Replaces every box that reaches into [Min, Max] with the pieces of it that lie outside.
	void CarveBoxes(TArray<FCollisionBox>& Boxes, const FVector& Min, const FVector& Max)
	{
		constexpr double Sliver = 0.05; // thinner leftovers are rounding, not hull
		TArray<FCollisionBox> Carved;
		Carved.Reserve(Boxes.Num() + 8);
		for (const FCollisionBox& Box : Boxes)
		{
			FVector BoxMin = Box.Center - Box.HalfExtent;
			FVector BoxMax = Box.Center + Box.HalfExtent;
			const bool bApart = BoxMax.X <= Min.X || BoxMin.X >= Max.X || BoxMax.Y <= Min.Y || BoxMin.Y >= Max.Y || BoxMax.Z <= Min.Z || BoxMin.Z >= Max.Z;
			if (bApart)
			{
				Carved.Add(Box);
				continue;
			}
			auto Keep = [&Carved, Sliver](const FVector& PieceMin, const FVector& PieceMax)
			{
				const FVector Size = PieceMax - PieceMin;
				if (Size.X < Sliver || Size.Y < Sliver || Size.Z < Sliver) return;
				FCollisionBox Piece;
				Piece.Center = (PieceMin + PieceMax) * 0.5;
				Piece.HalfExtent = Size * 0.5;
				Carved.Add(Piece);
			};
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (BoxMin[Axis] < Min[Axis])
				{
					FVector PieceMax = BoxMax;
					PieceMax[Axis] = Min[Axis];
					Keep(BoxMin, PieceMax);
					BoxMin[Axis] = Min[Axis];
				}
				if (BoxMax[Axis] > Max[Axis])
				{
					FVector PieceMin = BoxMin;
					PieceMin[Axis] = Max[Axis];
					Keep(PieceMin, BoxMax);
					BoxMax[Axis] = Max[Axis];
				}
			}
			// What's left lies inside the hollow and is dropped.
		}
		Boxes = MoveTemp(Carved);
	}
}

void FShipDefinition::CarveHangarBay()
{
	if (!HangarBay.IsSet()) return;
	if (CollisionBoxes.Num() == 0)
	{
		FCollisionBox Whole;
		Whole.HalfExtent = HitVolumeSize() * 0.5;
		CollisionBoxes.Add(Whole);
	}

	const int32 OpenAxis = HangarBay.OpenAxis();
	const double Sign = HangarBay.OpenSign();
	const double Through = 4.0 * FMath::Max3(LengthMeters, WidthMeters, HeightMeters);
	const FVector BayMin = HangarBay.Center - HangarBay.HalfExtent;
	const FVector BayMax = HangarBay.Center + HangarBay.HalfExtent;

	if (!HangarBay.HasMouth())
	{
		// No door: the whole open side is cut out through the hull.
		FVector Min = BayMin, Max = BayMax;
		if (Sign > 0.0) Max[OpenAxis] += Through; else Min[OpenAxis] -= Through;
		CarveBoxes(CollisionBoxes, Min, Max);
		BuildCollisionGroups();
		return;
	}

	// A room behind a door. Find where the door meets the outside of the hull first, before carving, checking the
	// whole door rectangle so a dent in the middle doesn't put the door inside the hull.
	const int32 DoorAxisU = (OpenAxis + 1) % 3, DoorAxisV = (OpenAxis + 2) % 3;
	const FVector DoorCenter = HangarBay.MouthAxisCenter();
	if (!HangarBay.bMouthSurfaceKnown)
	{
		double Outer = Sign > 0.0 ? BayMax[OpenAxis] : BayMin[OpenAxis];
		for (const FCollisionBox& Box : CollisionBoxes)
		{
			if (FMath::Abs(DoorCenter[DoorAxisU] - Box.Center[DoorAxisU]) >= Box.HalfExtent[DoorAxisU] + HangarBay.MouthHalfExtent[DoorAxisU]) continue;
			if (FMath::Abs(DoorCenter[DoorAxisV] - Box.Center[DoorAxisV]) >= Box.HalfExtent[DoorAxisV] + HangarBay.MouthHalfExtent[DoorAxisV]) continue;
			const double Face = Box.Center[OpenAxis] + Sign * Box.HalfExtent[OpenAxis];
			if (Sign > 0.0 ? Face > Outer : Face < Outer) Outer = Face;
		}
		HangarBay.MouthSurface = Outer;
		HangarBay.bMouthSurfaceKnown = true;
	}

	// The room...
	CarveBoxes(CollisionBoxes, BayMin, BayMax);
	// ...and the door, a shaft straight out through the hull.
	FVector MouthMin = DoorCenter, MouthMax = DoorCenter;
	MouthMin[DoorAxisU] -= HangarBay.MouthHalfExtent[DoorAxisU]; MouthMax[DoorAxisU] += HangarBay.MouthHalfExtent[DoorAxisU];
	MouthMin[DoorAxisV] -= HangarBay.MouthHalfExtent[DoorAxisV]; MouthMax[DoorAxisV] += HangarBay.MouthHalfExtent[DoorAxisV];
	if (Sign > 0.0) MouthMax[OpenAxis] += Through; else MouthMin[OpenAxis] -= Through;
	CarveBoxes(CollisionBoxes, MouthMin, MouthMax);
	BuildCollisionGroups();
}

namespace
{
	const FName HangarRoomId(TEXT("hangar_bay"));

	// Cuts every room that crosses the bay back to the bay's edge. Each piece keeps a little overlap with the bay so it
	// still opens onto it. Pieces too narrow to walk through are dropped.
	void CutRoomsAroundBay(TArray<FInteriorRoom>& Rooms, const FVector& BayCenter, const FVector& BayHalfExtent)
	{
		constexpr double Overlap = 1.5;
		constexpr double MinimumWidth = 1.5;
		const FVector2D BayMin(BayCenter.X - BayHalfExtent.X + Overlap, BayCenter.Y - BayHalfExtent.Y + Overlap);
		const FVector2D BayMax(BayCenter.X + BayHalfExtent.X - Overlap, BayCenter.Y + BayHalfExtent.Y - Overlap);
		TArray<FInteriorRoom> Kept;
		for (const FInteriorRoom& Room : Rooms)
		{
			const FVector2D RoomMin(Room.Center.X - Room.Extent.X, Room.Center.Y - Room.Extent.Y);
			const FVector2D RoomMax(Room.Center.X + Room.Extent.X, Room.Center.Y + Room.Extent.Y);
			const bool bCrossesBay = RoomMin.X < BayMax.X && RoomMax.X > BayMin.X && RoomMin.Y < BayMax.Y && RoomMax.Y > BayMin.Y;
			if (!bCrossesBay)
			{
				Kept.Add(Room);
				continue;
			}
			auto AddPiece = [&](double MinX, double MaxX, double MinY, double MaxY)
			{
				if (MaxX - MinX < MinimumWidth || MaxY - MinY < MinimumWidth) return;
				FInteriorRoom Piece = Room;
				Piece.Center = FVector((MinX + MaxX) * 0.5, (MinY + MaxY) * 0.5, Room.Center.Z);
				Piece.Extent = FVector((MaxX - MinX) * 0.5, (MaxY - MinY) * 0.5, Room.Extent.Z);
				Kept.Add(Piece);
			};
			AddPiece(RoomMin.X, FMath::Min(RoomMax.X, BayMin.X), RoomMin.Y, RoomMax.Y);
			AddPiece(FMath::Max(RoomMin.X, BayMax.X), RoomMax.X, RoomMin.Y, RoomMax.Y);
			const double InsideMinX = FMath::Max(RoomMin.X, BayMin.X);
			const double InsideMaxX = FMath::Min(RoomMax.X, BayMax.X);
			AddPiece(InsideMinX, InsideMaxX, RoomMin.Y, FMath::Min(RoomMax.Y, BayMin.Y));
			AddPiece(InsideMinX, InsideMaxX, FMath::Max(RoomMin.Y, BayMax.Y), RoomMax.Y);
		}
		Rooms = MoveTemp(Kept);
	}

	// Scales the deck plan about the ship's centre. Ceilings grow with the square root of the floor's growth.
	void StretchLayout(FInteriorLayoutDefinition& Layout, double DeckFloor, double StretchX, double StretchY)
	{
		const double StretchZ = FMath::Sqrt(StretchX * StretchY);
		for (FInteriorRoom& Room : Layout.Rooms)
		{
			const double Floor = Room.FloorZ();
			Room.Center.X *= StretchX;
			Room.Center.Y *= StretchY;
			Room.Extent.X *= StretchX;
			Room.Extent.Y *= StretchY;
			Room.Extent.Z *= StretchZ;
			Room.Center.Z = Floor + Room.Extent.Z;
		}
		for (FVector& Spawn : Layout.SpawnPoints)
		{
			Spawn.X *= StretchX;
			Spawn.Y *= StretchY;
		}
		for (FInteriorWindow& Window : Layout.Windows)
		{
			Window.Position.X *= StretchX;
			Window.Position.Y *= StretchY;
			Window.Position.Z = DeckFloor + (Window.Position.Z - DeckFloor) * StretchZ;
			Window.Size *= StretchZ;
		}
	}

	void MoveLayout(FInteriorLayoutDefinition& Layout, const FVector& Offset)
	{
		for (FInteriorRoom& Room : Layout.Rooms) Room.Center += Offset;
		for (FVector& Spawn : Layout.SpawnPoints) Spawn += Offset;
		for (FInteriorWindow& Window : Layout.Windows) Window.Position += Offset;
	}

	bool WindowIsOnAWall(const FInteriorWindow& Window, const TArray<FInteriorRoom>& Rooms)
	{
		const int32 Axis = FMath::Abs(Window.Forward.X) >= FMath::Abs(Window.Forward.Y) ? 0 : 1;
		const int32 Across = 1 - Axis;
		const double Side = Window.Forward[Axis] >= 0.0 ? 1.0 : -1.0;
		for (const FInteriorRoom& Room : Rooms)
		{
			const double Wall = Room.Center[Axis] + Side * Room.Extent[Axis];
			if (FMath::Abs(Window.Position[Axis] - Wall) <= 1.5 && FMath::Abs(Window.Position[Across] - Room.Center[Across]) <= Room.Extent[Across])
			{
				return true;
			}
		}
		return false;
	}
}

namespace
{
	constexpr double RequiredInsideShare = 0.9;

	// How much of a room's floor lies inside the hull or the bay, sampled every few metres just above the deck.
	double InsideHullShare(const FShipDefinition& Ship, const FInteriorRoom& Room)
	{
		constexpr double SampleSpacing = 6.0;
		const FBox Bay(Ship.HangarBay.Center - Ship.HangarBay.HalfExtent, Ship.HangarBay.Center + Ship.HangarBay.HalfExtent);
		const int32 StepsX = FMath::Max(1, FMath::CeilToInt32(2.0 * Room.Extent.X / SampleSpacing));
		const int32 StepsY = FMath::Max(1, FMath::CeilToInt32(2.0 * Room.Extent.Y / SampleSpacing));
		int32 Inside = 0;
		for (int32 StepX = 0; StepX <= StepsX; ++StepX)
		{
			for (int32 StepY = 0; StepY <= StepsY; ++StepY)
			{
				const FVector Point(Room.Center.X - Room.Extent.X + 2.0 * Room.Extent.X * StepX / StepsX,
				                    Room.Center.Y - Room.Extent.Y + 2.0 * Room.Extent.Y * StepY / StepsY,
				                    Room.FloorZ() + 1.5);
				if (Bay.IsInside(Point) || Ship.PointInAnyPart(Point)) ++Inside;
			}
		}
		return static_cast<double>(Inside) / ((StepsX + 1) * (StepsY + 1));
	}

	// True when every room can be walked to from the bay through overlaps wide enough to pass.
	bool AllRoomsReachBay(const TArray<FInteriorRoom>& Rooms, const FVector& BayCenter, const FVector& BayHalfExtent)
	{
		constexpr double DoorWidth = 1.0; // the same as FInteriorWorld's doorway width
		TArray<FBox2D> Boxes;
		Boxes.Add(FBox2D(FVector2D(BayCenter - BayHalfExtent), FVector2D(BayCenter + BayHalfExtent)));
		for (const FInteriorRoom& Room : Rooms) Boxes.Add(FBox2D(FVector2D(Room.Center - Room.Extent), FVector2D(Room.Center + Room.Extent)));
		TArray<bool> Reached;
		Reached.Init(false, Boxes.Num());
		Reached[0] = true;
		TArray<int32> Open = { 0 };
		while (Open.Num() > 0)
		{
			const FBox2D Current = Boxes[Open.Pop()];
			for (int32 Index = 0; Index < Boxes.Num(); ++Index)
			{
				if (Reached[Index]) continue;
				const FVector2D OverlapMin = Current.Min.ComponentMax(Boxes[Index].Min);
				const FVector2D OverlapMax = Current.Max.ComponentMin(Boxes[Index].Max);
				if (OverlapMax.X - OverlapMin.X > DoorWidth && OverlapMax.Y - OverlapMin.Y > DoorWidth)
				{
					Reached[Index] = true;
					Open.Add(Index);
				}
			}
		}
		return !Reached.Contains(false);
	}
}

double FShipDefinition::DeckInsideHullShare(const FInteriorLayoutDefinition& Deck) const
{
	double Inside = 0.0, Total = 0.0;
	for (const FInteriorRoom& Room : Deck.Rooms)
	{
		const double Area = 4.0 * Room.Extent.X * Room.Extent.Y;
		Inside += Area * InsideHullShare(*this, Room);
		Total += Area;
	}
	return Total > 0.0 ? Inside / Total : 0.0;
}

bool FShipDefinition::DeckFitsInsideHull(const FInteriorLayoutDefinition& Deck) const
{
	for (const FInteriorRoom& Room : Deck.Rooms)
	{
		if (InsideHullShare(*this, Room) < RequiredInsideShare) return false;
	}
	return true;
}

void FShipDefinition::FitInteriorToBay()
{
	if (Interior == nullptr || !HangarBay.IsSet() || OwnInterior.IsValid()) return;
	const FInteriorRoom* TemplateHangar = Interior->FindRoom(HangarRoomId);
	if (TemplateHangar == nullptr) return;
	const FInteriorRoom* MainCorridor = Interior->FindRoom(TEXT("corridor_main"));
	const double TemplateFloor = MainCorridor ? MainCorridor->FloorZ() : TemplateHangar->FloorZ();
	const double BayFloor = HangarBay.Center.Z - HangarBay.HalfExtent.Z;

	// Crew posts in the template's hangar move into the real bay.
	TArray<int32> HangarSpawns;
	for (int32 Index = 0; Index < Interior->SpawnPoints.Num(); ++Index)
	{
		if (TemplateHangar->ContainsXY(Interior->SpawnPoints[Index])) HangarSpawns.Add(Index);
	}

	FVector2D TemplateMin(TNumericLimits<double>::Max()), TemplateMax(-TNumericLimits<double>::Max());
	for (const FInteriorRoom& Room : Interior->Rooms)
	{
		if (Room.RoomId == HangarRoomId) continue;
		TemplateMin = TemplateMin.ComponentMin(FVector2D(Room.Center.X - Room.Extent.X, Room.Center.Y - Room.Extent.Y));
		TemplateMax = TemplateMax.ComponentMax(FVector2D(Room.Center.X + Room.Extent.X, Room.Center.Y + Room.Extent.Y));
	}
	const FVector2D TemplateSize = (TemplateMax - TemplateMin).ComponentMax(FVector2D(1.0, 1.0));

	TArray<FName> SystemRooms;
	for (const FInteriorRoom& Room : Interior->Rooms)
	{
		if (!Room.SystemSlotId.IsNone()) SystemRooms.Add(Room.RoomId);
	}
	auto BuildDeck = [&](double StretchX, double StretchY, double ShiftX)
	{
		TSharedPtr<FInteriorLayoutDefinition> Deck = MakeShared<FInteriorLayoutDefinition>(*Interior);
		Deck->Rooms.RemoveAll([](const FInteriorRoom& Room) { return Room.RoomId == HangarRoomId; });
		StretchLayout(*Deck, TemplateFloor, StretchX, StretchY);
		MoveLayout(*Deck, FVector(ShiftX, 0.0, BayFloor - TemplateFloor));
		CutRoomsAroundBay(Deck->Rooms, HangarBay.Center, HangarBay.HalfExtent);
		return Deck;
	};
	// Rooms outside the hull are dropped, except the system rooms, which the deck can't do without. It's usable when
	// those are all inside the hull and every room left still connects to the bay.
	auto IsUsable = [&](FInteriorLayoutDefinition& Deck)
	{
		Deck.Rooms.RemoveAll([&](const FInteriorRoom& Room)
		{
			return Room.SystemSlotId.IsNone() && InsideHullShare(*this, Room) < RequiredInsideShare;
		});
		for (const FName& RoomId : SystemRooms)
		{
			if (Deck.FindRoom(RoomId) == nullptr) return false;
		}
		return DeckFitsInsideHull(Deck) && AllRoomsReachBay(Deck.Rooms, HangarBay.Center, HangarBay.HalfExtent);
	};

	// Stretch the deck along most of the ship's length, as far as it stays inside the hull. A small hull shrinks it.
	// Where the hull is slimmer than the deck at the bay's floor height, the deck narrows too.
	constexpr double DeckShareOfLength = 0.7;
	const double WantedStretchX = FMath::Clamp(DeckShareOfLength * LengthMeters / TemplateSize.X, 0.4, 3.0);
	constexpr double SmallestStretch = 0.4, SmallestWidth = 0.25;
	// Centred on the ship first. A deck that doesn't fit there slides toward the bay.
	TSharedPtr<FInteriorLayoutDefinition> Deck;
	for (const double ShiftShare : { 0.0, 0.5, 1.0 })
	{
		for (int32 LengthStep = 10; LengthStep >= 0 && !Deck.IsValid(); --LengthStep)
		{
			const double StretchX = FMath::Lerp(FMath::Min(SmallestStretch, WantedStretchX), WantedStretchX, LengthStep / 10.0);
			for (int32 WidthStep = 15; WidthStep >= 0; --WidthStep)
			{
				TSharedPtr<FInteriorLayoutDefinition> Candidate = BuildDeck(StretchX, SmallestWidth + 0.05 * WidthStep, HangarBay.Center.X * ShiftShare);
				if (IsUsable(*Candidate))
				{
					Deck = Candidate;
					break;
				}
			}
		}
		if (Deck.IsValid()) break;
	}
	if (!Deck.IsValid())
	{
		// Nothing fits completely, a hull that is thin around its bay: take the plan with the most of itself inside the
		// hull that still has every system room.
		double BestShare = -1.0;
		for (int32 LengthStep = 0; LengthStep <= 5; ++LengthStep)
		{
			for (int32 WidthStep = 0; WidthStep <= 5; ++WidthStep)
			{
				const double StretchX = FMath::Lerp(FMath::Min(SmallestStretch, WantedStretchX), WantedStretchX, LengthStep / 5.0);
				TSharedPtr<FInteriorLayoutDefinition> Candidate = BuildDeck(StretchX, FMath::Lerp(SmallestWidth, 1.0, WidthStep / 5.0), HangarBay.Center.X);
				if (SystemRooms.ContainsByPredicate([&Candidate](const FName& RoomId) { return Candidate->FindRoom(RoomId) == nullptr; })) continue;
				const double Share = DeckInsideHullShare(*Candidate);
				if (Share > BestShare)
				{
					BestShare = Share;
					Deck = Candidate;
				}
			}
		}
		if (!Deck.IsValid()) Deck = BuildDeck(1.0, 1.0, 0.0);
	}

	FInteriorRoom Bay = *TemplateHangar;
	Bay.Center = HangarBay.Center;
	Bay.Extent = HangarBay.HalfExtent;
	Deck->Rooms.Add(Bay);
	for (const int32 Index : HangarSpawns) Deck->SpawnPoints[Index] = FVector(Bay.Center.X, Bay.Center.Y, BayFloor);
	for (FVector& Spawn : Deck->SpawnPoints)
	{
		// A post in a room that was dropped moves to the hangar.
		if (!Deck->Rooms.ContainsByPredicate([&Spawn](const FInteriorRoom& Room) { return Room.ContainsXY(Spawn, 1.0); }))
		{
			Spawn = FVector(Bay.Center.X, Bay.Center.Y, BayFloor);
		}
	}
	Deck->Windows.RemoveAll([&Deck](const FInteriorWindow& Window) { return !WindowIsOnAWall(Window, Deck->Rooms); });

	// A belly door is a hole in the hangar floor.
	if (HangarBay.HasMouth() && HangarBay.OpenAxis() == 2 && HangarBay.OpenSign() < 0.0)
	{
		const FVector Mouth = HangarBay.MouthAxisCenter();
		const FVector2D MouthHalf(HangarBay.MouthHalfExtent.X, HangarBay.MouthHalfExtent.Y);
		Deck->FloorHoles.Add(FBox2D(FVector2D(Mouth.X, Mouth.Y) - MouthHalf, FVector2D(Mouth.X, Mouth.Y) + MouthHalf));
	}
	// A side door is an opening in the hangar's wall, so it can be seen out of.
	else if (HangarBay.HasMouth() && HangarBay.OpenAxis() != 2)
	{
		const int32 Axis = HangarBay.OpenAxis();
		const int32 Across = Axis == 0 ? 1 : 0;
		FInteriorWindow Door;
		Door.Position = HangarBay.MouthAxisCenter();
		Door.Position[Axis] = HangarBay.Center[Axis] + HangarBay.OpenSign() * HangarBay.HalfExtent[Axis];
		Door.Forward = FVector::ZeroVector;
		Door.Forward[Axis] = HangarBay.OpenSign();
		Door.Size = FVector2D(2.0 * HangarBay.MouthHalfExtent[Across], 2.0 * HangarBay.MouthHalfExtent.Z);
		Deck->Windows.Add(Door);
	}
	OwnInterior = Deck;
	Interior = OwnInterior.Get();
}

void FShipDefinition::BuildCollisionGroups(int32 MaxPerGroup)
{
	CollisionGroups.Reset();
	CollisionNodes.Reset();
	CollisionGroupOrder.Reset();
	CollisionGroupedCount = CollisionBoxes.Num();
	CollisionMinHalfExtent = -1.f;
	if (CollisionBoxes.Num() == 0) return;

	double MinHalf = TNumericLimits<double>::Max();
	for (const FCollisionBox& Box : CollisionBoxes) MinHalf = FMath::Min(MinHalf, static_cast<double>(FMath::Min3(Box.HalfExtent.X, Box.HalfExtent.Y, Box.HalfExtent.Z)));
	CollisionMinHalfExtent = static_cast<float>(MinHalf);

	CollisionGroupOrder.Reserve(CollisionBoxes.Num());
	for (int32 i = 0; i < CollisionBoxes.Num(); ++i) CollisionGroupOrder.Add(i);
	MaxPerGroup = FMath::Max(1, MaxPerGroup);

	// Median split along the longest axis of the box centres until each group is small. Ties keep index order, so the
	// grouping is the same on every machine. Each call adds one tree node and returns its index.
	TFunction<int32(int32, int32)> Split = [&](int32 First, int32 Count) -> int32
	{
		const int32 NodeIndex = CollisionNodes.AddDefaulted();
		CollisionNodes[NodeIndex].FirstGroup = CollisionGroups.Num();
		FVector CenterMin(TNumericLimits<double>::Max()), CenterMax(-TNumericLimits<double>::Max());
		for (int32 Index = First; Index < First + Count; ++Index)
		{
			const FVector Center = CollisionBoxes[CollisionGroupOrder[Index]].Center;
			CenterMin = CenterMin.ComponentMin(Center);
			CenterMax = CenterMax.ComponentMax(Center);
		}
		if (Count <= MaxPerGroup)
		{
			FCollisionGroup Group;
			Group.First = First;
			Group.Count = Count;
			Group.Min = FVector(TNumericLimits<double>::Max());
			Group.Max = FVector(-TNumericLimits<double>::Max());
			for (int32 Index = First; Index < First + Count; ++Index)
			{
				const FCollisionBox& Box = CollisionBoxes[CollisionGroupOrder[Index]];
				Group.Min = Group.Min.ComponentMin(Box.Center - Box.HalfExtent);
				Group.Max = Group.Max.ComponentMax(Box.Center + Box.HalfExtent);
			}
			CollisionGroups.Add(Group);
			CollisionNodes[NodeIndex].Min = Group.Min;
			CollisionNodes[NodeIndex].Max = Group.Max;
			CollisionNodes[NodeIndex].GroupCount = 1;
			return NodeIndex;
		}
		const FVector Spread = CenterMax - CenterMin;
		const int32 Axis = Spread.X >= Spread.Y && Spread.X >= Spread.Z ? 0 : (Spread.Y >= Spread.Z ? 1 : 2);
		TArrayView<int32> Range(CollisionGroupOrder.GetData() + First, Count);
		Algo::StableSort(Range, [this, Axis](int32 BoxA, int32 BoxB) { return CollisionBoxes[BoxA].Center[Axis] < CollisionBoxes[BoxB].Center[Axis]; });
		const int32 Half = Count / 2;
		const int32 LeftChild = Split(First, Half);
		const int32 RightChild = Split(First + Half, Count - Half);
		FCollisionNode& Node = CollisionNodes[NodeIndex];
		Node.Left = LeftChild;
		Node.Right = RightChild;
		Node.Min = CollisionNodes[LeftChild].Min.ComponentMin(CollisionNodes[RightChild].Min);
		Node.Max = CollisionNodes[LeftChild].Max.ComponentMax(CollisionNodes[RightChild].Max);
		Node.GroupCount = CollisionGroups.Num() - Node.FirstGroup;
		return NodeIndex;
	};
	Split(0, CollisionBoxes.Num());
}

void FShipDefinition::PartBounds(FVector& OutMin, FVector& OutMax) const
{
	if (CollisionBoxes.Num() == 0)
	{
		OutMax = HitVolumeSize() * 0.5;
		OutMin = -OutMax;
		return;
	}
	OutMin = FVector(TNumericLimits<double>::Max());
	OutMax = FVector(-TNumericLimits<double>::Max());
	if (HasCollisionGroups())
	{
		for (const FCollisionGroup& Group : CollisionGroups) { OutMin = OutMin.ComponentMin(Group.Min); OutMax = OutMax.ComponentMax(Group.Max); }
		return;
	}
	for (const FCollisionBox& Box : CollisionBoxes) { OutMin = OutMin.ComponentMin(Box.Center - Box.HalfExtent); OutMax = OutMax.ComponentMax(Box.Center + Box.HalfExtent); }
}

bool FShipDefinition::PointInAnyPart(const FVector& Local) const
{
	bool bInside = false;
	ForEachPart(
		[&Local](const FVector& Min, const FVector& Max)
		{
			return Local.X >= Min.X && Local.Y >= Min.Y && Local.Z >= Min.Z && Local.X <= Max.X && Local.Y <= Max.Y && Local.Z <= Max.Z;
		},
		[&](const FVector& Center, const FVector& HalfExtent)
		{
			const FVector Offset = (Local - Center).GetAbs();
			if (Offset.X <= HalfExtent.X && Offset.Y <= HalfExtent.Y && Offset.Z <= HalfExtent.Z) { bInside = true; return false; }
			return true;
		});
	return bInside;
}
