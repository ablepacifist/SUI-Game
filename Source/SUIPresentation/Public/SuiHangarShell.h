#pragma once

#include "CoreMinimal.h"

struct FHangarBay;

/** One flat piece of a hangar's walls, floor or roof: a thin box in ship-local metres. */
struct FSuiHangarPanel
{
	FVector Center = FVector::ZeroVector;
	FVector Size = FVector::ZeroVector;
	bool bFloor = false;
};

/** The drawn inside of a hangar bay, built from the same room and door the physics carves out of the hull, so what is seen
 *  from outside, what is walked in aboard and what is solid are one place. */
namespace SuiHangarShell
{
	/** The room's floor, roof and walls with the door cut out, bRoom, and the walls of the shaft from the door out through
	 *  the hull, bShaft. Panels sit just outside the room, so its inside is open. */
	SUIPRESENTATION_API void Build(const FHangarBay& Bay, bool bRoom, bool bShaft, TArray<FSuiHangarPanel>& Out);
	/** The boxes the hull is cut away inside, so the bay can be seen from outside: the room, and the door shaft out a
	 *  little past the hull. Ship-local metres. The shaft is invalid for a bay without a door. */
	SUIPRESENTATION_API void CutBoxes(const FHangarBay& Bay, FBox& OutRoom, FBox& OutShaft);
}
