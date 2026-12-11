#include "SimWorld.h"
#include "HAL/PlatformTime.h"
#include "Math/RotationMatrix.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SUISimModule.h"
#include "SpacePlanner.h"
#include "SphereMath.h"

FInteriorWorld* FSimWorld::GetInterior(FSimEntityId ShipId) const
{
	const TUniquePtr<FInteriorWorld>* Found = Interiors.Find(ShipId);
	return Found ? Found->Get() : nullptr;
}

void FSimWorld::SpawnCrew(FInteriorWorld& Interior, const FSimUnit& Ship)
{
	const FInteriorLayoutDefinition& Layout = *Ship.Definition->Interior;
	// System rooms first, guarded, then the rest, patrolled, shared out in turn.
	TArray<FVector> Posts;
	TArray<bool> IsGuard;
	for (const FInteriorRoom& Room : Layout.Rooms) { if (!Room.SystemSlotId.IsNone()) { Posts.Add(Room.Center); IsGuard.Add(true); } }
	for (const FInteriorRoom& Room : Layout.Rooms) { if (Room.SystemSlotId.IsNone()) { Posts.Add(Room.Center); IsGuard.Add(false); } }
	if (Posts.Num() == 0) { Posts.Add(FVector::ZeroVector); IsGuard.Add(false); }

	int32 Index = 0;
	for (const FSuiTroopSlot& Slot : Ship.Definition->TroopComplement)
	{
		if (Slot.Troop == nullptr) continue;
		for (int32 n = 0; n < Slot.Count; ++n, ++Index)
		{
			const int32 P = Index % Posts.Num();
			const EInteriorBehaviour Behaviour = IsGuard[P] ? EInteriorBehaviour::Guard : EInteriorBehaviour::Patrol;
			Interior.SpawnTroop(Entities.Allocate(), *Slot.Troop, Ship.FactionId, Posts[P], Behaviour);
		}
	}
}

FInteriorWorld* FSimWorld::EnterInterior(FSimEntityId ShipId, FSimEntityId BesideCraftId)
{
	const FSimUnit* Ship = FindUnit(ShipId);
	if (Ship == nullptr || !Ship->IsAlive() || Ship->Definition == nullptr || Ship->Definition->Interior == nullptr) return nullptr;
	FInteriorWorld* World = GetInterior(ShipId);
	if (World == nullptr)
	{
		World = Interiors.Add(ShipId, MakeUnique<FInteriorWorld>(*Ship->Definition->Interior, ShipId)).Get();
		SpawnCrew(*World, *Ship); // the crew only exist while someone is aboard
	}
	if (World->GetPlayerAvatar() == nullptr)
	{
		// Take control of one of the crew, or a lone avatar if the ship has none.
		TArray<FInteriorUnit*> Crew = World->CrewOfFaction(Ship->FactionId);
		if (Crew.Num() > 0) World->SetUnitPlayerControlled(Crew[0]->Id, true);
		else World->SpawnAvatar(Entities.Allocate(), /*bPlayerControlled*/ true);
	}
	// Getting out of a craft parked in the hangar: start beside it, not at the crew member's post.
	const FSimUnit* Craft = FindUnit(BesideCraftId);
	FInteriorUnit* Avatar = World->GetPlayerAvatar();
	if (Avatar && Craft && Craft->IsAlive() && Craft->Definition && Craft->IsDocked() && Craft->DockShipId == ShipId)
	{
		PlaceBesideCraft(*World, *Ship, *Craft, *Avatar);
	}
	return World;
}

