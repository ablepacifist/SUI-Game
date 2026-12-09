#pragma once

#include "CoreMinimal.h"

class FSimWorld;
class FSimUnit;
struct FShipDefinition;

/** Selected units and control groups 0-9. Units are never freed during a battle, so plain pointers are safe. Dead
 *  units drop out of every query. */
class SUICONTROL_API FSuiSelection
{
public:
	explicit FSuiSelection(FSimWorld& InWorld) : World(InWorld) {}

	void Clear();
	void Select(FSimUnit* Unit, bool bAppend = false);
	void Deselect(FSimUnit* Unit);
	/** Every living unit of this type on the given side, double-click. */
	void SelectSameType(const FShipDefinition* Definition, FName FactionId);
	/** Replaces the selection with these units, box select, or adds them. */
	void SelectMany(const TArray<FSimUnit*>& Units, bool bAppend);
	/** Keeps only the selected units of one type, the HUD's type cards. */
	void KeepOnlyType(const FShipDefinition* Definition);

	void AssignControlGroup(int32 Group);
	bool SelectControlGroup(int32 Group);
	int32 ControlGroupSize(int32 Group) const;

	bool Contains(const FSimUnit* Unit) const { return Selected.Contains(Unit); }
	/** Living selected units, dead ones are removed as a side effect. */
	const TArray<FSimUnit*>& GetUnits();
	int32 Num();
	FVector GetCenter();
	TArray<struct FSimEntityId> GetIds();

	TMulticastDelegate<void()> OnChanged;

private:
	void Prune();

	FSimWorld& World;
	TArray<FSimUnit*> Selected;
	TMap<int32, TArray<FSimUnit*>> Groups;
};
