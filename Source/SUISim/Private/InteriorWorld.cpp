#include "InteriorWorld.h"
#include "SuiDefinitions.h"
#include "Algo/Reverse.h"
#include "Containers/Queue.h"

namespace
{
	constexpr int32 DecisionIntervalTicks = 45; // about 1.5 s between AI decisions
	constexpr double GuardRadius = 5.0;         // how far a guard strays from its post
	constexpr double ArriveRadius = 0.8;        // close enough to a waypoint to move on
	constexpr double SightRangeMeters = 60.0; // how far a trooper notices an enemy in sight
	constexpr double EyeHeight = 1.3; // height shots come from and aim at
	constexpr float DeathLingerSeconds = 3.5f; // a body stays this long so the kill is seen
	constexpr double LosSampleStep = 0.5; // metres between line of sight samples
	constexpr float SabotageSeconds = 3.0f; // time to plant a charge in a system room
	constexpr float CaptureSeconds = 3.0f; // time to take the bridge by holding it

	template <typename T>
	void HashBytes(uint32& H, const T& Value)
	{
		const uint8* Bytes = reinterpret_cast<const uint8*>(&Value);
		for (int32 i = 0; i < static_cast<int32>(sizeof(T)); ++i) { H ^= Bytes[i]; H *= 16777619u; }
	}

	// Lerps along the shorter way round, in degrees.
	double LerpAngleDegrees(double A, double B, double Alpha)
	{
		const double Delta = FMath::UnwindDegrees(B - A);
		return A + Delta * Alpha;
	}

	double YawTowardDegrees(double DeltaX, double DeltaY)
	{
		return FMath::RadiansToDegrees(FMath::Atan2(DeltaY, DeltaX));
	}
}

double FInteriorUnit::InterpolatedYawDegrees(float Alpha) const
{
	return LerpAngleDegrees(PreviousFacingYawDegrees, FacingYawDegrees, static_cast<double>(Alpha));
}

FInteriorWorld::FInteriorWorld(const FInteriorLayoutDefinition& InLayout, FSimEntityId InShipId)
	: Layout(InLayout), ShipId(InShipId)
{
	Random.SetSeed(InShipId.Value * 2654435761u + 1u); // per ship, separate from the fleet's random
	BuildNavGraph();
	// Holes in the deck, like a belly hangar's door, are footprints nobody steps into.
	for (const FBox2D& Hole : Layout.FloorHoles)
	{
		FObstacle Obstacle;
		Obstacle.Center = Hole.GetCenter();
		Obstacle.Half = Hole.GetExtent();
		FixedObstacles.Add(Obstacle);
	}
	Obstacles = FixedObstacles;
	SabotageProgress.Init(0.f, Layout.Rooms.Num());
	SystemDestroyed.Init(false, Layout.Rooms.Num());
}

FVector FInteriorWorld::ForwardFor(double YawDegrees)
{
	const double R = FMath::DegreesToRadians(YawDegrees);
	return FVector(FMath::Cos(R), FMath::Sin(R), 0.0);
}

FVector FInteriorWorld::RightFor(double YawDegrees)
{
	const double R = FMath::DegreesToRadians(YawDegrees);
	return FVector(-FMath::Sin(R), FMath::Cos(R), 0.0); // +Y at yaw 0
}

void FInteriorWorld::BuildNavGraph()
{
	const int32 Count = Layout.Rooms.Num();
	Adjacency.Reset();
	Adjacency.SetNum(Count);
	for (int32 i = 0; i < Count; ++i)
	{
		const FInteriorRoom& A = Layout.Rooms[i];
		for (int32 j = i + 1; j < Count; ++j)
		{
			const FInteriorRoom& B = Layout.Rooms[j];
			const double OverlapMinX = FMath::Max(A.Center.X - A.Extent.X, B.Center.X - B.Extent.X);
			const double OverlapMaxX = FMath::Min(A.Center.X + A.Extent.X, B.Center.X + B.Extent.X);
			const double OverlapMinY = FMath::Max(A.Center.Y - A.Extent.Y, B.Center.Y - B.Extent.Y);
			const double OverlapMaxY = FMath::Min(A.Center.Y + A.Extent.Y, B.Center.Y + B.Extent.Y);
			// Only an overlap wide enough to walk through counts as a doorway.
			if (OverlapMaxX - OverlapMinX > 2.0 * CapsuleRadius + 0.3 && OverlapMaxY - OverlapMinY > 2.0 * CapsuleRadius + 0.3)
			{
				const double DoorX = 0.5 * (OverlapMinX + OverlapMaxX), DoorY = 0.5 * (OverlapMinY + OverlapMaxY);
				Adjacency[i].Add({ j, FVector(DoorX, DoorY, A.FloorZ()) });
				Adjacency[j].Add({ i, FVector(DoorX, DoorY, B.FloorZ()) });
			}
		}
	}
}

FInteriorUnit* FInteriorWorld::SpawnAvatar(FSimEntityId Id, bool bInPlayerControlled)
{
	FInteriorUnit* Unit = Units.Add_GetRef(MakeUnique<FInteriorUnit>()).Get();
	Unit->Id = Id;
	Unit->bPlayerControlled = bInPlayerControlled;
	const FVector Spawn = Layout.SpawnPoints.Num() > 0 ? Layout.SpawnPoints[0] : FVector::ZeroVector;
	Unit->Position = FVector(Spawn.X, Spawn.Y, FloorAt(Spawn.X, Spawn.Y));
	Unit->PreviousPosition = Unit->Position;
	return Unit;
}

FInteriorUnit* FInteriorWorld::SpawnTroop(FSimEntityId Id, const FTroopDefinition& Definition, FName Faction, const FVector& Post, EInteriorBehaviour Behaviour)
{
	FInteriorUnit* Unit = Units.Add_GetRef(MakeUnique<FInteriorUnit>()).Get();
	Unit->Id = Id;
	Unit->FactionId = Faction;
	Unit->Definition = &Definition;
	Unit->WalkSpeed = Definition.WalkSpeed;
	Unit->RunSpeed = Definition.RunSpeed;
	Unit->Health = Definition.MaxHealth;
	Unit->Behaviour = Behaviour;
	Unit->Position = FVector(Post.X, Post.Y, FloorAt(Post.X, Post.Y));
	Unit->PreviousPosition = Unit->Position;
	Unit->HomePost = Unit->Position;
	Unit->FacingYawDegrees = Unit->IntentYawDegrees = 0.0;
	Unit->DecisionCountdown = 1 + (static_cast<int32>(Id.Value) % DecisionIntervalTicks); // staggered
	return Unit;
}

void FInteriorWorld::RemoveAvatar(FSimEntityId Id)
{
	Units.RemoveAll([Id](const TUniquePtr<FInteriorUnit>& Person) { return Person->Id == Id; });
}

