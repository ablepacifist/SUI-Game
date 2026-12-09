#include "CraftCollision.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

namespace
{
	// The thinnest half-size across a hull's boxes: how far it can move per swept substep before a faster mover could
	// skip past it.
	inline double SmallestHalfExtent(const FShipDefinition& Definition)
	{
		if (Definition.CollisionBoxes.Num() == 0)
		{
			const FVector Half = Definition.HitVolumeSize() * 0.5;
			return FMath::Min3(Half.X, Half.Y, Half.Z);
		}
		if (Definition.HasCollisionGroups() && Definition.CollisionMinHalfExtent > 0.f) return Definition.CollisionMinHalfExtent;
		double Min = TNumericLimits<double>::Max();
		for (const FCollisionBox& Box : Definition.CollisionBoxes)
		{
			Min = FMath::Min(Min, static_cast<double>(FMath::Min3(Box.HalfExtent.X, Box.HalfExtent.Y, Box.HalfExtent.Z)));
		}
		return Min;
	}

	// Squared distance from a point to an axis-aligned box, 0 inside.
	inline double DistanceSquaredPointAABB(const FVector& P, const FVector& Min, const FVector& Max)
	{
		const FVector C(FMath::Clamp(P.X, Min.X, Max.X), FMath::Clamp(P.Y, Min.Y, Max.Y), FMath::Clamp(P.Z, Min.Z, Max.Z));
		return FVector::DistSquared(P, C);
	}

	// Does an oriented box - centre C, axes Ax in B's frame, half-extents H - overlap B's axis-aligned box [Min, Max]?
	// Full 15-axis separating axis test without square roots, after Ericson, Real-Time Collision Detection 4.4.1, with the
	// axis-aligned box as box "a". Unlike a bounding sphere it rejects two long thin boxes that cross without touching.
	inline bool BoxMayTouchAABB(const FVector& C, const FVector Ax[3], const FVector& H, const FVector& Min, const FVector& Max)
	{
		constexpr double Eps = 1e-9;
		const double Ea[3] = { (Max.X - Min.X) * 0.5, (Max.Y - Min.Y) * 0.5, (Max.Z - Min.Z) * 0.5 };
		const double Eb[3] = { H.X, H.Y, H.Z };
		const double T[3] = { C.X - (Min.X + Max.X) * 0.5, C.Y - (Min.Y + Max.Y) * 0.5, C.Z - (Min.Z + Max.Z) * 0.5 };
		double R[3][3], AbsR[3][3];
		for (int32 i = 0; i < 3; ++i)
		{
			for (int32 j = 0; j < 3; ++j)
			{
				R[i][j] = Ax[j][i]; // axis i of the aligned box dotted with axis j of the other
				AbsR[i][j] = FMath::Abs(R[i][j]) + Eps;
			}
		}
		for (int32 i = 0; i < 3; ++i) // the aligned box's faces
		{
			if (FMath::Abs(T[i]) > Ea[i] + Eb[0] * AbsR[i][0] + Eb[1] * AbsR[i][1] + Eb[2] * AbsR[i][2]) return false;
		}
		for (int32 j = 0; j < 3; ++j) // the other box's faces
		{
			const double Ra = Ea[0] * AbsR[0][j] + Ea[1] * AbsR[1][j] + Ea[2] * AbsR[2][j];
			if (FMath::Abs(T[0] * R[0][j] + T[1] * R[1][j] + T[2] * R[2][j]) > Ra + Eb[j]) return false;
		}
		// The nine edge-edge axes.
		if (FMath::Abs(T[2] * R[1][0] - T[1] * R[2][0]) > Ea[1] * AbsR[2][0] + Ea[2] * AbsR[1][0] + Eb[1] * AbsR[0][2] + Eb[2] * AbsR[0][1]) return false;
		if (FMath::Abs(T[2] * R[1][1] - T[1] * R[2][1]) > Ea[1] * AbsR[2][1] + Ea[2] * AbsR[1][1] + Eb[0] * AbsR[0][2] + Eb[2] * AbsR[0][0]) return false;
		if (FMath::Abs(T[2] * R[1][2] - T[1] * R[2][2]) > Ea[1] * AbsR[2][2] + Ea[2] * AbsR[1][2] + Eb[0] * AbsR[0][1] + Eb[1] * AbsR[0][0]) return false;
		if (FMath::Abs(T[0] * R[2][0] - T[2] * R[0][0]) > Ea[0] * AbsR[2][0] + Ea[2] * AbsR[0][0] + Eb[1] * AbsR[1][2] + Eb[2] * AbsR[1][1]) return false;
		if (FMath::Abs(T[0] * R[2][1] - T[2] * R[0][1]) > Ea[0] * AbsR[2][1] + Ea[2] * AbsR[0][1] + Eb[0] * AbsR[1][2] + Eb[2] * AbsR[1][0]) return false;
		if (FMath::Abs(T[0] * R[2][2] - T[2] * R[0][2]) > Ea[0] * AbsR[2][2] + Ea[2] * AbsR[0][2] + Eb[0] * AbsR[1][1] + Eb[1] * AbsR[1][0]) return false;
		if (FMath::Abs(T[1] * R[0][0] - T[0] * R[1][0]) > Ea[0] * AbsR[1][0] + Ea[1] * AbsR[0][0] + Eb[1] * AbsR[2][2] + Eb[2] * AbsR[2][1]) return false;
		if (FMath::Abs(T[1] * R[0][1] - T[0] * R[1][1]) > Ea[0] * AbsR[1][1] + Ea[1] * AbsR[0][1] + Eb[0] * AbsR[2][2] + Eb[2] * AbsR[2][0]) return false;
		if (FMath::Abs(T[1] * R[0][2] - T[0] * R[1][2]) > Ea[0] * AbsR[1][2] + Ea[1] * AbsR[0][2] + Eb[0] * AbsR[2][1] + Eb[1] * AbsR[2][0]) return false;
		return true;
	}

