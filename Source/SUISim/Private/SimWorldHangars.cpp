#include "SimWorld.h"
#include "HAL/PlatformTime.h"
#include "Math/RotationMatrix.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SUISimModule.h"
#include "SpacePlanner.h"
#include "SphereMath.h"

void FSimWorld::StepDocking(float DeltaTime)
{
	constexpr float LandSeconds = 1.6f;
	for (FSimUnit* Unit : Active)
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->DockPhase == FSimUnit::EDock::None) continue;

		// The seat is in the carrier's frame, or in world space for a landing on the ground.
		FSimUnit* Carrier = nullptr;
		FVector SeatW;
		FQuat SeatRotationWorld;
		if (Unit->DockShipId.IsValid())
		{
			Carrier = FindUnit(Unit->DockShipId);
			if (Carrier == nullptr || !Carrier->IsAlive()) { Unit->DockPhase = FSimUnit::EDock::None; Unit->DockShipId = FSimEntityId(); continue; }
			SeatW = Carrier->TransformPoint(Unit->DockSeatLocal);
			SeatRotationWorld = (Carrier->Rotation * Unit->DockSeatRotation).GetNormalized();
		}
		else // on the ground: the seat is in world space
		{
			SeatW = Unit->DockSeatLocal;
			SeatRotationWorld = Unit->DockSeatRotation;
		}

		switch (Unit->DockPhase)
		{
		case FSimUnit::EDock::Docked:
			// Sit on the seat, riding the carrier if there is one.
			Unit->Position = SeatW;
			Unit->Rotation = SeatRotationWorld;
			Unit->Motor.Stop();
			break;
		case FSimUnit::EDock::Landing:
		{
			// Ease from where landing started onto the seat. Into a bay room the path has legs so it never cuts through the
			// deck or a wall: through a side door it goes in at berth height, then across. Under a belly door it lines up and
			// levels outside the hull, rises straight up through the hole, then crosses the deck. Longer paths take longer.
			const bool bVia = Unit->bDockVia && Carrier != nullptr;
			const bool bBelly = bVia && Carrier->Definition != nullptr && Carrier->Definition->HangarBay.HasMouth() && Carrier->Definition->HangarBay.OpenAxis() == 2;
			FVector Pts[4];
			int32 NumPts = 0;
			Pts[NumPts++] = Unit->DockStartPosition;
			if (bBelly)
			{
				FVector BelowL = Unit->DockViaLocal;
				BelowL.Z = Carrier->InverseTransformPoint(Unit->DockStartPosition).Z; // under the door, at the starting height
				Pts[NumPts++] = Carrier->TransformPoint(BelowL);
			}
			if (bVia) Pts[NumPts++] = Carrier->TransformPoint(Unit->DockViaLocal);
			Pts[NumPts++] = SeatW;
			double Length[3] = { 0.0, 0.0, 0.0 };
			double PathLength = 0.0;
			for (int32 k = 0; k + 1 < NumPts; ++k) { Length[k] = FVector::Distance(Pts[k], Pts[k + 1]); PathLength += Length[k]; }
			// The first leg, where it turns, gets at least a quarter of the time so it never spins in a blink.
			double Weight[3] = { Length[0], Length[1], Length[2] };
			if (NumPts > 2) Weight[0] = FMath::Max(Length[0], (PathLength - Length[0]) / 3.0);
			double WeightSum = 0.0;
			for (int32 k = 0; k + 1 < NumPts; ++k) WeightSum += Weight[k];
			// A long way down, a transport setting down from orbit, takes its time instead of dropping in a blink.
			const float Seconds = bVia ? FMath::Max(LandSeconds, static_cast<float>(PathLength / 30.0))
				: FMath::Max(LandSeconds, static_cast<float>((FVector::Distance(Unit->DockStartPosition, SeatW) - 200.0) / 40.0));
			Unit->DockLandProgress = FMath::Min(1.f, Unit->DockLandProgress + DeltaTime / Seconds);
			const float T = FMath::SmoothStep(0.f, 1.f, Unit->DockLandProgress);
			float TurnT = T; // how far it has turned toward the berth
			if (NumPts > 2 && WeightSum > 1e-6)
			{
				double Remaining = static_cast<double>(T) * WeightSum;
				int32 Leg = 0;
				while (Leg < NumPts - 2 && Remaining > Weight[Leg]) { Remaining -= Weight[Leg]; ++Leg; }
				const double F = Weight[Leg] > 1e-6 ? FMath::Clamp(Remaining / Weight[Leg], 0.0, 1.0) : 1.0;
				Unit->Position = FMath::Lerp(Pts[Leg], Pts[Leg + 1], F);
				TurnT = Leg == 0 ? static_cast<float>(F) : 1.f; // level by the end of the first leg
			}
			else
			{
				Unit->Position = FMath::Lerp(Unit->DockStartPosition, SeatW, static_cast<double>(T));
			}
			Unit->Rotation = FQuat::Slerp(Unit->DockStartRotation, SeatRotationWorld, TurnT).GetNormalized();
			Unit->Motor.Stop();
			if (Unit->DockLandProgress >= 1.f)
			{
				Unit->Position = SeatW;
				Unit->Rotation = SeatRotationWorld;
				Unit->bDockVia = false;
				Unit->DockPhase = FSimUnit::EDock::Docked;
				Unit->UnloadBoardingParty(); // settled: the party can get out
			}
			break;
		}
		case FSimUnit::EDock::Catapult:
		{
			// Flung along the launch lane from the seat to just outside the door, in the carrier's frame so it keeps up with a
			// moving carrier. The lane is inside the bay and its door, so no hull is crossed.
			if (Carrier == nullptr)
			{
				Unit->DockPhase = FSimUnit::EDock::None;
				break;
			}
			const float Seconds = FMath::Max(0.05f, Unit->DockCatapultSeconds);
			Unit->DockLandProgress = FMath::Min(1.f, Unit->DockLandProgress + DeltaTime / Seconds);
			const double T = static_cast<double>(Unit->DockLandProgress);
			const FVector ExitW = Carrier->TransformPoint(Unit->DockExitLocal);
			Unit->Position = FMath::Lerp(SeatW, ExitW, T * T); // constant acceleration from rest
			Unit->Rotation = SeatRotationWorld;
			Unit->Motor.Stop();
			if (Unit->DockLandProgress >= 1.f)
			{
				// Released with the carrier's velocity plus the push.
				const FVector Run = ExitW - SeatW;
				Unit->Motor.SetVelocity(Carrier->GetVelocity() + Run * (2.0 / static_cast<double>(Seconds)));
				Unit->DockPhase = FSimUnit::EDock::None;
				Unit->DockShipId = FSimEntityId();
			}
			break;
		}
		case FSimUnit::EDock::TakeOff:
		{
			// Lifts off the deck and flies out along its path, in the carrier's frame so it keeps up with a moving carrier. The
			// path stays inside the bay and its door, so no hull is crossed.
			const TArray<FVector>& Path = Unit->DockPathLocal;
			if (Carrier == nullptr || Path.Num() < 2)
			{
				Unit->DockPhase = FSimUnit::EDock::None;
				Unit->DockShipId = FSimEntityId();
				break;
			}
			Unit->Motor.Stop();
			if (Unit->DockWaitSeconds > 0.f)
			{
				// Waiting its turn on the deck.
				Unit->DockWaitSeconds -= DeltaTime;
				Unit->Position = Carrier->TransformPoint(Path[0]);
				Unit->Rotation = SeatRotationWorld;
				break;
			}
			const float Seconds = FMath::Max(0.05f, Unit->DockCatapultSeconds);
			Unit->DockLandProgress = FMath::Min(1.f, Unit->DockLandProgress + DeltaTime / Seconds);
			double Total = 0.0;
			for (int32 k = 0; k + 1 < Path.Num(); ++k) Total += FVector::Distance(Path[k], Path[k + 1]);
			// Gentle off the deck and quickest out of the door: steady acceleration along the path.
			const double Progress = static_cast<double>(Unit->DockLandProgress);
			double Along = Progress * Progress * Total;
			const double Travelled = Along;
			int32 Leg = 0;
			while (Leg < Path.Num() - 2 && Along > FVector::Distance(Path[Leg], Path[Leg + 1])) { Along -= FVector::Distance(Path[Leg], Path[Leg + 1]); ++Leg; }
			const double LegLength = FVector::Distance(Path[Leg], Path[Leg + 1]);
			Unit->Position = Carrier->TransformPoint(FMath::Lerp(Path[Leg], Path[Leg + 1], LegLength > 1e-6 ? FMath::Clamp(Along / LegLength, 0.0, 1.0) : 1.0));
			// It turns to its exit heading on the leg before the last, across open floor, clear of the walls and of the craft
			// parked below, so it lifts off straight and goes out of the door straight.
			double TurnFrom = 0.0;
			for (int32 k = 0; k + 3 < Path.Num(); ++k) TurnFrom += FVector::Distance(Path[k], Path[k + 1]);
			const double TurnTo = Path.Num() >= 3 ? TurnFrom + FVector::Distance(Path[Path.Num() - 3], Path[Path.Num() - 2]) : Total;
			const float Turn = TurnTo - TurnFrom > 1e-3 ? static_cast<float>(FMath::Clamp((Travelled - TurnFrom) / (TurnTo - TurnFrom), 0.0, 1.0))
				: (Travelled >= TurnFrom ? 1.f : 0.f);
			Unit->Rotation = (Carrier->Rotation * FQuat::Slerp(Unit->DockSeatRotation, Unit->DockExitRotation, FMath::SmoothStep(0.f, 1.f, Turn))).GetNormalized();
			if (Unit->DockLandProgress >= 1.f)
			{
				// Out: released with the carrier's velocity plus its own speed along the last leg.
				const FVector Out = Carrier->TransformDirection((Path.Last() - Path[Path.Num() - 2]).GetSafeNormal());
				Unit->Motor.SetVelocity(Carrier->GetVelocity() + Out * (2.0 * Total / static_cast<double>(Seconds)));
				Unit->DockPhase = FSimUnit::EDock::None;
				Unit->DockShipId = FSimEntityId();
				Unit->DockPathLocal.Reset();
			}
			break;
		}
		case FSimUnit::EDock::Launching:
			// The player is flying it out. Collision with the carrier comes back once it's clear of the hull.
			if (Carrier == nullptr)
			{
				Unit->DockPhase = FSimUnit::EDock::None; // took off from the ground
			}
			else
			{
				// The carrier's hull is solid again as soon as the craft isn't inside it. A craft on a deck or bay floor is touching,
				// not inside, so it has to fly out through the door. Only a craft parked overlapping a hull with no bay keeps the
				// exemption while it eases out.
				FVector Direction;
				double Depth = 0.0;
				const bool bInsideHull = Carrier->Definition != nullptr && Unit->Definition != nullptr
					&& FCraftCollision::ComputePenetration(*Unit, *Carrier, Direction, Depth) && Depth > 0.5;
				if (!bInsideHull)
				{
					Unit->DockPhase = FSimUnit::EDock::None;
					Unit->DockShipId = FSimEntityId();
				}
			}
			break;
		default: break;
		}
	}
}

