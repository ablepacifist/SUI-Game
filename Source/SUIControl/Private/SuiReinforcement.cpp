#include "SuiReinforcement.h"
#include "SimCommands.h"
#include "SimWorld.h"
#include "SphereMath.h"

void FSuiReinforcement::BeginPlacement(FName DefinitionId)
{
	PlacingId = DefinitionId;
	bHasMarker = false;
	AltitudeOffset = 0.0;
	LastMessage = FString::Printf(TEXT("Left-click inside a jump point (blue sphere) to drop %s. Hold Shift and move the mouse up/down to set the height. Right-click cancels."), *DisplayName(DefinitionId));
}

void FSuiReinforcement::CancelPlacement()
{
	PlacingId = NAME_None;
	bHasMarker = false;
	AltitudeOffset = 0.0;
}

void FSuiReinforcement::UpdateMarker(const FVector& Point)
{
	MarkerPoint = Point;
	bHasMarker = true;
	int32 Cost = 0;
	bMarkerOk = IsPlacing() && World.Reinforcements.CanReinforce(PlayerFaction, PlacingId, Point, Cost) == EReinforceResult::Accepted;
}

EReinforceResult FSuiReinforcement::RequestDrop(FName DefinitionId, const FVector& Position)
{
	int32 Cost = 0;
	const EReinforceResult Result = World.Reinforcements.CanReinforce(PlayerFaction, DefinitionId, Position, Cost);
	if (Result == EReinforceResult::Accepted)
	{
		FQuat Rotation;
		if (World.SpaceFrame.HasFrameBody())
		{
			Rotation = World.Reinforcements.FacingEnemy(PlayerFaction, Position); // along the surface toward the enemy
		}
		else
		{
			// Flat map: face the middle of the battle space.
			const FVector ToCentre = -FVector(Position.X, Position.Y, 0.0);
			Rotation = ToCentre.SizeSquared() > 1.0 ? SimMath::LookRotation(ToCentre.GetSafeNormal(), FVector::ZAxisVector) : FQuat::Identity;
		}
		World.Commands.Enqueue(MakeShared<FReinforceCommand>(World.Clock.CurrentTick + 1, FSimEntityId::Invalid(), DefinitionId, PlayerFaction, Position, Rotation));
		LastMessage = FString::Printf(TEXT("Incoming: %s (population %d)."), *DisplayName(DefinitionId), Cost);
	}
	else
	{
		LastMessage = FString::Printf(TEXT("Cannot drop %s: %s."), *DisplayName(DefinitionId), *Explain(Result));
	}
	return Result;
}

FString FSuiReinforcement::DisplayName(FName DefinitionId) const
{
	const FBattleSide* Side = World.Reinforcements.GetSide(PlayerFaction);
	const FFleetRosterEntry* Entry = Side && Side->RosterDefinition ? Side->RosterDefinition->Find(DefinitionId) : nullptr;
	if (Entry)
	{
		if (Entry->ShipDefinition) return Entry->ShipDefinition->GetDisplayName();
		if (Entry->SquadronDefinition) return Entry->SquadronDefinition->GetDisplayName();
	}
	return DefinitionId.ToString();
}

FString FSuiReinforcement::Explain(EReinforceResult Result)
{
	switch (Result)
	{
	case EReinforceResult::OutOfStock:      return TEXT("none left in your fleet");
	case EReinforceResult::PopulationCap:   return TEXT("population cap reached");
	case EReinforceResult::OutsideJumpPoint: return TEXT("outside every jump point (the blue spheres)");
	case EReinforceResult::UnknownUnit:     return TEXT("not in your fleet roster");
	case EReinforceResult::UnknownSide:     return TEXT("no such side in this battle");
	case EReinforceResult::NotConfigured:   return TEXT("no battle running");
	default:                                return TEXT("ok");
	}
}