	// Separating axis test of two oriented boxes. On overlap gives the axis of least overlap, pointing from B to A, and
	// the depth.
	bool SatBoxBox(const FVector& Ca, const FVector Axa[3], const FVector& Ea,
	               const FVector& Cb, const FVector Axb[3], const FVector& Eb,
	               FVector& OutDirectionAToward, double& OutDepth)
	{
		const double Eav[3] = { Ea.X, Ea.Y, Ea.Z };
		const double Ebv[3] = { Eb.X, Eb.Y, Eb.Z };
		const FVector T = Ca - Cb;
		double BestOverlap = TNumericLimits<double>::Max();
		FVector BestAxis = FVector::ZeroVector;
		auto TestAxis = [&](FVector L) -> bool
		{
			const double Length2 = L.SizeSquared();
			if (Length2 < 1e-10) return true; // parallel edges tell us nothing
			L /= FMath::Sqrt(Length2);
			double Ra = 0.0, Rb = 0.0;
			for (int32 i = 0; i < 3; ++i)
			{
				Ra += Eav[i] * FMath::Abs(FVector::DotProduct(Axa[i], L));
				Rb += Ebv[i] * FMath::Abs(FVector::DotProduct(Axb[i], L));
			}
			const double D = FVector::DotProduct(T, L);
			const double Overlap = Ra + Rb - FMath::Abs(D);
			if (Overlap <= 0.0) return false; // separating axis
			if (Overlap < BestOverlap) { BestOverlap = Overlap; BestAxis = D < 0.0 ? -L : L; }
			return true;
		};
		for (int32 i = 0; i < 3; ++i) if (!TestAxis(Axa[i]) || !TestAxis(Axb[i])) return false;
		for (int32 i = 0; i < 3; ++i) for (int32 j = 0; j < 3; ++j) if (!TestAxis(FVector::CrossProduct(Axa[i], Axb[j]))) return false;
		OutDirectionAToward = BestAxis;
		OutDepth = BestOverlap;
		return true;
	}

	// A hull's boxes as groups: its real groups if they were built, otherwise one group with every box, or the single
	// HitVolumeSize box.
	struct FPartView
	{
		const FShipDefinition& Definition;
		TArray<FCollisionGroup, TInlineAllocator<1>> Own;
		TArrayView<const FCollisionGroup> Groups;
		bool bGrouped = false;
		bool bProxyFree = false;

		explicit FPartView(const FShipDefinition& InDefinition) : Definition(InDefinition)
		{
			bProxyFree = Definition.CollisionBoxes.Num() == 0;
			bGrouped = !bProxyFree && Definition.HasCollisionGroups();
			if (bGrouped) { Groups = MakeArrayView(Definition.CollisionGroups); return; }
			FCollisionGroup G;
			Definition.PartBounds(G.Min, G.Max);
			G.First = 0;
			G.Count = bProxyFree ? 1 : Definition.CollisionBoxes.Num();
			Own.Add(G);
			Groups = MakeArrayView(Own);
		}
		void Box(int32 k, FVector& OutC, FVector& OutH) const
		{
			if (bProxyFree) { OutC = FVector::ZeroVector; OutH = Definition.HitVolumeSize() * 0.5; return; }
			const FCollisionBox& B = Definition.CollisionBoxes[bGrouped ? Definition.CollisionGroupOrder[k] : k];
			OutC = B.Center;
			OutH = B.HalfExtent;
		}
	};

	// Deepest overlapping box pair of two hulls at the given poses, not necessarily where the units are now, so the swept
	// test can probe mid-tick. OutDirectionAOut points A out of B. Works in B's frame: each of A's groups walks B's group
	// tree to find the groups it reaches, and only their boxes are tested. Once this many overlapping pairs are found the
	// hulls are deeply interlocked and the search stops. The caller then pushes the whole hulls apart.
	constexpr int32 DeepInterlockPairs = 256;