namespace
{
	// Is a ship-local point inside the hull?
	bool PointInAnyBox(const FShipDefinition& Definition, const FVector& LocalPt)
	{
		return Definition.PointInAnyPart(LocalPt);
	}

	// The first live hangar hardpoint, or null.
	const FSimHardpoint* FindHangarHardpoint(const FSimUnit& Ship)
	{
		for (const FSimHardpoint& Hardpoint : Ship.Hardpoints)
		{
			if (Hardpoint.Type == EHardpointType::Hangar && !Hardpoint.bIsDestroyed) return &Hardpoint;
		}
		return nullptr;
	}

	// The two door axes of a bay, in the same order as a derived opening: open axis + 1, then open axis + 2.
	void BayMouthAxes(const FHangarBay& Bay, int32& OutU, int32& OutV)
	{
		const int32 OA = Bay.OpenAxis();
		OutU = (OA + 1) % 3;
		OutV = (OA + 2) % 3;
	}

	// First point of a landing into a bay room: straight in through the door to the berth's height, and depth for a side
	// door, so the next leg runs level across the deck. False for a bay without a room.
	bool BerthVia(const FSimUnit& Target, const FVector& SeatLocal, FVector& OutViaLocal)
	{
		if (Target.Definition == nullptr || !Target.Definition->HangarBay.HasMouth()) return false;
		const FHangarBay& Bay = Target.Definition->HangarBay;
		int32 U, V;
		BayMouthAxes(Bay, U, V);
		const FVector Mouth = Bay.MouthCenterLocal();
		OutViaLocal = SeatLocal;
		if (U != 2) OutViaLocal[U] = Mouth[U];
		if (V != 2) OutViaLocal[V] = Mouth[V];
		// Through a belly door it rises straight up to the berth's height.
		return true;
	}

	// How a craft sits to pass a bay's door, in the ship's frame, or false if it can't. Through the floor or roof it stays
	// level, nose to the bow or, if that's what fits, a quarter turn round. Through a side door it points out.
	bool DoorPassRotation(const FShipDefinition& Craft, const FHangarBay& Bay, FQuat& OutRotation)
	{
		if (!Bay.HasMouth()) return false;
		const double HalfL = Craft.LengthMeters * 0.5, HalfW = Craft.WidthMeters * 0.5, HalfH = Craft.HeightMeters * 0.5;
		constexpr double Clearance = 1.0;
		const FVector Door = Bay.MouthHalfExtent;
		if (Bay.OpenAxis() == 2)
		{
			if (HalfL + Clearance <= Door.X && HalfW + Clearance <= Door.Y) { OutRotation = FQuat::Identity; return true; }
			if (HalfL + Clearance <= Door.Y && HalfW + Clearance <= Door.X) { OutRotation = FRotationMatrix::MakeFromXZ(FVector::YAxisVector, FVector::ZAxisVector).ToQuat(); return true; }
			return false;
		}
		const int32 Across = Bay.OpenAxis() == 0 ? 1 : 0;
		if (HalfW + Clearance > Door[Across] || HalfH + Clearance > Door.Z) return false;
		FVector Out = FVector::ZeroVector;
		Out[Bay.OpenAxis()] = Bay.OpenSign();
		OutRotation = FRotationMatrix::MakeFromXZ(Out, FVector::ZAxisVector).ToQuat();
		return true;
	}

