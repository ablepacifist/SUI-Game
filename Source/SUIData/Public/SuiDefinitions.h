#pragma once

#include "CoreMinimal.h"
#include "UObject/SoftObjectPath.h"
#include "SuiEnums.h"
#include "SuiDefinitions.generated.h"

/*
 * Content definitions: what things are - stats, layouts, maps, not what they look like. Loaded from
 * Content/SUI/Data/<kind>/<id>.json; JSON keys are the property names in camelCase - "lengthMeters", "isHoming".
 * Missing keys keep the defaults below. Unreal axes - +X forward, +Y right, +Z up, lengths in metres.
 * Fields marked "resolved" are filled in by FContentRegistry::Link from the id next to them.
 */

struct FHardpointLayoutDefinition;
struct FWeaponDefinition;
struct FProjectileDefinition;
struct FShipDefinition;
struct FSquadronDefinition;
struct FFormationDefinition;
struct FFleetRosterDefinition;
struct FInteriorLayoutDefinition;
struct FTroopDefinition;

/** Base of every definition: a stable lowercase dotted ID, never renamed, a display name and a description. */
USTRUCT()
struct SUIDATA_API FSuiDefinition
{
	GENERATED_BODY()

	virtual ~FSuiDefinition() = default;

	UPROPERTY() FName Id;
	UPROPERTY() FString DisplayName;
	UPROPERTY() FString Description;

	FString GetDisplayName() const { return DisplayName.IsEmpty() ? Id.ToString() : DisplayName; }
};

/** One line of a ship's troop complement: a troop type and how many it carries. */
USTRUCT()
struct SUIDATA_API FSuiTroopSlot
{
	GENERATED_BODY()

	UPROPERTY() FName TroopId;
	UPROPERTY() int32 Count = 1;
	const FTroopDefinition* Troop = nullptr; // resolved
};

// --- Ships ---

/** One box of a ship's collision hull, ship-local and axis-aligned. A list of these follows the hull shape;
 *  an empty list means the single HitVolumeSize box. */
USTRUCT()
struct SUIDATA_API FCollisionBox
{
	GENERATED_BODY()

	UPROPERTY() FVector Center = FVector::ZeroVector;
	UPROPERTY() FVector HalfExtent = FVector::ZeroVector;
};

/** A cluster of neighbouring collision boxes, built at load. Hit and contact tests check the cluster bounds first
 *  and skip every box in a cluster they can't touch. */
struct FCollisionGroup
{
	FVector Min = FVector::ZeroVector;
	FVector Max = FVector::ZeroVector;
	int32 First = 0; // into FShipDefinition::CollisionGroupOrder
	int32 Count = 0;
};

/** A node of a hull's collision-group tree. */
struct FCollisionNode
{
	FVector Min = FVector::ZeroVector;
	FVector Max = FVector::ZeroVector;
	int32 FirstGroup = 0;
	int32 GroupCount = 0;
	int32 Left = -1;
	int32 Right = -1;
};

/** A hangar mouth a craft can fly through, ship-local. Optional: when missing, or HalfSize is zero, it is worked
 *  out from the hangar hardpoint and the hollow in the collision boxes. */
USTRUCT()
struct SUIDATA_API FShipOpening
{
	GENERATED_BODY()

	UPROPERTY() FName Kind = NAME_None;                     // for example "hangar"
	UPROPERTY() FVector Center = FVector::ZeroVector;       // mouth centre, ship-local
	UPROPERTY() FVector Normal = FVector::ZeroVector; // zero = from the hangar hardpoint
	UPROPERTY() FVector TangentU = FVector::ZeroVector; // across the mouth. Zero = derive
	UPROPERTY() FVector TangentV = FVector::ZeroVector; // up the mouth. Zero = derive
	UPROPERTY() FVector2D HalfSize = FVector2D::ZeroVector; // along U and V. Zero = derive
};

/** A hangar bay cut into the hull: an axis-aligned room, ship-local, open on one side. It is carved out of the
 *  collision boxes at load, so craft can sit in it and fly in and out. Kept separate from the boxes so refitting a
 *  hull from its model can't fill the bay back in. */
USTRUCT()
struct SUIDATA_API FHangarBay
{
	GENERATED_BODY()

	UPROPERTY() FVector Center = FVector::ZeroVector; // middle of the room
	UPROPERTY() FVector HalfExtent = FVector::ZeroVector; // half its size along the ship's X / Y / Z
	UPROPERTY() FVector Open = FVector::ZeroVector; // the open side as a ship axis, for example (0,-1,0) = port
	/** Half-size of the door cut through the hull on the open side, the open axis is ignored. Smaller than the room,
	 *  so a belly bay keeps a deck around its door. Zero = the whole side is open. */
	UPROPERTY() FVector MouthHalfExtent = FVector::ZeroVector;
	/** Offset of the door from the room's centre along the two door axes. */
	UPROPERTY() FVector MouthOffset = FVector::ZeroVector;

	bool IsSet() const { return HalfExtent.X > 0.0 && HalfExtent.Y > 0.0 && HalfExtent.Z > 0.0 && !Open.IsNearlyZero(); }
	/** The ship axis the bay opens along - 0 = X, 1 = Y, 2 = Z - and which way (+1 / -1). */
	int32 OpenAxis() const { const FVector A = Open.GetAbs(); return A.X >= A.Y && A.X >= A.Z ? 0 : (A.Y >= A.Z ? 1 : 2); }
	double OpenSign() const { return Open[OpenAxis()] >= 0.0 ? 1.0 : -1.0; }
	/** Has a mouth smaller than the bay, a room behind a door, rather than a whole open side. */
	bool HasMouth() const
	{
		const int32 A = OpenAxis();
		return IsSet() && MouthHalfExtent[(A + 1) % 3] > 0.0 && MouthHalfExtent[(A + 2) % 3] > 0.0;
	}
	/** Ship-local point inside the room, not the door shaft, at least Margin from its walls. */
	bool RoomContains(const FVector& Local, double Margin = 0.0) const
	{
		const FVector D = (Local - Center).GetAbs();
		return D.X <= HalfExtent.X - Margin && D.Y <= HalfExtent.Y - Margin && D.Z <= HalfExtent.Z - Margin;
	}

	// Set by CarveHangarBay: where the door meets the outside of the hull, along the open axis.
	double MouthSurface = 0.0;
	bool bMouthSurfaceKnown = false;
	/** Centre of the door on the room's open face. */
	FVector MouthAxisCenter() const
	{
		FVector C = Center + MouthOffset;
		C[OpenAxis()] = Center[OpenAxis()];
		return C;
	}
	/** Centre of the door where it meets the outside of the hull. */
	FVector MouthCenterLocal() const
	{
		FVector C = MouthAxisCenter();
		const int32 A = OpenAxis();
		C[A] = bMouthSurfaceKnown ? MouthSurface : Center[A] + OpenSign() * HalfExtent[A];
		return C;
	}
};