	bool PenetrationAt(const FShipDefinition& DefinitionA, const FVector& PositionA, const FQuat& RotationA,
	                   const FShipDefinition& DefinitionB, const FVector& PositionB, const FQuat& RotationB,
	                   FVector& OutDirectionAOut, double& OutDepth, bool* bOutDeep = nullptr)
	{
		if (bOutDeep) *bOutDeep = false;
		int32 Overlaps = 0;
		++FCraftCollision::Stats.PenetrationCalls;
		const FQuat RelativeRotation = (RotationB.Inverse() * RotationA).GetNormalized(); // A's frame to B's frame
		const FVector RelativePosition = RotationB.UnrotateVector(PositionA - PositionB);
		const FVector AxesA[3] = { RelativeRotation.GetAxisX(), RelativeRotation.GetAxisY(), RelativeRotation.GetAxisZ() }; // A's axes in B's frame
		static const FVector AxesB[3] = { FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector };
		const FPartView PartsA(DefinitionA), PartsB(DefinitionB);
		FVector BoundsMinB, BoundsMaxB;
		DefinitionB.PartBounds(BoundsMinB, BoundsMaxB);

		double BestDepth = 0.0;
		FVector BestDirection = FVector::ZeroVector;
		bool bFound = false;
		TArray<int32, TInlineAllocator<64>> Near;
		for (const FCollisionGroup& GroupA : PartsA.Groups)
		{
			const FVector GroupCenter = RelativePosition + RelativeRotation.RotateVector((GroupA.Min + GroupA.Max) * 0.5);
			const FVector GroupHalf = (GroupA.Max - GroupA.Min) * 0.5;
			if (!BoxMayTouchAABB(GroupCenter, AxesA, GroupHalf, BoundsMinB, BoundsMaxB)) continue; // this part of A is nowhere near B
			Near.Reset();
			if (PartsB.bGrouped && DefinitionB.CollisionNodes.Num() > 0)
			{
				// Walk B's group tree, only into branches this part of A reaches. Left first keeps the usual order.
				TArray<int32, TInlineAllocator<32>> Stack;
				Stack.Add(0);
				while (Stack.Num() > 0)
				{
					const FCollisionNode& Node = DefinitionB.CollisionNodes[Stack.Pop(EAllowShrinking::No)];
					if (!BoxMayTouchAABB(GroupCenter, AxesA, GroupHalf, Node.Min, Node.Max)) continue;
					if (Node.Left < 0) { Near.Add(Node.FirstGroup); continue; }
					Stack.Add(Node.Right);
					Stack.Add(Node.Left);
				}
			}
			else
			{
				for (int32 j = 0; j < PartsB.Groups.Num(); ++j)
				{
					if (BoxMayTouchAABB(GroupCenter, AxesA, GroupHalf, PartsB.Groups[j].Min, PartsB.Groups[j].Max)) Near.Add(j);
				}
			}
			if (Near.Num() == 0) continue;
			for (int32 IndexA = GroupA.First; IndexA < GroupA.First + GroupA.Count; ++IndexA)
			{
				FVector CenterA, HalfA;
				PartsA.Box(IndexA, CenterA, HalfA);
				const FVector CenterInB = RelativePosition + RelativeRotation.RotateVector(CenterA);
				const double RadiusA = HalfA.Size();
				for (const int32 j : Near)
				{
					const FCollisionGroup& GroupB = PartsB.Groups[j];
					if (!BoxMayTouchAABB(CenterInB, AxesA, HalfA, GroupB.Min, GroupB.Max)) continue;
					for (int32 IndexB = GroupB.First; IndexB < GroupB.First + GroupB.Count; ++IndexB)
					{
						FVector CenterB, HalfB;
						PartsB.Box(IndexB, CenterB, HalfB);
						const double RadiusB = HalfB.Size();
						if (FVector::DistSquared(CenterInB, CenterB) > FMath::Square(RadiusA + RadiusB)) continue;
						if (!BoxMayTouchAABB(CenterInB, AxesA, HalfA, CenterB - HalfB, CenterB + HalfB)) continue;
						FVector Direction;
						double Depth;
						++FCraftCollision::Stats.BoxTests;
						if (!SatBoxBox(CenterInB, AxesA, HalfA, CenterB, AxesB, HalfB, Direction, Depth)) continue;
						if (Depth > BestDepth)
						{
							BestDepth = Depth;
							BestDirection = Direction;
							bFound = true;
						}
						if (++Overlaps >= DeepInterlockPairs)
						{
							if (bOutDeep) *bOutDeep = true;
							OutDirectionAOut = RotationB.RotateVector(BestDirection);
							OutDepth = BestDepth;
							return bFound;
						}
					}
				}
			}
		}
		if (!bFound) return false;
		OutDirectionAOut = RotationB.RotateVector(BestDirection); // back to world space
		OutDepth = BestDepth;
		return true;
	}

	// Every solid body in the battle, plus the battle space's planet when it isn't one of them. Fixed order.
	template <typename FnType>
	void ForEachSolidBody(const FSimWorld& World, FnType&& Visit)
	{
		const FBattleSpace& Space = World.BattleSpace;
		bool bPlanetListed = !Space.bHasPlanet;
		for (const FCelestialBody& Body : World.SpaceFrame.GetBodies())
		{
			if (!bPlanetListed && FVector::DistSquared(Body.Position, Space.PlanetCenter) < 1.0 && FMath::Abs(Body.Radius - Space.PlanetRadius) < 1.0)
			{
				bPlanetListed = true;
			}
			Visit(Body.Position, static_cast<double>(Body.Radius));
		}
		if (!bPlanetListed) Visit(Space.PlanetCenter, Space.PlanetRadius);
	}
}

void FCraftCollision::Reset()
{
	LastRamTick.Reset();
	ContactsResolvedTotal = 0;
	ContactsResolvedThisTick = 0;
}

// --- Avoidance ---