	// Offset of lane N across a door: 0 in the middle, then alternating sides a craft's width apart, kept inside the frame.
	double LaneOffset(int32 Lane, double CraftHalfAcross, double DoorHalf)
	{
		const double Room = FMath::Max(0.0, DoorHalf - CraftHalfAcross - 1.5);
		if (Room <= 0.0 || Lane <= 0) return 0.0;
		const double Pitch = 2.0 * CraftHalfAcross + 3.0;
		const int32 Step = (Lane + 1) / 2;
		const double Offset = FMath::Min(Room, Step * Pitch);
		return (Lane % 2 == 1) ? Offset : -Offset;
	}

	// A berth on the deck of Target's bay room for Craft, in the ship's frame: the whole craft over solid deck, never over a
	// floor door, clear of the walls and of every craft already parked, landing or taking off there. The clearest spot wins,
	// then the one nearest the door - or furthest, bFarFromDoor. With Preferred the craft sits that way round if it fits.
	// Over a door in the floor or roof a craft parks nose toward the hole, so whoever climbs in flies straight to it. Turned
	// end for end it still fits the same berth and the same door.
	FQuat FaceTheDoor(const FHangarBay& Bay, const FVector& SeatLocal, const FQuat& RotationLocal)
	{
		if (Bay.OpenAxis() != 2) return RotationLocal;
		const FVector Nose = RotationLocal.GetForwardVector();
		const FVector Door = Bay.MouthAxisCenter();
		const double Toward = Nose.X * (Door.X - SeatLocal.X) + Nose.Y * (Door.Y - SeatLocal.Y);
		return Toward < 0.0 ? (FQuat(FVector::ZAxisVector, UE_DOUBLE_PI) * RotationLocal).GetNormalized() : RotationLocal;
	}

	bool FindDeckBerth(const FSimWorld& World, const FSimUnit& Craft, const FSimUnit& Target, bool bFarFromDoor, const FQuat* Preferred, FVector& OutSeatLocal, FQuat& OutRotationLocal)
	{
		const FShipDefinition& TDefinition = *Target.Definition;
		const FHangarBay& Bay = TDefinition.HangarBay;
		const double L = Craft.Definition ? Craft.Definition->LengthMeters : 12.0;
		const double W = Craft.Definition ? Craft.Definition->WidthMeters : 10.0;
		const double H = Craft.Definition ? Craft.Definition->HeightMeters : 4.0;
		const double FloorZ = Bay.Center.Z - Bay.HalfExtent.Z;
		if (Bay.HalfExtent.Z * 2.0 < H + 1.0) return false; // too low for this craft

		// What is already on this deck, and what is near enough to the ship to matter for clearance.
		TArray<FBox2D> Taken;
		TArray<const FSimUnit*> Near;
		const double NearRadius = static_cast<double>(Target.BoundingRadius()) + 100.0;
		for (const FSimUnit* Unit : World.GetUnits())
		{
			if (Unit != &Craft && Unit != &Target && Unit->IsAlive() && FVector::DistSquared(Unit->Position, Target.Position) < NearRadius * NearRadius) Near.Add(Unit);
			if (Unit == &Craft || !Unit->IsAlive() || Unit->DockShipId != Target.Id || !Unit->IsDockingOrDocked() || Unit->Definition == nullptr) continue;
			const FVector Half = Unit->DockSeatRotation.RotateVector(FVector(Unit->Definition->LengthMeters, Unit->Definition->WidthMeters, Unit->Definition->HeightMeters) * 0.5).GetAbs();
			const FVector Seat = Unit->DockSeatLocal;
			Taken.Add(FBox2D(FVector2D(Seat.X - Half.X, Seat.Y - Half.Y), FVector2D(Seat.X + Half.X, Seat.Y + Half.Y)));
		}

		// Nose along the bow for a belly or top door, into the room for a side door, or a quarter turn round if that's what
		// fits. A preferred way round is tried on its own first.
		FVector NoseLocal = FVector::ForwardVector;
		if (Bay.OpenAxis() != 2) { NoseLocal = FVector::ZeroVector; NoseLocal[Bay.OpenAxis()] = -Bay.OpenSign(); }
		const FQuat Default = FRotationMatrix::MakeFromXZ(NoseLocal, FVector::ZAxisVector).ToQuat();
		const FQuat Quarter = FRotationMatrix::MakeFromXZ(FVector::CrossProduct(FVector::ZAxisVector, NoseLocal), FVector::ZAxisVector).ToQuat();
		TArray<TArray<FQuat>> Passes;
		if (Preferred != nullptr) Passes.Add({ *Preferred });
		Passes.Add({ Default, Quarter });

		const FVector Mouth = Bay.MouthCenterLocal();
		const double Want = Craft.BoundingRadius() + 4.0; // clearance that counts as free
		// Parked to leave through a side door, a spot lined up with the door comes first: the craft flies straight out without
		// crossing in front of the others.
		const int32 DoorAcross = Bay.OpenAxis() == 0 ? 1 : 0;
		const FVector DoorCenter = Bay.MouthAxisCenter();
		const bool bLineUp = Preferred != nullptr && Bay.OpenAxis() != 2;
		constexpr double Edge = 1.5; // keep clear of the walls
		constexpr double Gap = 1.0; // and of other craft
		for (const TArray<FQuat>& Rotations : Passes)
		{
			bool bAny = false, bBestLinedUp = false;
			double BestClear = -TNumericLimits<double>::Max(), BestToDoor = TNumericLimits<double>::Max();
			for (const FQuat& SeatRotationLocal : Rotations)
			{
				const FVector HalfLocal = SeatRotationLocal.RotateVector(FVector(L * 0.5, W * 0.5, H * 0.5)).GetAbs();
				const double SpanX = Bay.HalfExtent.X - HalfLocal.X - Edge, SpanY = Bay.HalfExtent.Y - HalfLocal.Y - Edge;
				if (SpanX < 0.0 || SpanY < 0.0) continue;
				const double Step = FMath::Max(4.0, FMath::Min(HalfLocal.X, HalfLocal.Y));
				const int32 NX = 1 + FMath::FloorToInt32(2.0 * SpanX / Step), NY = 1 + FMath::FloorToInt32(2.0 * SpanY / Step);
				for (int32 ix = 0; ix < NX; ++ix)
				{
					for (int32 iy = 0; iy < NY; ++iy)
					{
						const double X = Bay.Center.X - SpanX + (NX > 1 ? 2.0 * SpanX * ix / (NX - 1) : SpanX);
						const double Y = Bay.Center.Y - SpanY + (NY > 1 ? 2.0 * SpanY * iy / (NY - 1) : SpanY);
						const FVector Seat(X, Y, FloorZ + HalfLocal.Z + 0.5);
						// Never on top of another craft.
						const FBox2D Footprint(FVector2D(X - HalfLocal.X - Gap, Y - HalfLocal.Y - Gap), FVector2D(X + HalfLocal.X + Gap, Y + HalfLocal.Y + Gap));
						bool bOk = !Taken.ContainsByPredicate([&Footprint](const FBox2D& Other) { return Footprint.Intersect(Other); });
						// Deck under every corner and the middle, and no wall where the craft would sit.
						for (int32 c = 0; c < 5 && bOk; ++c)
						{
							const double SX = c == 4 ? 0.0 : ((c & 1) ? 1.0 : -1.0), SY = c == 4 ? 0.0 : ((c & 2) ? 1.0 : -1.0);
							const FVector Under(X + SX * HalfLocal.X, Y + SY * HalfLocal.Y, FloorZ - 0.5);
							if (!TDefinition.PointInAnyPart(Under)) bOk = false;
							if (TDefinition.PointInAnyPart(FVector(Under.X, Under.Y, Seat.Z))) bOk = false;
						}
						if (!bOk) continue;
						const FVector SeatW = Target.TransformPoint(Seat);
						double Nearest = TNumericLimits<double>::Max();
						for (const FSimUnit* Unit : Near)
						{
							Nearest = FMath::Min(Nearest, FVector::Distance(Unit->Position, SeatW) - static_cast<double>(Unit->BoundingRadius()));
						}
						const double Clear = FMath::Min(Nearest, Want); // anything clear enough is equally good...
						const double ToDoor = (bFarFromDoor ? -1.0 : 1.0) * FVector2D(X - Mouth.X, Y - Mouth.Y).Size(); // ...then nearest the door, or furthest
						const bool bLinedUp = bLineUp && FMath::Abs(Seat[DoorAcross] - DoorCenter[DoorAcross]) <= Bay.MouthHalfExtent[DoorAcross] - HalfLocal[DoorAcross] - 1.5;
						const bool bBetter = bLinedUp != bBestLinedUp ? bLinedUp
							: (Clear > BestClear + 1e-6 || (FMath::Abs(Clear - BestClear) <= 1e-6 && ToDoor < BestToDoor - 1e-6));
						if (!bAny || bBetter)
						{
							bBestLinedUp = bLinedUp;
							BestClear = Clear;
							BestToDoor = ToDoor;
							OutSeatLocal = Seat;
							OutRotationLocal = FaceTheDoor(Bay, Seat, SeatRotationLocal);
							bAny = true;
						}
					}
				}
			}
			if (bAny) return true;
		}
		return false;
	}
}

