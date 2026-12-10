#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"
#include "SimCommands.h"

class FSimWorld;
class FSimUnit;

/**
 * Turns the player's orders into commands for the next tick. Move orders land on a reference: on a flat map the
 * plane at the selection's height, on a round map a shell round every planet at the selection's height above its own
 * planet, so a click on any planet or moon sends the fleet there at the height it flies now. While dragging, Shift
 * raises or lowers the target.
 */
class SUICONTROL_API FSuiOrderIssuer
{
public:
	explicit FSuiOrderIssuer(FSimWorld& InWorld) : World(InWorld) {}

	// Move-order reference and drag
	void SetReference(const FVector& SelectionCenter);
	/** The point under a ray on the reference: the nearest planet shell the ray meets. A ray hitting a planet is lifted
	 *  to the shell above that spot. A ray into empty space falls back to the plane through the selection, then to the
	 *  selection's distance along the ray. */
	bool PickOnReference(const FVector& Origin, const FVector& Direction, FVector& OutPoint) const;

	void BeginMoveDrag(const FVector& PlanePoint) { DragPlanePoint = PlanePoint; AltitudeOffset = 0.0; bDragging = true; }
	void UpdateDragPoint(const FVector& PlanePoint) { DragPlanePoint = PlanePoint; }
	void AddAltitude(double Metres) { AltitudeOffset += Metres; }
	void EndMoveDrag() { bDragging = false; AltitudeOffset = 0.0; }
	bool IsDragging() const { return bDragging; }
	FVector GetDragPlanePoint() const { return DragPlanePoint; }
	double GetAltitudeOffset() const { return AltitudeOffset; }
	/** The move target: the point on the reference raised by the altitude offset along the local up. */
	FVector GetDragTarget() const;
	/** The local up at the drag point, the move marker's ring lies across it. */
	FVector GetDragUp() const;

	// Orders
	/** Squadron craft each get a move, one ship gets a move, two or more ships get one formation move. */
	void IssueMove(const TArray<FSimUnit*>& Units, const FVector& Destination, bool bQueued);
	void IssueAttack(const TArray<FSimUnit*>& Units, FSimEntityId Target, FName HardpointSlotId, bool bQueued);
	void IssueStop(const TArray<FSimUnit*>& Units);
	/** J: the selected ships fly to the nearest jump point and leave the system. Returns the status line. */
	FString IssueJumpOut(const TArray<FSimUnit*>& Units);
	void IssueFireStance(const TArray<FSimUnit*>& Units, EFireStance Stance);
	/** Ability N - Z, C, V - of the first selected ship. Self abilities fire at once on every selected ship that has it;
	 *  targeted ones wait for a right-click. */
	void BeginAbility(const TArray<FSimUnit*>& Units, int32 Slot);
	void IssueAbility(const TArray<FSimUnit*>& Units, FName AbilityId, const FSimUnit* Target);
	void CancelAbilityTargeting() { PendingAbility = NAME_None; }
	FName GetPendingAbility() const { return PendingAbility; }
	/** Carriers: launch a squadron of this type, None = the next in rotation. */
	void IssueLaunch(const TArray<FSimUnit*>& Units, FName SquadronId);
	/** L: selected ships with hangars start launching until their complement runs out, or stop if they already are.
	 *  True when launching was switched on. */
	bool ToggleLaunching(const TArray<FSimUnit*>& Units);

	/** Slot of the living hardpoint nearest a point, within the combat rules' pick radius; None otherwise. */
	FName PickHardpoint(FSimUnit& Target, const FVector& WorldPoint) const;
	static EFireStance NextStance(EFireStance Current);

private:
	uint32 NextTick() const;

	FSimWorld& World;
	bool bReferenceIsShell = false;
	double ReferenceAltitude = 0.0;
	FVector PlaneOrigin = FVector::ZeroVector;
	FVector PlaneNormal = FVector::ZeroVector; // set by SetReference
	bool bDragging = false;
	FVector DragPlanePoint = FVector::ZeroVector;
	double AltitudeOffset = 0.0;
	FName PendingAbility;
};