void FCraftCollision::ApplyAvoidance(FSimUnit& Unit)
{
	const FShipDefinition* Definition = Unit.Definition;
	if (Definition == nullptr || !Unit.IsAlive() || Unit.ArrivalPhase == EArrivalPhase::InHyperspace) return;

	const FCombatRulesDefinition& Rules = World.Rules();
	const bool bSmall = SuiSim::IsSmallCraft(Definition->ShipClass);
	const FVector Position = Unit.Position;
	const FVector Forward = Unit.Forward();
	const double Speed = FMath::Abs(Unit.Motor.GetCurrentSpeed());
	// Look ahead past the bow. Slow-turning capital ships look much further.
	const double Seconds = Rules.AvoidanceLookAheadSeconds * (bSmall ? 1.0 : Rules.CapitalLookAheadMultiplier);
	const double LookAhead = Definition->LengthMeters * 0.5 + FMath::Max(static_cast<double>(Definition->LengthMeters), Speed * Seconds);
	const double Clearance = FMath::Max(Definition->WidthMeters, Definition->HeightMeters) * 0.5 + Rules.AvoidanceClearanceMeters;

	// Capital ships only dodge ships, so they don't look at small craft.
	QueryNeighbours(Position + Forward * (LookAhead * 0.5), LookAhead * 0.5 + Clearance, !bSmall);
	const FVector PathEnd = Position + Forward * LookAhead;

	FVector Steer = FVector::ZeroVector;
	double Brake = 0.0;
	bool bWarning = false;

	for (FSimUnit* Other : Neighbours)
	{
		if (Other == &Unit || Other == nullptr || !Other->IsTargetable() || Other->Definition == nullptr) continue;
		if (IgnoresForLanding(Unit, *Other)) continue;
		// A boarding craft lined up on the bay door stops dodging its target so it can fly in. The hull stays solid.
		if (World.IsBoardingCraftOnFinalApproach(Unit.Id, Other->Id)) continue;
		// The same for a craft coming home to its carrier.
		if (FSimWorld::IsOnHangarFinal(Unit, *Other)) continue;
		// A ship doesn't swerve away from the enemy it's attacking.
		if (Other == Unit.GetOrderedTarget()) continue;

		const bool bOtherSmall = SuiSim::IsSmallCraft(Other->Definition->ShipClass);
		if (!bSmall && bOtherSmall) continue; // capital ships don't dodge fighters

		// Warships don't swerve away from any enemy hull either. They hold their position and shoot, and contacts deal
		// with actual collisions. They still avoid friendly hulls and planets. Small craft keep dodging.
		if (!bSmall && Other->FactionId != Unit.FactionId) continue;

		// Too far from our path to matter and too far apart to need separating.
		const FVector OtherPosition = Other->Position;
		const double Reach = Other->BoundingRadius() + Clearance;
		const bool bNearPath = SphereMath::SqrDistancePointSegment(OtherPosition, Position, PathEnd) <= Reach * Reach;
		if (!bNearPath && !(bSmall && bOtherSmall)) continue;

		const double Weight = bSmall ? 1.0 : Rules.CapitalAvoidanceWeight;

		// Probe three points along the path. The nearest hit counts most.
		for (int32 K = 1; K <= 3 && bNearPath; ++K)
		{
			const FVector Probe = Position + Forward * (LookAhead * K / 3.0);
			FVector Away;
			double Closeness;
			if (!ProbeBox(*Other, Probe, Clearance, Away, Closeness)) continue;
			const double Urgency = Closeness * (1.0 - (K - 1) / 3.0);
			Steer += Away * Urgency * Weight;
			if (K == 1) Brake = FMath::Max(Brake, Urgency);
			bWarning = true;
			break;
		}

		// Small craft also keep a little room around each other.
		if (bSmall && bOtherSmall)
		{
			const FVector Apart = Position - OtherPosition;
			const double Distance = Apart.Size();
			const double Sep = (Definition->LengthMeters + Other->Definition->LengthMeters) * Rules.SmallCraftSeparationFactor;
			if (Distance > 0.01 && Distance < Sep)
			{
				Steer += Apart / Distance * (1.0 - Distance / Sep) * 0.6;
			}
		}
	}

	// Planets, moons and asteroids: spheres nothing may enter.
	const FBattleSpace& Space = World.BattleSpace;
	ForEachSolidBody(World, [&](const FVector& BodyCenter, double BodyRadius)
	{
		for (int32 K = 1; K <= 3; ++K)
		{
			const FVector Probe = Position + Forward * (LookAhead * K / 3.0);
			const FVector FromCenter = Probe - BodyCenter;
			const double AboveSurface = FromCenter.Size() - BodyRadius;
			if (AboveSurface >= Clearance * 3.0) continue;
			const double Closeness = 1.0 - FMath::Clamp(AboveSurface / (Clearance * 3.0), 0.0, 1.0);
			Steer += FromCenter.GetSafeNormal() * Closeness * (1.0 - (K - 1) / 3.0);
			bWarning = true;
			break;
		}
	});

	// Near the edge of the battle space, drift back in - not an obstacle, so no warning.
	Steer += Space.InwardPull(Position) * 0.8;

	if (Unit.bIsPlayerControlled)
	{
		Unit.bProximityWarning = bWarning; // the pilot steers. We only warn
		return;
	}
	Unit.bProximityWarning = false;
	if (Steer.SizeSquared() < 1e-6) return;

	FVector Local = Unit.InverseTransformDirection(Steer.GetSafeNormal()); // X forward, Y right, Z up
	const double Strength = FMath::Clamp(Steer.Size(), 0.0, 1.0);
	const double Gain = Rules.AvoidanceSteerGain * Strength;
	if (Local.X < -0.2 && FMath::Abs(Local.Y) < 0.35 && FMath::Abs(Local.Z) < 0.35)
	{
		// Obstacle dead ahead and the way out is behind us: commit to a right turn, so two ships meeting head-on pass side
		// by side.
		Local.Y = 1.0;
		Local.Z = 0.0;
	}
	// A one-tick correction on top of the AI's intent, negative pitch = nose up.
	Unit.Motor.SetAvoidance(static_cast<float>(Local.Y * Gain), static_cast<float>(-Local.Z * Gain), bSmall ? 1.f : static_cast<float>(1.0 - Brake * 0.6));
}

bool FCraftCollision::ProbeBox(const FSimUnit& Other, const FVector& Probe, double Clearance, FVector& OutAway, double& OutCloseness)
{
	// Probe the nearest hull box. Inside a box means touching, leave through its nearest face. Outside, steer away from
	// the closest box within Clearance.
	const FShipDefinition& Definition = *Other.Definition;
	const FVector Local = Other.InverseTransformPoint(Probe);

	bool bInside = false;
	double InsideBestFace = TNumericLimits<double>::Max();
	FVector InsideAxisLocal = FVector::ZeroVector;
	double OutsideBestDistance = TNumericLimits<double>::Max();
	FVector OutsideAwayLocal = FVector::ZeroVector;
	auto SignOf = [](double V) { return V == 0.0 ? 1.0 : FMath::Sign(V); };

	// Only groups within Clearance of the probe can matter.
	const double ClearSquared = Clearance * Clearance;
	Definition.ForEachPart([&](const FVector& GMin, const FVector& GMax) { return DistanceSquaredPointAABB(Local, GMin, GMax) <= ClearSquared; },
		[&](const FVector& C, const FVector& Half)
	{
		const FVector P = Local - C; // probe relative to this box's centre
		const FVector Clamped(FMath::Clamp(P.X, -Half.X, Half.X), FMath::Clamp(P.Y, -Half.Y, Half.Y), FMath::Clamp(P.Z, -Half.Z, Half.Z));
		const FVector Delta = P - Clamped;
		const double Distance = Delta.Size();
		if (Distance > 1e-4)
		{
			if (!bInside && Distance < OutsideBestDistance) { OutsideBestDistance = Distance; OutsideAwayLocal = Delta / Distance; }
		}
		else
		{
			// Inside this box: leave through the nearest face.
			const FVector Depth = Half - P.GetAbs();
			const double Face = FMath::Min3(Depth.X, Depth.Y, Depth.Z);
			if (!bInside || Face < InsideBestFace)
			{
				InsideBestFace = Face;
				if (Depth.X <= Depth.Y && Depth.X <= Depth.Z) InsideAxisLocal = FVector(SignOf(P.X), 0, 0);
				else if (Depth.Y <= Depth.Z) InsideAxisLocal = FVector(0, SignOf(P.Y), 0);
				else InsideAxisLocal = FVector(0, 0, SignOf(P.Z));
			}
			bInside = true;
		}
		return true;
	});

	if (bInside)
	{
		OutAway = Other.TransformDirection(InsideAxisLocal);
		OutCloseness = 1.0;
		return true;
	}
	if (OutsideBestDistance > Clearance)
	{
		OutAway = FVector::ZeroVector;
		OutCloseness = 0.0;
		return false;
	}
	OutAway = Other.TransformDirection(OutsideAwayLocal);
	OutCloseness = 1.0 - OutsideBestDistance / Clearance;
	return true;
}

