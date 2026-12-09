#pragma once

#include "CoreMinimal.h"

class FSimUnit;
class FSimWorld;
struct FFormationDefinition;

/** Slot offsets for a group in the formation's frame, leader at 0. Default is a wedge spaced by the largest ship,
 *  staggered a little vertically. A formation definition can replace the shape. */
namespace FormationLayout
{
	/** Spacing between neighbouring ships, largest size plus room to manoeuvre. */
	SUISIM_API double Spacing(const TArray<FSimUnit*>& Members);
	/** Offsets for slots 0..Count-1, slot 0 = leader at the origin. */
	SUISIM_API void Offsets(int32 Count, double Spacing, const FFormationDefinition* Shape, TArray<FVector>& Into);
	/** Matches followers to slots in order of their sideways position so paths don't cross. Ties break by id. */
	SUISIM_API void AssignSlots(const TArray<FSimUnit*>& Followers, const TArray<FVector>& WorldSlots, const FVector& Right, const FVector& Origin, TArray<FSimUnit*>& SlotOwners);
}

/**
 * Ships ordered to move together. The biggest leads. The others fly to slots around the destination, keep the
 * leader's up on the way, match speeds to arrive together and turn to the same final heading. A new order to a member
 * takes it out of the group. A dead leader is replaced.
 */
class SUISIM_API FFleetGroupSystem
{
public:
	struct FGroup
	{
		int32 Id = 0;
		/** [0] = leader. */
		TArray<FSimUnit*> Members;
		FVector Destination = FVector::ZeroVector;
		FQuat ArrivalRotation = FQuat::Identity;
		FSimUnit* Leader() const { return Members.Num() > 0 ? Members[0] : nullptr; }
	};

	explicit FFleetGroupSystem(FSimWorld& InWorld) : World(InWorld) {}
	FFleetGroupSystem(const FFleetGroupSystem&) = delete;
	FFleetGroupSystem& operator=(const FFleetGroupSystem&) = delete;

	void Reset();
	const TArray<TUniquePtr<FGroup>>& GetGroups() const { return Groups; }
	FGroup* GroupOf(const FSimUnit* Unit) const;
	/** Takes a ship out of its group - its own order, possession, death. */
	void Remove(FSimUnit* Unit);
	/** Orders ships to move together. A single ship gets a plain move. Small craft are left out. */
	FGroup* Issue(const TArray<FSimUnit*>& Units, const FVector& Destination, bool bQueued, const FFormationDefinition* Shape = nullptr);
	/** Once per tick: drops dead or possessed members and finished groups. */
	void SimStep();

private:
	void AssignAndFly(FGroup& Group, bool bQueued, const FFormationDefinition* Shape);
	static void Repoint(FGroup& Group);
	static bool LeadsBefore(const FSimUnit& A, const FSimUnit& B);

	FSimWorld& World;
	TArray<TUniquePtr<FGroup>> Groups;
	int32 NextId = 0;
};
