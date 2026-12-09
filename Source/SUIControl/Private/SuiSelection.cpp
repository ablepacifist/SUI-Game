#include "SuiSelection.h"
#include "SimWorld.h"

void FSuiSelection::Prune()
{
	Selected.RemoveAll([](const FSimUnit* Unit) { return !Unit || !Unit->IsAlive(); });
}

const TArray<FSimUnit*>& FSuiSelection::GetUnits()
{
	Prune();
	return Selected;
}

int32 FSuiSelection::Num()
{
	Prune();
	return Selected.Num();
}

TArray<FSimEntityId> FSuiSelection::GetIds()
{
	TArray<FSimEntityId> Ids;
	for (const FSimUnit* Unit : GetUnits()) Ids.Add(Unit->Id);
	return Ids;
}

void FSuiSelection::Clear()
{
	if (Selected.Num() == 0) return;
	Selected.Reset();
	OnChanged.Broadcast();
}

void FSuiSelection::Select(FSimUnit* Unit, bool bAppend)
{
	if (!Unit || !Unit->IsAlive()) return;
	if (!bAppend) Selected.Reset();
	Selected.AddUnique(Unit);
	OnChanged.Broadcast();
}

void FSuiSelection::Deselect(FSimUnit* Unit)
{
	if (Selected.Remove(Unit) > 0) OnChanged.Broadcast();
}

void FSuiSelection::SelectSameType(const FShipDefinition* Definition, FName FactionId)
{
	if (!Definition) return;
	Selected.Reset();
	for (FSimUnit* Unit : World.GetUnits())
	{
		if (Unit->IsAlive() && Unit->Definition == Definition && Unit->FactionId == FactionId) Selected.Add(Unit);
	}
	OnChanged.Broadcast();
}

void FSuiSelection::SelectMany(const TArray<FSimUnit*>& Units, bool bAppend)
{
	if (!bAppend) Selected.Reset();
	for (FSimUnit* Unit : Units)
	{
		if (Unit && Unit->IsAlive()) Selected.AddUnique(Unit);
	}
	OnChanged.Broadcast();
}

void FSuiSelection::KeepOnlyType(const FShipDefinition* Definition)
{
	if (!Definition) return;
	if (Selected.RemoveAll([Definition](const FSimUnit* Unit) { return !Unit || Unit->Definition != Definition; }) > 0) OnChanged.Broadcast();
}

void FSuiSelection::AssignControlGroup(int32 Group)
{
	if (Group < 0 || Group > 9) return;
	Groups.Add(Group, GetUnits());
}

bool FSuiSelection::SelectControlGroup(int32 Group)
{
	TArray<FSimUnit*>* Members = Groups.Find(Group);
	if (!Members) return false;
	Members->RemoveAll([](const FSimUnit* Unit) { return !Unit || !Unit->IsAlive(); });
	Selected = *Members;
	OnChanged.Broadcast();
	return true;
}

int32 FSuiSelection::ControlGroupSize(int32 Group) const
{
	const TArray<FSimUnit*>* Members = Groups.Find(Group);
	if (!Members) return 0;
	int32 N = 0;
	for (const FSimUnit* Unit : *Members) N += Unit && Unit->IsAlive() ? 1 : 0;
	return N;
}

FVector FSuiSelection::GetCenter()
{
	const TArray<FSimUnit*>& Units = GetUnits();
	if (Units.Num() == 0) return FVector::ZeroVector;
	FVector Sum = FVector::ZeroVector;
	for (const FSimUnit* Unit : Units) Sum += Unit->Position;
	return Sum / Units.Num();
}