USTRUCT()
struct SUIDATA_API FShipDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() EShipClass ShipClass = EShipClass::Frigate;
	UPROPERTY() FName FactionId = TEXT("faction.republic");

	/** Bow to stern along +X. */
	UPROPERTY() float LengthMeters = 250.f;
	UPROPERTY() float WidthMeters = 60.f;
	UPROPERTY() float HeightMeters = 40.f;

	UPROPERTY() float BaseHull = 3500.f;
	UPROPERTY() float BaseShields = 2000.f;
	UPROPERTY() float ShieldRegenRate = 50.f;
	UPROPERTY() EArmorType ArmorType = EArmorType::Medium;

	UPROPERTY() float MaxSpeed = 120.f;
	UPROPERTY() float Acceleration = 30.f;
	UPROPERTY() float TurnRateDeg = 25.f;
	UPROPERTY() float RollRateDeg = 35.f;
	/** Degrees per second; 0 = turn rate times the combat rules' capital pitch factor. */
	UPROPERTY() float PitchRateDeg = 0.f;
	/** How fast turning starts and stops, degrees per second squared, 0 = instantly. */
	UPROPERTY() float AngularAccelerationDeg = 0.f;
	/** Projects a gravity well this many metres round the ship, 0 = none. Ships inside it fly at normal speed. */
	UPROPERTY() float GravityWellRadius = 0.f;

	/** When attacking, circle to keep the broadside on the target. Otherwise hold nose-on and line the guns up
	 *  without circling. */
	UPROPERTY() bool bPrefersBroadside = false;

	UPROPERTY() FName HardpointLayout;
	const FHardpointLayoutDefinition* Layout = nullptr; // resolved

	/** Maximum squadrons out at once, 0 = no hangar. */
	UPROPERTY() int32 HangarCapacity = 0;
	UPROPERTY() float LaunchIntervalSeconds = 5.f;
	/** Squadron definition IDs launched in rotation. */
	UPROPERTY() TArray<FName> HangarSquadronIds;
	/** Squadrons that can still be launched, -1 = unlimited. Docked squadrons go back to the reserve. */
	UPROPERTY() int32 HangarReserves = -1;

	/** Population when called in - 0 = default for the class. See GetPopulationCost. */
	UPROPERTY() int32 PopulationCost = 0;

	UPROPERTY() TArray<FName> AbilityIds;

	/** Key matched in the active visual set. */
	UPROPERTY() FName VisualKey;

	/** Interior layout to use when the ship is boarded. Empty = no interior. */
	UPROPERTY() FName InteriorKey;
	const FInteriorLayoutDefinition* Interior = nullptr; // resolved

	/** Crew and troops carried, spawned into the interior when the ship is occupied. */
	UPROPERTY() TArray<FSuiTroopSlot> TroopComplement;

	/** How many boarders this craft carries into an enemy hangar. */
	UPROPERTY() int32 BoardingPartySize = 1;

	/** An invisible frame-holder that a ground site rides on. Never drawn, hit, targeted, selected or stepped. */
	UPROPERTY() bool bAnchorOnly = false;
	/** Where troops stand to capture this structure, in its local metres. Zero = a little way out from its front. */
	UPROPERTY() FVector CaptureOffset = FVector::ZeroVector;
	/** Radius of the capture point; 0 = 8 m. */
	UPROPERTY() float CaptureRadius = 0.f;
	/** Troops that guard the capture point once a ground fight starts there. */
	UPROPERTY() int32 GarrisonTroops = 0;
	/** Radius of the planetary shield dome this structure projects, from its base, 0 = none. Enemy fire stops on the
	 *  dome and enemy ships can't fly under it. */
	UPROPERTY() float PlanetaryShieldRadius = 0.f;
	bool IsCapturable() const { return ShipClass == EShipClass::Structure && !bAnchorOnly; }
	FVector CapturePointLocal() const
	{
		return CaptureOffset.IsNearlyZero() ? FVector(LengthMeters * 0.5 + 10.0, 0.0, -HeightMeters * 0.5) : CaptureOffset;
	}
	double CaptureRadiusMeters() const { return CaptureRadius > 0.f ? CaptureRadius : 8.0; }

	/** Hit volume size in ship-local axes - X length, Y width, Z height. */
	FVector HitVolumeSize() const { return FVector(LengthMeters, WidthMeters, HeightMeters); }

	/** Mass for collision response. Only the ratio between two ships matters, so this is just the hull volume. */
	double Mass() const { return FMath::Max(1.0, static_cast<double>(LengthMeters) * WidthMeters * HeightMeters); }

	/** Rotational inertia per unit of mass about the ship's axes - X roll, Y pitch, Z yaw, as a solid box. */
	FVector InertiaPerUnitMass() const
	{
		const double L = FMath::Max(1.0, static_cast<double>(LengthMeters));
		const double W = FMath::Max(1.0, static_cast<double>(WidthMeters));
		const double H = FMath::Max(1.0, static_cast<double>(HeightMeters));
		return FVector((W * W + H * H) / 12.0, (L * L + H * H) / 12.0, (L * L + W * W) / 12.0);
	}

	/** Collision hull as ship-local boxes. Empty = the single HitVolumeSize box. */
	UPROPERTY() TArray<FCollisionBox> CollisionBoxes;
	bool HasCollisionProxy() const { return CollisionBoxes.Num() > 0; }

	// Built at load by BuildCollisionGroups, after CarveHangarBay.
	TArray<FCollisionGroup> CollisionGroups;
	/** The groups as a tree. A node covers groups [FirstGroup, FirstGroup + GroupCount). Node 0 is the root. */
	TArray<FCollisionNode> CollisionNodes;
	TArray<int32> CollisionGroupOrder;  // box indices, group by group
	int32 CollisionGroupedCount = -1; // box count when the groups were built, to spot stale groups
	float CollisionMinHalfExtent = -1.f; // thinnest half-size over all boxes
	/** Clusters the boxes into groups of at most MaxPerGroup neighbours. Call again after editing CollisionBoxes. */
	void BuildCollisionGroups(int32 MaxPerGroup = 16);
	bool HasCollisionGroups() const { return CollisionGroups.Num() > 0 && CollisionGroupedCount == CollisionBoxes.Num(); }
	/** Visits the collision boxes, skipping whole groups that fail GroupTest(Min, Max). Visit(Center, HalfExtent)
	 *  returns false to stop. Without groups every box is visited, so the result never depends on the grouping. */
	template <typename TGroupTest, typename TVisit>
	void ForEachPart(TGroupTest&& GroupTest, TVisit&& Visit) const
	{
		if (CollisionBoxes.Num() == 0)
		{
			const FVector H = HitVolumeSize() * 0.5;
			if (GroupTest(-H, H)) Visit(FVector::ZeroVector, H);
			return;
		}
		if (!HasCollisionGroups())
		{
			for (const FCollisionBox& B : CollisionBoxes) { if (!Visit(B.Center, B.HalfExtent)) return; }
			return;
		}
		for (const FCollisionGroup& G : CollisionGroups)
		{
			if (!GroupTest(G.Min, G.Max)) continue;
			for (int32 k = G.First; k < G.First + G.Count; ++k)
			{
				const FCollisionBox& B = CollisionBoxes[CollisionGroupOrder[k]];
				if (!Visit(B.Center, B.HalfExtent)) return;
			}
		}
	}
	/** Ship-local bounds of every collision part, the HitVolumeSize box when proxy-free. */
	void PartBounds(FVector& OutMin, FVector& OutMax) const;
	/** Is a ship-local point inside any collision part? */
	bool PointInAnyPart(const FVector& Local) const;

	/** Optional hangar bay, carved out of CollisionBoxes at load, CarveHangarBay. Unset = no carved bay. */
	UPROPERTY() FHangarBay HangarBay;
	/** Cuts HangarBay out of the collision boxes. Safe to call twice. */
	void CarveHangarBay();
	/** Gives the ship its own copy of the interior: the walkable hangar becomes the carved bay, and the rest of the deck
	 *  is stretched along the hull and lowered to the bay floor. Call after CarveHangarBay. */
	void FitInteriorToBay();
	/** True when at least 90% of every room's floor lies inside the hull or the bay. */
	bool DeckFitsInsideHull(const FInteriorLayoutDefinition& Deck) const;
	/** The share of the deck's floor area that lies inside the hull or the bay. */
	double DeckInsideHullShare(const FInteriorLayoutDefinition& Deck) const;
	TSharedPtr<FInteriorLayoutDefinition> OwnInterior;

	/** Optional authored hull openings. If none matches, the opening is worked out at runtime. */
	UPROPERTY() TArray<FShipOpening> Openings;
	const FShipOpening* FindOpening(FName Kind) const
	{
		for (const FShipOpening& O : Openings) { if (O.Kind == Kind) return &O; }
		return nullptr;
	}

	/** Radius around the ship's origin that encloses every collision box. */
	float ProxyBoundingRadius() const
	{
		float R = 0.5f * FMath::Sqrt(LengthMeters * LengthMeters + WidthMeters * WidthMeters + HeightMeters * HeightMeters);
		for (const FCollisionBox& Box : CollisionBoxes)
		{
			const float Far = FMath::Sqrt(
				FMath::Square(FMath::Abs(Box.Center.X) + Box.HalfExtent.X) +
				FMath::Square(FMath::Abs(Box.Center.Y) + Box.HalfExtent.Y) +
				FMath::Square(FMath::Abs(Box.Center.Z) + Box.HalfExtent.Z));
			R = FMath::Max(R, Far);
		}
		return R;
	}

	int32 GetPopulationCost() const
	{
		if (PopulationCost > 0) return PopulationCost;
		switch (ShipClass)
		{
		case EShipClass::Fighter:
		case EShipClass::Bomber:
		case EShipClass::Interceptor: return 0; // small craft come as squadrons
		case EShipClass::Structure: return 0;   // ground structures are placed by the map, never called in
		case EShipClass::Corvette: return 1;
		case EShipClass::Frigate: return 2;
		case EShipClass::Carrier: return 4;
		case EShipClass::Cruiser: return 3;
		default: return 5; // battleship, titan
		}
	}
};

USTRUCT()
struct SUIDATA_API FHardpointSlot
{
	GENERATED_BODY()