FInteriorUnit* FInteriorWorld::FindAvatar(FSimEntityId Id) const
{
	const TUniquePtr<FInteriorUnit>* Found = Units.FindByPredicate([Id](const TUniquePtr<FInteriorUnit>& Person) { return Person->Id == Id; });
	return Found ? Found->Get() : nullptr;
}

FInteriorUnit* FInteriorWorld::GetPlayerAvatar() const
{
	const TUniquePtr<FInteriorUnit>* Found = Units.FindByPredicate([](const TUniquePtr<FInteriorUnit>& Person) { return Person->bPlayerControlled; });
	return Found ? Found->Get() : nullptr;
}

TArray<FInteriorUnit*> FInteriorWorld::CrewOfFaction(FName Faction) const
{
	TArray<FInteriorUnit*> Out;
	for (const TUniquePtr<FInteriorUnit>& Person : Units)
	{
		if (Person->FactionId == Faction) Out.Add(Person.Get());
	}
	return Out;
}

void FInteriorWorld::SetUnitPlayerControlled(FSimEntityId Id, bool bControlled)
{
	FInteriorUnit* Person = FindAvatar(Id);
	if (Person == nullptr) return;
	Person->bPlayerControlled = bControlled;
	Person->IntentForward = 0.f;
	Person->IntentRight = 0.f;
	Person->bRun = false;
	Person->PathWaypoints.Reset();
	Person->PathIndex = 0;
	if (!bControlled) Person->DecisionCountdown = 1; // AI takes over next tick
}

void FInteriorWorld::SetPlayerIntent(float Forward, float Right, bool bInRun, double YawDegrees, bool bFire, bool bSabotage)
{
	if (FInteriorUnit* Person = GetPlayerAvatar())
	{
		Person->IntentForward = FMath::Clamp(Forward, -1.f, 1.f);
		Person->IntentRight = FMath::Clamp(Right, -1.f, 1.f);
		Person->bRun = bInRun;
		Person->IntentYawDegrees = YawDegrees;
		Person->bPlayerFire = bFire;
		Person->bPlayerSabotage = bSabotage;
	}
}

bool FInteriorWorld::InObstacle(const FVector& P, double Margin) const
{
	for (const FObstacle& Obstacle : Obstacles)
	{
		const double Yaw = FMath::DegreesToRadians(Obstacle.YawDegrees);
		const double Cosine = FMath::Cos(Yaw), Sine = FMath::Sin(Yaw);
		const double OffsetX = P.X - Obstacle.Center.X, OffsetY = P.Y - Obstacle.Center.Y;
		const double LocalX = OffsetX * Cosine + OffsetY * Sine, LocalY = -OffsetX * Sine + OffsetY * Cosine; // into the footprint's own axes
		if (FMath::Abs(LocalX) <= Obstacle.Half.X + Margin && FMath::Abs(LocalY) <= Obstacle.Half.Y + Margin) return true;
	}
	return false;
}

bool FInteriorWorld::IsWalkable(const FVector& P) const
{
	for (const FInteriorRoom& Room : Layout.Rooms)
	{
		if (Room.ContainsXY(P, CapsuleRadius)) return !InObstacle(P, CapsuleRadius); // nobody walks into a craft or a structure
	}
	return false;
}

double FInteriorWorld::FloorAt(double X, double Y) const
{
	// On open ground the floor follows the planet's curve, so nobody floats near the edge of a site.
	if (GroundRadius > 0.0) return FMath::Sqrt(FMath::Max(0.0, GroundRadius * GroundRadius - X * X - Y * Y)) - GroundRadius;
	const FVector P(X, Y, 0.0);
	for (const FInteriorRoom& Room : Layout.Rooms)
	{
		if (Room.ContainsXY(P, 0.0)) return Room.FloorZ();
	}
	return 0.0;
}

FVector FInteriorWorld::ClampMove(const FVector& From, const FVector& To) const
{
	if (IsWalkable(To)) return FVector(To.X, To.Y, FloorAt(To.X, To.Y));
	const FVector SlideX(To.X, From.Y, 0.0);
	if (IsWalkable(SlideX)) return FVector(SlideX.X, SlideX.Y, FloorAt(SlideX.X, SlideX.Y));
	const FVector SlideY(From.X, To.Y, 0.0);
	if (IsWalkable(SlideY)) return FVector(SlideY.X, SlideY.Y, FloorAt(SlideY.X, SlideY.Y));
	return FVector(From.X, From.Y, FloorAt(From.X, From.Y));
}

int32 FInteriorWorld::RoomIndexAt(const FVector& P) const
{
	for (int32 i = 0; i < Layout.Rooms.Num(); ++i)
	{
		if (Layout.Rooms[i].ContainsXY(P, 0.0)) return i;
	}
	return INDEX_NONE;
}

bool FInteriorWorld::PlayerInRoom(FName RoomId) const
{
	const FInteriorUnit* Person = GetPlayerAvatar();
	if (Person == nullptr) return false;
	const int32 R = RoomIndexAt(Person->Position);
	return R != INDEX_NONE && Layout.Rooms[R].RoomId == RoomId;
}

bool FInteriorWorld::FindPath(int32 From, int32 To, TArray<FVector>& Out) const
{
	Out.Reset();
	if (From == INDEX_NONE || To == INDEX_NONE) return false;
	if (From == To) return true;

	const int32 Count = Layout.Rooms.Num();
	TArray<int32> CameFrom;
	CameFrom.Init(INDEX_NONE, Count);
	TArray<bool> Visited;
	Visited.Init(false, Count);
	TQueue<int32> Queue;
	Queue.Enqueue(From);
	Visited[From] = true;
	bool bFound = false;
	int32 Current;
	while (Queue.Dequeue(Current))
	{
		if (Current == To) { bFound = true; break; }
		for (const FNavEdge& Edge : Adjacency[Current])
		{
			if (!Visited[Edge.To]) { Visited[Edge.To] = true; CameFrom[Edge.To] = Current; Queue.Enqueue(Edge.To); }
		}
	}
	if (!bFound) return false;

	TArray<int32> RoomPath;
	for (int32 R = To; R != INDEX_NONE; R = CameFrom[R]) RoomPath.Add(R);
	Algo::Reverse(RoomPath);
	for (int32 i = 0; i + 1 < RoomPath.Num(); ++i)
	{
		for (const FNavEdge& Edge : Adjacency[RoomPath[i]])
		{
			if (Edge.To == RoomPath[i + 1]) { Out.Add(Edge.Door); break; }
		}
	}
	return true;
}