// --- Contacts ---

bool FCraftCollision::ComputePenetration(const FSimUnit& A, const FSimUnit& B, FVector& OutDirectionAOut, double& OutDepth, bool* bOutDeeplyInterlocked)
{
	// The ships overlap if any box of A overlaps any box of B. The deepest pair is resolved. Later passes settle the
	// rest.
	return PenetrationAt(*A.Definition, A.Position, A.Rotation, *B.Definition, B.Position, B.Rotation, OutDirectionAOut, OutDepth, bOutDeeplyInterlocked);
}

int32 FCraftCollision::SweptSubsteps(const FSimUnit& A, const FSimUnit& B)
{
	if (A.Definition == nullptr || B.Definition == nullptr) return 1;
	const FVector MoveA = A.Position - A.PreviousPosition;
	const FVector MoveB = B.Position - B.PreviousPosition;
	const double RelativeTravel = (MoveA - MoveB).Size(); // how far they slide past each other this tick
	// Step finely enough that neither skips past the thinner hull's thinnest part. At least 2 m, because fitted hulls
	// have slivers a few centimetres thick that aren't real hull.
	const double Gate = FMath::Max(2.0, FMath::Min(SmallestHalfExtent(*A.Definition), SmallestHalfExtent(*B.Definition)));
	const int32 Substeps = FMath::CeilToInt(RelativeTravel / Gate);
	return FMath::Clamp(Substeps, 1, 8);
}

bool FCraftCollision::SweptPenetration(const FSimUnit& A, const FSimUnit& B, FVector& OutDirectionAOut, double& OutDepth, double& OutToi)
{
	const int32 Substeps = SweptSubsteps(A, B);
	if (Substeps <= 1) return false; // slow pair: the static test at the end of the tick is exact
	++Stats.SweptCalls;
	for (int32 Step = 1; Step <= Substeps; ++Step)
	{
		const double T = static_cast<double>(Step) / static_cast<double>(Substeps);
		const FVector PositionA = FMath::Lerp(A.PreviousPosition, A.Position, T);
		const FQuat RotationA = FQuat::Slerp(A.PreviousRotation, A.Rotation, static_cast<float>(T)).GetNormalized();
		const FVector PositionB = FMath::Lerp(B.PreviousPosition, B.Position, T);
		const FQuat RotationB = FQuat::Slerp(B.PreviousRotation, B.Rotation, static_cast<float>(T)).GetNormalized();
		FVector Direction;
		double Depth;
		if (PenetrationAt(*A.Definition, PositionA, RotationA, *B.Definition, PositionB, RotationB, Direction, Depth) && Depth > 0.0)
		{
			OutDirectionAOut = Direction;
			OutDepth = Depth;
			OutToi = T;
			return true;
		}
	}
	return false;
}

FCraftCollision::FContactStats FCraftCollision::Stats;

void FCraftCollision::ResolveContacts(const TArray<FSimUnit*>& Units)
{
	ContactsResolvedThisTick = 0;
	Stats = FContactStats();
	// Pushing one pair apart can push a craft into a third, so a few passes settle crowds.
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		const int32 Before = ContactsResolvedThisTick;
		ResolvePass(Units, Pass);
		if (ContactsResolvedThisTick == Before) break;
	}
}

