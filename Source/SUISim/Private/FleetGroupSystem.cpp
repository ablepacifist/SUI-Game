#include "FleetGroupSystem.h"
#include "SimUnit.h"
#include "SimWorld.h"
#include "SphereMath.h"

// --- Layout ---

double FormationLayout::Spacing(const TArray<FSimUnit*>& Members)
{
	double Largest = 20.0;
	for (const FSimUnit* Member : Members)
	{
		if (Member != nullptr && Member->Definition != nullptr) Largest = FMath::Max(Largest, static_cast<double>(FMath::Max(Member->Definition->LengthMeters, Member->Definition->WidthMeters)));
	}
	return Largest * 1.25;
}

void FormationLayout::Offsets(int32 Count, double InSpacing, const FFormationDefinition* Shape, TArray<FVector>& Into)
{
	Into.Reset();
	Into.Add(FVector::ZeroVector);
	if (Shape != nullptr && Shape->SlotOffsets.Num() > 0)
	{
		const double Unit = FMath::Max(1.0, Shape->GetOffset(1).Size());
		for (int32 i = 1; i < Count; ++i) Into.Add(Shape->GetOffset(i) * (InSpacing / Unit));
		return;
	}
	for (int32 i = 1; i < Count; ++i)
	{
		const int32 Row = (i + 1) / 2;
		const double Side = (i % 2 == 1) ? 1.0 : -1.0;
		// Back along -X, out to the side along Y, staggered up/down along Z.
		Into.Add(FVector(-Row * InSpacing * 0.8, Side * Row * InSpacing, Side * Row * InSpacing * 0.15));
	}
}

void FormationLayout::AssignSlots(const TArray<FSimUnit*>& Followers, const TArray<FVector>& WorldSlots, const FVector& Right, const FVector& Origin, TArray<FSimUnit*>& SlotOwners)
{
	const int32 Count = FMath::Min(Followers.Num(), WorldSlots.Num() - 1);
	TArray<int32> UnitOrder, SlotOrder;
	for (int32 i = 0; i < Count; ++i)
	{
		UnitOrder.Add(i);
		SlotOrder.Add(i + 1);
	}
	UnitOrder.StableSort([&](int32 A, int32 B)
	{
		const double Da = FVector::DotProduct(Followers[A]->Position - Origin, Right);
		const double Db = FVector::DotProduct(Followers[B]->Position - Origin, Right);
		return Da != Db ? Da < Db : Followers[A]->Id.Value < Followers[B]->Id.Value;
	});
	SlotOrder.StableSort([&](int32 A, int32 B)
	{
		const double Da = FVector::DotProduct(WorldSlots[A] - Origin, Right);
		const double Db = FVector::DotProduct(WorldSlots[B] - Origin, Right);
		return Da != Db ? Da < Db : A < B;
	});
	for (int32 i = 0; i < Count; ++i) SlotOwners[SlotOrder[i]] = Followers[UnitOrder[i]];
}

// --- Groups ---

void FFleetGroupSystem::Reset()
{
	Groups.Reset();
	NextId = 0;
}

FFleetGroupSystem::FGroup* FFleetGroupSystem::GroupOf(const FSimUnit* Unit) const
{
	for (const TUniquePtr<FGroup>& Group : Groups)
	{
		if (Group->Members.Contains(Unit)) return Group.Get();
	}
	return nullptr;
}

void FFleetGroupSystem::Remove(FSimUnit* Unit)
{
	for (int32 g = Groups.Num() - 1; g >= 0; --g)
	{
		FGroup& Group = *Groups[g];
		if (Group.Members.Remove(Unit) == 0) continue;
		if (Group.Members.Num() <= 1)
		{
			if (Group.Members.Num() == 1) Group.Members[0]->Navigator.SetSpeedCap(0.f);
			Groups.RemoveAt(g);
		}
		else
		{
			Repoint(Group);
		}
	}
}

bool FFleetGroupSystem::LeadsBefore(const FSimUnit& A, const FSimUnit& B)
{
	// The biggest ship leads: class, then length. Ties by id.
	if (A.Definition->ShipClass != B.Definition->ShipClass) return A.Definition->ShipClass > B.Definition->ShipClass;
	if (A.Definition->LengthMeters != B.Definition->LengthMeters) return A.Definition->LengthMeters > B.Definition->LengthMeters;
	return A.Id.Value < B.Id.Value;
}

