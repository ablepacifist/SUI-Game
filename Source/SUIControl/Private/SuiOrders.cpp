#include "SuiOrders.h"
#include "SimCommands.h"
#include "SimHardpoint.h"
#include "SimSquadron.h"
#include "SimTypes.h"
#include "SimWorld.h"
#include "SphereMath.h"

DEFINE_LOG_CATEGORY_STATIC(LogSuiOrders, Log, All);

namespace
{
	bool RayPlane(const FVector& Origin, const FVector& Direction, const FVector& PlaneOrigin, const FVector& Normal, double& OutT)
	{
		const double Denom = FVector::DotProduct(Direction, Normal);
		if (FMath::Abs(Denom) < 1e-9) return false;
		OutT = FVector::DotProduct(PlaneOrigin - Origin, Normal) / Denom;
		return OutT >= 0.0;
	}
}

uint32 FSuiOrderIssuer::NextTick() const
{
	return World.Clock.CurrentTick + 1;
}

void FSuiOrderIssuer::SetReference(const FVector& SelectionCenter)
{
	// The level plane through the selection. On a round map also its height above its own planet.
	bReferenceIsShell = World.SpaceFrame.HasFrameBody();
	PlaneOrigin = SelectionCenter;
	PlaneNormal = World.SpaceFrame.LocalUp(SelectionCenter);
	if (bReferenceIsShell)
	{
		const double Floor = World.BattleSpace.bIsShell ? World.BattleSpace.ShellMinAltitude : 0.0;
		ReferenceAltitude = FMath::Max(World.SpaceFrame.Altitude(SelectionCenter), Floor);
	}
}

bool FSuiOrderIssuer::PickOnReference(const FVector& Origin, const FVector& Direction, FVector& OutPoint) const
{
	double T;
	if (!bReferenceIsShell || !World.SpaceFrame.HasFrameBody())
	{
		if (!RayPlane(Origin, Direction, PlaneOrigin, PlaneNormal, T)) return false;
		OutPoint = Origin + Direction * T;
		return true;
	}

	// Each planet has a shell at the reference height. The nearest place the ray comes in onto a shell, or hits a surface,
	// wins. Only when there is none, the camera being inside a shell, does the far side of a shell count.
	double BestT = TNumericLimits<double>::Max(), BestFarT = TNumericLimits<double>::Max();
	FVector Best = FVector::ZeroVector, BestFar = FVector::ZeroVector;
	for (const FCelestialBody& Body : World.SpaceFrame.GetBodies())
	{
		if (!Body.bDefinesLocalFrame) continue;
		const FVector Centre = Body.Position;
		const double ShellRadius = Body.Radius + ReferenceAltitude;
		double Near = -1.0, Far = -1.0, Ground = -1.0, GroundFar = -1.0;
		const bool bShell = SphereMath::RayHitSphere(Origin, Direction, Centre, ShellRadius, Near, Far);
		const bool bGround = SphereMath::RayHitSphere(Origin, Direction, Centre, Body.Radius, Ground, GroundFar) && Ground > 0.0;
		if (bGround && (!bShell || Near <= 0.0 || Ground < Near))
		{
			if (Ground < BestT)
			{
				BestT = Ground;
				Best = Centre + (Origin + Direction * Ground - Centre).GetSafeNormal() * ShellRadius;
			}
		}
		else if (bShell && Near > 0.0)
		{
			if (Near < BestT) { BestT = Near; Best = Origin + Direction * Near; }
		}
		else if (bShell && Far > 0.0 && Far < BestFarT)
		{
			BestFarT = Far;
			BestFar = Origin + Direction * Far;
		}
	}
	if (BestT < TNumericLimits<double>::Max()) OutPoint = Best;
	else if (BestFarT < TNumericLimits<double>::Max()) OutPoint = BestFar;
	else if (RayPlane(Origin, Direction, PlaneOrigin, PlaneNormal, T)) OutPoint = Origin + Direction * T;
	else OutPoint = Origin + Direction * FVector::Distance(Origin, PlaneOrigin); // open space, as far out as the fleet
	OutPoint = World.BattleSpace.ClampInside(OutPoint);
	return true;
}

FVector FSuiOrderIssuer::GetDragTarget() const
{
	return DragPlanePoint + World.SpaceFrame.LocalUp(DragPlanePoint) * AltitudeOffset;
}

FVector FSuiOrderIssuer::GetDragUp() const
{
	return World.SpaceFrame.LocalUp(DragPlanePoint);
}

void FSuiOrderIssuer::IssueMove(const TArray<FSimUnit*>& Units, const FVector& Destination, bool bQueued)
{
	const uint32 Tick = NextTick();
	TArray<FSimEntityId> Group;
	for (const FSimUnit* Unit : Units)
	{
		if (!Unit || !Unit->IsAlive()) continue;
		// Squadron craft keep their own orders, their squadron flies in formation. Ships move as one group.
		if (Unit->Squadron || !Unit->Definition || SuiSim::IsSmallCraft(Unit->Definition->ShipClass))
		{
			World.Commands.Enqueue(MakeShared<FMoveCommand>(Tick, Unit->Id, Destination, bQueued));
		}
		else
		{
			Group.Add(Unit->Id);
		}
	}
	if (Group.Num() == 1)
	{
		World.Commands.Enqueue(MakeShared<FMoveCommand>(Tick, Group[0], Destination, bQueued));
	}
	else if (Group.Num() > 1)
	{
		// Two or more ships: one formation move. They keep formation and match the leader's orientation.
		World.Commands.Enqueue(MakeShared<FFormationMoveCommand>(Tick, Group, Destination, bQueued));
	}
	UE_LOG(LogSuiOrders, Verbose, TEXT("Move to %s for %d units (%d as a formation, queued %d)."), *Destination.ToString(), Units.Num(), Group.Num(), bQueued);
}

