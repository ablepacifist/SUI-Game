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
	bReferenceIsShell = World.SpaceFrame.HasFrameBody();
	if (bReferenceIsShell)
	{
		const FCelestialBody& Body = World.SpaceFrame.GetPrimary();
		const double MinR = Body.Radius + (World.BattleSpace.bIsShell ? World.BattleSpace.ShellMinAltitude : 0.0);
		ShellRadius = FMath::Max(FVector::Distance(SelectionCenter, Body.Position), MinR);
		PlaneOrigin = SelectionCenter;
		PlaneNormal = World.SpaceFrame.LocalUp(SelectionCenter);
	}
	else
	{
		// Flat map: the level plane through the selection, the space frame's up is the map's up here.
		PlaneOrigin = SelectionCenter;
		PlaneNormal = World.SpaceFrame.LocalUp(SelectionCenter);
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

	const FCelestialBody& Body = World.SpaceFrame.GetPrimary();
	const FVector C = Body.Position;
	double TShell = -1.0, Near, Far;
	if (SphereMath::RayHitSphere(Origin, Direction, C, ShellRadius, Near, Far)) TShell = Near > 0.0 ? Near : Far > 0.0 ? Far : -1.0;
	double Ground, GroundFar;
	if (SphereMath::RayHitSphere(Origin, Direction, C, Body.Radius, Ground, GroundFar) && Ground > 0.0 && (TShell < 0.0 || Ground < TShell))
	{
		const FVector Surface = Origin + Direction * Ground;
		OutPoint = C + (Surface - C).GetSafeNormal() * ShellRadius;
		return true;
	}
	if (TShell > 0.0)
	{
		OutPoint = Origin + Direction * TShell;
		return true;
	}
	if (RayPlane(Origin, Direction, PlaneOrigin, PlaneNormal, T))
	{
		OutPoint = Origin + Direction * T;
		return true;
	}
	return false;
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