	/** Unique within the layout, for example "turret_top_01". */
	UPROPERTY() FName SlotId;
	UPROPERTY() EHardpointType Type = EHardpointType::Weapon;
	/** Position normalised to ship length, X from -0.5 stern to +0.5 bow. */
	UPROPERTY() FVector NormalizedPosition = FVector::ZeroVector;
	/** Default mount direction in ship-local axes. */
	UPROPERTY() FVector MountForward = FVector::ForwardVector;
	/** Hull normal under the mount, ship-local. Yaw turns around it and pitch is measured from the plane under it.
	 *  Zero = the ship's up. Written by Tools/sync_turret_hardpoints.py. */
	UPROPERTY() FVector MountUp = FVector::ZeroVector;
	/** Firing arcs relative to the mount, degrees. */
	UPROPERTY() float YawMin = -60.f;
	UPROPERTY() float YawMax = 60.f;
	UPROPERTY() float PitchMin = -10.f;
	UPROPERTY() float PitchMax = 75.f;
	UPROPERTY() float BaseHealth = 200.f;
	UPROPERTY() EArmorType ArmorType = EArmorType::Medium;
	UPROPERTY() FName DefaultWeapon;
	const FWeaponDefinition* Weapon = nullptr; // resolved
};

USTRUCT()
struct SUIDATA_API FHardpointLayoutDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() TArray<FHardpointSlot> Slots;

	const FHardpointSlot* FindSlot(FName InSlotId) const
	{
		return Slots.FindByPredicate([InSlotId](const FHardpointSlot& S) { return S.SlotId == InSlotId; });
	}
};

// --- Interiors ---

/** A walkable room or corridor: an axis-aligned box in ship-local metres. */
USTRUCT()
struct SUIDATA_API FInteriorRoom
{
	GENERATED_BODY()

	UPROPERTY() FName RoomId;
	/** Centre of the box in ship-local metres. */
	UPROPERTY() FVector Center = FVector::ZeroVector;
	/** Half-size of the box in ship-local metres. */
	UPROPERTY() FVector Extent = FVector(5.0, 5.0, 2.5);
	/** The hardpoint this room houses - shield_gen, engine... None = not a system room. */
	UPROPERTY() FName SystemSlotId;

	/** Floor level, bottom of the box, in ship-local metres. */
	double FloorZ() const { return Center.Z - Extent.Z; }
	/** True when - X, Y - is within the room's footprint, inset by Margin. */
	bool ContainsXY(const FVector& P, double Margin = 0.0) const
	{
		return FMath::Abs(P.X - Center.X) <= Extent.X - Margin && FMath::Abs(P.Y - Center.Y) <= Extent.Y - Margin;
	}
};

/** A window in the hull: where it is and which way it looks out, ship-local. */
USTRUCT()
struct SUIDATA_API FInteriorWindow
{
	GENERATED_BODY()

	UPROPERTY() FVector Position = FVector::ZeroVector;
	UPROPERTY() FVector Forward = FVector::ForwardVector; // outward normal
	UPROPERTY() FVector2D Size = FVector2D(3.0, 2.0); // width, height
};

/** A ship's walkable interior: rooms, crew posts and windows, all in ship-local metres. The interior is simulated
 *  in this frame and drawn riding the ship. */
USTRUCT()
struct SUIDATA_API FInteriorLayoutDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() TArray<FInteriorRoom> Rooms;
	/** Where crew and boarders appear, on the floor. */
	UPROPERTY() TArray<FVector> SpawnPoints;
	UPROPERTY() TArray<FInteriorWindow> Windows;
	/** The deck's up in ship-local axes, usually +Z. */
	UPROPERTY() FVector DeckUp = FVector::UpVector;
	/** Open ground on a planet rather than a deck: no walls or ceiling, and the floor follows the planet's curve. */
	UPROPERTY() bool bOpenGround = false;
	/** Holes in the floor nobody may step into, a belly hangar's door, as ship-local XY rectangles. */
	TArray<FBox2D> FloorHoles;

	const FInteriorRoom* FindRoom(FName InRoomId) const
	{
		return Rooms.FindByPredicate([InRoomId](const FInteriorRoom& R) { return R.RoomId == InRoomId; });
	}
};

/** A kind of person aboard a ship: crew or boarding marines. */
USTRUCT()
struct SUIDATA_API FTroopDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() float MaxHealth = 100.f;
	UPROPERTY() float WalkSpeed = 4.f; // m/s
	UPROPERTY() float RunSpeed = 7.f;
	/** Crew guard their posts. Marines board ships and hit harder. */
	UPROPERTY() ESuiTroopRole Role = ESuiTroopRole::Crew;

	// Hitscan blaster.
	UPROPERTY() float WeaponRangeMeters = 25.f;
	UPROPERTY() float WeaponDamage = 12.f;      // per shot that lands
	UPROPERTY() float FireIntervalSeconds = 0.6f;
	UPROPERTY() float Accuracy = 0.7f; // hit chance at point blank, falling to about 0 at max range

	/** Key in the active visual set. */
	UPROPERTY() FName VisualKey;
	/** Look of this troop's blaster bolts. */
	UPROPERTY() FName WeaponVisualKey;
};

// --- Weapons ---

USTRUCT()
struct SUIDATA_API FProjectileDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() EDamageType DamageType = EDamageType::Laser;
	UPROPERTY() float BaseDamage = 25.f;
	UPROPERTY() float Speed = 600.f;
	UPROPERTY() float LifetimeSeconds = 4.f;
	/** Passes straight through shields to the hull, EaW torpedoes. */
	UPROPERTY() bool bBypassesShields = false;
	UPROPERTY() bool bIsHoming = false;
	UPROPERTY() float TurnRateDeg = 90.f;
	/** Key in the projectile visual catalog. */
	UPROPERTY() FName VisualKey;
	/** A hit knocks the target's engines and guns out for this long, like EaW's planetary ion cannon. 0 = normal shot. */
	UPROPERTY() float IonDisableSeconds = 0.f;
};

USTRUCT()
struct SUIDATA_API FWeaponDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() FName Projectile;
	const FProjectileDefinition* ProjectileDefinition = nullptr; // resolved

	UPROPERTY() float RangeMeters = 1500.f;
	UPROPERTY() float FireRateRoundsPerSec = 1.5f;
	UPROPERTY() int32 SalvoCount = 2;
	UPROPERTY() float SalvoDelaySeconds = 0.15f;
	UPROPERTY() ETargetPriority TargetPriority = ETargetPriority::Any;
	UPROPERTY() float TurretTrackingSpeedDeg = 45.f;
	/** Default arcs for authoring new slots. At runtime the slot's own arcs apply. */
	UPROPERTY() float YawMinDeg = -60.f;
	UPROPERTY() float YawMaxDeg = 60.f;
	UPROPERTY() float PitchMinDeg = -10.f;
	UPROPERTY() float PitchMaxDeg = 75.f;
	UPROPERTY() FName FireSoundKey;
	UPROPERTY() FName MuzzleVfxKey;
};

USTRUCT()
struct SUIDATA_API FAbilityStatModifiers
{
	GENERATED_BODY()

	UPROPERTY() float SpeedMultiplier = 1.f;
	UPROPERTY() float TurnRateMultiplier = 1.f;
	UPROPERTY() float ShieldRechargeMultiplier = 1.f;
	UPROPERTY() float DamageMultiplier = 1.f;
	UPROPERTY() float RangeMultiplier = 1.f;

	/** True when every multiplier is 1, the module does nothing. */
	bool IsIdentity() const
	{
		return FMath::IsNearlyEqual(SpeedMultiplier, 1.f) && FMath::IsNearlyEqual(TurnRateMultiplier, 1.f)
			&& FMath::IsNearlyEqual(ShieldRechargeMultiplier, 1.f) && FMath::IsNearlyEqual(DamageMultiplier, 1.f)
			&& FMath::IsNearlyEqual(RangeMultiplier, 1.f);
	}

	/** Stacks two modifier sets, multiplicative. */
	static FAbilityStatModifiers Combine(const FAbilityStatModifiers& A, const FAbilityStatModifiers& B)
	{
		FAbilityStatModifiers R;
		R.SpeedMultiplier = A.SpeedMultiplier * B.SpeedMultiplier;
		R.TurnRateMultiplier = A.TurnRateMultiplier * B.TurnRateMultiplier;
		R.ShieldRechargeMultiplier = A.ShieldRechargeMultiplier * B.ShieldRechargeMultiplier;
		R.DamageMultiplier = A.DamageMultiplier * B.DamageMultiplier;
		R.RangeMultiplier = A.RangeMultiplier * B.RangeMultiplier;
		return R;
	}
};

