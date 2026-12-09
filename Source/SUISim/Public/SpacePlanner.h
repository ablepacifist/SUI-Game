#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"

class FSimWorld;
class FSimUnit;

/**
 * Routing in open space: fly straight when the line is clear, otherwise build a small graph of waypoints around the
 * capital hulls in the way and search it for a route. Small craft are left to avoidance and contacts, and planets to
 * the navigator's great-circle routing.
 */
class SUISIM_API FSpacePlanner
{
public:
	/** Fills OutWaypoints, ending at Goal, with a route whose legs clear every obstacle. Just {Goal} when the line is
	 *  clear or no route was found. */
	static void PlanPath(const FSimWorld& World, const FSimUnit& Unit, const FVector& Goal, double Clearance, TArray<FVector>& OutWaypoints);

	/** True when A->B stays Clearance away from every capital hull except IgnoreId. OutBlocker = the first ship in the
	 *  way. */
	static bool SegmentClear(const FSimWorld& World, FSimEntityId IgnoreId, const FVector& A, const FVector& B, double Clearance, FSimEntityId& OutBlocker);
};
