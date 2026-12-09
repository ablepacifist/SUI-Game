#pragma once

#include "CoreMinimal.h"
#include "BattleSystems.h" // EReinforceResult

class FSimWorld;

/** Reinforcement placement. The chosen roster entry follows the cursor as a marker, green where a drop is allowed and
 *  red where it isn't. A left-click sends the command and the ship arrives from hyperspace. */
class SUICONTROL_API FSuiReinforcement
{
public:
	explicit FSuiReinforcement(FSimWorld& InWorld) : World(InWorld) {}

	/** The side whose roster, drop zones and population cap apply, the local commander. */
	void SetPlayerFaction(FName Faction) { PlayerFaction = Faction; }
	FName GetPlayerFaction() const { return PlayerFaction; }

	/** Start placing a roster entry, from a panel button or the console. */
	void BeginPlacement(FName DefinitionId);
	void CancelPlacement();
	bool IsPlacing() const { return !PlacingId.IsNone(); }
	FName GetPlacingId() const { return PlacingId; }

	/** While placing: the marker centres on this point and turns green or red by whether a drop there is allowed. */
	void UpdateMarker(const FVector& Point);
	bool HasMarker() const { return bHasMarker; }
	FVector GetMarkerPoint() const { return MarkerPoint; }
	double GetMarkerRadius() const { return MarkerRadius; }
	bool IsMarkerOk() const { return bMarkerOk; }

	/** Drop height above the zone's tangent plane, set with Shift and the mouse while placing. The controller applies it. */
	void AddAltitude(double Metres) { AltitudeOffset += Metres; }
	double GetAltitudeOffset() const { return AltitudeOffset; }

	/** Validates and, if accepted, queues a reinforcement at Position. Sets the message either way. */
	EReinforceResult RequestDrop(FName DefinitionId, const FVector& Position);

	const FString& GetLastMessage() const { return LastMessage; }
	void SetLastMessage(const FString& Message) { LastMessage = Message; }

	/** The roster entry's display name, ship or squadron, or the raw id when unknown. */
	FString DisplayName(FName DefinitionId) const;
	/** Plain-English reason for a refusal, shown in the panel. */
	static FString Explain(EReinforceResult Result);

private:
	FSimWorld& World;
	FName PlayerFaction = TEXT("faction.republic");
	FName PlacingId;
	FString LastMessage;
	bool bHasMarker = false;
	bool bMarkerOk = false;
	FVector MarkerPoint = FVector::ZeroVector;
	double MarkerRadius = 120.0; // metres
	double AltitudeOffset = 0.0;
};
