#pragma once

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "ContentRegistry.h"
#include "SimWorld.h"
#include "SphereMath.h"

/** Flags for every SUI automation test: runs in the editor, headless with -nullrhi, listed under Product. */
#define SUI_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

namespace SuiTest
{
	/** The project's content, loaded once per test run into a registry owned by the tests, never the game's. */
	inline const FContentRegistry& Content()
	{
		static FContentRegistry Registry;
		if (!Registry.IsLoaded())
		{
			TArray<FString> Errors;
			Registry.LoadDirectory(FContentRegistry::DefaultDataDirectory(), Errors);
			for (const FString& Error : Errors)
			{
				UE_LOG(LogTemp, Error, TEXT("Test content: %s"), *Error);
			}
		}
		return Registry;
	}

	/** A position given as - x right, y up, z forward, turned into Unreal axes. The older tests use this layout. */
	inline FVector U(double X, double Y, double Z) { return FVector(Z, X, Y); }

	/** Euler angles in that layout - pitch around right, yaw around up, roll around forward - as an Unreal rotation. */
	inline FQuat UEuler(double X, double Y, double Z) { return SimMath::LocalEuler(X, Y, Z); }

	inline FShipDefinition const& Ship(const TCHAR* Id)
	{
		const FShipDefinition* Definition = Content().Find<FShipDefinition>(Id);
		check(Definition);
		return *Definition;
	}

	/**
	 * The test frigate: the Lancer's numbers with a plain one-box hull and four turrets built in code:
	 *   turret_dorsal_01  ion cannon, top front, faces forward, 150 degrees each way
	 *   turret_dorsal_02  turbolaser, top aft,   faces aft,     150 degrees each way
	 *   turret_port       turbolaser, port side, faces port,    60 degrees each way
	 *   turret_starboard  turbolaser, starboard, faces starboard, 60 degrees each way
	 * So 1 gun bears dead ahead and 3 on either beam. Used by the tests of how collision and turrets work, so they don't
	 * change when a real ship is refitted.
	 */
	inline const FShipDefinition& BoxFrigate()
	{
		static FHardpointLayoutDefinition Layout = []
		{
			FHardpointLayoutDefinition L;
			L.Id = TEXT("layout.test.box_frigate");
			auto Gun = [&L](const TCHAR* SlotId, const FVector& Position, const FVector& Forward, float Yaw, const TCHAR* WeaponId)
			{
				FHardpointSlot S;
				S.SlotId = SlotId;
				S.Type = EHardpointType::Weapon;
				S.NormalizedPosition = Position;
				S.MountForward = Forward;
				S.YawMin = -Yaw;
				S.YawMax = Yaw;
				S.PitchMin = -45.f;
				S.PitchMax = 75.f;
				S.BaseHealth = 600.f;
				S.ArmorType = EArmorType::Medium;
				S.DefaultWeapon = WeaponId;
				S.Weapon = Content().Find<FWeaponDefinition>(WeaponId);
				check(S.Weapon);
				L.Slots.Add(S);
			};
			Gun(TEXT("turret_dorsal_01"), FVector(0.24, 0.0, 0.08), FVector(1, 0, 0), 150.f, TEXT("weapon.ion.cannon"));
			Gun(TEXT("turret_dorsal_02"), FVector(-0.16, 0.0, 0.08), FVector(-1, 0, 0), 150.f, TEXT("weapon.turbolaser.heavy"));
			Gun(TEXT("turret_port"), FVector(0.04, -0.112, 0.0), FVector(0, -1, 0), 60.f, TEXT("weapon.turbolaser.heavy"));
			Gun(TEXT("turret_starboard"), FVector(0.04, 0.112, 0.0), FVector(0, 1, 0), 60.f, TEXT("weapon.turbolaser.heavy"));
			// The shield generator, engine and sensor are the real Lancer's.
			if (const FHardpointLayoutDefinition* Real = Ship(TEXT("ship.frigate.lancer")).Layout)
			{
				for (const FHardpointSlot& S : Real->Slots) if (S.Type != EHardpointType::Weapon) L.Slots.Add(S);
			}
			return L;
		}();
		static const FShipDefinition Definition = []
		{
			FShipDefinition D = Ship(TEXT("ship.frigate.lancer"));
			D.Id = TEXT("ship.test.box_frigate");
			D.CollisionBoxes.Reset();
			D.Layout = &Layout;
			return D;
		}();
		return Definition;
	}

