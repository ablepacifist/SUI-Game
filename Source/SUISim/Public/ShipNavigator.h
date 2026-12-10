#pragma once

#include "CoreMinimal.h"
#include "Containers/Queue.h"
#include "SimTypes.h"

class FSimUnit;

/** The ship's autopilot. Each tick it sets an intent that flies toward the destination: around planets, turning
 *  hard when the target is behind, optionally matching an up, a speed cap and a final rotation, and slowing to arrive. */
class SUISIM_API FShipNavigator
{
public:
	enum class EUpSource : uint8
	{
		None,
		Fixed,
		FollowUnit
	};

	explicit FShipNavigator(FSimUnit& InUnit) : Unit(InUnit) {}

	/** Flies to a point. A new, not queued, order also clears the group settings. */
	void SetDestination(const FVector& Destination, bool bQueue = false);
	/** Drops the order without touching the engines, the ship keeps its speed and heading. */
	void ClearDestination();
	/** Drops the order and stops the ship dead. */
	void Stop();

	/** Roll to keep this up while flying. */
	void SetDesiredUp(const FVector& Up);
	/** Roll to keep the same up as another ship, a group leader. */
	void FollowUpOf(FSimUnit* Leader);
	/** On arrival, turn in place to this rotation before going idle. */
	void SetArrival(const FQuat& Rotation);
	/** Limit cruising speed - metres/second; 0 removes the cap. */
	void SetSpeedCap(float MetresPerSecond);

	void SimStep(float DeltaTime);

	/** Copies another navigator's orders, path prediction. A followed leader becomes a fixed up: its current one. */
	void CopyOrderFrom(const FShipNavigator& Other);
	/** Passes every stored point - destination, queued waypoints, plan goal - to Carry, which may move it. */
	void CarryPoints(TFunctionRef<void(FVector&)> Carry);

	// Planned route: the planner fills the waypoint queue and stores the goal here so the current leg can be checked
	// each tick. Cleared when the order is dropped.
	void SetPlan(const FVector& Goal, uint32 Tick) { PlanGoal = Goal; PlanTick = Tick; bHasPlan = true; }
	void ClearPlan() { bHasPlan = false; }
	bool HasPlan() const { return bHasPlan; }
	const FVector& GetPlanGoal() const { return PlanGoal; }
	uint32 GetPlanTick() const { return PlanTick; }

	bool HasDestination() const { return bHasDestination; }
	const FVector& GetDestination() const { return Destination; }
	double DistanceToDestination() const;
	/** True while turning to the final arrival rotation after reaching the destination. */
	bool IsAligning() const { return bAligningOnArrival; }
	EUpSource GetDesiredUpSource() const { return UpSource; }

private:
	void StepAlign();
	TOptional<FVector> DesiredUp() const;
	FControlIntent Steer(const FVector& WorldDirection, const TOptional<FVector>& InDesiredUp);
	FVector ComputeObstacleAvoidance() const;
	void ClearGroupSettings();

	static constexpr double AlignedDegrees = 3.0;

	FSimUnit& Unit;
	FVector Destination = FVector::ZeroVector;
	bool bHasDestination = false;
	float ArrivalDistance = 15.f;
	TArray<FVector> WaypointQueue;

	EUpSource UpSource = EUpSource::None;
	FVector FixedUp = FVector::ZeroVector;
	FSimUnit* UpLeader = nullptr;
	bool bHasArrivalRotation = false;
	FQuat ArrivalRotation = FQuat::Identity;
	bool bAligningOnArrival = false;
	float SpeedCap = 0.f;
	/** Latched turn direction while the target is behind, 0 = none. */
	int32 BehindTurnSign = 0;

	// Planned route
	bool bHasPlan = false;
	FVector PlanGoal = FVector::ZeroVector;
	uint32 PlanTick = 0;
};