bool FSimWorld::ResolveOpening(const FSimUnit& Ship, FName Kind, FResolvedOpening& Out) const
{
	if (Ship.Definition == nullptr) return false;

	// A bay room behind a door: the opening is that door, where it meets the outside of the hull.
	if (Kind == FName(TEXT("hangar")) && Ship.Definition->HangarBay.HasMouth())
	{
		const FHangarBay& Bay = Ship.Definition->HangarBay;
		int32 U, V;
		BayMouthAxes(Bay, U, V);
		FVector NormalLocal = FVector::ZeroVector, ULocal = FVector::ZeroVector, VLocal = FVector::ZeroVector;
		NormalLocal[Bay.OpenAxis()] = Bay.OpenSign();
		ULocal[U] = 1.0;
		VLocal[V] = 1.0;
		Out.Center = Ship.TransformPoint(Bay.MouthCenterLocal());
		Out.Normal = Ship.TransformDirection(NormalLocal);
		Out.TangentU = Ship.TransformDirection(ULocal);
		Out.TangentV = Ship.TransformDirection(VLocal);
		Out.HalfSize = FVector2D(Bay.MouthHalfExtent[U], Bay.MouthHalfExtent[V]);
		return true;
	}

	// An authored opening with a real size.
	if (const FShipOpening* A = Ship.Definition->FindOpening(Kind); A != nullptr && !A->HalfSize.IsZero())
	{
		Out.Center = Ship.TransformPoint(A->Center);
		Out.Normal = Ship.TransformDirection(A->Normal).GetSafeNormal();
		Out.TangentU = Ship.TransformDirection(A->TangentU).GetSafeNormal();
		Out.TangentV = Ship.TransformDirection(A->TangentV).GetSafeNormal();
		Out.HalfSize = A->HalfSize;
		return true;
	}

	// Otherwise work it out from the hangar hardpoint and the hollow in the hull.
	const FSimHardpoint* Hardpoint = FindHangarHardpoint(Ship);
	if (Hardpoint == nullptr) return false;
	const FVector CenterLocal = Hardpoint->LocalPosition;
	FVector NormalLocal = Hardpoint->LocalRotation.GetForwardVector();
	if (NormalLocal.IsNearlyZero()) NormalLocal = FVector::ForwardVector;
	NormalLocal.Normalize();

	// The two ship axes most square to the normal are the door's across U and up V axes.
	const FVector Axes[3] = { FVector::XAxisVector, FVector::YAxisVector, FVector::ZAxisVector };
	int32 NormalAxis = 0;
	for (int32 i = 1; i < 3; ++i) if (FMath::Abs(NormalLocal[i]) > FMath::Abs(NormalLocal[NormalAxis])) NormalAxis = i;
	const FVector ULocal = Axes[(NormalAxis + 1) % 3];
	const FVector VLocal = Axes[(NormalAxis + 2) % 3];

	const FShipDefinition& Definition = *Ship.Definition;
	// The hardpoint may sit on a wall of the hollow, so look for a point that is really in open space just inside.
	FVector Seed = CenterLocal - NormalLocal * 10.0;
	if (PointInAnyBox(Definition, Seed))
	{
		bool bFound = false;
		const FVector Dirs[4] = { VLocal, -VLocal, ULocal, -ULocal };
		for (double S = 2.0; S <= 60.0 && !bFound; S += 2.0)
		{
			for (const FVector& D : Dirs) { if (!PointInAnyBox(Definition, Seed + D * S)) { Seed += D * S; bFound = true; break; } }
		}
	}
	// Measure how far the hollow stays open each way along U and V, then take the full span and its centre.
	auto OpenExtent = [&](const FVector& Direction) -> double
	{
		const double Step = 2.0;
		const double Max = FMath::Max3(Definition.LengthMeters, Definition.WidthMeters, Definition.HeightMeters);
		double D = 0.0;
		while (D < Max && !PointInAnyBox(Definition, Seed + Direction * (D + Step))) D += Step;
		return D;
	};
	const double Up = OpenExtent(ULocal), Un = OpenExtent(-ULocal);
	const double Vp = OpenExtent(VLocal), Vn = OpenExtent(-VLocal);
	const double HalfU = FMath::Max(10.0, (Up + Un) * 0.5);
	const double HalfV = FMath::Max(10.0, (Vp + Vn) * 0.5);
	// Recentre the door across the opening, keeping it on the face.
	const FVector MouthLocal = CenterLocal + ULocal * ((Up - Un) * 0.5 + FVector::DotProduct(Seed - CenterLocal, ULocal))
	                                       + VLocal * ((Vp - Vn) * 0.5 + FVector::DotProduct(Seed - CenterLocal, VLocal));

	Out.Center = Ship.TransformPoint(MouthLocal);
	Out.Normal = Ship.TransformDirection(NormalLocal).GetSafeNormal();
	Out.TangentU = Ship.TransformDirection(ULocal).GetSafeNormal();
	Out.TangentV = Ship.TransformDirection(VLocal).GetSafeNormal();
	Out.HalfSize = FVector2D(HalfU, HalfV);
	return true;
}

bool FSimWorld::IsInsideHull(const FSimUnit& Ship, const FVector& WorldPoint)
{
	return Ship.Definition != nullptr && PointInAnyBox(*Ship.Definition, Ship.InverseTransformPoint(WorldPoint));
}