void FCraftCollision::ResolvePass(const TArray<FSimUnit*>& Units, int32 Pass)
{
	const bool bCountStats = Pass == 0;
	// Swept collision only on the first pass: it reads this tick's motion, and later passes just settle what's left.
	const bool bSwept = Pass == 0;
	for (FSimUnit* A : Units)
	{
		if (A == nullptr || !A->IsAlive() || A->Definition == nullptr || !A->bHitVolumeEnabled) continue;
		// The ground, against the hull's real shape. Craft docking or docked are held in place by StepDocking.
		if (!A->IsDockingOrDocked() && !A->IsStructure()) ResolveBodyContacts(*A, bSwept); // structures are anchored

		// Widen the search by how far A moved this tick, so a fast mover that flew past a hull is still checked against it.
		const double ATravel = bSwept ? (A->Position - A->PreviousPosition).Size() : 0.0;
		QueryNeighbours(A->Position, A->BoundingRadius() + ATravel);
		for (FSimUnit* B : Neighbours)
		{
			if (B == nullptr || B == A || !B->IsAlive() || B->Definition == nullptr || !B->bHitVolumeEnabled) continue;
			if (B->Id.Value < A->Id.Value) continue;
			if (IgnoresForLanding(*A, *B) || IgnoresForLanding(*B, *A)) continue;

			// The closest they came this tick is at least the distance now minus the relative travel.
			const double Reach = A->BoundingRadius() + B->BoundingRadius();
			const double RelativeTravel = bSwept ? ((A->Position - A->PreviousPosition) - (B->Position - B->PreviousPosition)).Size() : 0.0;
			const double BroadReach = Reach + RelativeTravel;
			if (FVector::DistSquared(A->Position, B->Position) > BroadReach * BroadReach) continue;
			++Stats.Pairs;

			FVector Direction;
			double Depth;

			// A fast mover may have passed through B during the tick and be clear of it now. Find the first substep of contact
			// and rewind the faster unit to it, so the hit happens at the hull's surface.
			double Toi;
			FSimUnit* Rewound = nullptr;
			if (bSwept && SweptPenetration(*A, *B, Direction, Depth, Toi))
			{
				Rewound = (A->Position - A->PreviousPosition).SizeSquared() >= (B->Position - B->PreviousPosition).SizeSquared() ? A : B;
				Rewound->Position = FMath::Lerp(Rewound->PreviousPosition, Rewound->Position, Toi);
				Rewound->Rotation = FQuat::Slerp(Rewound->PreviousRotation, Rewound->Rotation, static_cast<float>(Toi)).GetNormalized();
			}

			// Resolve every overlapping box pair, deepest first, so two interlocked hulls don't keep parts inside each other.
			// The impulse and damage only happen on the first contact, so one collision is counted once.
			int32 Resolved = 0;
			bool bDeep = false;
			for (int32 It = 0; It < 6; ++It)
			{
				if (!ComputePenetration(*A, *B, Direction, Depth, &bDeep) || Depth <= 0.0) break;
				Separate(*A, *B, Direction, Depth, /*bImpact*/ It == 0);
				++Resolved;
				if (bDeep) break; // deep in each other: push the whole hulls apart below
			}
			// Still overlapping: the hulls are deeply interlocked. Pushing box pairs apart only shuffles them around, so push the
			// whole hulls apart along their bounding boxes' separating axis, a bounded step at a time.
			if (bDeep || (Resolved == 6 && ComputePenetration(*A, *B, Direction, Depth) && Depth > 0.0))
			{
				++Stats.MaxedPairs;
				FVector AMin, AMax, BMin, BMax;
				A->Definition->PartBounds(AMin, AMax);
				B->Definition->PartBounds(BMin, BMax);
				const FVector Axa[3] = { A->Rotation.GetAxisX(), A->Rotation.GetAxisY(), A->Rotation.GetAxisZ() };
				const FVector Axb[3] = { B->Rotation.GetAxisX(), B->Rotation.GetAxisY(), B->Rotation.GetAxisZ() };
				FVector HullDirection;
				double HullDepth;
				if (SatBoxBox(A->TransformPoint((AMin + AMax) * 0.5), Axa, (AMax - AMin) * 0.5, B->TransformPoint((BMin + BMax) * 0.5), Axb, (BMax - BMin) * 0.5, HullDirection, HullDepth))
				{
					Separate(*A, *B, HullDirection, FMath::Min(HullDepth, 25.0), /*bImpact*/ false);
				}
			}
			// A swept hit exactly at the surface: slow the faster craft so it doesn't drive straight back in next tick.
			if (Resolved == 0 && Rewound != nullptr) Rewound->Motor.ScaleSpeed(World.Rules().ImpactSpeedRetained);
			if (Resolved > 0 || Rewound != nullptr)
			{
				++ContactsResolvedThisTick;
				if (bCountStats) ++ContactsResolvedTotal;
			}
		}
	}
}

int32 FCraftCollision::CountOverlaps(const TArray<FSimUnit*>& Units) const
{
	int32 Count = 0;
	for (int32 i = 0; i < Units.Num(); ++i)
	{
		const FSimUnit* A = Units[i];
		if (A == nullptr || !A->IsAlive() || !A->bHitVolumeEnabled || A->Definition == nullptr) continue;
		for (int32 j = i + 1; j < Units.Num(); ++j)
		{
			const FSimUnit* B = Units[j];
			if (B == nullptr || !B->IsAlive() || !B->bHitVolumeEnabled || B->Definition == nullptr) continue;
			if (IgnoresForLanding(*A, *B) || IgnoresForLanding(*B, *A)) continue;
			const double Reach = A->BoundingRadius() + B->BoundingRadius();
			if (FVector::DistSquared(A->Position, B->Position) > Reach * Reach) continue;
			FVector Direction;
			double Depth;
			if (ComputePenetration(*A, *B, Direction, Depth) && Depth > 0.05) ++Count;
		}
	}
	return Count;
}

void FCraftCollision::Separate(FSimUnit& A, FSimUnit& B, const FVector& DirectionAOut, double Depth, bool bImpact)
{
	// Collision response. DirectionAOut is the contact normal from B to A. The heavier ship barely moves and the lighter
	// one is thrown. With bImpact false only the overlap is fixed. The impulse and damage happen once per collision.
	const FVector Normal = DirectionAOut;
	const double MassA = A.Definition->Mass();
	const double MassB = B.Definition->Mass();
	// Structures act as infinitely heavy.
	const bool bFixedA = A.IsStructure(), bFixedB = B.IsStructure();
	if (bFixedA && bFixedB) return;
	const double InverseMassA = bFixedA ? 0.0 : 1.0 / MassA;
	const double InverseMassB = bFixedB ? 0.0 : 1.0 / MassB;
	const double InverseMassSum = InverseMassA + InverseMassB;
	constexpr double Slop = 0.1;

	// Separate by inverse mass, lighter moves more. Also eases apart a resting overlap with no impact.
	const double Correction = (Depth + Slop) / InverseMassSum;
	A.Position += Normal * (Correction * InverseMassA);
	B.Position -= Normal * (Correction * InverseMassB);

	// Impulse, only on the first contact and only when really closing along the normal.
	const FVector RelativeVelocity = A.GetVelocity() - B.GetVelocity();
	const double NormalSpeed = FVector::DotProduct(RelativeVelocity, Normal); // negative while closing
	constexpr double MinClosing = 1.0; // slower than this is a resting touch
	if (bImpact && NormalSpeed < -MinClosing)
	{
		const double Restitution = World.Rules().CollisionRestitution;
		const double ImpulseSize = -(1.0 + Restitution) * NormalSpeed / InverseMassSum;
		const FVector Impulse = Normal * ImpulseSize;
		if (!bFixedA) A.Motor.AddImpulse(Impulse * InverseMassA); // heavy barely moves, light is thrown
		if (!bFixedB) B.Motor.AddImpulse(Impulse * -InverseMassB);

		// Spin around the contact point on each hull. A glancing hit spins, a dead-centre hit doesn't.
		const double RadiusA = A.BoundingRadius();
		const double RadiusB = B.BoundingRadius();
		const double RadiusSum = FMath::Max(1.0, RadiusA + RadiusB);
		if (!bFixedA) ApplySpinImpulse(A, (B.Position - A.Position) * (RadiusA / RadiusSum), Impulse);
		if (!bFixedB) ApplySpinImpulse(B, (A.Position - B.Position) * (RadiusB / RadiusSum), Impulse * -1.0);

		// Damage both by closing speed and size ratio: a fighter hitting a capital ship is wrecked, the capital ship barely
		// scratched.
		const double Closing = -NormalSpeed;
		RamDamage(A, &B, Closing * 2.0 * MassB / (MassA + MassB));
		RamDamage(B, &A, Closing * 2.0 * MassA / (MassA + MassB));
	}
}