void FSimWorld::PlaceBesideCraft(FInteriorWorld& Interior, const FSimUnit& Ship, const FSimUnit& Craft, FInteriorUnit& Person) const
{
	RefreshHangarObstacles(Interior, Ship); // the parked craft are solid, so the spot found is outside every one of them
	FVector Min, Max;
	Craft.Definition->PartBounds(Min, Max);
	const FVector Center = Ship.InverseTransformPoint(Craft.TransformPoint((Min + Max) * 0.5));
	const FVector Forward3 = Ship.InverseTransformDirection(Craft.Forward());
	FVector2D Forward = FVector2D(Forward3.X, Forward3.Y).GetSafeNormal();
	if (Forward.IsNearlyZero()) Forward = FVector2D(1.0, 0.0);
	const FVector2D Right(-Forward.Y, Forward.X);
	const double HalfLength = (Max.X - Min.X) * 0.5;
	const double HalfWidth = (Max.Y - Min.Y) * 0.5;
	const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(Forward.Y, Forward.X));

	// Step down at either side, as from a cockpit, then at the nose or tail, a little further out each ring.
	for (double Gap = 1.0; Gap <= 15.0; Gap += 1.0)
	{
		const FVector2D Offsets[] = { Right * (HalfWidth + Gap), -Right * (HalfWidth + Gap), Forward * (HalfLength + Gap), -Forward * (HalfLength + Gap) };
		for (const FVector2D& Offset : Offsets)
		{
			const FVector Spot(Center.X + Offset.X, Center.Y + Offset.Y, 0.0);
			if (!Interior.IsWalkable(Spot)) continue;
			Person.Position = Person.PreviousPosition = FVector(Spot.X, Spot.Y, Interior.FloorAt(Spot.X, Spot.Y));
			Person.HomePost = Person.Position;
			Person.FacingYawDegrees = Person.PreviousFacingYawDegrees = Person.IntentYawDegrees = Yaw;
			Person.IntentForward = Person.IntentRight = 0.f;
			Person.PathWaypoints.Reset();
			Person.PathIndex = 0;
			return;
		}
	}
}

void FSimWorld::ExitInterior(FSimEntityId ShipId)
{
	FInteriorWorld* Interior = GetInterior(ShipId);
	if (Interior == nullptr) return;
	// Stop controlling the avatar but keep the interior running while two sides are aboard, so a boarding fight goes
	// on. Drop it once only one side is left.
	Interior->ReleasePlayerControl();
	if (IsGroundSite(ShipId)) return; // troops on the ground stay put when the player goes back to command
	if (Interior->FactionsPresent() < 2) Interiors.Remove(ShipId);
}

int32 FSimWorld::SpawnInteriorEnemies(FSimEntityId ShipId, int32 Count)
{
	FInteriorWorld* World = GetInterior(ShipId);
	const FSimUnit* Ship = FindUnit(ShipId);
	if (World == nullptr || Ship == nullptr || Ship->Definition == nullptr || Ship->Definition->Interior == nullptr) return 0;
	const FTroopDefinition* Marine = Content.Find<FTroopDefinition>(TEXT("troop.marine"));
	if (Marine == nullptr) return 0;

	// The enemy: any side aboard that isn't the ship's, otherwise the other faction.
	FName Enemy;
	for (const FSimUnit* Unit : Active) { if (Unit && !Unit->FactionId.IsNone() && Unit->FactionId != Ship->FactionId) { Enemy = Unit->FactionId; break; } }
	if (Enemy.IsNone()) Enemy = (Ship->FactionId == FName(TEXT("faction.republic"))) ? FName(TEXT("faction.separatist")) : FName(TEXT("faction.republic"));

	// Breach in front of the player so the fight starts in view, otherwise aft in the main corridor.
	const FInteriorLayoutDefinition& Layout = *Ship->Definition->Interior;
	FVector Base;
	if (FInteriorUnit* Player = World->GetPlayerAvatar())
	{
		const FVector Forward = FInteriorWorld::ForwardFor(Player->FacingYawDegrees);
		Base = Player->Position + Forward * 12.0;
		for (double D = 12.0; D > 2.0 && !World->IsWalkable(Base); D -= 2.0) Base = Player->Position + Forward * D;
		if (!World->IsWalkable(Base)) Base = Player->Position;
	}
	else
	{
		const FInteriorRoom* Corridor = Layout.FindRoom(TEXT("corridor_main"));
		Base = Corridor ? FVector(Corridor->Center.X - 60.0, Corridor->Center.Y, 0.0) : FVector::ZeroVector;
	}

	int32 Spawned = 0;
	for (int32 i = 0; i < Count; ++i)
	{
		FVector Post = Base + FVector((i % 3 - 1) * 2.0, (i / 3) * 2.0, 0.0);
		if (!World->IsWalkable(Post)) Post = Base;
		if (World->SpawnTroop(Entities.Allocate(), *Marine, Enemy, Post, EInteriorBehaviour::Patrol)) ++Spawned;
	}
	return Spawned;
}