bool FSimWorld::ResolveBay(const FSimUnit& Ship, FResolvedBay& Out) const
{
	if (Ship.Definition == nullptr || !ResolveOpening(Ship, FName(TEXT("hangar")), Out.Mouth)) return false;
	// A bay needs open space behind the middle of its door. A hangar hardpoint on solid hull has no depth.
	const FShipDefinition& Definition = *Ship.Definition;
	const FVector MouthLocal = Ship.InverseTransformPoint(Out.Mouth.Center);
	const FVector InLocal = Ship.InverseTransformDirection(-Out.Mouth.Normal);
	constexpr double Step = 2.0;
	const double Max = FMath::Max3(Definition.LengthMeters, Definition.WidthMeters, Definition.HeightMeters);
	double Depth = 0.0;
	while (Depth < Max && !PointInAnyBox(Definition, MouthLocal + InLocal * (Depth + Step))) Depth += Step;
	Out.Depth = Depth;
	constexpr double MinBayDepth = 12.0;
	return Depth >= MinBayDepth && Depth < Max; // open all the way through is a gap, not a bay
}

bool FSimWorld::FindBerth(const FSimUnit& Craft, const FSimUnit& Target, FVector& OutSeatWorld, FQuat& OutSeatRotationWorld, bool bFarFromDoor) const
{
	// A bay room: a berth on its deck, see FindDeckBerth.
	if (Target.Definition != nullptr && Target.Definition->HangarBay.HasMouth())
	{
		FVector SeatLocal;
		FQuat RotationLocal;
		if (!FindDeckBerth(*this, Craft, Target, bFarFromDoor, nullptr, SeatLocal, RotationLocal)) return false;
		OutSeatWorld = Target.TransformPoint(SeatLocal);
		OutSeatRotationWorld = (Target.Rotation * RotationLocal).GetNormalized();
		return true;
	}

	FResolvedOpening Opening;
	if (!ResolveOpening(Target, FName(TEXT("hangar")), Opening)) return false;

	// Berths sit on the bay floor, nose in, level with the ship. The door's centre is mid-height, so drop by its half
	// height and lift the craft onto the floor. Berths are spread along the other door axis.
	const double HalfH = Craft.Definition ? Craft.Definition->HeightMeters * 0.5 : 2.0;
	const FVector ShipUp = Target.Up();
	const bool bUIsVert = FMath::Abs(FVector::DotProduct(Opening.TangentU, ShipUp)) > FMath::Abs(FVector::DotProduct(Opening.TangentV, ShipUp));
	const double VertHalf = bUIsVert ? Opening.HalfSize.X : Opening.HalfSize.Y;
	const double AcrossHalf = bUIsVert ? Opening.HalfSize.Y : Opening.HalfSize.X;
	const FVector Across = bUIsVert ? Opening.TangentV : Opening.TangentU; // the wide, level door axis
	const FVector Inward = -Opening.Normal;
	const FVector FloorMouth = Opening.Center - ShipUp * VertHalf + ShipUp * (HalfH + 2.0); // on the floor below the door's centre

	const FVector Flat = FVector::VectorPlaneProject(Inward, ShipUp).GetSafeNormal();
	OutSeatRotationWorld = FRotationMatrix::MakeFromXZ(Flat.IsNearlyZero() ? Target.Forward() : Flat, ShipUp).ToQuat();

	// Pick the spot furthest from any craft already in the bay, so we never land on top of one. Spots inside a wall are
	// skipped. An empty bay keeps the centre berth.
	const double Depths[3] = { 40.0, 70.0, 100.0 };
	const double AcrossFracs[5] = { 0.0, 0.55, -0.55, 0.85, -0.85 };
	FVector Best = FloorMouth + Inward * 45.0;
	double BestClear = -1.0;
	for (double D : Depths)
	{
		for (double AF : AcrossFracs)
		{
			const FVector Cand = FloorMouth + Inward * D + Across * (AF * AcrossHalf);
			if (PointInAnyBox(*Target.Definition, Target.InverseTransformPoint(Cand))) continue; // inside a wall, floor or roof
			double Nearest = TNumericLimits<double>::Max();
			for (const FSimUnit* Unit : GetUnits())
			{
				if (Unit == nullptr || Unit == &Craft || Unit == &Target || !Unit->IsAlive()) continue;
				Nearest = FMath::Min(Nearest, FVector::Distance(Unit->Position, Cand) - static_cast<double>(Unit->BoundingRadius()));
			}
			if (Nearest > BestClear) { BestClear = Nearest; Best = Cand; }
		}
	}
	OutSeatWorld = Best;
	return true;
}

FSimUnit* FSimWorld::LaunchBoardingCraft(FSimUnit& Carrier, FSimUnit& Target)
{
	if (!Carrier.IsAlive() || Carrier.Hangar == nullptr || !Carrier.Hangar->IsOperational()) return nullptr;
	if (!IsBoardable(Target) || Target.FactionId == Carrier.FactionId) return nullptr;
	const FShipDefinition* TransportDefinition = Content.Find<FShipDefinition>(TEXT("ship.transport.shuttle"));
	if (TransportDefinition == nullptr) return nullptr;

	// From a real bay the shuttle starts inside on a launch lane and is flung out through the door. Without a bay it
	// appears just off the hangar hardpoint.
	FSimUnit* Craft = GetDeckTransport(Carrier);
	TArray<FVector> Starts, Exits;
	FQuat LaneRotation;
	if (Craft != nullptr && BeginTakeOff(*Craft, Carrier, 0, 0.f))
	{
		// The transport parked on the deck flies out through the door.
	}
	else if (Carrier.Hangar->GetLaunchLanes(*TransportDefinition, 1, Starts, Exits, LaneRotation))
	{
		Craft = SpawnUnit(*TransportDefinition, Carrier.FactionId, Starts[0], LaneRotation);
		if (Craft != nullptr) Carrier.Hangar->BeginCatapult(*Craft, Starts[0], Exits[0], LaneRotation);
	}
	else
	{
		FVector Position, Direction;
		Carrier.Hangar->GetLaunchPose(Position, Direction);
		const FQuat Rotation = Direction.IsNearlyZero() ? Carrier.Rotation : FRotationMatrix::MakeFromX(Direction).ToQuat();
		Craft = SpawnUnit(*TransportDefinition, Carrier.FactionId, Position, Rotation);
	}
	if (Craft == nullptr) return nullptr;
	const int32 Party = TransportDefinition->BoardingPartySize > 0 ? TransportDefinition->BoardingPartySize : 1;
	BoardingRuns.Add({ Craft->Id, Target.Id, Carrier.FactionId, Party });
	return Craft;
}

bool FSimWorld::HasBoardingRunInFlight(FName Faction) const
{
	for (const FBoardingRun& Run : BoardingRuns) { if (Run.Faction == Faction) return true; }
	return false;
}

bool FSimWorld::IsBoardingCraftOnFinalApproach(FSimEntityId CraftId, FSimEntityId TargetId) const
{
	for (const FBoardingRun& Run : BoardingRuns) { if (Run.CraftId == CraftId && Run.TargetId == TargetId) return Run.bFinalApproach; }
	return false;
}