FString FSuiOrderIssuer::IssueJumpOut(const TArray<FSimUnit*>& Units)
{
	if (World.Reinforcements.NumJumpPoints() == 0) return TEXT("This map has no jump points.");
	const uint32 Tick = NextTick();
	int32 Sent = 0;
	bool bFlagship = false;
	for (const FSimUnit* Unit : Units)
	{
		if (!Unit || !Unit->IsAlive() || !Unit->Definition || Unit->Squadron || SuiSim::IsSmallCraft(Unit->Definition->ShipClass)) continue;
		if (World.Match.FlagshipOf(Unit->FactionId) == Unit) { bFlagship = true; continue; }
		World.Commands.Enqueue(MakeShared<FJumpOutCommand>(Tick, Unit->Id));
		++Sent;
	}
	if (Sent == 0) return bFlagship ? TEXT("The flagship can't leave the battle.") : TEXT("Only ships can jump out, not fighters or bombers.");
	FString Status = FString::Printf(TEXT("Jumping out: %d ship%s heading for the nearest jump point."), Sent, Sent == 1 ? TEXT("") : TEXT("s"));
	if (bFlagship) Status += TEXT(" The flagship stays.");
	return Status;
}

void FSuiOrderIssuer::IssueAttack(const TArray<FSimUnit*>& Units, FSimEntityId Target, FName HardpointSlotId, bool bQueued)
{
	const uint32 Tick = NextTick();
	for (const FSimUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive()) World.Commands.Enqueue(MakeShared<FAttackCommand>(Tick, Unit->Id, Target, HardpointSlotId, bQueued));
	}
}

void FSuiOrderIssuer::IssueStop(const TArray<FSimUnit*>& Units)
{
	const uint32 Tick = NextTick();
	for (const FSimUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive()) World.Commands.Enqueue(MakeShared<FStopCommand>(Tick, Unit->Id));
	}
}

void FSuiOrderIssuer::IssueFireStance(const TArray<FSimUnit*>& Units, EFireStance Stance)
{
	const uint32 Tick = NextTick();
	for (const FSimUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive()) World.Commands.Enqueue(MakeShared<FFireStanceCommand>(Tick, Unit->Id, Stance));
	}
}

EFireStance FSuiOrderIssuer::NextStance(EFireStance Current)
{
	switch (Current)
	{
	case EFireStance::FireAtWill: return EFireStance::ReturnFire;
	case EFireStance::ReturnFire: return EFireStance::HoldFire;
	default: return EFireStance::FireAtWill;
	}
}

void FSuiOrderIssuer::BeginAbility(const TArray<FSimUnit*>& Units, int32 Slot)
{
	if (Units.Num() == 0 || !Units[0]) return;
	const TArray<FSimAbilityState>& States = Units[0]->Abilities.GetStates();
	if (!States.IsValidIndex(Slot) || !States[Slot].Definition) return;
	const FAbilityDefinition& Definition = *States[Slot].Definition;
	if (Definition.NeedsTargetUnit()) PendingAbility = Definition.Id;
	else IssueAbility(Units, Definition.Id, nullptr);
}

void FSuiOrderIssuer::IssueAbility(const TArray<FSimUnit*>& Units, FName AbilityId, const FSimUnit* Target)
{
	const uint32 Tick = NextTick();
	for (FSimUnit* Unit : Units)
	{
		if (!Unit || !Unit->IsAlive() || !Unit->Abilities.Find(AbilityId)) continue;
		World.Commands.Enqueue(MakeShared<FAbilityCommand>(Tick, Unit->Id, AbilityId, Target ? Target->Id : FSimEntityId::Invalid(), Target ? Target->Position : Unit->Position));
	}
	PendingAbility = NAME_None;
}

void FSuiOrderIssuer::IssueLaunch(const TArray<FSimUnit*>& Units, FName SquadronId)
{
	const uint32 Tick = NextTick();
	for (const FSimUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive() && Unit->Hangar) World.Commands.Enqueue(MakeShared<FLaunchCommand>(Tick, Unit->Id, SquadronId));
	}
}

bool FSuiOrderIssuer::ToggleLaunching(const TArray<FSimUnit*>& Units)
{
	// If any selected hangar is holding, they all start launching. If all are launching, they all stop.
	bool bAnyHolding = false;
	for (const FSimUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive() && Unit->Hangar && !Unit->Hangar->bAutoLaunch) bAnyHolding = true;
	}
	const uint32 Tick = NextTick();
	for (const FSimUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive() && Unit->Hangar) World.Commands.Enqueue(MakeShared<FAutoLaunchCommand>(Tick, Unit->Id, bAnyHolding));
	}
	return bAnyHolding;
}

FName FSuiOrderIssuer::PickHardpoint(FSimUnit& Target, const FVector& WorldPoint) const
{
	if (!Target.Definition) return NAME_None;
	const float Radius = Target.Definition->LengthMeters * World.Rules().HardpointPickRadiusFraction;
	const FSimHardpoint* Hardpoint = Target.FindNearestHardpoint(WorldPoint, Radius);
	return Hardpoint ? Hardpoint->SlotId : NAME_None;
}