FFleetGroupSystem::FGroup* FFleetGroupSystem::Issue(const TArray<FSimUnit*>& Units, const FVector& InDestination, bool bQueued, const FFormationDefinition* Shape)
{
	TArray<FSimUnit*> Members;
	for (FSimUnit* Unit : Units)
	{
		if (Unit == nullptr || !Unit->IsAlive() || Unit->bIsPlayerControlled || Unit->Definition == nullptr) continue;
		if (SuiSim::IsSmallCraft(Unit->Definition->ShipClass) || Unit->IsStructure() || Members.Contains(Unit)) continue;
		Members.Add(Unit);
	}
	for (FSimUnit* Member : Members) Remove(Member);
	if (Members.Num() == 0) return nullptr;

	const FVector Destination = World.BattleSpace.ClampToShell(InDestination);
	if (Members.Num() == 1)
	{
		Members[0]->Navigator.SetDestination(Destination, bQueued);
		return nullptr;
	}

	Members.StableSort([](const FSimUnit& A, const FSimUnit& B) { return LeadsBefore(A, B); });
	TUniquePtr<FGroup> NewGroup = MakeUnique<FGroup>();
	NewGroup->Id = ++NextId;
	NewGroup->Destination = Destination;
	NewGroup->Members = Members;
	FGroup& Group = *NewGroup;
	Groups.Add(MoveTemp(NewGroup));

	FSimUnit* Leader = Group.Leader();
	FVector Centre = FVector::ZeroVector;
	for (const FSimUnit* Member : Members) Centre += Member->Position;
	Centre /= Members.Num();

	// Final heading: the direction of travel where the group arrives. Final up: the leader's.
	const FSpaceFrame& Frame = World.SpaceFrame;
	FVector Heading = Frame.HasFrameBody() ? -Frame.TangentToward(Destination, Centre) : Destination - Centre;
	if (Heading.SizeSquared() < 1e-4) Heading = Leader->Forward();
	Group.ArrivalRotation = SphereMath::SafeLookRotation(Heading, Leader->Up());

	AssignAndFly(Group, bQueued, Shape);
	return &Group;
}

void FFleetGroupSystem::AssignAndFly(FGroup& Group, bool bQueued, const FFormationDefinition* Shape)
{
	const TArray<FSimUnit*>& Members = Group.Members;
	FSimUnit* Leader = Group.Leader();
	TArray<FVector> Offsets;
	FormationLayout::Offsets(Members.Num(), FormationLayout::Spacing(Members), Shape, Offsets);
	TArray<FVector> Slots;
	for (const FVector& O : Offsets) Slots.Add(World.BattleSpace.ClampToShell(Group.Destination + Group.ArrivalRotation.RotateVector(O)));

	TArray<FSimUnit*> Owners;
	Owners.SetNumZeroed(Members.Num());
	Owners[0] = Leader;
	TArray<FSimUnit*> Followers(Members.GetData() + 1, Members.Num() - 1);
	FormationLayout::AssignSlots(Followers, Slots, Group.ArrivalRotation.GetRightVector(), Group.Destination, Owners);

	// Speeds matched so everyone arrives together: no faster than the slowest ship, scaled by distance.
	double Slowest = TNumericLimits<double>::Max();
	for (const FSimUnit* Member : Members) Slowest = FMath::Min(Slowest, static_cast<double>(Member->Definition->MaxSpeed));
	Slowest *= 0.95;
	double LongestTime = 0.0;
	for (int32 i = 0; i < Owners.Num(); ++i)
	{
		if (Owners[i] == nullptr) continue;
		LongestTime = FMath::Max(LongestTime, FVector::Distance(Owners[i]->Position, Slots[i]) / FMath::Max(1.0, Slowest));
	}

	for (int32 i = 0; i < Owners.Num(); ++i)
	{
		FSimUnit* Unit = Owners[i];
		if (Unit == nullptr) continue;
		Unit->Navigator.SetDestination(Slots[i], bQueued); // clears any old group settings
		if (Unit != Leader) Unit->Navigator.FollowUpOf(Leader);
		Unit->Navigator.SetArrival(Group.ArrivalRotation);
		const double Distance = FVector::Distance(Unit->Position, Slots[i]);
		const double Cap = LongestTime > 0.1 ? FMath::Clamp(Distance / LongestTime, Slowest * 0.5, Slowest) : Slowest;
		Unit->Navigator.SetSpeedCap(static_cast<float>(Cap));
	}
}

void FFleetGroupSystem::Repoint(FGroup& Group)
{
	Group.Members.StableSort([](const FSimUnit& A, const FSimUnit& B) { return LeadsBefore(A, B); });
	FSimUnit* Leader = Group.Leader();
	for (int32 i = 1; i < Group.Members.Num(); ++i)
	{
		FShipNavigator& Nav = Group.Members[i]->Navigator;
		if (Nav.HasDestination() || Nav.IsAligning()) Nav.FollowUpOf(Leader);
	}
}

void FFleetGroupSystem::SimStep()
{
	for (int32 g = Groups.Num() - 1; g >= 0; --g)
	{
		FGroup& Group = *Groups[g];
		bool bChanged = false;
		for (int32 i = Group.Members.Num() - 1; i >= 0; --i)
		{
			const FSimUnit* Unit = Group.Members[i];
			if (Unit == nullptr || !Unit->IsAlive() || Unit->bIsPlayerControlled)
			{
				Group.Members.RemoveAt(i);
				bChanged = true;
			}
		}
		if (Group.Members.Num() <= 1)
		{
			if (Group.Members.Num() == 1) Group.Members[0]->Navigator.SetSpeedCap(0.f);
			Groups.RemoveAt(g);
			continue;
		}
		if (bChanged) Repoint(Group);

		bool bAnyMoving = false;
		for (const FSimUnit* Member : Group.Members)
		{
			if (Member->Navigator.HasDestination() || Member->Navigator.IsAligning())
			{
				bAnyMoving = true;
				break;
			}
		}
		if (!bAnyMoving) Groups.RemoveAt(g); // everyone arrived and aligned
	}
}