FInteriorWorld* FSimWorld::BoardShip(FSimEntityId TargetShipId, FName AttackerFaction, int32 PartySize, bool bPossessFirstBoarder)
{
	const FSimUnit* Ship = FindUnit(TargetShipId);
	if (Ship == nullptr || !Ship->IsAlive() || Ship->Definition == nullptr || Ship->Definition->Interior == nullptr) return nullptr;

	// Creating the interior spawns its crew as the defenders.
	FInteriorWorld* World = GetInterior(TargetShipId);
	if (World == nullptr)
	{
		World = Interiors.Add(TargetShipId, MakeUnique<FInteriorWorld>(*Ship->Definition->Interior, TargetShipId)).Get();
		SpawnCrew(*World, *Ship);
	}

	const FTroopDefinition* Marine = Content.Find<FTroopDefinition>(TEXT("troop.marine"));
	if (Marine == nullptr) return World;

	// The party comes in at the hangar, where the boarding craft lands.
	const FInteriorLayoutDefinition& Layout = *Ship->Definition->Interior;
	const FInteriorRoom* Hangar = Layout.FindRoom(TEXT("hangar_bay"));
	FVector Base = Hangar ? FVector(Hangar->Center.X, Hangar->Center.Y, Hangar->FloorZ()) : FVector::ZeroVector;
	// The middle of a belly hangar is its door, so step along the bay to solid deck.
	for (int32 Try = 1; Hangar && Try <= 40 && !World->IsWalkable(Base); ++Try)
	{
		const double Step = (Try + 1) / 2 * 2.0 * ((Try % 2) ? 1.0 : -1.0);
		Base = FVector(Hangar->Center.X + Step, Hangar->Center.Y, Hangar->FloorZ());
	}
	FInteriorUnit* FirstBoarder = nullptr;
	for (int32 i = 0; i < PartySize; ++i)
	{
		FVector Post = Base + FVector((i % 3 - 1) * 2.5, (i / 3) * 2.5 - 2.5, 0.0);
		if (!World->IsWalkable(Post)) Post = Base;
		FInteriorUnit* Boarder = World->SpawnTroop(Entities.Allocate(), *Marine, AttackerFaction, Post, EInteriorBehaviour::Patrol);
		if (FirstBoarder == nullptr) FirstBoarder = Boarder;
	}

	// Only the player's own breach takes control of a boarder, so an enemy boarding party never takes the camera.
	if (bPossessFirstBoarder)
	{
		if (FInteriorUnit* Current = World->GetPlayerAvatar()) World->SetUnitPlayerControlled(Current->Id, false);
		if (FirstBoarder) World->SetUnitPlayerControlled(FirstBoarder->Id, true);
	}
	return World;
}

void FSimWorld::CaptureShip(FSimUnit& Ship, FName NewFaction)
{
	Ship.SetFaction(NewFaction); // raises OnOwnershipChanged
	Ship.bShieldLowered = false; // a shield generator taken over keeps its dome up, now for its new side
	// Forget the old owner's orders.
	Groups.Remove(&Ship);
	Ship.Navigator.Stop();
	Ship.SetOrderedTarget(nullptr);
	// Craft parked or landing in its bay change side with it.
	for (FSimUnit* Unit : Active)
	{
		if (Unit != nullptr && Unit != &Ship && Unit->IsAlive() && Unit->IsDockingOrDocked() && Unit->DockShipId == Ship.Id && Unit->FactionId != NewFaction)
		{
			Unit->SetFaction(NewFaction);
		}
	}
}

bool FSimWorld::IsBoardable(const FSimUnit& Ship)
{
	return Ship.IsAlive() && Ship.Definition != nullptr && Ship.Definition->Interior != nullptr && Ship.IsHangarFunctional();
}

