#pragma once

#include "CoreMinimal.h"
#include "SuiEnums.generated.h"

UENUM(BlueprintType)
enum class EShipClass : uint8
{
	Fighter,
	Bomber,
	Interceptor,
	Corvette,
	Frigate,
	Carrier,
	Battleship,
	Cruiser,
	Titan,
	/** A ground structure on a planet's surface that never moves - shield generators, gun towers. */
	Structure
};

UENUM(BlueprintType)
enum class EArmorType : uint8
{
	Unarmored,
	Light,
	Medium,
	Heavy,
	Capital
};

UENUM(BlueprintType, meta = (ScriptName = "SuiDamageType"))
enum class EDamageType : uint8
{
	Laser,
	Ion,
	Kinetic,
	Torpedo,
	Explosive,
	/** Fighter and point-defence lasers: deadly to small craft, little effect on capital armour. */
	LightLaser
};

UENUM(BlueprintType)
enum class EHardpointType : uint8
{
	Weapon,
	ShieldGenerator,
	Engine,
	Hangar,
	Sensor
};

/** Which targets a weapon prefers when it picks its own target. */
UENUM(BlueprintType)
enum class ETargetPriority : uint8
{
	Any,
	AntiFighter,
	AntiCapital
};

UENUM(BlueprintType)
enum class EAbilityTargetType : uint8
{
	Self,
	Friendly,
	Enemy,
	Area,
	Directional
};

UENUM(BlueprintType)
enum class ECelestialBodyKind : uint8
{
	Planet,
	Moon,
	Asteroid
};

/** How the battlespace is bounded. */
UENUM(BlueprintType)
enum class EBattleBoundsMode : uint8
{
	/** Flat map: a radius around the origin and a height limit, the first battle map. */
	LegacyCylinder,
	/** Round map: a shell around the planet between a minimum and maximum altitude. Fleets fly all the way round. */
	PlanetShell
};

/** How a starting unit's orientation is given. */
UENUM(BlueprintType)
enum class EStartingOrientation : uint8
{
	/** Heading only, yaw round world up: flat maps authored before round maps. */
	LegacyYaw,
	/** The given forward and up vectors. */
	Explicit,
	/** Face the enemy's home jump point along the surface, with up = away from the planet. */
	FaceEnemyTangent
};

/** How a side loses a battle, any enabled condition ends it. Stored in maps as a bit mask. */
namespace EVictoryConditions
{
	enum Type : int32
	{
		None = 0,
		/** A side with nothing left alive and nothing left to call in loses. */
		FleetDestroyed = 1,
		/** A side whose flagship is destroyed loses. */
		FlagshipDestroyed = 2
	};
}

/** How one layer of an effect is drawn, all layers are additive glow billboards. */
UENUM(BlueprintType)
enum class EEffectShape : uint8
{
	/** A soft glow with a hot core: flashes, fireballs, muzzle flashes. */
	Flash,
	/** An expanding ring: shockwaves, hyperspace arrival pulses. */
	Ring,
	/** Many small streaks flying outward: sparks and debris. */
	Sparks,
	/** One streak along a direction: impact streaks. */
	Streak
};

/** Recipes the procedural synthesizer can make when a sound has no asset. */
UENUM(BlueprintType)
enum class ESynthRecipe : uint8
{
	None,
	Laser,
	HeavyLaser,
	Ion,
	Torpedo,
	ShieldHit,
	HullHit,
	ExplosionSmall,
	ExplosionLarge,
	Hyperspace,
	Ability
};

/** Primitive shapes for data-driven greybox visuals - 1 m unit shapes. Cylinder along +Z. */
UENUM(BlueprintType)
enum class EGreyboxShape : uint8
{
	Cube,
	Cylinder,
	Sphere
};

/** A kind of person aboard a ship. Crew guard the ship. Marines board other ships. */
UENUM(BlueprintType)
enum class ESuiTroopRole : uint8
{
	Crew,
	Marine
};