/** An ability built from optional parts: stat modifiers on the caster for a while, and/or a salvo at a target. */
USTRUCT()
struct SUIDATA_API FAbilityDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() float CooldownSeconds = 30.f;
	UPROPERTY() float DurationSeconds = 10.f;
	UPROPERTY() EAbilityTargetType TargetType = EAbilityTargetType::Self;
	UPROPERTY() float RangeMeters = 0.f;
	UPROPERTY() FAbilityStatModifiers StatModifiers;
	UPROPERTY() FName Projectile;
	const FProjectileDefinition* ProjectileDefinition = nullptr; // resolved
	UPROPERTY() int32 ProjectileCount = 1;
	UPROPERTY() float ProjectileSpreadDeg = 0.f;
	UPROPERTY() FName ActivationSoundKey;
	UPROPERTY() FName VfxKey;

	int32 GetProjectileCount() const { return FMath::Max(1, ProjectileCount); }
	/** True when the ability applies a timed modifier to its caster. */
	bool HasTimedModifiers() const { return DurationSeconds > 0.f && !StatModifiers.IsIdentity(); }
	/** True when the ability needs a target unit. */
	bool NeedsTargetUnit() const { return TargetType == EAbilityTargetType::Enemy || TargetType == EAbilityTargetType::Friendly; }
};

// --- Squadrons and fleets ---

USTRUCT()
struct SUIDATA_API FFormationDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	/** Wingman offsets in metres relative to the leader at the origin, leader-local axes. */
	UPROPERTY() TArray<FVector> SlotOffsets;

	/** Slot 0 is the leader. Slots past the authored list repeat it, scaled outward by tier. */
	FVector GetOffset(int32 Index) const
	{
		if (SlotOffsets.Num() == 0 || Index == 0) return FVector::ZeroVector;
		const int32 SlotIndex = Index - 1;
		if (SlotIndex < SlotOffsets.Num()) return SlotOffsets[SlotIndex];
		const int32 Tier = SlotIndex / SlotOffsets.Num() + 1;
		return SlotOffsets[SlotIndex % SlotOffsets.Num()] * Tier;
	}
};

USTRUCT()
struct SUIDATA_API FSquadronDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() FName CraftDefinition;
	const FShipDefinition* Craft = nullptr; // resolved
	UPROPERTY() int32 SquadronSize = 5;
	UPROPERTY() FName DefaultFormation;
	const FFormationDefinition* Formation = nullptr; // resolved

	/** Fighter/Interceptor squadrons dogfight; Bomber squadrons make attack runs on capital ships. */
	UPROPERTY() EShipClass Role = EShipClass::Fighter;
	/** Enemies within this distance of the escort/patrol point are engaged automatically. */
	UPROPERTY() float EngageRangeMeters = 3000.f;
	/** Bombers: distance at which the formation breaks into its attack run. */
	UPROPERTY() float AttackRunDistance = 800.f;
	/** Fighters and bombers break off when closer than this to the target. */
	UPROPERTY() float BreakoffDistance = 150.f;
	/** Bombers: how far to fly out past the target before turning for the next run. */
	UPROPERTY() float ExtendDistance = 600.f;
	/** Bombers: attack runs before returning to the carrier to rearm, 0 = never return. */
	UPROPERTY() int32 AttackRunsPerSortie = 3;
	/** Throttle while cruising in formation (0.2..1). */
	UPROPERTY() float CruiseThrottle = 0.75f;
	/** Population when called in directly, not launched from a carrier. */
	UPROPERTY() int32 PopulationCost = 1;

	bool IsBomberRole() const { return Role == EShipClass::Bomber; }
	int32 GetPopulationCost() const { return FMath::Max(0, PopulationCost); }
};

USTRUCT()
struct SUIDATA_API FFactionDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() FLinearColor PrimaryColor = FLinearColor(0.1f, 0.45f, 0.95f, 1.f);
	UPROPERTY() FLinearColor SecondaryColor = FLinearColor(0.9f, 0.8f, 0.2f, 1.f);
	UPROPERTY() FLinearColor EngineGlowColor = FLinearColor(0.2f, 0.7f, 1.5f, 1.f);
};

USTRUCT()
struct SUIDATA_API FFleetRosterEntry
{
	GENERATED_BODY()

	/** Ship to call in, None for a squadron entry. */
	UPROPERTY() FName Ship;
	/** Squadron to call in, used when no ship is set. */
	UPROPERTY() FName Squadron;
	/** How many can be called in this battle, -1 = unlimited. */
	UPROPERTY() int32 Count = 1;

	const FShipDefinition* ShipDefinition = nullptr;         // resolved
	const FSquadronDefinition* SquadronDefinition = nullptr; // resolved

	FName GetId() const { return !Ship.IsNone() ? Ship : Squadron; }
};

/** What one side can call in during a battle, EaW-style reinforcements. */
USTRUCT()
struct SUIDATA_API FFleetRosterDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() TArray<FFleetRosterEntry> Entries;

	const FFleetRosterEntry* Find(FName DefinitionId) const
	{
		return Entries.FindByPredicate([DefinitionId](const FFleetRosterEntry& E) { return E.GetId() == DefinitionId; });
	}
};

/** How an AI fleet commander plays, one per difficulty. */
USTRUCT()
struct SUIDATA_API FAiProfileDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	/** Seconds between the commander's decisions, lower = sharper. */
	UPROPERTY() float DecisionIntervalSeconds = 1.5f;
	/** Seconds between reinforcement calls while there is population room. */
	UPROPERTY() float ReinforceIntervalSeconds = 12.f;
	/** Population of capital ships gathered before the fleet attacks. */
	UPROPERTY() int32 AttackPopulation = 10;
	/** Attack anyway after gathering this long, seconds. */
	UPROPERTY() float MaxGatherSeconds = 90.f;
	/** While attacking, fall back and regroup when capital-ship population drops below this. */
	UPROPERTY() int32 RegroupPopulation = 4;
	/** Ships prefer one shared fleet target when it is in their range. */
	UPROPERTY() bool bFocusFire = true;
	/** Aim at shield generators while the target's shields are up. */
	UPROPERTY() bool bTargetShieldGenerators = false;
	/** Call in counters to what the enemy fields. */
	UPROPERTY() bool bCounterPick = true;
	/** Send bombers at the enemy flagship whenever it is within reach. */
	UPROPERTY() bool bHuntFlagship = false;
	UPROPERTY() bool bUseAbilities = true;
	/** Chance per decision that a ship uses an ability whose conditions are met (0..1). */
	UPROPERTY() float AbilityChance = 0.6f;

	float GetDecisionIntervalSeconds() const { return FMath::Max(0.1f, DecisionIntervalSeconds); }
	float GetReinforceIntervalSeconds() const { return FMath::Max(1.f, ReinforceIntervalSeconds); }
	int32 GetAttackPopulation() const { return FMath::Max(1, AttackPopulation); }
	float GetMaxGatherSeconds() const { return FMath::Max(0.f, MaxGatherSeconds); }
	int32 GetRegroupPopulation() const { return FMath::Max(0, RegroupPopulation); }
};

// --- Rules and profiles ---