void FSimWorld::StepInteriors(float DeltaTime)
{
	for (auto It = Interiors.CreateIterator(); It; ++It)
	{
		FSimUnit* Ship = FindUnit(It->Key);
		if (Ship == nullptr || !Ship->IsAlive()) { It.RemoveCurrent(); continue; } // the ship is gone
		if (IsGroundSite(It->Key))
		{
			// Open ground: refresh what stands there. The troops then move and fight as aboard a ship.
			RefreshGroundObstacles(*It->Value, *Ship);
			RefreshGroundObjectives(*It->Value, *Ship);
			It->Value->Step(DeltaTime);
			// A planetary shield lowered or raised at its generator's console.
			for (const FSimEntityId& GeneratorId : It->Value->DrainShieldToggles())
			{
				if (FSimUnit* Generator = FindUnit(GeneratorId); Generator && Generator->IsAlive()) Generator->bShieldLowered = !Generator->bShieldLowered;
			}
			// A structure whose capture point was held changes side.
			for (const TPair<FSimEntityId, FName>& Taken : It->Value->DrainCapturedStructures())
			{
				FSimUnit* Structure = FindUnit(Taken.Key);
				if (Structure && Structure->IsAlive() && Structure->FactionId != Taken.Value) CaptureShip(*Structure, Taken.Value);
			}
			continue;
		}
		It->Value->SetOwnerFaction(Ship->FactionId); // capture is relative to whoever holds the hull now
		RefreshHangarObstacles(*It->Value, *Ship);
		It->Value->Step(DeltaTime);
		// A system room sabotaged inside destroys its hardpoint outside.
		for (const FName& SlotId : It->Value->DrainDestroyedSystems())
		{
			if (FSimHardpoint* Hardpoint = Ship->FindHardpoint(SlotId); Hardpoint && !Hardpoint->bIsDestroyed)
			{
				Ship->DamageHardpoint(*Hardpoint, Hardpoint->CurrentHealth + 1.f, It->Key); // destroy it
			}
		}
		// A held bridge hands the ship to whoever holds it.
		if (const FName By = It->Value->TakePendingCapture(); !By.IsNone() && By != Ship->FactionId)
		{
			CaptureShip(*Ship, By);
			It->Value->MarkCaptured();
		}
		// A quiet ship tops its crew back up over time. During a boarding fight nobody gets reinforcements, so the fight
		// actually ends and a captured ship can be retaken.
		if (It->Value->FactionsPresent() < 2 && It->Value->TakeRespawnTick(DeltaTime, 10.f)) ReinforceCrew(*It->Value, *Ship);
	}
}

void FSimWorld::RefreshHangarObstacles(FInteriorWorld& Interior, const FSimUnit& Ship) const
{
	TArray<FInteriorWorld::FObstacle> Obstacles;
	for (const FSimUnit* Craft : Active)
	{
		if (Craft == nullptr || !Craft->IsAlive() || Craft->Definition == nullptr) continue;
		if (Craft->DockShipId != Ship.Id || !Craft->IsDocked()) continue;
		FVector Min, Max;
		Craft->Definition->PartBounds(Min, Max);
		const FVector Center = Ship.InverseTransformPoint(Craft->TransformPoint((Min + Max) * 0.5));
		const FVector Forward = Ship.InverseTransformDirection(Craft->Forward());
		FInteriorWorld::FObstacle Obstacle;
		Obstacle.Center = FVector2D(Center.X, Center.Y);
		Obstacle.Half = FVector2D((Max.X - Min.X) * 0.5, (Max.Y - Min.Y) * 0.5);
		Obstacle.YawDegrees = FMath::RadiansToDegrees(FMath::Atan2(Forward.Y, Forward.X));
		Obstacles.Add(Obstacle);
	}
	Interior.SetObstacles(Obstacles);
}

void FSimWorld::ReinforceCrew(FInteriorWorld& Interior, const FSimUnit& Ship)
{
	if (Ship.Definition == nullptr || Ship.Definition->Interior == nullptr) return;
	int32 Complement = 0;
	const FTroopDefinition* Definition = nullptr;
	for (const FSuiTroopSlot& Slot : Ship.Definition->TroopComplement)
	{
		Complement += Slot.Count;
		if (Definition == nullptr) Definition = Slot.Troop;
	}
	if (Definition == nullptr || Interior.CountAlive(Ship.FactionId) >= Complement) return; // full crew

	// Appear at a spawn point picked by the current strength.
	const FInteriorLayoutDefinition& Layout = *Ship.Definition->Interior;
	const FVector Post = Layout.SpawnPoints.Num() > 0 ? Layout.SpawnPoints[Interior.CountAlive(Ship.FactionId) % Layout.SpawnPoints.Num()] : FVector::ZeroVector;
	Interior.SpawnTroop(Entities.Allocate(), *Definition, Ship.FactionId, Post, EInteriorBehaviour::Patrol);
}