namespace
{
	// Does walking from A to B cross the footprint grown by Margin? Slab test in its own axes.
	bool SegmentHitsFootprint(const FVector2D& A, const FVector2D& B, const FInteriorWorld::FObstacle& Obstacle, double Margin)
	{
		const double Yaw = FMath::DegreesToRadians(Obstacle.YawDegrees);
		const double Cosine = FMath::Cos(Yaw), Sine = FMath::Sin(Yaw);
		auto ToLocal = [&](const FVector2D& P)
		{
			const double OffsetX = P.X - Obstacle.Center.X, OffsetY = P.Y - Obstacle.Center.Y;
			return FVector2D(OffsetX * Cosine + OffsetY * Sine, -OffsetX * Sine + OffsetY * Cosine);
		};
		const FVector2D LocalA = ToLocal(A), LocalB = ToLocal(B);
		const double P0[2] = { LocalA.X, LocalA.Y };
		const double D[2] = { LocalB.X - LocalA.X, LocalB.Y - LocalA.Y };
		const double Half[2] = { Obstacle.Half.X + Margin, Obstacle.Half.Y + Margin };
		double T0 = 0.0, T1 = 1.0;
		for (int32 k = 0; k < 2; ++k)
		{
			if (FMath::Abs(D[k]) < 1e-12)
			{
				if (P0[k] < -Half[k] || P0[k] > Half[k]) return false;
				continue;
			}
			double Ta = (-Half[k] - P0[k]) / D[k], Tb = (Half[k] - P0[k]) / D[k];
			if (Ta > Tb) Swap(Ta, Tb);
			T0 = FMath::Max(T0, Ta);
			T1 = FMath::Min(T1, Tb);
			if (T0 > T1) return false;
		}
		return true;
	}

	bool FootprintHolds(const FInteriorWorld::FObstacle& Obstacle, const FVector2D& P, double Margin)
	{
		const double R = FMath::DegreesToRadians(Obstacle.YawDegrees);
		const double Cosine = FMath::Cos(R), Sine = FMath::Sin(R);
		const double DeltaX = P.X - Obstacle.Center.X, DeltaY = P.Y - Obstacle.Center.Y;
		return FMath::Abs(DeltaX * Cosine + DeltaY * Sine) <= Obstacle.Half.X + Margin && FMath::Abs(-DeltaX * Sine + DeltaY * Cosine) <= Obstacle.Half.Y + Margin;
	}
}

bool FInteriorWorld::GroundSegmentClear(const FVector2D& A, const FVector2D& B, double Margin) const
{
	for (const FObstacle& Obstacle : Obstacles)
	{
		if (FootprintHolds(Obstacle, A, Margin) || FootprintHolds(Obstacle, B, Margin)) continue; // stepping away from it or walking up to it
		if (SegmentHitsFootprint(A, B, Obstacle, Margin)) return false;
	}
	return true;
}

void FInteriorWorld::PlanGroundPath(const FVector2D& Start, const FVector2D& Goal, TArray<FVector>& Out) const
{
	Out.Reset();
	const double WalkMargin = CapsuleRadius + 0.3; // a walk keeps this clear of every footprint
	const double CornerMargin = CapsuleRadius + 1.5; // and goes round corners this far out
	if (GroundSegmentClear(Start, Goal, WalkMargin))
	{
		Out.Add(FVector(Goal.X, Goal.Y, 0.0));
		return;
	}
	// Nodes: start, goal and every footprint's corners grown out a little.
	TArray<FVector2D> Nodes;
	Nodes.Add(Start);
	Nodes.Add(Goal);
	for (const FObstacle& Obstacle : Obstacles)
	{
		const double R = FMath::DegreesToRadians(Obstacle.YawDegrees);
		const double Cosine = FMath::Cos(R), Sine = FMath::Sin(R);
		const double Hx = Obstacle.Half.X + CornerMargin, Hy = Obstacle.Half.Y + CornerMargin;
		for (int32 c = 0; c < 4; ++c)
		{
			const double Lx = (c & 1) ? Hx : -Hx, Ly = (c & 2) ? Hy : -Hy;
			const FVector Corner(Obstacle.Center.X + Lx * Cosine - Ly * Sine, Obstacle.Center.Y + Lx * Sine + Ly * Cosine, 0.0);
			if (IsWalkable(Corner) && !InObstacle(Corner, WalkMargin)) Nodes.Add(FVector2D(Corner.X, Corner.Y));
		}
	}
	// Dijkstra over the visibility graph, a few dozen nodes.
	const int32 Count = Nodes.Num();
	const double Inf = TNumericLimits<double>::Max();
	TArray<double> Distance;
	Distance.Init(Inf, Count);
	TArray<int32> CameFrom;
	CameFrom.Init(INDEX_NONE, Count);
	TArray<bool> Done;
	Done.Init(false, Count);
	Distance[0] = 0.0;
	for (int32 Iter = 0; Iter < Count; ++Iter)
	{
		int32 Current = INDEX_NONE;
		for (int32 i = 0; i < Count; ++i)
		{
			if (!Done[i] && Distance[i] < Inf && (Current == INDEX_NONE || Distance[i] < Distance[Current])) Current = i;
		}
		if (Current == INDEX_NONE || Current == 1) break;
		Done[Current] = true;
		for (int32 j = 0; j < Count; ++j)
		{
			if (Done[j]) continue;
			const double Nd = Distance[Current] + FVector2D::Distance(Nodes[Current], Nodes[j]);
			if (Nd >= Distance[j] || !GroundSegmentClear(Nodes[Current], Nodes[j], WalkMargin)) continue;
			Distance[j] = Nd;
			CameFrom[j] = Current;
		}
	}
	if (CameFrom[1] == INDEX_NONE)
	{
		Out.Add(FVector(Goal.X, Goal.Y, 0.0)); // boxed in: head straight for it
		return;
	}
	TArray<int32> Chain;
	for (int32 k = 1; k != INDEX_NONE && k != 0; k = CameFrom[k]) Chain.Add(k);
	for (int32 k = Chain.Num() - 1; k >= 0; --k) Out.Add(FVector(Nodes[Chain[k]].X, Nodes[Chain[k]].Y, 0.0));
}

void FInteriorWorld::PathToward(FInteriorUnit& Person, const FVector& Goal) const
{
	Person.PathWaypoints.Reset();
	Person.PathIndex = 0;
	if (GroundRadius > 0.0)
	{
		// Open ground is one area with no doorways, so just go round what's in the way.
		PlanGroundPath(FVector2D(Person.Position.X, Person.Position.Y), FVector2D(Goal.X, Goal.Y), Person.PathWaypoints);
		return;
	}
	const int32 FromRoom = RoomIndexAt(Person.Position);
	const int32 ToRoom = RoomIndexAt(Goal);
	if (FromRoom != INDEX_NONE && ToRoom != INDEX_NONE && FromRoom != ToRoom)
	{
		FindPath(FromRoom, ToRoom, Person.PathWaypoints);
	}
	Person.PathWaypoints.Add(FVector(Goal.X, Goal.Y, 0.0)); // then the goal itself
}