/** Global combat tuning, "combat.default". The defaults are used when none is loaded, for example in tests. */
USTRUCT()
struct SUIDATA_API FCombatRulesDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	static inline const FName DefaultId = TEXT("combat.default");

	// Subsystem damage
	UPROPERTY() float EngineDestroyedSpeedMultiplier = 0.2f;
	/** After an ion disable wears off the ship can't be disabled again for this long, so a fast gun can't pin it. */
	UPROPERTY() float IonDisableImmunitySeconds = 10.f;
	UPROPERTY() float EngineDestroyedAccelMultiplier = 0.2f;
	UPROPERTY() float SensorDestroyedRangeMultiplier = 0.5f;
	// Damage resolution
	UPROPERTY() float HardpointHitHullShare = 1.f;
	UPROPERTY() float HardpointHitRadiusFraction = 0.15f;
	UPROPERTY() float HardpointPickRadiusFraction = 0.12f;
	// Projectiles
	UPROPERTY() float ProjectileHitRadiusMeters = 1.5f;
	UPROPERTY() float MuzzleOffsetMeters = 2.f;
	// Turrets
	UPROPERTY() int32 TurretRetargetIntervalTicks = 15;
	UPROPERTY() float TurretAimToleranceDeg = 5.f;
	UPROPERTY() float TargetPriorityBonus = 1000.f;
	UPROPERTY() float ReturnFireWindowSeconds = 10.f;
	/** Chance that a ready point-defence gun shoots down an incoming torpedo or missile. */
	UPROPERTY() float PointDefenceInterceptChance = 0.6f;
	// Orders
	UPROPERTY() float AttackStandOffFraction = 0.8f;
	// Lifecycle
	UPROPERTY() float DeathDespawnDelaySeconds = 3.f;
	// Movement
	UPROPERTY() float CapitalPitchRateFactor = 0.5f;
	UPROPERTY() float CapitalBoostMultiplier = 1.35f;
	UPROPERTY() float CapitalBrakeMultiplier = 1.25f;
	UPROPERTY() float FighterBoostSpeedMultiplier = 1.75f;
	UPROPERTY() float FighterBoostAccelMultiplier = 1.5f;
	UPROPERTY() float NavigatorSteeringGain = 2.5f;
	UPROPERTY() float NavigatorUpAlignGain = 1.5f;
	UPROPERTY() float PlanetRouteClearanceMeters = 400.f;
	// Shields
	UPROPERTY() float ShieldRegenDelaySeconds = 4.f;
	/** Fighters, interceptors and bombers get their shields back sooner than big ships. */
	UPROPERTY() float SmallCraftShieldRegenDelaySeconds = 1.5f;
	UPROPERTY() bool bShieldHitsDelayRegen = true;
	// Squadron AI
	UPROPERTY() int32 SquadronDecisionIntervalTicks = 6;
	UPROPERTY() float SquadronLodDistanceFactor = 2.f;
	UPROPERTY() int32 SquadronLodIntervalMultiplier = 4;
	UPROPERTY() float LaunchClearSeconds = 2.f;
	UPROPERTY() float DockDistanceFraction = 0.15f;
	UPROPERTY() float SquadronOrbitRadiusMeters = 400.f;
	UPROPERTY() float AttackReleaseMaxSeconds = 6.f;
	UPROPERTY() float SquadronTravelMaxSeconds = 90.f;
	// Fighters strafing the ground: a shot only hurts a trooper landing this close, so small targets are hard to hit.
	UPROPERTY() float GroundShotSplashMeters = 1.f;
	UPROPERTY() float GroundShotScatterMeters = 10.f; // a fighter strafing troops aims somewhere within this of its trooper: small targets are hard to hit
	UPROPERTY() float StrafePullUpAltitudeMeters = 80.f; // a strafing run pulls up this low over the ground
	UPROPERTY() float StrafeClimbAltitudeMeters = 300.f; // and climbs back this high before the next run
	// Possession
	UPROPERTY() float PlayerAimAssistDeg = 6.f;
	// Collision avoidance and contacts
	UPROPERTY() float AvoidanceLookAheadSeconds = 2.f;
	UPROPERTY() float AvoidanceClearanceMeters = 15.f;
	UPROPERTY() float AvoidanceSteerGain = 2.5f;
	UPROPERTY() float SmallCraftSeparationFactor = 1.2f;
	UPROPERTY() float CapitalAvoidanceWeight = 0.5f;
	UPROPERTY() float CapitalLookAheadMultiplier = 3.f;
	UPROPERTY() float RamDamagePerImpactSpeed = 0.6f;
	UPROPERTY() float RamDamageCooldownSeconds = 0.5f;
	UPROPERTY() float ImpactSpeedRetained = 0.3f;
	UPROPERTY() float SpatialGridCellMeters = 500.f;
	// Sideways velocity, after a collision, bleeds off at this rate per second, so a rammed ship drifts and recovers.
	// Higher = less drift.
	UPROPERTY() float RigidBodyLateralDampingPerSec = 2.0f;        // capital ships
	UPROPERTY() float RigidBodyFighterLateralDampingPerSec = 3.0f; // small craft turn tighter, drift less
	// How fast spin recovers toward the commanded turn rate, in degrees/s^2, when the ship has no AngularAccelerationDeg.
	UPROPERTY() float DefaultAngularAccelDeg = 720.f;
	// Share of the closing speed returned as bounce, 0 = no bounce.
	UPROPERTY() float CollisionRestitution = 0.1f;
	// Every body pulls every ship toward its centre and the pulls add up. Surface gravity grows with the body's size:
	// GravitySurfaceAccel at GravityReferenceRadius, capped at GravityMaxSurfaceAccel, unless the body sets its own.
	// It falls off with distance and stops at the top of the pull, so ships in orbit fly freely. Keep each map's orbit
	// floor above its planet's pull.
	UPROPERTY() float GravitySurfaceAccel = 5.88f; // m/s^2 at the surface of a reference-size body
	UPROPERTY() float GravityReferenceRadius = 3000.f; // m
	UPROPERTY() float GravityMaxSurfaceAccel = 30.f; // m/s^2
	UPROPERTY() float GravityPullRadiusFraction = 0.1f; // pull height as a fraction of the body's radius
	UPROPERTY() float GravityDragPerSec = 0.25f; // air drag while falling. Terminal velocity is about accel / drag
	// Touching the ground slower than this does no damage, so a craft resting on it isn't hurt.
	UPROPERTY() float GroundRestSpeedThreshold = 3.f;     // m/s
	// Sliding friction on the ground, and how fast a tumble dies on the ground and in the air.
	UPROPERTY() float GroundFriction = 0.6f;
	UPROPERTY() float GroundAngularDampingPerSec = 0.2f;
	UPROPERTY() float SpinDampingPerSec = 1.0f;
	// Gravity wells: round every body, and round ships that project one, ships fly at their normal speed. Outside every
	// well they cruise faster the further out they are, up to CruiseSpeedMultiplier.
	UPROPERTY() float GravityWellRadii = 2.5f; // a body's well radius in body radii, unless the body sets its own
	UPROPERTY() float CruiseSpeedMultiplier = 20.f;
	UPROPERTY() float CruiseRampFraction = 0.25f; // full cruise this far past a well's edge, as a fraction of its radius
	// Reinforcements
	UPROPERTY() float HyperspaceArrivalSeconds = 2.5f;
	UPROPERTY() float HyperspaceArrivalDistance = 3000.f;
	UPROPERTY() float ArrivalVulnerableSeconds = 5.f;
	UPROPERTY() float HyperspaceDepartureSeconds = 2.5f;

	// Clamped getters
	int32 GetTurretRetargetIntervalTicks() const { return FMath::Max(1, TurretRetargetIntervalTicks); }
	float GetShieldRegenDelaySeconds(bool bSmallCraft = false) const { return FMath::Max(0.f, bSmallCraft ? SmallCraftShieldRegenDelaySeconds : ShieldRegenDelaySeconds); }
	int32 GetSquadronDecisionIntervalTicks() const { return FMath::Max(1, SquadronDecisionIntervalTicks); }
	int32 GetSquadronLodIntervalMultiplier() const { return FMath::Max(1, SquadronLodIntervalMultiplier); }
	float GetSpatialGridCellMeters() const { return FMath::Max(50.f, SpatialGridCellMeters); }
	float GetHyperspaceArrivalSeconds() const { return FMath::Max(0.1f, HyperspaceArrivalSeconds); }
	float GetHyperspaceDepartureSeconds() const { return FMath::Max(0.1f, HyperspaceDepartureSeconds); }
};

USTRUCT()
struct SUIDATA_API FDamageMultiplierEntry
{
	GENERATED_BODY()

	UPROPERTY() EDamageType DamageType = EDamageType::Laser;
	UPROPERTY() EArmorType ArmorType = EArmorType::Medium;
	UPROPERTY() float Multiplier = 1.f;
};

USTRUCT()
struct SUIDATA_API FShieldMultiplierEntry
{
	GENERATED_BODY()

	UPROPERTY() EDamageType DamageType = EDamageType::Laser;
	/** How effective this damage type is against shields, 0 = shields fully block it. */
	UPROPERTY() float Multiplier = 1.f;
};

USTRUCT()
struct SUIDATA_API FDamageTableDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	static inline const FName DefaultId = TEXT("damage.default");

	UPROPERTY() TArray<FDamageMultiplierEntry> Entries;
	UPROPERTY() TArray<FShieldMultiplierEntry> ShieldEntries;

	/** Damage-type multiplier against an armour type, 1 when not listed. */
	float GetMultiplier(EDamageType InDamage, EArmorType InArmor) const
	{
		for (const FDamageMultiplierEntry& E : Entries)
		{
			if (E.DamageType == InDamage && E.ArmorType == InArmor) return E.Multiplier;
		}
		return 1.f;
	}

	/** Damage-type multiplier against shields, 1 when not listed. */
	float GetShieldMultiplier(EDamageType InDamage) const
	{
		for (const FShieldMultiplierEntry& E : ShieldEntries)
		{
			if (E.DamageType == InDamage) return E.Multiplier;
		}
		return 1.f;
	}
};