void FCraftCollision::ApplySpinImpulse(FSimUnit& Unit, const FVector& Lever, const FVector& Impulse)
{
	const double Mass = Unit.Definition->Mass();
	const double RadiusSquared = FMath::Square(static_cast<double>(Unit.BoundingRadius()));
	const double Inertia = FMath::Max(1.0, 0.4 * Mass * RadiusSquared); // solid box
	const FVector OmegaWorldRadians = FVector::CrossProduct(Lever, Impulse) / Inertia; // change in spin = inverse inertia x, lever x impulse
	const FVector OmegaLocalRadians = Unit.Rotation.UnrotateVector(OmegaWorldRadians);
	const double RadToDeg = 180.0 / PI;
	// The motor's order is pitch, local Y, yaw, local Z, roll, local X.
	Unit.Motor.AddAngularImpulse(FVector(OmegaLocalRadians.Y, OmegaLocalRadians.Z, OmegaLocalRadians.X) * RadToDeg);
}

bool FCraftCollision::DeepestGroundContact(const FSimUnit& Unit, const FVector& BodyCenter, double BodyRadius, FVector& OutPoint, FVector& OutNormal, double& OutDepth)
{
	// Where does this hull touch the ground, and how deep? The ground is a sphere for now, so for each box the deepest
	// point is the box's closest point to the body's centre. A terrain heightfield would replace only this function.
	const FShipDefinition& Definition = *Unit.Definition;
	const FVector CentreLocal = Unit.InverseTransformPoint(BodyCenter);
	bool bFound = false;
	OutDepth = 0.0;
	// A group can only hold a deeper contact if its bounds reach further into the body.
	Definition.ForEachPart([&](const FVector& GroupMin, const FVector& GroupMax)
		{
			const double Reach = BodyRadius - OutDepth;
			return Reach > 0.0 && DistanceSquaredPointAABB(CentreLocal, GroupMin, GroupMax) < Reach * Reach;
		},
		[&](const FVector& BoxCenter, const FVector& Half)
	{
		const FVector FromBox = CentreLocal - BoxCenter; // body centre relative to this box
		const FVector Clamped(FMath::Clamp(FromBox.X, -Half.X, Half.X), FMath::Clamp(FromBox.Y, -Half.Y, Half.Y), FMath::Clamp(FromBox.Z, -Half.Z, Half.Z));
		const FVector Delta = Clamped - FromBox; // from the body's centre to the nearest point of the box
		const double Distance = Delta.Size();
		const double Depth = BodyRadius - Distance;
		if (Depth <= OutDepth) return true;
		// Outward normal at the contact. If the body's centre is inside the box, push toward the ship's centre.
		const FVector NormalLocal = Distance > 1e-6 ? Delta / Distance : (-CentreLocal).GetSafeNormal();
		if (NormalLocal.IsNearlyZero()) return true; // no way to push
		OutDepth = Depth;
		OutPoint = Unit.TransformPoint(BoxCenter + Clamped);
		OutNormal = Unit.TransformDirection(NormalLocal);
		bFound = true;
		return true;
	});
	return bFound;
}

void FCraftCollision::ResolveBodyContacts(FSimUnit& Unit, bool bFirstPass)
{
	ForEachSolidBody(World, [&](const FVector& Center, double Radius) { ResolveBodyContact(Unit, Center, Radius, bFirstPass); });
}