bool FInteriorWorld::DecideGroundOrder(FInteriorUnit& Person)
{
	if (GroundRadius <= 0.0) return false;
	if (Person.Behaviour == EInteriorBehaviour::Assault)
	{
		// Head for the nearest objective that isn't ours and hold it once there.
		const FCapturePoint* Best = nullptr;
		double BestDistance = TNumericLimits<double>::Max();
		for (const FCapturePoint& Point : CapturePoints)
		{
			if (Point.Owner == Person.FactionId) continue;
			const double Distance = FVector2D(Point.Center.X - Person.Position.X, Point.Center.Y - Person.Position.Y).Size();
			if (Distance < BestDistance) { BestDistance = Distance; Best = &Point; }
		}
		if (Best == nullptr)
		{
			// Everything here is ours: stand guard.
			Person.Behaviour = EInteriorBehaviour::Guard;
			Person.HomePost = FVector(Person.Position.X, Person.Position.Y, 0.0);
			return false;
		}
		// Each trooper gets its own spot on the point, a sunflower spiral by id, so the squad spreads out, and shuffles a
		// little once there.
		const double Slot = static_cast<double>(Person.Id.Value % 16);
		const double SpotRadius = Best->Radius * 0.65 * FMath::Sqrt((Slot + 0.5) / 16.0);
		const double SpotAngle = Slot * 2.39996;
		FVector Goal(Best->Center.X + FMath::Cos(SpotAngle) * SpotRadius, Best->Center.Y + FMath::Sin(SpotAngle) * SpotRadius, 0.0);
		if (BestDistance < Best->Radius * 0.7)
		{
			const float Shuffle = static_cast<float>(Best->Radius * 0.15);
			Goal.X += Random.Range(-Shuffle, Shuffle);
			Goal.Y += Random.Range(-Shuffle, Shuffle);
		}
		PathToward(Person, Goal);
		return true;
	}
	if (Person.Behaviour == EInteriorBehaviour::Follow)
	{
		const FInteriorUnit* Lead = nullptr;
		for (const TUniquePtr<FInteriorUnit>& Other : Units)
		{
			if (Other->bAlive && Other->bPlayerControlled && Other->FactionId == Person.FactionId) { Lead = Other.Get(); break; }
		}
		Person.PathWaypoints.Reset();
		Person.PathIndex = 0;
		if (Lead == nullptr) return true; // nobody to follow: hold here
		if (FVector2D(Lead->Position.X - Person.Position.X, Lead->Position.Y - Person.Position.Y).Size() > 6.0)
		{
			// Fall in a few metres behind the leader, spread out by id.
			const double Fan = static_cast<double>(Person.Id.Value % 7) * 20.0 - 60.0;
			const FVector Offset = ForwardFor(Lead->FacingYawDegrees + 180.0 + Fan) * 4.0;
			PathToward(Person, FVector(Lead->Position.X + Offset.X, Lead->Position.Y + Offset.Y, 0.0));
		}
		return true;
	}
	return false;
}

void FInteriorWorld::DecideTroop(FInteriorUnit& Person)
{
	if (DecideGroundOrder(Person)) return;
	// Anyone whose ship is held by the enemy heads for the bridge to take it back. Combat still interrupts on the way.
	if (!Person.FactionId.IsNone() && !OwnerFaction.IsNone() && Person.FactionId != OwnerFaction)
	{
		if (const FInteriorRoom* Bridge = Layout.FindRoom(TEXT("bridge"))) { PathToward(Person, Bridge->Center); return; }
	}

	switch (Person.Behaviour)
	{
	case EInteriorBehaviour::Guard:
	{
		const double Away = FVector2D(Person.Position.X - Person.HomePost.X, Person.Position.Y - Person.HomePost.Y).Size();
		if (Away > GuardRadius)
		{
			PathToward(Person, Person.HomePost); // back to the post
		}
		else
		{
			const double WanderX = Person.HomePost.X + Random.Range(-GuardRadius * 0.6f, GuardRadius * 0.6f);
			const double WanderY = Person.HomePost.Y + Random.Range(-GuardRadius * 0.6f, GuardRadius * 0.6f);
			Person.PathWaypoints.Reset();
			Person.PathIndex = 0;
			Person.PathWaypoints.Add(FVector(WanderX, WanderY, 0.0)); // a short wander near the post
		}
		break;
	}
	case EInteriorBehaviour::Patrol:
		if (GroundRadius > 0.0 && Layout.Rooms.Num() > 0)
		{
			// Open ground: wander to a random spot nearby rather than all to the middle.
			const FInteriorRoom& Area = Layout.Rooms[0];
			const double Reach = FMath::Min(60.0, FMath::Min(Area.Extent.X, Area.Extent.Y) * 0.8);
			const float R = static_cast<float>(Reach);
			FVector Goal(Person.Position.X + Random.Range(-R, R), Person.Position.Y + Random.Range(-R, R), 0.0);
			Goal.X = FMath::Clamp(Goal.X, Area.Center.X - Area.Extent.X * 0.9, Area.Center.X + Area.Extent.X * 0.9);
			Goal.Y = FMath::Clamp(Goal.Y, Area.Center.Y - Area.Extent.Y * 0.9, Area.Center.Y + Area.Extent.Y * 0.9);
			PathToward(Person, Goal);
		}
		else if (Layout.Rooms.Num() > 0)
		{
			PathToward(Person, Layout.Rooms[Random.RangeInt(0, Layout.Rooms.Num())].Center);
		}
		break;
	case EInteriorBehaviour::Idle:
	default:
		Person.PathWaypoints.Reset();
		Person.PathIndex = 0;
		Person.IntentYawDegrees = FMath::UnwindDegrees(Person.FacingYawDegrees + Random.Range(-60.f, 60.f));
		break;
	}
}

void FInteriorWorld::StepTroopAi(FInteriorUnit& Person)
{
	// If there's an enemy to fight, fight it and skip the rest.
	FInteriorUnit* Target = FindLiving(Person.TargetId);
	if (Target == nullptr || Target->FactionId == Person.FactionId) Target = NearestEnemyInSight(Person);
	if (Target) { Person.TargetId = Target->Id; EngageTarget(Person, *Target); return; }
	Person.TargetId = FSimEntityId();

	// Otherwise patrol, guard or idle.
	if (--Person.DecisionCountdown <= 0)
	{
		DecideTroop(Person);
		Person.DecisionCountdown = Person.Behaviour == EInteriorBehaviour::Follow ? DecisionIntervalTicks / 4 : DecisionIntervalTicks;
	}

	Person.IntentForward = 0.f;
	Person.IntentRight = 0.f;
	Person.bRun = false;
	while (Person.PathIndex < Person.PathWaypoints.Num())
	{
		const FVector& T = Person.PathWaypoints[Person.PathIndex];
		const double DeltaX = T.X - Person.Position.X, DeltaY = T.Y - Person.Position.Y;
		if (FVector2D(DeltaX, DeltaY).Size() < ArriveRadius) { ++Person.PathIndex; continue; } // reached this waypoint
		Person.IntentYawDegrees = YawTowardDegrees(DeltaX, DeltaY);
		Person.IntentForward = 1.f;
		if (Person.Behaviour == EInteriorBehaviour::Assault || Person.Behaviour == EInteriorBehaviour::Follow)
		{
			const FVector& End = Person.PathWaypoints.Last(); // on an order: run while still far off
			Person.bRun = FVector2D(End.X - Person.Position.X, End.Y - Person.Position.Y).Size() > 10.0;
		}
		break;
	}
}