USTRUCT()
struct SUIDATA_API FScaleProfileDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	/** Model and visual size multiplier, 1 = 1 unit per metre. */
	UPROPERTY() float SizeScale = 1.f;
	/** Ranges, sensors, spacing and map radius multiplier. */
	UPROPERTY() float DistanceScale = 1.f;
	/** Velocity and acceleration multiplier. */
	UPROPERTY() float SpeedScale = 1.f;
	UPROPERTY() float MinCameraDistance = 15.f;
	UPROPERTY() float MaxCameraDistance = 15000.f;
	UPROPERTY() float DefaultMapRadius = 8000.f;

	float ToWorldSize(float Meters) const { return Meters * SizeScale; }
	float ToWorldDistance(float Meters) const { return Meters * DistanceScale; }
	float ToWorldSpeed(float MetersPerSecond) const { return MetersPerSecond * SpeedScale; }
};

// --- Maps ---

/** A ground structure at a surface site: which one, whose, and where in the site. */
USTRUCT()
struct SUIDATA_API FSurfaceStructure
{
	GENERATED_BODY()

	/** A ship definition with shipClass Structure. */
	UPROPERTY() FName DefinitionId;
	UPROPERTY() FName FactionId;
	/** Offset from the site's centre along the surface, metres - east = growing longitude, north = growing latitude. */
	UPROPERTY() float EastMeters = 0.f;
	UPROPERTY() float NorthMeters = 0.f;
	/** Which way it faces round its up, degrees from north. */
	UPROPERTY() float HeadingDeg = 0.f;
};

/** A place on a body's surface with the ground structures that stand there when the battle starts. */
USTRUCT()
struct SUIDATA_API FSurfaceSite
{
	GENERATED_BODY()

	UPROPERTY() FName Id;
	UPROPERTY() float LatitudeDeg = 0.f;
	UPROPERTY() float LongitudeDeg = 0.f;
	/** Size of the site on the surface, metres. */
	UPROPERTY() float Radius = 0.f;
	/** Ground battle map for this site. */
	UPROPERTY() FName GroundMapId;
	/** Ground structures standing here when the battle starts. */
	UPROPERTY() TArray<FSurfaceStructure> Structures;
};

/**
 * A solid body in a battle: planet, moon or asteroid. Nothing may enter it. Shots and sight lines stop at it.
 * Planets and moons also define the local "up", away from their centre. Asteroids are only obstacles.
 */
USTRUCT()
struct SUIDATA_API FCelestialBody
{
	GENERATED_BODY()

	UPROPERTY() FName Id;
	UPROPERTY() ECelestialBodyKind Kind = ECelestialBodyKind::Planet;
	UPROPERTY() FVector Position = FVector::ZeroVector;
	/** Radius of the solid surface, metres. */
	UPROPERTY() float Radius = 0.f;
	/** Latitude/longitude grid orientation - all zero = identity: latitude 90 is +Z, longitude 0 is +X. */
	UPROPERTY() FQuat Orientation = FQuat(0, 0, 0, 0);
	/** Defines "up", away from its centre, for nearby ships, the camera and orders. */
	UPROPERTY() bool bDefinesLocalFrame = false;
	/** Ships route around this body instead of flying into it. */
	UPROPERTY() bool bRouteAround = false;
	/** Surface gravity in m/s^2. 0 = worked out from the body's size. */
	UPROPERTY() float SurfaceGravity = 0.f;
	/** How high this body's pull reaches above its surface. 0 = GravityPullRadiusFraction x Radius. */
	UPROPERTY() float GravityPullAltitude = 0.f;
	/** Radius of the gravity well from the centre, metres. Ships inside fly at normal speed and ride along with the body.
	 *  0 = GravityWellRadii x Radius. */
	UPROPERTY() float GravityWellRadius = 0.f;
	/** Height of the atmosphere above the surface, looks only. */
	UPROPERTY() float AtmosphereHeight = 0.f;
	UPROPERTY() FLinearColor AtmosphereColor = FLinearColor(0, 0, 0, 0);
	/** Surface colours - lowlands, highlands. All zero = derived from the atmosphere colour. */
	UPROPERTY() FLinearColor SurfaceColorA = FLinearColor(0, 0, 0, 0);
	UPROPERTY() FLinearColor SurfaceColorB = FLinearColor(0, 0, 0, 0);
	UPROPERTY() TArray<FSurfaceSite> SurfaceSites;
	/** The body this one orbits, None = fixed. The orbit runs on rails at the Keplerian rate for the parent's mass. */
	UPROPERTY() FName OrbitParentId;
	/** Speeds up the orbit so it shows during a battle. 1 = real rate, 0 = fixed. */
	UPROPERTY() float OrbitSpeedScale = 1.f;

	// Orbit state, worked out at the start and advanced each tick.
	bool bOrbiting = false;
	double OrbitOmega = 0.0; // rad/s, already scaled
	double OrbitRadius = 0.0;       // radius from the parent centre
	double OrbitAngle = 0.0;        // current angle in the orbit plane
	FVector OrbitU = FVector::ZeroVector; // orbit plane: Position = OrbitCenterPosition + OrbitRadius * (U cos + V sin)
	FVector OrbitV = FVector::ZeroVector;
	FVector OrbitCenterPosition = FVector::ZeroVector; // the parent's centre
	FVector OrbitVelocity = FVector::ZeroVector; // ships near the body ride along with it

	static bool IsUnset(const FLinearColor& C) { return C.R == 0.f && C.G == 0.f && C.B == 0.f && C.A == 0.f; }

	/** The grid orientation, with an all-zero, unset, quaternion read as identity. */
	FQuat GetOrientation() const
	{
		return Orientation.X == 0 && Orientation.Y == 0 && Orientation.Z == 0 && Orientation.W == 0 ? FQuat::Identity : Orientation;
	}

	FLinearColor BaseColor() const
	{
		return IsUnset(AtmosphereColor) ? FLinearColor(0.3f, 0.45f, 0.7f, 1.f) : FLinearColor(AtmosphereColor.R, AtmosphereColor.G, AtmosphereColor.B, 1.f);
	}
	/** Lowland colour: as authored, or a dark version of the atmosphere colour. */
	FLinearColor SurfaceA() const { return IsUnset(SurfaceColorA) ? FMath::Lerp(BaseColor(), FLinearColor::Black, 0.45f) : SurfaceColorA; }
	/** Highland colour: as authored, or a light, desaturated version of the atmosphere colour. */
	FLinearColor SurfaceB() const { return IsUnset(SurfaceColorB) ? FMath::Lerp(BaseColor(), FLinearColor(0.85f, 0.8f, 0.7f, 1.f), 0.45f) : SurfaceColorB; }
	/** Atmosphere glow colour, opaque. A pale blue when unset. */
	FLinearColor AtmosphereGlow() const
	{
		return IsUnset(AtmosphereColor) ? FLinearColor(0.45f, 0.65f, 1.f, 1.f) : FLinearColor(AtmosphereColor.R, AtmosphereColor.G, AtmosphereColor.B, 1.f);
	}
};

/** A sphere where ships come in from hyperspace and leave through it. Any side may use any jump point. */
USTRUCT()
struct SUIDATA_API FJumpPoint
{
	GENERATED_BODY()

	UPROPERTY() FName Id;
	/** World position, or the offset from the body's centre when BodyId is set. */
	UPROPERTY() FVector Center = FVector::ZeroVector;
	UPROPERTY() float Radius = 0.f;
	/** The body it moves with, None = fixed in space. */
	UPROPERTY() FName BodyId;
};

/** One ship or squadron that starts the battle on the map. */
USTRUCT()
struct SUIDATA_API FStartingUnit
{
	GENERATED_BODY()

	/** Ship or squadron definition ID. */
	UPROPERTY() FName DefinitionId;
	UPROPERTY() FVector Position = FVector::ZeroVector;
	/** LegacyYaw: heading in degrees round the up axis, 0 = +X. */
	UPROPERTY() float Yaw = 0.f;
	UPROPERTY() EStartingOrientation Orientation = EStartingOrientation::LegacyYaw;
	/** Explicit: the ship's forward and up. */
	UPROPERTY() FVector Forward = FVector::ZeroVector;
	UPROPERTY() FVector Up = FVector::ZeroVector;
	/** This side's flagship: losing it loses the battle when the map uses FlagshipDestroyed. */
	UPROPERTY() bool bIsFlagship = false;
};

/** Everything one side brings to a battle. */
USTRUCT()
struct SUIDATA_API FBattleSide
{
	GENERATED_BODY()