	/** Steps only a unit's autopilot and motor, without a world tick. */
	inline void Fly(FSimUnit& Unit, float Seconds, TFunctionRef<void()> PerTick = [] {})
	{
		const int32 Ticks = FMath::RoundToInt(Seconds * FSimClock::TickRate);
		for (int32 i = 0; i < Ticks; ++i)
		{
			Unit.Navigator.SimStep(FSimClock::DeltaTime);
			Unit.Motor.SimStep(FSimClock::DeltaTime);
			PerTick();
		}
	}

	inline void Step(FSimWorld& World, float Seconds)
	{
		const int32 Ticks = FMath::RoundToInt(Seconds * FSimClock::TickRate);
		for (int32 i = 0; i < Ticks; ++i) World.Step();
	}

	inline FCelestialBody Planet(float Radius, const FVector& Position = FVector::ZeroVector)
	{
		FCelestialBody B;
		B.Id = TEXT("test");
		B.Kind = ECelestialBodyKind::Planet;
		B.Position = Position;
		B.Radius = Radius;
		B.bDefinesLocalFrame = true;
		B.bRouteAround = true;
		return B;
	}

	/** A ship-local seat on the deck of a ship's hangar-bay ROOM, AlongX metres fore/aft of the room's centre, for a craft
	 *  resting on it, Lift raises it above the deck. Data-driven, so it follows the bay wherever the ship's model has it. */
	inline FVector BayFloorSeat(const FShipDefinition& ShipDefinition, const FShipDefinition& Craft, double AlongX = 0.0, double Lift = 0.0)
	{
		const FHangarBay& Bay = ShipDefinition.HangarBay;
		return FVector(Bay.Center.X + AlongX, Bay.Center.Y, Bay.Center.Z - Bay.HalfExtent.Z + Craft.HeightMeters * 0.5 + 0.5 + Lift);
	}
	/** The top of a ship's solid hull straight above ship-local - X, Y: its highest collision-box face there. */
	inline double HullTopAt(const FShipDefinition& Definition, double X, double Y)
	{
		double Top = -TNumericLimits<double>::Max();
		for (const FCollisionBox& B : Definition.CollisionBoxes)
		{
			if (FMath::Abs(X - B.Center.X) <= B.HalfExtent.X && FMath::Abs(Y - B.Center.Y) <= B.HalfExtent.Y) Top = FMath::Max(Top, B.Center.Z + B.HalfExtent.Z);
		}
		return Top;
	}

	inline const FName Rep(TEXT("faction.republic"));
	inline const FName Sep(TEXT("faction.separatist"));
	/** A hand-made weapon, with the content's blue laser bolt, for turrets independent of authored layouts. */
	struct FTestGun
	{
		FWeaponDefinition Weapon;
		FSimHardpoint Hardpoint;
		TUniquePtr<FSimTurret> Turret;

		FTestGun(FSimUnit& Ship, ETargetPriority Priority, int32 SalvoCount = 1, float SalvoDelay = 0.1f, float FireRate = 1.f, float Range = 2000.f)
		{
			Weapon.Id = TEXT("weapon.test");
			Weapon.ProjectileDefinition = Content().Find<FProjectileDefinition>(TEXT("projectile.laser.blue"));
			Weapon.RangeMeters = Range;
			Weapon.FireRateRoundsPerSec = FireRate;
			Weapon.SalvoCount = SalvoCount;
			Weapon.SalvoDelaySeconds = SalvoDelay;
			Weapon.TurretTrackingSpeedDeg = 720.f;
			Weapon.TargetPriority = Priority;

			// A forward-facing mount with wide arcs.
			FHardpointSlot Slot;
			Slot.SlotId = TEXT("test_gun");
			Slot.YawMin = -80.f;
			Slot.YawMax = 80.f;
			Slot.PitchMin = -60.f;
			Slot.PitchMax = 60.f;
			Slot.BaseHealth = 500.f;
			Slot.Weapon = &Weapon;
			Hardpoint = FSimHardpoint(Slot, Ship.Definition->LengthMeters);
			Turret = MakeUnique<FSimTurret>(Ship, Hardpoint, 0);
		}
	};

}