void FSimWorld::StepBoardingRuns(float DeltaTime)
{
	for (int32 i = BoardingRuns.Num() - 1; i >= 0; --i)
	{
		FBoardingRun& Run = BoardingRuns[i];
		FSimUnit* Craft = FindUnit(Run.CraftId);
		if (Craft == nullptr || !Craft->IsAlive()) { BoardingRuns.RemoveAt(i); continue; } // shot down or gone
		FSimUnit* Target = FindUnit(Run.TargetId);
		if (Target == nullptr || !IsBoardable(*Target) || Target->FactionId == Run.Faction)
		{
			DespawnUnit(*Craft); // the target died, lost its hangar or is already ours
			BoardingRuns.RemoveAt(i);
			continue;
		}

		// Landed in the bay: the party gets out and the shuttle stays parked, so the player sees it land and the troops
		// come out.
		if (Craft->IsDocked())
		{
			BoardShip(Target->Id, Run.Faction, Run.PartySize, /*bPossessFirstBoarder*/ false); // an AI party never takes the player's view
			Craft->UnloadBoardingParty();
			BoardingRuns.RemoveAt(i);
			continue;
		}
		if (Craft->DockPhase == FSimUnit::EDock::Landing) continue; // StepDocking is setting it down

		// The craft flies in through the bay's door and lands, never through the hull:
		//   The planner routes it around the hull to a staging point in front of the door;
		//   It flies straight in through the door - avoidance relaxed for the target, the hull still solid;
		//   Once inside the opening it starts the same set-down the player uses, then the party gets out.
		FResolvedOpening Opening;
		if (!ResolveOpening(*Target, FName(TEXT("hangar")), Opening)) { DespawnUnit(*Craft); BoardingRuns.RemoveAt(i); continue; }
		const FVector Dock = Opening.Center;
		const FVector OpenDirection = Opening.Normal;
		const FVector Stage = Dock + OpenDirection * (Target->BoundingRadius() + 120.0); // in front of the door, clear of the hull
		FVector BerthSeat;
		FQuat BerthRotation;
		const bool bHasBerth = FindBerth(*Craft, *Target, BerthSeat, BerthRotation); // the berth inside the bay

		if (!Run.bFinalApproach && FVector::Distance(Craft->Position, Stage) <= 80.0) Run.bFinalApproach = true; // reached the staging point

		// At the door, inside its rectangle and lined up: start the set-down.
		if (Run.bFinalApproach && bHasBerth)
		{
			const FVector FromMouth = Craft->Position - Dock;
			const double Along = FVector::DotProduct(FromMouth, OpenDirection); // + outside, - inside
			const double LatU = FMath::Abs(FVector::DotProduct(FromMouth, Opening.TangentU)); // offset across one door axis
			const double LatV = FMath::Abs(FVector::DotProduct(FromMouth, Opening.TangentV)); // and the other
			// The whole craft has to fit the door, not just its centre, or its wings clip the frame.
			const double L = Craft->Definition ? Craft->Definition->LengthMeters : 12.0;
			const double W = Craft->Definition ? Craft->Definition->WidthMeters : 10.0;
			const double H = Craft->Definition ? Craft->Definition->HeightMeters : 4.0;
			auto HalfAcross = [&](const FVector& Axis)
			{
				return 0.5 * (FMath::Abs(FVector::DotProduct(Axis, Craft->Forward())) * L + FMath::Abs(FVector::DotProduct(Axis, Craft->Right())) * W
				            + FMath::Abs(FVector::DotProduct(Axis, Craft->Up())) * H);
			};
			// Into a belly room it levels outside under the door, so what has to fit is its level footprint, centred.
			const bool bBellyRoom = Target->Definition->HangarBay.HasMouth() && Target->Definition->HangarBay.OpenAxis() == 2;
			auto SeatedHalfAcross = [&](const FVector& Axis)
			{
				return 0.5 * (FMath::Abs(FVector::DotProduct(Axis, BerthRotation.GetForwardVector())) * L + FMath::Abs(FVector::DotProduct(Axis, BerthRotation.GetRightVector())) * W
				            + FMath::Abs(FVector::DotProduct(Axis, BerthRotation.GetUpVector())) * H);
			};
			const bool bFits = bBellyRoom
				? (LatU < Opening.HalfSize.X && LatV < Opening.HalfSize.Y && SeatedHalfAcross(Opening.TangentU) < Opening.HalfSize.X - 0.5 && SeatedHalfAcross(Opening.TangentV) < Opening.HalfSize.Y - 0.5)
				: (LatU + HalfAcross(Opening.TangentU) < Opening.HalfSize.X - 0.5 && LatV + HalfAcross(Opening.TangentV) < Opening.HalfSize.Y - 0.5);
			const double Clear = static_cast<double>(Craft->BoundingRadius()) + 4.0;
			const bool bInPlace = bBellyRoom ? (Along > Clear && Along < Clear + 60.0) : (Along < 60.0 && Along > -40.0);
			if (bInPlace && bFits)
			{
				BeginBayLanding(*Craft, *Target, BerthSeat, BerthRotation);
				continue;
			}
		}

		if (Run.bFinalApproach)
		{
			// Fly straight through the door at its centre height so it stays clear of the floor and roof. Once it's through,
			// the set-down brings it onto the berth. Into a belly room it hovers just below the door instead.
			const bool bBellyRoom = Target->Definition->HangarBay.HasMouth() && Target->Definition->HangarBay.OpenAxis() == 2;
			Craft->Navigator.SetDestination(bBellyRoom ? Dock + OpenDirection * (static_cast<double>(Craft->BoundingRadius()) + 20.0) : Dock - OpenDirection * 30.0);
			// Drop the approach plan so RevalidatePlan doesn't pull it back out to the staging point.
			Craft->Navigator.ClearPlan();
		}
		else
		{
			// Still outside: route around the hull to the staging point.
			PlanAndSetDestination(*Craft, Stage);
		}
	}
}

bool FSimWorld::IsLaunchingFromOrDockingWith(const FSimUnit& Craft, const FSimUnit& Other)
{
	const FSimSquadron* Squadron = Craft.Squadron;
	if (Squadron == nullptr || Squadron->Carrier() != &Other) return false;
	// A carrier with a real bay needs no exemption: its craft go in and out through the door. Only a carrier without one
	// lets its own squadrons pass through its hull.
	if (Squadron->Hangar != nullptr && Squadron->Hangar->HasBay()) return false;
	return Squadron->GetState() == ESquadronState::Launching || Squadron->GetState() == ESquadronState::ReturnToHangar;
}

bool FSimWorld::IsOnHangarFinal(const FSimUnit& Craft, const FSimUnit& Other)
{
	const FSimSquadron* Squadron = Craft.Squadron;
	if (Squadron == nullptr || Squadron->Carrier() != &Other || Squadron->GetState() != ESquadronState::ReturnToHangar || Squadron->Hangar == nullptr) return false;
	return Squadron->Hangar->IsOnFinal(Craft.Position);
}

void FSimWorld::BeginBayLanding(FSimUnit& Craft, const FSimUnit& Target, const FVector& SeatWorld, const FQuat& SeatRotationWorld)
{
	Craft.DockShipId = Target.Id;
	Craft.DockSeatLocal = Target.InverseTransformPoint(SeatWorld);
	Craft.DockSeatRotation = (Target.Rotation.Inverse() * SeatRotationWorld).GetNormalized();
	Craft.DockStartPosition = Craft.Position;
	Craft.DockStartRotation = Craft.Rotation;
	Craft.DockLandProgress = 0.f;
	Craft.bDockVia = BerthVia(Target, Craft.DockSeatLocal, Craft.DockViaLocal);
	Craft.DockPhase = FSimUnit::EDock::Landing;
	Craft.Motor.Stop();
}

bool FSimWorld::FitsThroughDoor(const FShipDefinition& Craft, const FHangarBay& Bay)
{
	FQuat Rotation;
	return DoorPassRotation(Craft, Bay, Rotation);
}