	UPROPERTY() FName FactionId;
	UPROPERTY() FName Roster;
	const FFleetRosterDefinition* RosterDefinition = nullptr; // resolved
	/** Maximum total population of reinforced and starting units alive at once. */
	UPROPERTY() int32 PopulationCap = 20;
	/** The jump point this side's fleet starts near. The AI calls its reinforcements in here. */
	UPROPERTY() FName HomeJumpPoint;
	UPROPERTY() TArray<FStartingUnit> StartingFleet;
};

USTRUCT()
struct SUIDATA_API FBattleMapDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	UPROPERTY() float MapRadius = 8000.f;
	UPROPERTY() float MaxAltitude = 3000.f;

	/** Backdrop planet of maps authored before bodies existed, see GetBodies. */
	UPROPERTY() FVector PlanetPosition = FVector(12000.f, 0.f, -6000.f);
	UPROPERTY() float PlanetRadius = 4000.f;
	UPROPERTY() FLinearColor PlanetAtmosphereColor = FLinearColor(0.2f, 0.5f, 0.9f, 0.5f);

	UPROPERTY() FVector SunDirection = FVector(0.7f, -0.4f, -0.6f);
	UPROPERTY() FLinearColor BackgroundColor = FLinearColor(0.01f, 0.012f, 0.03f, 1.f);
	/** Nebula colours, all zero = default blue / violet. */
	UPROPERTY() FLinearColor NebulaColorA = FLinearColor(0, 0, 0, 0);
	UPROPERTY() FLinearColor NebulaColorB = FLinearColor(0, 0, 0, 0);
	UPROPERTY() float StarDensity = 0.5f;

	/** Visual set the battle opens with, for example visualset.swhero. None = greybox. */
	UPROPERTY() FName DefaultVisualSet;

	UPROPERTY() TArray<FBattleSide> Sides;
	/** Where ships enter and leave the system. */
	UPROPERTY() TArray<FJumpPoint> JumpPoints;

	/** Planets, moons and asteroids. Empty: the backdrop planet above is used as an obstacle only. */
	UPROPERTY() TArray<FCelestialBody> Bodies;
	UPROPERTY() EBattleBoundsMode BoundsMode = EBattleBoundsMode::LegacyCylinder;
	/** PlanetShell: lowest altitude above any body, and how far past the outermost body ships may go. */
	UPROPERTY() float OrbitMinAltitude = 300.f;
	UPROPERTY() float OrbitMaxAltitude = 4000.f;

	/** EVictoryConditions bit mask. */
	UPROPERTY() int32 VictoryConditions = EVictoryConditions::FleetDestroyed | EVictoryConditions::FlagshipDestroyed;
	/** Flagships get this much more hull than a normal ship of their class. */
	UPROPERTY() float FlagshipHullMultiplier = 3.f;

	/** Filled by ResolveBodies. Old maps get their backdrop planet as an obstacle that doesn't set the up. */
	TArray<FCelestialBody> ResolvedBodies;

	FVector GetSunDirection() const { return SunDirection.SizeSquared() > 1e-4 ? SunDirection.GetSafeNormal() : FVector::DownVector; }
	FLinearColor GetNebulaColorA() const { return FCelestialBody::IsUnset(NebulaColorA) ? FLinearColor(0.12f, 0.22f, 0.45f, 1.f) : NebulaColorA; }
	FLinearColor GetNebulaColorB() const { return FCelestialBody::IsUnset(NebulaColorB) ? FLinearColor(0.35f, 0.12f, 0.4f, 1.f) : NebulaColorB; }
	float GetFlagshipHullMultiplier() const { return FMath::Max(0.1f, FlagshipHullMultiplier); }
	bool HasVictoryCondition(EVictoryConditions::Type C) const { return (VictoryConditions & C) != 0; }

	const TArray<FCelestialBody>& GetBodies() const { return ResolvedBodies; }

	const FBattleSide* FindSide(FName Faction) const
	{
		return Sides.FindByPredicate([Faction](const FBattleSide& S) { return S.FactionId == Faction; });
	}

	/** Index of a side's home jump point: the one it names, else the first. INDEX_NONE without jump points. */
	int32 HomeJumpPointIndex(FName Faction) const
	{
		if (JumpPoints.Num() == 0) return INDEX_NONE;
		const FBattleSide* Side = FindSide(Faction);
		const int32 Named = Side ? JumpPoints.IndexOfByPredicate([Side](const FJumpPoint& Point) { return Point.Id == Side->HomeJumpPoint; }) : INDEX_NONE;
		return Named != INDEX_NONE ? Named : 0;
	}

	/** Builds ResolvedBodies from Bodies or the legacy planet fields. */
	void ResolveBodies();
};

// --- Presentation data ---

USTRUCT()
struct SUIDATA_API FGreyboxPrimitive
{
	GENERATED_BODY()

	UPROPERTY() FName Name;
	UPROPERTY() EGreyboxShape Shape = EGreyboxShape::Cube;
	/** Model-local metres. */
	UPROPERTY() FVector Location = FVector::ZeroVector;
	UPROPERTY() FRotator Rotation = FRotator::ZeroRotator;
	/** Size in metres of the 1 m unit shape. */
	UPROPERTY() FVector Scale = FVector::OneVector;
};

/** A named point on a visual: HP_<slot> for a hardpoint, ENG_ for an engine glow, HANGAR_ for a launch point, CAM_ for a camera. */
USTRUCT()
struct SUIDATA_API FVisualMarker
{
	GENERATED_BODY()

	UPROPERTY() FName Name;
	UPROPERTY() FVector Location = FVector::ZeroVector;
	UPROPERTY() FRotator Rotation = FRotator::ZeroRotator;
};

USTRUCT()
struct SUIDATA_API FGreyboxSpec
{
	GENERATED_BODY()

	UPROPERTY() TArray<FGreyboxPrimitive> Primitives;
	UPROPERTY() TArray<FVisualMarker> Markers;
};

/** One look for one visualKey: a mesh asset, or a greybox built from primitives. Fit and correction per entry. */
USTRUCT()
struct SUIDATA_API FVisualEntry
{
	GENERATED_BODY()

	UPROPERTY() FName VisualKey;
	/** Static or skeletal mesh asset, sockets named like markers. Empty = use Greybox. */
	UPROPERTY() FSoftObjectPath Mesh;
	UPROPERTY() FGreyboxSpec Greybox;
	/** Scale the model so its length, +X extent, matches the ship definition's lengthMeters. */
	UPROPERTY() bool bAutoFitToLength = true;
	/** Rotation correction for models authored facing another way. */
	UPROPERTY() FRotator RotationCorrection = FRotator::ZeroRotator;
	/** Translation offset in metres to centre the pivot. */
	UPROPERTY() FVector OffsetCorrection = FVector::ZeroVector;
	/** Applied on top of auto-fit. */
	UPROPERTY() float ManualScaleMultiplier = 1.f;
	/** Turret mounts on this mesh, ship-local, taken from the model's turret bones. Empty = use the sim hardpoints. */
	UPROPERTY() TArray<FVector> TurretMounts;
	/** Hull normal at each mount, matching TurretMounts. Missing = that turret stands upright. */
	UPROPERTY() TArray<FVector> TurretMountNormals;
};

USTRUCT()
struct SUIDATA_API FVisualSetDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	/** Visual set used when a key is not found here. */
	UPROPERTY() FName FallbackSet;
	const FVisualSetDefinition* Fallback = nullptr; // resolved
	UPROPERTY() TArray<FVisualEntry> Entries;

	const FVisualEntry* FindEntry(FName Key) const
	{
		if (Key.IsNone()) return nullptr;
		if (const FVisualEntry* Found = Entries.FindByPredicate([Key](const FVisualEntry& E) { return E.VisualKey == Key; }))
		{
			return Found;
		}
		return Fallback != nullptr && Fallback != this ? Fallback->FindEntry(Key) : nullptr;
	}
};

USTRUCT()
struct SUIDATA_API FProjectileVisualEntry
{
	GENERATED_BODY()

	UPROPERTY() FName VisualKey;
	UPROPERTY() FLinearColor Color = FLinearColor::White;
	UPROPERTY() float LengthMeters = 12.f;
	UPROPERTY() float WidthMeters = 0.6f;
};