// --- Combat ---

bool FInteriorWorld::LineOfSightClear(const FVector& From, const FVector& To) const
{
	const FVector A(From.X, From.Y, 0.0), B(To.X, To.Y, 0.0);
	const double Distance = FVector::Dist(A, B);
	const int32 Steps = FMath::Max(1, FMath::CeilToInt(Distance / LosSampleStep));
	for (int32 i = 1; i < Steps; ++i)
	{
		if (!IsWalkable(FMath::Lerp(A, B, static_cast<double>(i) / Steps))) return false; // a wall is in the way
	}
	return true;
}

FInteriorUnit* FInteriorWorld::FindLiving(FSimEntityId Id) const
{
	if (!Id.IsValid()) return nullptr;
	FInteriorUnit* Person = FindAvatar(Id);
	return (Person && Person->bAlive) ? Person : nullptr;
}

FInteriorUnit* FInteriorWorld::NearestEnemyInSight(const FInteriorUnit& Person) const
{
	FInteriorUnit* Best = nullptr;
	double BestDistanceSquared = SightRangeMeters * SightRangeMeters;
	for (const TUniquePtr<FInteriorUnit>& Entry : Units)
	{
		FInteriorUnit& Enemy = *Entry;
		if (!Enemy.bAlive || Enemy.FactionId == Person.FactionId || &Enemy == &Person || Enemy.FactionId.IsNone()) continue;
		const double DSquared = FVector2D(Enemy.Position.X - Person.Position.X, Enemy.Position.Y - Person.Position.Y).SizeSquared();
		if (DSquared >= BestDistanceSquared) continue;
		if (!LineOfSightClear(Person.Position, Enemy.Position)) continue;
		BestDistanceSquared = DSquared;
		Best = &Enemy;
	}
	return Best;
}

FInteriorUnit* FInteriorWorld::BestEnemyInFront(const FInteriorUnit& Person) const
{
	const double Range = Person.Definition ? Person.Definition->WeaponRangeMeters : 25.0;
	const FVector Forward = ForwardFor(Person.IntentYawDegrees); // where the player is aiming
	FInteriorUnit* Best = nullptr;
	double BestScore = 0.6; // within about 53 degrees of the aim
	for (const TUniquePtr<FInteriorUnit>& Entry : Units)
	{
		FInteriorUnit& Enemy = *Entry;
		if (!Enemy.bAlive || Enemy.FactionId == Person.FactionId || &Enemy == &Person || Enemy.FactionId.IsNone()) continue;
		FVector D(Enemy.Position.X - Person.Position.X, Enemy.Position.Y - Person.Position.Y, 0.0);
		const double Distance = D.Size();
		if (Distance > Range || Distance < 0.01) continue;
		const double Dot = FVector::DotProduct(D / Distance, Forward);
		if (Dot <= BestScore) continue;
		if (!LineOfSightClear(Person.Position, Enemy.Position)) continue;
		BestScore = Dot;
		Best = &Enemy;
	}
	return Best;
}

bool FInteriorWorld::EngageTarget(FInteriorUnit& Person, FInteriorUnit& Target)
{
	const double DeltaX = Target.Position.X - Person.Position.X, DeltaY = Target.Position.Y - Person.Position.Y;
	const double Distance = FVector2D(DeltaX, DeltaY).Size();
	Person.IntentYawDegrees = YawTowardDegrees(DeltaX, DeltaY); // face the enemy
	const double Range = Person.Definition ? Person.Definition->WeaponRangeMeters : 25.0;
	if (Distance <= Range && LineOfSightClear(Person.Position, Target.Position))
	{
		Person.IntentForward = 0.f; Person.IntentRight = 0.f; Person.bRun = false; // hold and fire
		Fire(Person, &Target, FVector::ZeroVector);
	}
	else
	{
		Person.IntentForward = 1.f; Person.IntentRight = 0.f; // advance for a shot
		Person.bRun = (Person.Definition && Person.Definition->Role == ESuiTroopRole::Marine);
	}
	return true;
}

void FInteriorWorld::Fire(FInteriorUnit& Shooter, FInteriorUnit* Target, const FVector& FallbackDirection)
{
	if (Shooter.FireCooldown > 0.f) return;
	const double Range = Shooter.Definition ? Shooter.Definition->WeaponRangeMeters : 25.0;
	const FVector From = Shooter.Position + FVector(0.0, 0.0, EyeHeight);
	FVector To = From + FallbackDirection.GetSafeNormal() * Range;
	bool bHit = false;
	if (Target)
	{
		const double Distance = FVector2D(Target->Position.X - Shooter.Position.X, Target->Position.Y - Shooter.Position.Y).Size();
		if (Distance > Range || !LineOfSightClear(Shooter.Position, Target->Position)) return; // can't take this shot
		To = Target->Position + FVector(0.0, 0.0, EyeHeight);
		const float Acc = Shooter.Definition ? Shooter.Definition->Accuracy : 0.6f;
		const float Chance = Acc * static_cast<float>(1.0 - 0.5 * FMath::Clamp(Distance / Range, 0.0, 1.0));
		bHit = Random.NextFloat() < Chance;
		if (bHit) ApplyTroopDamage(*Target, Shooter.Definition ? Shooter.Definition->WeaponDamage : 10.f);
	}
	else if (FallbackDirection.IsNearlyZero())
	{
		return;
	}
	Shooter.FireCooldown = Shooter.Definition ? Shooter.Definition->FireIntervalSeconds : 0.5f;
	ShotsThisTick.Add({ From, To, bHit, Shooter.FactionId });
}

int32 FInteriorWorld::DamageTroopsNear(const FVector& LocalPoint, double Radius, float Damage, FName ShooterFaction)
{
	int32 Hit = 0;
	for (const TUniquePtr<FInteriorUnit>& Person : Units)
	{
		if (!Person->bAlive || Person->FactionId == ShooterFaction) continue;
		if (FVector::DistSquared(Person->Position, LocalPoint) > Radius * Radius) continue;
		ApplyTroopDamage(*Person, Damage);
		++Hit;
	}
	return Hit;
}