bool FSimWorld::BeginTakeOff(FSimUnit& Craft, const FSimUnit& Carrier, int32 Lane, float Delay)
{
	if (Carrier.Definition == nullptr || Craft.Definition == nullptr) return false;
	const FHangarBay& Bay = Carrier.Definition->HangarBay;
	FQuat Exit;
	if (!DoorPassRotation(*Craft.Definition, Bay, Exit)) return false;
	const int32 OpenAxis = Bay.OpenAxis();
	const double Sign = Bay.OpenSign();

	// Everything in the carrier's frame.
	const FVector Seat = Carrier.InverseTransformPoint(Craft.Position);
	const FQuat SeatRotation = (Carrier.Rotation.Inverse() * Craft.Rotation).GetNormalized();
	// Through the floor or roof it keeps the way it is parked, facing the hole, if the door fits it that way: either end
	// first, and lengthwise or across.
	if (OpenAxis == 2)
	{
		const double HalfL = Craft.Definition->LengthMeters * 0.5, HalfW = Craft.Definition->WidthMeters * 0.5;
		TArray<FQuat> Fits;
		if (HalfL + 1.0 <= Bay.MouthHalfExtent.X && HalfW + 1.0 <= Bay.MouthHalfExtent.Y) Fits.Add(FQuat::Identity);
		if (HalfL + 1.0 <= Bay.MouthHalfExtent.Y && HalfW + 1.0 <= Bay.MouthHalfExtent.X) Fits.Add(FQuat(FVector::ZAxisVector, UE_DOUBLE_HALF_PI));
		for (int32 k = 0, N = Fits.Num(); k < N; ++k) Fits.Add((FQuat(FVector::ZAxisVector, UE_DOUBLE_PI) * Fits[k]).GetNormalized());
		for (const FQuat& Candidate : Fits)
		{
			if (SeatRotation.AngularDistance(Candidate) < SeatRotation.AngularDistance(Exit)) Exit = Candidate;
		}
	}
	const FVector HalfSize = Exit.RotateVector(FVector(Craft.Definition->LengthMeters, Craft.Definition->WidthMeters, Craft.Definition->HeightMeters) * 0.5).GetAbs();
	const FVector Door = Bay.MouthAxisCenter(); // the door on the room's face
	const FVector Outside = Bay.MouthCenterLocal(); // where it meets the outside of the hull
	const double Floor = Bay.Center.Z - Bay.HalfExtent.Z, Ceiling = Bay.Center.Z + Bay.HalfExtent.Z;

	TArray<FVector> Path;
	Path.Add(Seat);
	if (OpenAxis == 2)
	{
		// Through the floor or the roof: up clear of whatever else is parked, across to its lane over the hole, then
		// straight out.
		double Tallest = 0.0;
		for (const FSimUnit* Other : Active)
		{
			if (Other != &Craft && Other->IsAlive() && Other->DockShipId == Carrier.Id && Other->IsDocked() && Other->Definition)
			{
				Tallest = FMath::Max(Tallest, static_cast<double>(Other->Definition->HeightMeters));
			}
		}
		const double Lift = FMath::Min(Ceiling - HalfSize.Z - 1.0, Floor + FMath::Max(HalfSize.Z + 2.0, Tallest + HalfSize.Z + 2.0));
		FVector OverDoor = Door;
		OverDoor.Z = Lift;
		// Spread a flight across the door's wider side.
		const int32 Across = Bay.MouthHalfExtent.X - HalfSize.X >= Bay.MouthHalfExtent.Y - HalfSize.Y ? 0 : 1;
		OverDoor[Across] += LaneOffset(Lane, HalfSize[Across], Bay.MouthHalfExtent[Across]);
		Path.Add(FVector(Seat.X, Seat.Y, FMath::Max(Lift, Seat.Z)));
		Path.Add(OverDoor);
		FVector Out = OverDoor;
		Out.Z = Outside.Z + Sign * (HalfSize.Z + 20.0); // well clear of whatever hangs below the hull round the door
		Path.Add(Out);
	}
	else
	{
		// Through a side door: up off the deck to a height that clears the door frame, across to its lane in front of the
		// door, then straight out.
		const int32 Across = OpenAxis == 0 ? 1 : 0;
		const double Low = Door.Z - Bay.MouthHalfExtent.Z + HalfSize.Z + 0.5, High = Door.Z + Bay.MouthHalfExtent.Z - HalfSize.Z - 0.5;
		const double Height = Low <= High ? FMath::Clamp(Seat.Z + 1.0, Low, High) : Door.Z;
		FVector Lifted = Seat;
		Lifted.Z = FMath::Max(Height, Seat.Z);
		Path.Add(Lifted);
		FVector Lined = Lifted;
		Lined.Z = Height;
		// Straight out if its berth lines up with the door. Otherwise along to its lane in front of it first.
		const double DoorRoom = Bay.MouthHalfExtent[Across] - HalfSize[Across] - 1.5;
		if (FMath::Abs(Seat[Across] - Door[Across]) > DoorRoom) Lined[Across] = Door[Across] + LaneOffset(Lane, HalfSize[Across], Bay.MouthHalfExtent[Across]);
		if (SeatRotation.AngularDistance(Exit) > FMath::DegreesToRadians(5.0))
		{
			// It has to turn round: first out from the walls into open floor, where it turns on its way to its lane.
			const double Swing = 0.5 * FMath::Sqrt(FMath::Square(Craft.Definition->LengthMeters) + FMath::Square(Craft.Definition->WidthMeters)) + 1.0;
			FVector Open = Lifted;
			for (const int32 Axis : { 0, 1 })
			{
				const double Room = FMath::Max(0.0, Bay.HalfExtent[Axis] - Swing);
				Open[Axis] = FMath::Clamp(Open[Axis], Bay.Center[Axis] - Room, Bay.Center[Axis] + Room);
			}
			Lined[OpenAxis] = Open[OpenAxis];
			Path.Add(Open);
		}
		FVector Out = Lined;
		Out[OpenAxis] = Outside[OpenAxis] + Sign * (HalfSize[OpenAxis] + 10.0);
		Path.Add(Lined);
		Path.Add(Out);
	}

	// No zero-length legs - a berth already lined up with the door, or already at the right height.
	for (int32 k = Path.Num() - 1; k > 0; --k)
	{
		if (FVector::DistSquared(Path[k], Path[k - 1]) < 0.01) Path.RemoveAt(k);
	}
	double Total = 0.0;
	for (int32 k = 0; k + 1 < Path.Num(); ++k) Total += FVector::Distance(Path[k], Path[k + 1]);
	// It leaves the door at a good flying speed for its type.
	const double ExitSpeed = FMath::Clamp(0.5 * static_cast<double>(Craft.Definition->MaxSpeed), 25.0, 70.0);
	Craft.DockShipId = Carrier.Id;
	Craft.DockSeatLocal = Seat;
	Craft.DockSeatRotation = SeatRotation;
	Craft.DockExitRotation = Exit;
	Craft.DockPathLocal = MoveTemp(Path);
	Craft.DockWaitSeconds = FMath::Max(0.f, Delay);
	Craft.DockLandProgress = 0.f;
	Craft.DockCatapultSeconds = static_cast<float>(FMath::Max(1.0, 2.0 * Total / ExitSpeed));
	Craft.DockPhase = FSimUnit::EDock::TakeOff;
	Craft.Motor.Stop();
	return true;
}