/** How each projectile visualKey is drawn. Swappable like a visual set. */
USTRUCT()
struct SUIDATA_API FProjectileVisualCatalogDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	static inline const FName DefaultId = TEXT("projectilevisuals.default");

	UPROPERTY() TArray<FProjectileVisualEntry> Entries;
	UPROPERTY() FProjectileVisualEntry Fallback = MakeFallback();

	static FProjectileVisualEntry MakeFallback()
	{
		FProjectileVisualEntry E;
		E.VisualKey = TEXT("default");
		E.Color = FLinearColor(1.f, 0.9f, 0.4f, 1.f);
		E.LengthMeters = 10.f;
		E.WidthMeters = 0.5f;
		return E;
	}

	const FProjectileVisualEntry& Find(FName Key) const
	{
		if (!Key.IsNone())
		{
			if (const FProjectileVisualEntry* Found = Entries.FindByPredicate([Key](const FProjectileVisualEntry& E) { return E.VisualKey == Key; }))
			{
				return *Found;
			}
		}
		return Fallback;
	}
};

USTRUCT()
struct SUIDATA_API FEffectLayer
{
	GENERATED_BODY()

	UPROPERTY() EEffectShape Shape = EEffectShape::Flash;
	/** HDR colour, values above 1 glow. */
	UPROPERTY() FLinearColor Color = FLinearColor::White;
	/** Size at the start and end, as multiples of the subject size. */
	UPROPERTY() float StartSize = 0.2f;
	UPROPERTY() float EndSize = 1.f;
	UPROPERTY() float Duration = 0.5f;
	/** Seconds before this layer appears, secondary blasts. */
	UPROPERTY() float Delay = 0.f;
	/** Sparks: how many. Other shapes: how many copies. */
	UPROPERTY() int32 Count = 1;
	/** Sparks: outward speed, subject sizes per second. */
	UPROPERTY() float Speed = 0.f;
	/** Random placement round the point, as a multiple of the subject size. */
	UPROPERTY() float Scatter = 0.f;
	/** Rings: band thickness, 0..1 of the radius. */
	UPROPERTY() float Thickness = 0.15f;
};

USTRUCT()
struct SUIDATA_API FEffectEntry
{
	GENERATED_BODY()

	UPROPERTY() FName Key;
	UPROPERTY() TArray<FEffectLayer> Layers;
	/** Sound played with this effect, a key in Sounds, or None. */
	UPROPERTY() FName SoundKey;
};

USTRUCT()
struct SUIDATA_API FSoundEntry
{
	GENERATED_BODY()

	UPROPERTY() FName Key;
	/** A real sound asset. When empty, the synth recipe is used. */
	UPROPERTY() FSoftObjectPath Sound;
	UPROPERTY() ESynthRecipe Synth = ESynthRecipe::None;
	UPROPERTY() float Volume = 0.6f;
	UPROPERTY() float Pitch = 1.f;
	/** Random pitch variation, plus or minus this fraction. */
	UPROPERTY() float PitchJitter = 0.06f;
	/** Not played further than this from the listener, metres. */
	UPROPERTY() float MaxDistance = 4000.f;
	/** At most this many playing at once. */
	UPROPERTY() int32 MaxVoices = 4;
	/** At least this long between two starts, seconds. */
	UPROPERTY() float MinInterval = 0.05f;
};

// --- Turret visuals ---

/** The meshes for one class of turret. Sizes and offsets in metres. */
USTRUCT()
struct SUIDATA_API FTurretVisualEntry
{
	GENERATED_BODY()

	/** heavy / medium / light / point_defence / default. */
	UPROPERTY() FName VisualKey;
	/** Base that yaws, barrel that pitches, and the wreck shown when the hardpoint is destroyed. */
	UPROPERTY() FSoftObjectPath BaseMesh;
	UPROPERTY() FSoftObjectPath BarrelMesh;
	UPROPERTY() FSoftObjectPath DestroyedMesh;
	/** Base diameter / barrel length in metres, the source meshes are 1 m BasicShapes. */
	UPROPERTY() float BaseScale = 4.f;
	UPROPERTY() float BarrelScale = 5.f;
	/** How far above the mount the barrel pivots, metres. */
	UPROPERTY() float BarrelPivotHeight = 1.5f;
	/** BaseMesh is a full turret model with its barrels. It is scaled so its footprint is BaseScale metres and the
	 *  whole thing yaws. No separate barrel is drawn. */
	UPROPERTY() bool bWholeMesh = false;
	/** Yaw that points the whole-mesh turret's barrels along +X. EaW turret models need -90. */
	UPROPERTY() float MeshYawCorrectionDeg = 0.f;
};

/** Turret looks by class, with a fallback. */
USTRUCT()
struct SUIDATA_API FTurretVisualCatalogDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	static inline const FName DefaultId = TEXT("turretvisuals.default");

	UPROPERTY() TArray<FTurretVisualEntry> Entries;
	UPROPERTY() FTurretVisualEntry Fallback = MakeFallback();

	static FTurretVisualEntry MakeFallback()
	{
		FTurretVisualEntry E;
		E.VisualKey = TEXT("default");
		E.BaseMesh = FSoftObjectPath(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		E.BarrelMesh = FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
		return E;
	}

	/** Which class key a weapon turret uses: point-defence by role, otherwise by range. Pure, so it's testable. */
	static FName ClassForWeapon(bool bPointDefence, float RangeMeters)
	{
		if (bPointDefence) return TEXT("point_defence");
		if (RangeMeters >= 3000.f) return TEXT("heavy");
		if (RangeMeters >= 1800.f) return TEXT("medium");
		return TEXT("light");
	}

	const FTurretVisualEntry& Find(FName Key) const
	{
		if (!Key.IsNone())
		{
			if (const FTurretVisualEntry* Found = Entries.FindByPredicate([Key](const FTurretVisualEntry& E) { return E.VisualKey == Key; }))
			{
				return *Found;
			}
		}
		return Fallback;
	}
};

/** One troop's look: a skeletal mesh and a clip per state. Empty mesh = greybox cylinder. Each character uses its
 *  own skeleton and clips. */
USTRUCT()
struct SUIDATA_API FTroopVisualEntry
{
	GENERATED_BODY()

	/** Matches FTroopDefinition::VisualKey, for example crew / marine / stormtrooper / rebel / default. */
	UPROPERTY() FName VisualKey;
	UPROPERTY() FSoftObjectPath SkeletalMesh;
	// Clips per state. Any may be empty. The nearest available state is used.
	UPROPERTY() FSoftObjectPath IdleAnim;
	UPROPERTY() FSoftObjectPath WalkAnim;
	UPROPERTY() FSoftObjectPath RunAnim;
	UPROPERTY() FSoftObjectPath FireAnim;
	UPROPERTY() FSoftObjectPath DeathAnim;
	UPROPERTY() FSoftObjectPath HitAnim;
	/** Height of the character in metres, used to scale the mesh; 0 = use MeshScale only. */
	UPROPERTY() float HeightMeters = 1.8f;
	/** Extra uniform scale on top of the height fit. */
	UPROPERTY() float MeshScale = 1.f;
	/** Yaw that turns the mesh to face +X. Mixamo characters need -90. */
	UPROPERTY() float YawCorrectionDeg = 0.f;
	/** Lift so the feet sit on the deck, for meshes with the origin at the hips. */
	UPROPERTY() float FootZOffsetMeters = 0.f;
};

/** Troop looks by key, with a fallback. */
USTRUCT()
struct SUIDATA_API FTroopVisualCatalogDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	static inline const FName DefaultId = TEXT("troopvisuals.default");

	UPROPERTY() TArray<FTroopVisualEntry> Entries;
	UPROPERTY() FTroopVisualEntry Fallback;

	/** The entry for a troop's VisualKey, or the fallback, greybox, when there's none. */
	const FTroopVisualEntry& Find(FName Key) const
	{
		if (!Key.IsNone())
		{
			if (const FTroopVisualEntry* Found = Entries.FindByPredicate([Key](const FTroopVisualEntry& E) { return E.VisualKey == Key; }))
			{
				return *Found;
			}
		}
		return Fallback;
	}
};

/** Every visual effect and sound in a battle, by key. Sizes are multiples of the "subject size". */
USTRUCT()
struct SUIDATA_API FEffectsCatalogDefinition : public FSuiDefinition
{
	GENERATED_BODY()

	static inline const FName DefaultId = TEXT("effects.default");

	UPROPERTY() TArray<FEffectEntry> Effects;
	UPROPERTY() TArray<FSoundEntry> Sounds;

	const FEffectEntry* FindEffect(FName Key) const
	{
		return Key.IsNone() ? nullptr : Effects.FindByPredicate([Key](const FEffectEntry& E) { return E.Key == Key; });
	}

	const FSoundEntry* FindSound(FName Key) const
	{
		return Key.IsNone() ? nullptr : Sounds.FindByPredicate([Key](const FSoundEntry& S) { return S.Key == Key; });
	}
};