void FInteriorWorld::ApplyTroopDamage(FInteriorUnit& Target, float Damage)
{
	if (!Target.bAlive) return;
	Target.Health -= Damage;
	if (Target.Health <= 0.f)
	{
		Target.Health = 0.f;
		Target.bAlive = false;
		Target.DeathTimer = DeathLingerSeconds;
		Target.TargetId = FSimEntityId();
		Target.IntentForward = 0.f;
		Target.IntentRight = 0.f;
	}
}

// --- The shield generator's console ---

const FInteriorWorld::FCapturePoint* FInteriorWorld::ShieldConsoleInReach() const
{
	const FInteriorUnit* Player = GetPlayerAvatar();
	if (Player == nullptr || !Player->bAlive) return nullptr;
	const FCapturePoint* Point = CapturePointAt(Player->Position);
	return Point != nullptr && Point->bShieldConsole && Point->Owner == Player->FactionId ? Point : nullptr;
}

void FInteriorWorld::StepShieldConsole(float DeltaTime)
{
	const FInteriorUnit* Player = GetPlayerAvatar();
	const bool bHolding = Player != nullptr && Player->bAlive && Player->bPlayerSabotage;
	if (!bHolding) bShieldConsoleWaitsForRelease = false;
	const FCapturePoint* Console = ShieldConsoleInReach();
	if (Console == nullptr || !bHolding || bShieldConsoleWaitsForRelease)
	{
		ShieldConsoleProgress = 0.f;
		return;
	}
	ShieldConsoleProgress = FMath::Min(1.f, ShieldConsoleProgress + DeltaTime / ShieldConsoleSeconds);
	if (ShieldConsoleProgress >= 1.f)
	{
		PendingShieldToggles.Add(Console->StructureId); // the host lowers or raises the dome
		ShieldConsoleProgress = 0.f;
		bShieldConsoleWaitsForRelease = true;
	}
}

TArray<FSimEntityId> FInteriorWorld::DrainShieldToggles()
{
	TArray<FSimEntityId> Out = MoveTemp(PendingShieldToggles);
	PendingShieldToggles.Reset();
	return Out;
}

// --- Sabotage ---

void FInteriorWorld::StepSabotage(float DeltaTime)
{
	const FInteriorUnit* Player = GetPlayerAvatar();
	if (Player == nullptr || !Player->bAlive || !Player->bPlayerSabotage) return;
	const int32 Room = RoomIndexAt(Player->Position);
	if (Room == INDEX_NONE || !SabotageProgress.IsValidIndex(Room)) return;
	if (Layout.Rooms[Room].SystemSlotId.IsNone() || SystemDestroyed[Room]) return; // only live system rooms
	if (IsBridgeRoom(Room)) return; // the bridge is captured, not sabotaged

	SabotageProgress[Room] = FMath::Min(1.f, SabotageProgress[Room] + DeltaTime / SabotageSeconds);
	if (SabotageProgress[Room] >= 1.f)
	{
		SystemDestroyed[Room] = true;
		PendingDestroyedSystems.Add(Layout.Rooms[Room].SystemSlotId); // the host destroys the hardpoint
	}
}

void FInteriorWorld::StepBridgeCapture(float DeltaTime)
{
	// One attacking side holding the bridge with no defender in it takes the ship over CaptureSeconds. The same for the
	// player and the AI.
	int32 Bridge = INDEX_NONE;
	for (int32 i = 0; i < Layout.Rooms.Num(); ++i) { if (IsBridgeRoom(i)) { Bridge = i; break; } }
	if (Bridge == INDEX_NONE) { BridgeCaptureProgress = 0.f; BridgeCaptureFaction = NAME_None; return; }

	FName Attacker; // the one non-owner side on the bridge
	bool bOwnerPresent = false;
	bool bContested = false; // more than one attacking side
	for (const TUniquePtr<FInteriorUnit>& Person : Units)
	{
		if (!Person->bAlive || Person->FactionId.IsNone() || !IsBridgeRoom(RoomIndexAt(Person->Position))) continue; // any piece of the bridge
		if (Person->FactionId == OwnerFaction) { bOwnerPresent = true; continue; }
		if (Attacker.IsNone()) Attacker = Person->FactionId;
		else if (Person->FactionId != Attacker) bContested = true;
	}

	if (Attacker.IsNone() || bOwnerPresent || bContested) // empty, defended or fought over: no progress
	{
		BridgeCaptureProgress = 0.f;
		BridgeCaptureFaction = NAME_None;
		return;
	}
	if (Attacker != BridgeCaptureFaction) { BridgeCaptureFaction = Attacker; BridgeCaptureProgress = 0.f; } // a new holder starts over
	BridgeCaptureProgress = FMath::Min(1.f, BridgeCaptureProgress + DeltaTime / CaptureSeconds);
	if (BridgeCaptureProgress >= 1.f)
	{
		PendingCaptureFaction = Attacker; // the host hands the ship over
		BridgeCaptureProgress = 0.f;
		BridgeCaptureFaction = NAME_None;
	}
}

bool FInteriorWorld::GetSabotageStatus(FName& OutSlotId, float& OutProgress, bool& bOutDestroyed) const
{
	bOutDestroyed = false;
	const FInteriorUnit* Player = GetPlayerAvatar();
	if (Player == nullptr) return false;
	const int32 Room = RoomIndexAt(Player->Position);
	if (Room == INDEX_NONE || Layout.Rooms[Room].SystemSlotId.IsNone() || IsBridgeRoom(Room)) return false;
	OutSlotId = Layout.Rooms[Room].SystemSlotId;
	OutProgress = SabotageProgress.IsValidIndex(Room) ? SabotageProgress[Room] : 0.f;
	bOutDestroyed = SystemDestroyed.IsValidIndex(Room) && SystemDestroyed[Room];
	// True for a destroyed room too, so the HUD can show "destroyed" instead of the prompt vanishing.
	return true;
}

TArray<FName> FInteriorWorld::DrainDestroyedSystems()
{
	TArray<FName> Out = MoveTemp(PendingDestroyedSystems);
	PendingDestroyedSystems.Reset();
	return Out;
}

bool FInteriorWorld::GetBridgeCaptureStatus(float& OutProgress, bool& bOutContested, bool& bOutOwn) const
{
	OutProgress = 0.f;
	bOutContested = false;
	bOutOwn = false;
	const FInteriorUnit* Player = GetPlayerAvatar();
	if (Player == nullptr || !Player->bAlive) return false;
	const int32 Room = RoomIndexAt(Player->Position);
	if (!IsBridgeRoom(Room)) return false;
	bOutOwn = (Player->FactionId == OwnerFaction);
	for (const TUniquePtr<FInteriorUnit>& Person : Units)
	{
		if (!Person->bAlive || Person.Get() == Player || RoomIndexAt(Person->Position) != Room) continue;
		if (Person->FactionId != Player->FactionId) bOutContested = true; // someone from the other side is on the bridge too
	}
	OutProgress = (BridgeCaptureFaction == Player->FactionId) ? BridgeCaptureProgress : 0.f;
	return true;
}