FSimUnit* FSimWorld::ParkCraft(FSimUnit& Ship, const FShipDefinition& CraftDefinition, bool bFarFromDoor)
{
	if (Ship.Definition == nullptr || !Ship.Definition->HangarBay.HasMouth()) return nullptr;
	// Made on the ship's own spot so the berth search can size it, then set on its berth.
	FSimUnit* Craft = SpawnUnit(CraftDefinition, Ship.FactionId, Ship.Position, Ship.Rotation);
	if (Craft == nullptr) return nullptr;
	// Parked facing the way it will leave, so it never has to turn round on a crowded deck.
	FQuat Leaving;
	const bool bCanLeave = DoorPassRotation(CraftDefinition, Ship.Definition->HangarBay, Leaving);
	FVector SeatLocal;
	FQuat RotationLocal;
	if (!FindDeckBerth(*this, *Craft, Ship, bFarFromDoor, bCanLeave ? &Leaving : nullptr, SeatLocal, RotationLocal))
	{
		DespawnUnit(*Craft);
		return nullptr;
	}
	Craft->Position = Craft->PreviousPosition = Ship.TransformPoint(SeatLocal);
	Craft->Rotation = Craft->PreviousRotation = (Ship.Rotation * RotationLocal).GetNormalized();
	Craft->PopulationCost = 0; // part of the ship's complement, not the side's population
	Craft->DockTo(Ship, FSimUnit::EDock::Docked);
	return Craft;
}

namespace
{
	bool IsOnDeck(const FSimUnit* Craft, const FSimUnit& Ship)
	{
		return Craft != nullptr && Craft->IsAlive() && Craft->IsDocked() && Craft->DockShipId == Ship.Id;
	}
}

FSimUnit* FSimWorld::GetDeckTransport(const FSimUnit& Ship) const
{
	FSimUnit* Transport = FindUnit(Ship.DeckTransportId);
	return IsOnDeck(Transport, Ship) && !Transport->bIsPlayerControlled ? Transport : nullptr;
}

FSimUnit* FSimWorld::EnsureDeckTransport(FSimUnit& Ship)
{
	if (FSimUnit* Parked = FindUnit(Ship.DeckTransportId); IsOnDeck(Parked, Ship)) return Parked;
	if (!Ship.IsAlive() || Ship.Definition == nullptr || Ship.Definition->Interior == nullptr || !Ship.Definition->HangarBay.HasMouth()
		|| Ship.ArrivalPhase != EArrivalPhase::None)
	{
		return nullptr;
	}
	const FShipDefinition* Transport = Content.Find<FShipDefinition>(TEXT("ship.transport.shuttle"));
	if (Transport == nullptr || !FitsThroughDoor(*Transport, Ship.Definition->HangarBay)) return nullptr;
	// At the back of the bay, out of the way of the fighters launching.
	FSimUnit* Craft = ParkCraft(Ship, *Transport, /*bFarFromDoor*/ true);
	if (Craft == nullptr) return nullptr;
	Craft->LoadBoardingParty();
	Ship.DeckTransportId = Craft->Id;
	return Craft;
}

void FSimWorld::StepHangarDecks(float DeltaTime)
{
	// When the transport leaves, the hangar crew bring up another after a while.
	constexpr float RestockSeconds = 60.f;
	for (int32 i = 0; i < Active.Num(); ++i)
	{
		FSimUnit* Ship = Active[i];
		if (!Ship->IsAlive() || Ship->Definition == nullptr || Ship->Definition->Interior == nullptr || !Ship->Definition->HangarBay.HasMouth()
			|| Ship->ArrivalPhase != EArrivalPhase::None)
		{
			continue;
		}
		if (IsOnDeck(FindUnit(Ship->DeckTransportId), *Ship)) continue;
		if (Ship->DeckTransportId.IsValid())
		{
			Ship->DeckTransportId = FSimEntityId();
			Ship->DeckTransportCooldown = RestockSeconds;
		}
		if (Ship->DeckTransportCooldown > 0.f)
		{
			Ship->DeckTransportCooldown -= DeltaTime;
			continue;
		}
		if (EnsureDeckTransport(*Ship) == nullptr) Ship->DeckTransportCooldown = RestockSeconds; // no room on the deck: try again later
	}
}

FSimUnit* FSimWorld::SendLandingCraft(FSimUnit& Carrier, const FVector& GroundPoint)
{
	FSimUnit* Craft = GetDeckTransport(Carrier);
	if (Craft == nullptr || !BeginTakeOff(*Craft, Carrier, 0, 0.f)) return nullptr;
	Craft->SetFireStance(EFireStance::HoldFire);
	LandingRuns.Add({ Craft->Id, GroundPoint, Carrier.FactionId });
	return Craft;
}

bool FSimWorld::HasLandingRunInFlight(FName Faction) const
{
	return LandingRuns.ContainsByPredicate([Faction](const FLandingRun& Run) { return Run.Faction == Faction; });
}

void FSimWorld::StepLandingRuns(float DeltaTime)
{
	for (int32 i = LandingRuns.Num() - 1; i >= 0; --i)
	{
		const FLandingRun Run = LandingRuns[i];
		FSimUnit* Craft = FindUnit(Run.CraftId);
		if (Craft == nullptr || !Craft->IsAlive() || Craft->FactionId != Run.Faction || !SpaceFrame.HasFrameBody())
		{
			LandingRuns.RemoveAt(i); // shot down or taken
			continue;
		}
		// Still leaving its carrier, or setting down.
		if (Craft->DockPhase == FSimUnit::EDock::TakeOff || Craft->DockPhase == FSimUnit::EDock::Landing) continue;
		if (Craft->IsDocked() && Craft->IsGroundDock())
		{
			// Down: the squad gets out and goes for the objective.
			const int32 Party = Craft->Definition && Craft->Definition->BoardingPartySize > 0 ? Craft->Definition->BoardingPartySize : 1;
			if (FInteriorWorld* Site = DisembarkOnSurface(*Craft, Run.Faction, Party, /*bPossessFirst*/ false)) Site->OrderFaction(Run.Faction, EInteriorBehaviour::Assault);
			LandingRuns.RemoveAt(i);
			continue;
		}
		if (Craft->IsDockingOrDocked()) continue;

		// Fly to a point high over the spot, ships keep well clear of the ground on their own, then set down from there in one
		// steady descent.
		const FCelestialBody& Body = SpaceFrame.GetPrimary();
		const FVector Up = (Run.GroundPoint - Body.Position).GetSafeNormal();
		const FVector Ground = Body.Position + Up * Body.Radius;
		const FVector Above = Ground + Up * 600.0;
		if (FVector::Distance(Craft->Position, Above) > 250.0)
		{
			PlanAndSetDestination(*Craft, Above);
			continue;
		}
		const double Half = Craft->Definition ? Craft->Definition->HeightMeters * 0.5 : 2.0;
		const FVector Seat = Ground + Up * Half;
		Craft->Navigator.Stop();
		Craft->DockShipId = FSimEntityId();
		Craft->DockSeatLocal = Seat;
		Craft->DockSeatRotation = SpaceFrame.TangentFrame(Seat, Craft->Forward());
		Craft->DockStartPosition = Craft->Position;
		Craft->DockStartRotation = Craft->Rotation;
		Craft->DockLandProgress = 0.f;
		Craft->bDockVia = false;
		Craft->DockPhase = FSimUnit::EDock::Landing;
		Craft->Motor.Stop();
	}
}