void FCraftCollision::ResolveBodyContact(FSimUnit& Unit, const FVector& BodyCenter, double BodyRadius, bool bFirstPass)
{
	// A hull against the ground as a rigid body. The contact is found on the hull's real shape, and the response acts at
	// the contact point, so an off-centre contact also turns the ship and a hull set down on one end topples over.
	if (BodyRadius <= 0.0) return;
	const FShipDefinition& Definition = *Unit.Definition;
	const FCombatRulesDefinition& Rules = World.Rules();
	const FVector Move = Unit.Position - Unit.PreviousPosition;
	const double TravelLength = bFirstPass ? Move.Size() : 0.0;

	// Nowhere near this body, even counting this tick's travel.
	const double Reach = BodyRadius + Unit.BoundingRadius() + TravelLength;
	if (FVector::DistSquared(Unit.Position, BodyCenter) > Reach * Reach) return;

	bool bTouched = false;

	// First pass: a craft diving faster than its hull is thick could end up past the surface. If its centre went down
	// through the surface this tick, stop it where it entered.
	if (bFirstPass && TravelLength > 1.0)
	{
		const double Thin = SmallestHalfExtent(Definition);
		const FVector PreviousOut = (Unit.PreviousPosition - BodyCenter).GetSafeNormal();
		const double InwardTravel = -FVector::DotProduct(Move, PreviousOut);
		const double MinDistance = BodyRadius + Thin;
		double TNear, TFar;
		if (InwardTravel > FMath::Max(0.5, Thin * 0.5)
			&& SphereMath::RayHitSphere(Unit.PreviousPosition, Move, BodyCenter, MinDistance, TNear, TFar) && TNear >= 0.0 && TNear <= TravelLength)
		{
			const FVector Entry = Unit.PreviousPosition + Move / TravelLength * TNear;
			const FVector Outward = (Entry - BodyCenter).GetSafeNormal();
			const double Closing = FMath::Max(0.0, -FVector::DotProduct(Unit.GetVelocity(), Outward));
			Unit.Position = BodyCenter + Outward * (MinDistance + 0.1);
			if (Closing > Rules.GroundRestSpeedThreshold) RamDamage(Unit, nullptr, Closing); // a crash hurts, a gentle landing doesn't
			Unit.Motor.ApplyContactImpulse(Outward, Closing); // stop the dive
			bTouched = true;
		}
	}

	// The hull against the ground: each round takes the deepest point in the ground, stops its motion into the ground
	// and moves the hull out, split between moving and turning by the hull's inertia. A few rounds settle several contacts.
	const FVector Inertia = Definition.InertiaPerUnitMass();
	const FVector InvInertia(1.0 / Inertia.X, 1.0 / Inertia.Y, 1.0 / Inertia.Z);
	constexpr double Slop = 0.02; // a resting hull stays this far in so it doesn't chatter
	for (int32 It = 0; It < 4; ++It)
	{
		FVector Point, Normal;
		double Depth;
		if (!DeepestGroundContact(Unit, BodyCenter, BodyRadius, Point, Normal, Depth) || Depth <= 0.0) break;
		bTouched = true;

		const FVector Lever = Point - Unit.Position;
		const FVector LeverXNormal = FVector::CrossProduct(Lever, Normal);
		// How much the ship turns per push at this point.
		const FVector TurnPerPush = Unit.Rotation.RotateVector(Unit.Rotation.UnrotateVector(LeverXNormal) * InvInertia);
		const double TurnShare = FVector::DotProduct(LeverXNormal, TurnPerPush);

		// How fast this point of the hull is moving into the ground.
		const FVector PointVelocity = Unit.GetVelocity() + FVector::CrossProduct(Unit.Motor.GetOmegaWorld(), Lever);
		const double Closing = -FVector::DotProduct(PointVelocity, Normal);
		if (Closing > 0.0)
		{
			// Resting under gravity closes very slowly and takes no damage. Only a real crash hurts.
			if (Closing > Rules.GroundRestSpeedThreshold) RamDamage(Unit, nullptr, Closing);
			const double Push = Closing / (1.0 + TurnShare);
			Unit.Motor.ApplyContactImpulse(Normal, Push);
			Unit.Motor.AddSpin(TurnPerPush * Push);
			Unit.Motor.ApplySurfaceFriction(Normal, Rules.GroundFriction * Push); // the harder it presses, the more grip
		}

		// Move out of the ground, shifting and turning in the same proportion.
		const double Correction = Depth - Slop;
		if (Correction <= 0.0) break;
		const double Shift = Correction / (1.0 + TurnShare);
		Unit.Position += Normal * Shift;
		const FVector Turn = TurnPerPush * Shift;
		if (Turn.SizeSquared() > 1e-18) Unit.Rotation = (FQuat::MakeFromRotationVector(Turn) * Unit.Rotation).GetNormalized();
	}

	if (!bTouched) return;
	Unit.Motor.NoteGroundContact();
	++ContactsResolvedThisTick;
	if (bFirstPass) ++ContactsResolvedTotal;
}

void FCraftCollision::RamDamage(FSimUnit& Pilot, const FSimUnit* Hit, double ImpactSpeed)
{
	const FCombatRulesDefinition& Rules = World.Rules();
	const uint32 Now = World.Clock.CurrentTick;
	const uint32 CooldownTicks = static_cast<uint32>(FMath::CeilToInt(Rules.RamDamageCooldownSeconds * FSimClock::TickRate));
	if (const uint32* Last = LastRamTick.Find(Pilot.Id); Last && Now - *Last < CooldownTicks) return;
	LastRamTick.Add(Pilot.Id, Now);

	FDamageHit DamageHit;
	DamageHit.RawDamage = static_cast<float>(FMath::Max(1.0, ImpactSpeed) * Rules.RamDamagePerImpactSpeed);
	DamageHit.DamageType = EDamageType::Kinetic;
	DamageHit.AttackerId = Hit ? Hit->Id : FSimEntityId::Invalid();
	DamageHit.HitPoint = Pilot.Position;
	Pilot.ApplyHit(DamageHit);
}

// --- Helpers ---

bool FCraftCollision::IgnoresForLanding(const FSimUnit& Craft, const FSimUnit& Other) const
{
	// A craft docked in, launching from or landing on a carrier ignores that carrier's hull, so it can sit in the bay and
	// fly out through the door.
	if (Craft.IsDockingOrDocked() && Craft.DockShipId == Other.Id) return true;
	// A boarding craft is not exempt: its target's hull stays solid. Avoidance only relaxes on the final run in.
	return Craft.Squadron != nullptr && FSimWorld::IsLaunchingFromOrDockingWith(Craft, Other);
}

void FCraftCollision::QueryNeighbours(const FVector& Center, double Radius, bool bShipsOnly)
{
	const FSpatialGrid& Grid = World.Grid;
	if (Grid.IsFresh(World.Clock.CurrentTick))
	{
		if (bShipsOnly) Grid.QueryShips(Center, Radius, Neighbours);
		else Grid.Query(Center, Radius, Neighbours);
		return;
	}
	// No grid this tick, a test stepping by hand: check everything.
	Neighbours = World.GetUnits();
}