FName FInteriorWorld::TakePendingCapture()
{
	const FName Out = PendingCaptureFaction;
	PendingCaptureFaction = NAME_None;
	return Out;
}

bool FInteriorWorld::IsBridgeRoom(int32 RoomIndex) const
{
	return Layout.Rooms.IsValidIndex(RoomIndex) && Layout.Rooms[RoomIndex].SystemSlotId == FName(TEXT("bridge"));
}

void FInteriorWorld::DebugCaptureBridge()
{
	const FInteriorUnit* Player = GetPlayerAvatar();
	if (Player == nullptr || !Player->bAlive) return;
	if (!IsBridgeRoom(RoomIndexAt(Player->Position))) return;
	PendingCaptureFaction = Player->FactionId;
}

bool FInteriorWorld::TakeRespawnTick(float DeltaTime, float Interval)
{
	RespawnTimer += DeltaTime;
	if (RespawnTimer >= Interval) { RespawnTimer -= Interval; return true; }
	return false;
}

int32 FInteriorWorld::CountAlive(FName Faction) const
{
	int32 N = 0;
	for (const TUniquePtr<FInteriorUnit>& Person : Units) { if (Person->bAlive && Person->FactionId == Faction) ++N; }
	return N;
}

void FInteriorWorld::ReleasePlayerControl()
{
	for (const TUniquePtr<FInteriorUnit>& Person : Units) { if (Person->bPlayerControlled) Person->bPlayerControlled = false; }
}

int32 FInteriorWorld::FactionsPresent() const
{
	TSet<FName> Factions;
	for (const TUniquePtr<FInteriorUnit>& Person : Units) { if (Person->bAlive) Factions.Add(Person->FactionId); }
	return Factions.Num();
}

void FInteriorWorld::DebugCompleteSabotage()
{
	const FInteriorUnit* Player = GetPlayerAvatar();
	if (Player == nullptr) return;
	const int32 Room = RoomIndexAt(Player->Position);
	if (Room == INDEX_NONE || !SabotageProgress.IsValidIndex(Room)) return;
	if (Layout.Rooms[Room].SystemSlotId.IsNone() || SystemDestroyed[Room]) return;
	SabotageProgress[Room] = 1.f;
	SystemDestroyed[Room] = true;
	PendingDestroyedSystems.Add(Layout.Rooms[Room].SystemSlotId);
}

void FInteriorWorld::MoveUnit(FInteriorUnit& Person, float DeltaTime) const
{
	Person.FacingYawDegrees = Person.IntentYawDegrees;
	FVector Direction = Person.IntentForward * ForwardFor(Person.FacingYawDegrees) + Person.IntentRight * RightFor(Person.FacingYawDegrees);
	if (Direction.SizeSquared() > 1.0) Direction.Normalize();
	if (!Direction.IsNearlyZero())
	{
		const float Speed = Person.bRun ? Person.RunSpeed : Person.WalkSpeed;
		const double StepLength = static_cast<double>(Speed) * DeltaTime;
		const FVector Planned = ClampMove(Person.Position, Person.Position + Direction * StepLength);
		FVector Next = StepRoundPeople(Person, Planned);
		// Blocked head-on: step aside right, else left, so two people can pass.
		if (FVector2D(Next.X - Person.Position.X, Next.Y - Person.Position.Y).Size() < StepLength * 0.3)
		{
			for (const double Turn : { 60.0, -60.0 })
			{
				const FVector Aside = StepRoundPeople(Person, ClampMove(Person.Position, Person.Position + ForwardFor(Person.FacingYawDegrees + Turn) * StepLength));
				if (FVector2D(Aside.X - Person.Position.X, Aside.Y - Person.Position.Y).Size() >= StepLength * 0.3) { Next = Aside; break; }
			}
		}
		Person.Position = Next;
	}
}

FVector FInteriorWorld::StepRoundPeople(const FInteriorUnit& Person, const FVector& To) const
{
	// People are solid: a step ending inside someone is slid out to their edge, and a step that still ends deeper in
	// anyone than before isn't taken.
	const double MinGap = CapsuleRadius * 2.0;
	FVector Out = To;
	for (const TUniquePtr<FInteriorUnit>& Entry : Units)
	{
		const FInteriorUnit& Other = *Entry;
		if (&Other == &Person || !Other.bAlive) continue;
		FVector2D D(Out.X - Other.Position.X, Out.Y - Other.Position.Y);
		const double Distance = D.Size();
		if (Distance >= MinGap || Distance < 1e-9) continue;
		D /= Distance;
		Out = ClampMove(Person.Position, FVector(Other.Position.X + D.X * MinGap, Other.Position.Y + D.Y * MinGap, Out.Z));
	}
	for (const TUniquePtr<FInteriorUnit>& Entry : Units)
	{
		const FInteriorUnit& Other = *Entry;
		if (&Other == &Person || !Other.bAlive) continue;
		const double Was = FVector2D(Person.Position.X - Other.Position.X, Person.Position.Y - Other.Position.Y).Size();
		const double Now = FVector2D(Out.X - Other.Position.X, Out.Y - Other.Position.Y).Size();
		if (Now < MinGap - 1e-6 && Now < Was - 1e-6) return Person.Position; // it would walk into them
	}
	return Out;
}

void FInteriorWorld::SeparateUnits()
{
	// People closer than two capsule radii are eased apart, each move kept on the floor. Fixed pair order, so it's
	// deterministic. The fallen stay where they are.
	const double MinGap = CapsuleRadius * 2.0;
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		for (int32 i = 0; i < Units.Num(); ++i)
		{
			FInteriorUnit& A = *Units[i];
			if (!A.bAlive) continue;
			for (int32 j = i + 1; j < Units.Num(); ++j)
			{
				FInteriorUnit& B = *Units[j];
				if (!B.bAlive) continue;
				FVector2D D(B.Position.X - A.Position.X, B.Position.Y - A.Position.Y);
				const double Distance = D.Size();
				if (Distance >= MinGap) continue;
				// Exactly on top of each other: part in a direction picked from their order.
				D = Distance > 1e-6 ? D / Distance : FVector2D(FMath::Cos(i * 2.399 + j), FMath::Sin(i * 2.399 + j));
				// Half each, except the player's trooper is never pushed. The other one moves the whole way.
				const double Overlap = MinGap - Distance;
				const double PushA = A.bPlayerControlled ? 0.0 : (B.bPlayerControlled ? Overlap : Overlap * 0.5);
				const double PushB = B.bPlayerControlled ? 0.0 : (A.bPlayerControlled ? Overlap : Overlap * 0.5);
				if (PushA > 0.0) A.Position = ClampMove(A.Position, FVector(A.Position.X - D.X * PushA, A.Position.Y - D.Y * PushA, A.Position.Z));
				if (PushB > 0.0) B.Position = ClampMove(B.Position, FVector(B.Position.X + D.X * PushB, B.Position.Y + D.Y * PushB, B.Position.Z));
			}
		}
	}
}

void FInteriorWorld::Step(float DeltaTime)
{
	ShotsThisTick.Reset();
	MoveOutOfObstacles();
	for (const TUniquePtr<FInteriorUnit>& Entry : Units)
	{
		FInteriorUnit& Person = *Entry;
		Person.PreviousPosition = Person.Position;
		Person.PreviousFacingYawDegrees = Person.FacingYawDegrees;
		if (!Person.bAlive) { Person.DeathTimer -= DeltaTime; continue; } // down: lies there until removed
		Person.FireCooldown = FMath::Max(0.f, Person.FireCooldown - DeltaTime);

		if (Person.bPlayerControlled)
		{
			if (Person.bPlayerFire) Fire(Person, BestEnemyInFront(Person), ForwardFor(Person.IntentYawDegrees)); // aim assist at the crosshair
		}
		else
		{
			StepTroopAi(Person);
		}
		MoveUnit(Person, DeltaTime);
	}
	SeparateUnits();
	StepSabotage(DeltaTime);
	StepShieldConsole(DeltaTime);
	StepBridgeCapture(DeltaTime);
	if (GroundRadius > 0.0) StepGroundCapture(DeltaTime);
	Units.RemoveAll([](const TUniquePtr<FInteriorUnit>& Person) { return !Person->bAlive && Person->DeathTimer <= 0.f; });
}

void FInteriorWorld::MoveOutOfObstacles()
{
	for (const TUniquePtr<FInteriorUnit>& Entry : Units)
	{
		FInteriorUnit& Person = *Entry;
		if (!Person.bAlive || !InObstacle(Person.Position, CapsuleRadius)) continue;
		// Search rings outward, eight directions each, for the nearest spot where the person can stand.
		for (double Radius = 1.0; Radius <= 60.0; Radius += 1.0)
		{
			bool bMoved = false;
			for (int32 Direction = 0; Direction < 8 && !bMoved; ++Direction)
			{
				const double Angle = Direction * PI / 4.0;
				const FVector Spot(Person.Position.X + FMath::Cos(Angle) * Radius, Person.Position.Y + FMath::Sin(Angle) * Radius, 0.0);
				if (!IsWalkable(Spot)) continue;
				Person.Position = Person.PreviousPosition = FVector(Spot.X, Spot.Y, FloorAt(Spot.X, Spot.Y));
				Person.PathWaypoints.Reset();
				Person.PathIndex = 0;
				bMoved = true;
			}
			if (bMoved) break;
		}
	}
}

uint32 FInteriorWorld::StateHash() const
{
	uint32 H = 2166136261u;
	HashBytes(H, ShipId.Value);
	for (const TUniquePtr<FInteriorUnit>& Person : Units)
	{
		HashBytes(H, Person->Id.Value);
		HashBytes(H, Person->Position);
		HashBytes(H, Person->FacingYawDegrees);
		HashBytes(H, Person->Health);
		HashBytes(H, Person->bAlive);
		HashBytes(H, Person->TargetId.Value);
	}
	for (float Point : SabotageProgress) HashBytes(H, Point);
	HashBytes(H, ShieldConsoleProgress);
	HashBytes(H, BridgeCaptureProgress);
	for (const FCapturePoint& Point : CapturePoints)
	{
		HashBytes(H, Point.StructureId.Value);
		HashBytes(H, Point.Progress);
	}
	return H;
}

// --- Objectives ---

void FInteriorWorld::SetCapturePoints(TArray<FCapturePoint> InPoints)
{
	for (FCapturePoint& Point : InPoints)
	{
		for (const FCapturePoint& Old : CapturePoints)
		{
			if (Old.StructureId != Point.StructureId) continue;
			if (Old.Owner == Point.Owner) { Point.Holder = Old.Holder; Point.Progress = Old.Progress; Point.bContested = Old.bContested; }
			break;
		}
	}
	CapturePoints = MoveTemp(InPoints);
}

const FInteriorWorld::FCapturePoint* FInteriorWorld::CapturePointAt(const FVector& Local) const
{
	for (const FCapturePoint& Point : CapturePoints)
	{
		if (FVector2D(Local.X - Point.Center.X, Local.Y - Point.Center.Y).SizeSquared() <= Point.Radius * Point.Radius) return &Point;
	}
	return nullptr;
}

TArray<TPair<FSimEntityId, FName>> FInteriorWorld::DrainCapturedStructures()
{
	TArray<TPair<FSimEntityId, FName>> Out = MoveTemp(PendingCapturedStructures);
	PendingCapturedStructures.Reset();
	return Out;
}

void FInteriorWorld::OrderFaction(FName Faction, EInteriorBehaviour Order)
{
	for (const TUniquePtr<FInteriorUnit>& Person : Units)
	{
		if (!Person->bAlive || Person->FactionId != Faction) continue;
		Person->Behaviour = Order;
		if (Order == EInteriorBehaviour::Guard) Person->HomePost = FVector(Person->Position.X, Person->Position.Y, 0.0);
		Person->DecisionCountdown = 0; // act on it now
	}
}

void FInteriorWorld::StepGroundCapture(float DeltaTime)
{
	for (FCapturePoint& Point : CapturePoints)
	{
		FName Taker;
		bool bOwnerThere = false, bTwoTakers = false;
		for (const TUniquePtr<FInteriorUnit>& Person : Units)
		{
			if (!Person->bAlive || Person->FactionId.IsNone()) continue;
			if (FVector2D(Person->Position.X - Point.Center.X, Person->Position.Y - Point.Center.Y).SizeSquared() > Point.Radius * Point.Radius) continue;
			if (Person->FactionId == Point.Owner) { bOwnerThere = true; continue; }
			if (Taker.IsNone()) Taker = Person->FactionId;
			else if (Person->FactionId != Taker) bTwoTakers = true;
		}
		Point.bContested = !Taker.IsNone() && (bOwnerThere || bTwoTakers);
		if (Taker.IsNone()) { Point.Holder = NAME_None; Point.Progress = 0.f; continue; } // nobody taking it: start over
		if (Point.bContested) continue; // fought over: progress waits
		if (Taker != Point.Holder) { Point.Holder = Taker; Point.Progress = 0.f; } // a new side starts over
		Point.Progress = FMath::Min(1.f, Point.Progress + DeltaTime / GroundCaptureSeconds);
		if (Point.Progress >= 1.f)
		{
			PendingCapturedStructures.Add(TPair<FSimEntityId, FName>(Point.StructureId, Taker));
			Point.Owner = Taker; // the host hands the structure over
			Point.Holder = NAME_None;
			Point.Progress = 0.f;
		}
	}
}
