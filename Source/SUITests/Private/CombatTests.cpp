#include "SuiTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	/** The default damage table rules, used by the damage tests. */
	FDamageTableDefinition DefaultDamageTable()
	{
		FDamageTableDefinition T;
		for (uint8 D = 0; D <= static_cast<uint8>(EDamageType::LightLaser); ++D)
		{
			for (uint8 A = 0; A <= static_cast<uint8>(EArmorType::Capital); ++A)
			{
				const EDamageType DeltaTime = static_cast<EDamageType>(D);
				const EArmorType At = static_cast<EArmorType>(A);
				float M = 1.f;
				const bool bBig = At == EArmorType::Capital || At == EArmorType::Heavy;
				switch (DeltaTime)
				{
				case EDamageType::Ion: M = bBig ? 0.6f : 1.2f; break;
				case EDamageType::Torpedo: M = bBig ? 1.75f : 0.5f; break;
				case EDamageType::Laser: M = (At == EArmorType::Light || At == EArmorType::Unarmored) ? 1.25f : 0.9f; break;
				case EDamageType::LightLaser:
					M = At == EArmorType::Unarmored ? 1.25f : At == EArmorType::Light ? 1.f : At == EArmorType::Medium ? 0.6f : At == EArmorType::Heavy ? 0.3f : 0.15f;
					break;
				case EDamageType::Kinetic: M = (At == EArmorType::Medium || At == EArmorType::Heavy) ? 1.2f : 1.f; break;
				default: break;
				}
				T.Entries.Add({ DeltaTime, At, M });
			}
			const EDamageType DeltaTime = static_cast<EDamageType>(D);
			T.ShieldEntries.Add({ DeltaTime, DeltaTime == EDamageType::Ion ? 2.5f : DeltaTime == EDamageType::Kinetic ? 0.75f : 1.f });
		}
		return T;
	}

	FSimTurret* TurretOn(FSimUnit& Ship, const TCHAR* SlotId)
	{
		for (const TUniquePtr<FSimTurret>& Turret : Ship.Turrets)
		{
			if (Turret->Hardpoint.SlotId == FName(SlotId)) return Turret.Get();
		}
		return nullptr;
	}

	void StepTurret(FSimWorld& World, FSimTurret& Turret, float Seconds)
	{
		const int32 Ticks = FMath::CeilToInt(Seconds / FSimClock::DeltaTime);
		for (int32 i = 0; i < Ticks; ++i)
		{
			World.Clock.AdvanceTick();
			Turret.SimStep(FSimClock::DeltaTime);
		}
	}

	FSimUnit& Frigate(FSimWorld& World, FName Faction, const FVector& Position, double Yaw = 0.0)
	{
		return *World.SpawnUnit(BoxFrigate(), Faction, Position, UEuler(0, Yaw, 0));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDamageTableTest, "SUI.Combat.DamageTableBalance", SUI_TEST_FLAGS)
bool FSuiDamageTableTest::RunTest(const FString& Parameters)
{
	const FDamageTableDefinition& T = Content().GetDamageTable();
	// Each weapon is best against its own kind of target.
	TestTrue(TEXT("torpedoes weak on light armour"), T.GetMultiplier(EDamageType::Torpedo, EArmorType::Light) < 1.f);
	TestTrue(TEXT("torpedoes better on heavy"), T.GetMultiplier(EDamageType::Torpedo, EArmorType::Heavy) > T.GetMultiplier(EDamageType::Torpedo, EArmorType::Light));
	TestTrue(TEXT("fighter lasers shred small craft"), T.GetMultiplier(EDamageType::LightLaser, EArmorType::Light) >= 1.f);
	TestTrue(TEXT("fighter lasers barely scratch capital armour"), T.GetMultiplier(EDamageType::LightLaser, EArmorType::Capital) < 0.3f);
	TestTrue(TEXT("turbolasers hit capital armour"), T.GetMultiplier(EDamageType::Laser, EArmorType::Capital) >= 1.f);
	TestTrue(TEXT("turbolasers weaker on light"), T.GetMultiplier(EDamageType::Laser, EArmorType::Light) < T.GetMultiplier(EDamageType::Laser, EArmorType::Capital));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiArmourTest, "SUI.Combat.ShipArmourMatchesClassAndFightersUseLightLasers", SUI_TEST_FLAGS)
bool FSuiArmourTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("fighter light"), Ship(TEXT("ship.fighter.dagger")).ArmorType == EArmorType::Light);
	TestTrue(TEXT("bomber light"), Ship(TEXT("ship.bomber.broadsword")).ArmorType == EArmorType::Light);
	TestTrue(TEXT("frigate heavy"), Ship(TEXT("ship.frigate.lancer")).ArmorType == EArmorType::Heavy);
	TestTrue(TEXT("carrier capital"), Ship(TEXT("ship.carrier.venator")).ArmorType == EArmorType::Capital);
	const FWeaponDefinition* Light = Content().Find<FWeaponDefinition>(TEXT("weapon.laser.light"));
	const FWeaponDefinition* Turbo = Content().Find<FWeaponDefinition>(TEXT("weapon.turbolaser.heavy"));
	if (!TestNotNull(TEXT("weapons"), Light) || !TestNotNull(TEXT("turbo"), Turbo)) return false;
	TestTrue(TEXT("fighter guns are light lasers"), Light->ProjectileDefinition->DamageType == EDamageType::LightLaser);
	TestTrue(TEXT("turbolasers are lasers"), Turbo->ProjectileDefinition->DamageType == EDamageType::Laser);
	TestTrue(TEXT("a turbolaser bolt hits harder"), Turbo->ProjectileDefinition->BaseDamage > Light->ProjectileDefinition->BaseDamage);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldGenTest, "SUI.Combat.ShieldGeneratorDestructionDropsShields", SUI_TEST_FLAGS)
bool FSuiShieldGenTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Rep, FVector::ZeroVector);
	TestEqual(TEXT("full shields"), Unit.CurrentShields, Unit.Definition->BaseShields);
	FSimHardpoint* Gen = Unit.FindHardpoint(TEXT("shield_gen"));
	if (!TestNotNull(TEXT("shield generator"), Gen)) return false;
	Unit.ApplyDamage(Unit.CurrentShields, FSimEntityId(99)); // strip shields first
	Unit.ApplyDamage(Gen->MaxHealth + 10.f, FSimEntityId(99), EDamageType::Laser, Gen->SlotId);
	TestTrue(TEXT("generator destroyed"), Gen->bIsDestroyed);
	TestFalse(TEXT("subsystem down"), Unit.IsShieldGeneratorFunctional());
	Unit.SimTick(FSimClock::DeltaTime * 10.f);
	TestEqual(TEXT("shields stay at 0"), Unit.CurrentShields, 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiLeadTest, "SUI.Combat.TurretLeadsAMovingTarget", SUI_TEST_FLAGS)
bool FSuiLeadTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Shooter = Frigate(World, Rep, FVector::ZeroVector);
	FSimUnit& Target = Frigate(World, Sep, U(0, 0, 800), 90.0);
	FControlIntent Full;
	Full.Throttle = 1.f;
	Target.Motor.SetIntent(Full);
	for (int32 i = 0; i < 30; ++i) Target.Motor.SimStep(FSimClock::DeltaTime); // build up speed
	FSimTurret& Turret = *Shooter.Turrets[0];
	Turret.SetTarget(&Target);
	TestTrue(TEXT("lead point ahead of the target along its motion"), Turret.ComputeLeadTargetPosition().Y > Target.Position.Y + 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiProjectileHitTest, "SUI.Combat.ProjectileSweptCollisionDamagesTarget", SUI_TEST_FLAGS)
bool FSuiProjectileHitTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Target = Frigate(World, Sep, U(0, 0, 150));
	const float StartShields = Target.CurrentShields;
	World.Projectiles.Spawn(*Content().Find<FProjectileDefinition>(TEXT("projectile.laser.blue")), nullptr, FSimEntityId(9999), FVector::ZeroVector, U(0, 0, 600), &Target);
	TestEqual(TEXT("one shot"), World.Projectiles.Num(), 1);
	World.Projectiles.SimStepAll(0.25f); // covers 150 m and crosses the hull's near face
	TestTrue(TEXT("shields took the hit"), Target.CurrentShields < StartShields);
	TestEqual(TEXT("the shot is spent"), World.Projectiles.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTorpedoTargetsTest, "SUI.Combat.BomberTorpedoesLockOntoShipsNeverFighters", SUI_TEST_FLAGS)
bool FSuiTorpedoTargetsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Bomber = *World.SpawnUnit(Ship(TEXT("ship.bomber.broadsword")), Sep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit& Fighter = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Rep, U(0, 0, 600), UEuler(0, 180, 0));
	FSimUnit& Target = Frigate(World, Rep, U(0, 0, 900), 90.0);
	int32 Tubes = 0;
	for (const TUniquePtr<FSimTurret>& Turret : Bomber.Turrets)
	{
		if (!Turret->IsSecondaryWeapon()) continue;
		++Tubes;
		TestFalse(TEXT("torpedoes not wasted on a fighter"), Turret->CanEngage(&Fighter));
		TestTrue(TEXT("but they lock onto a ship"), Turret->CanEngage(&Target));
	}
	TestTrue(TEXT("the bomber carries torpedoes"), Tubes > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCapitalDuelTest, "SUI.Combat.FullCapitalDuel", SUI_TEST_FLAGS)
bool FSuiCapitalDuelTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& RepShip = Frigate(World, Rep, U(-200, 0, 0), 90.0);
	FSimUnit& SepShip = Frigate(World, Sep, U(200, 0, 0), -90.0);
	for (const TUniquePtr<FSimTurret>& Turret : RepShip.Turrets) Turret->SetTarget(&SepShip);
	for (int32 i = 0; i < 60; ++i)
	{
		World.Clock.AdvanceTick();
		for (const TUniquePtr<FSimTurret>& Turret : RepShip.Turrets) Turret->SimStep(FSimClock::DeltaTime);
		World.Projectiles.SimStepAll(FSimClock::DeltaTime);
	}
	TestTrue(TEXT("the Separatist ship took damage"), SepShip.CurrentShields < SepShip.GetMaxShields());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHardpointPoseTest, "SUI.Combat.HardpointPoseFollowsRotatedShip", SUI_TEST_FLAGS)
bool FSuiHardpointPoseTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FHardpointSlot Slot;
	Slot.SlotId = TEXT("s");
	Slot.NormalizedPosition = U(0, 0.08, 0.24);
	const FSimHardpoint Hardpoint(Slot, 250.f);
	TestTrue(TEXT("local position"), FVector::Distance(Hardpoint.LocalPosition, U(0, 20, 60)) < 0.001);

	FSimUnit& Ship = Frigate(World, Rep, U(100, 0, 0), 90.0);
	const FVector WorldPosition = Ship.GetHardpointWorldPosition(Hardpoint);
	TestTrue(FString::Printf(TEXT("follows the ship (%s)"), *WorldPosition.ToString()), FVector::Distance(WorldPosition, U(160, 20, 0)) < 0.01);

	// A mount pointing straight up, shield generators, still gives a valid rotation.
	FHardpointSlot UpSlot;
	UpSlot.MountForward = FVector::UpVector;
	TestTrue(TEXT("vertical mount"), FVector::Distance(HardpointMath::LocalRotation(UpSlot).GetForwardVector(), FVector::UpVector) < 0.001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAimPointTest, "SUI.Combat.HardpointAimPointLiesInsideHitVolume", SUI_TEST_FLAGS)
bool FSuiAimPointTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Sep, FVector::ZeroVector);
	const FSimHardpoint* Gen = Unit.FindHardpoint(TEXT("shield_gen"));
	if (!TestNotNull(TEXT("generator"), Gen)) return false;
	TestTrue(TEXT("precondition: mount above the hull"), Gen->LocalPosition.Z > Unit.Definition->HeightMeters * 0.5);
	const FVector Aim = Unit.GetHardpointAimPoint(*Gen);
	const FVector Half = Unit.Definition->HitVolumeSize() * 0.5;
	TestTrue(TEXT("inside the hit volume"), FMath::Abs(Aim.X) <= Half.X && FMath::Abs(Aim.Y) <= Half.Y && FMath::Abs(Aim.Z) <= Half.Z);
	TestEqual(TEXT("only the out-of-volume axis is pulled in"), Aim.X, Gen->LocalPosition.X, 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTurretMountTest, "SUI.Combat.TurretSitsOnItsHardpointMount", SUI_TEST_FLAGS)
bool FSuiTurretMountTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Rep, FVector::ZeroVector);
	FSimTurret* Port = TurretOn(Unit, TEXT("turret_port"));
	if (!TestNotNull(TEXT("port turret"), Port)) return false;
	TestTrue(TEXT("on the mount"), FVector::Distance(Port->MountPosition(), Unit.GetHardpointWorldPosition(Port->Hardpoint)) < 0.01);
	TestTrue(TEXT("faces port (-Y)"), FVector::DotProduct(Port->MountRotation().GetForwardVector(), U(-1, 0, 0)) > 0.99);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiNearestHardpointHitTest, "SUI.Combat.ProjectileDamagesHardpointNearestImpact", SUI_TEST_FLAGS)
bool FSuiNearestHardpointHitTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Target = Frigate(World, Sep, FVector::ZeroVector);
	Target.ApplyDamage(Target.CurrentShields, FSimEntityId(99)); // strip shields, hull untouched
	FSimHardpoint* Gen = Target.FindHardpoint(TEXT("shield_gen"));
	FSimHardpoint* First = Target.FindHardpoint(TEXT("turret_dorsal_01"));
	const FVector GenWorld = Target.GetHardpointWorldPosition(*Gen);
	const float GenStart = Gen->CurrentHealth, FirstStart = First->CurrentHealth;
	// Drop a bolt straight down onto the hull right above the shield generator.
	World.Projectiles.Spawn(*Content().Find<FProjectileDefinition>(TEXT("projectile.laser.blue")), nullptr, FSimEntityId(9999),
		FVector(GenWorld.X, GenWorld.Y, 200.0), FVector(0, 0, -800.0));
	for (int32 i = 0; i < 10; ++i) World.Projectiles.SimStepAll(FSimClock::DeltaTime);
	TestTrue(TEXT("the generator (nearest the impact) takes the hit"), Gen->CurrentHealth < GenStart);
	TestEqual(TEXT("the first hardpoint in the list is untouched"), First->CurrentHealth, FirstStart);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTurretArcTest, "SUI.Combat.TurretFiresOnlyInsideItsArc", SUI_TEST_FLAGS)
bool FSuiTurretArcTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Shooter = Frigate(World, Rep, FVector::ZeroVector);
	FSimTurret& Port = *TurretOn(Shooter, TEXT("turret_port"));
	Frigate(World, Sep, U(600, 0, 0)); // starboard
	StepTurret(World, Port, 3.f);
	TestEqual(TEXT("no shots at a starboard target"), World.Projectiles.Num(), 0);
	TestNull(TEXT("no target"), Port.GetCurrentTarget());

	FSimUnit& PortEnemy = Frigate(World, Sep, U(-600, 0, 0));
	StepTurret(World, Port, 3.f);
	TestTrue(TEXT("engages the port-side target"), Port.GetCurrentTarget() == &PortEnemy);
	TestTrue(TEXT("fires"), World.Projectiles.Num() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTurretFallbackTest, "SUI.Combat.TurretUnreachableOrderFallsBackToReachableEnemy", SUI_TEST_FLAGS)
bool FSuiTurretFallbackTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Shooter = Frigate(World, Rep, FVector::ZeroVector);
	FSimTurret& Port = *TurretOn(Shooter, TEXT("turret_port"));
	FSimUnit& Starboard = Frigate(World, Sep, U(600, 0, 0));
	FSimUnit& PortEnemy = Frigate(World, Sep, U(-600, 0, 0));
	Port.SetTarget(&Starboard);
	StepTurret(World, Port, 2.f);
	TestTrue(TEXT("the order is kept"), Port.GetOrderedTarget() == &Starboard);
	TestTrue(TEXT("but it engages what it can bear on"), Port.GetCurrentTarget() == &PortEnemy);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTargetPriorityTest, "SUI.Combat.TurretPriorityPicksMatchingClass", SUI_TEST_FLAGS)
bool FSuiTargetPriorityTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Shooter = Frigate(World, Rep, FVector::ZeroVector);
	FSimUnit& Fighter = *World.SpawnUnit(Ship(TEXT("ship.fighter.dagger")), Sep, U(-150, 0, 500), FQuat::Identity);
	FSimUnit& Enemy = Frigate(World, Sep, U(150, 0, 500));
	FTestGun AntiFighter(Shooter, ETargetPriority::AntiFighter);
	StepTurret(World, *AntiFighter.Turret, 0.2f);
	TestTrue(TEXT("anti-fighter picks the fighter"), AntiFighter.Turret->GetCurrentTarget() == &Fighter);
	FTestGun AntiCapital(Shooter, ETargetPriority::AntiCapital);
	StepTurret(World, *AntiCapital.Turret, 0.2f);
	TestTrue(TEXT("anti-capital picks the frigate"), AntiCapital.Turret->GetCurrentTarget() == &Enemy);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiInterceptTest, "SUI.Combat.InterceptMeetsConstantVelocityTarget", SUI_TEST_FLAGS)
bool FSuiInterceptTest::RunTest(const FString& Parameters)
{
	const FVector R(500, 0, 0), V(-20, 60, 10);
	const double S = 800.0;
	double T;
	TestTrue(TEXT("solves"), FSimTurret::TrySolveIntercept(R, V, S, T));
	TestTrue(TEXT("positive time"), T > 0.0);
	TestEqual(TEXT("both arrive together"), (R + V * T).Size(), S * T, 0.01);
	TestFalse(TEXT("a target outrunning the shot has no intercept"), FSimTurret::TrySolveIntercept(R, FVector(900, 0, 0), S, T));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFireStancesTest, "SUI.Combat.HoldFireAndReturnFire", SUI_TEST_FLAGS)
bool FSuiFireStancesTest::RunTest(const FString& Parameters)
{
	{
		FSimWorld World(Content());
		FSimUnit& Shooter = Frigate(World, Rep, FVector::ZeroVector);
		Frigate(World, Sep, U(0, 0, 600));
		FTestGun Gun(Shooter, ETargetPriority::Any);
		Shooter.SetFireStance(EFireStance::HoldFire);
		StepTurret(World, *Gun.Turret, 3.f);
		TestEqual(TEXT("hold fire: no shots"), World.Projectiles.Num(), 0);
		Shooter.SetFireStance(EFireStance::FireAtWill);
		StepTurret(World, *Gun.Turret, 1.f);
		TestTrue(TEXT("fire at will: shots"), World.Projectiles.Num() > 0);
	}
	{
		FSimWorld World(Content());
		FSimUnit& Shooter = Frigate(World, Rep, FVector::ZeroVector);
		Frigate(World, Sep, U(0, 0, 600));
		FTestGun Gun(Shooter, ETargetPriority::Any);
		Shooter.SetFireStance(EFireStance::ReturnFire);
		StepTurret(World, *Gun.Turret, 2.f);
		TestEqual(TEXT("return fire: holds until attacked"), World.Projectiles.Num(), 0);
		Shooter.ApplyDamage(10.f, FSimEntityId(9999));
		StepTurret(World, *Gun.Turret, 1.f);
		TestTrue(TEXT("attacked: fires back"), World.Projectiles.Num() > 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiSalvoTest, "SUI.Combat.SalvoFiresSalvoCountRounds", SUI_TEST_FLAGS)
bool FSuiSalvoTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Shooter = Frigate(World, Rep, FVector::ZeroVector);
	Frigate(World, Sep, U(0, 0, 600));
	FTestGun Gun(Shooter, ETargetPriority::Any, 3, 0.1f, 0.1f); // 3 rounds 0.1 s apart, then 10 s cooldown
	StepTurret(World, *Gun.Turret, 1.5f);
	TestEqual(TEXT("three rounds"), World.Projectiles.Num(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFireStanceCommandTest, "SUI.Combat.FireStanceCommandThroughQueue", SUI_TEST_FLAGS)
bool FSuiFireStanceCommandTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Rep, FVector::ZeroVector);
	World.Commands.Enqueue(MakeShared<FFireStanceCommand>(1, Unit.Id, EFireStance::HoldFire));
	World.Step();
	TestTrue(TEXT("stance changed"), Unit.FireStance == EFireStance::HoldFire);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDamageResolverTest, "SUI.Combat.DamageResolverRules", SUI_TEST_FLAGS)
bool FSuiDamageResolverTest::RunTest(const FString& Parameters)
{
	const FDamageTableDefinition T = DefaultDamageTable();
	FDamageResult R = DamageResolver::Resolve(100.f, EDamageType::Ion, false, 1000.f, EArmorType::Medium, false, EArmorType::Medium, &T, 1.f);
	TestEqual(TEXT("ion shreds shields"), R.ShieldDamage, 250.f, 0.001f);
	TestEqual(TEXT("ion: no hull damage"), R.HullDamage, 0.f, 0.001f);
	TestTrue(TEXT("shield took the hit"), R.bShieldTookHit);

	R = DamageResolver::Resolve(350.f, EDamageType::Torpedo, true, 1000.f, EArmorType::Capital, false, EArmorType::Medium, &T, 1.f);
	TestEqual(TEXT("torpedo bypasses shields"), R.ShieldDamage, 0.f, 0.001f);
	TestEqual(TEXT("torpedo hull damage with armour"), R.HullDamage, 350.f * T.GetMultiplier(EDamageType::Torpedo, EArmorType::Capital), 0.001f);
	TestFalse(TEXT("no shield hit"), R.bShieldTookHit);

	R = DamageResolver::Resolve(100.f, EDamageType::Laser, false, 30.f, EArmorType::Medium, false, EArmorType::Medium, &T, 1.f);
	TestEqual(TEXT("shield absorbs what it has"), R.ShieldDamage, 30.f, 0.001f);
	TestEqual(TEXT("overflow reaches the hull with armour"), R.HullDamage, 70.f * T.GetMultiplier(EDamageType::Laser, EArmorType::Medium), 0.001f);

	R = DamageResolver::Resolve(100.f, EDamageType::Laser, false, 0.f, EArmorType::Medium, true, EArmorType::Light, &T, 0.5f);
	TestEqual(TEXT("hardpoint uses its own armour"), R.HardpointDamage, 100.f * T.GetMultiplier(EDamageType::Laser, EArmorType::Light), 0.001f);
	TestEqual(TEXT("hull takes its share"), R.HullDamage, 100.f * T.GetMultiplier(EDamageType::Laser, EArmorType::Medium) * 0.5f, 0.001f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiStandOffTest, "SUI.Combat.AttackOrderStopsAtStandOffRange", SUI_TEST_FLAGS)
bool FSuiStandOffTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Attacker = Frigate(World, Rep, U(-5000, 0, 0));
	FSimUnit& Target = Frigate(World, Sep, FVector::ZeroVector);
	const FVector Point = World.ComputeStandOffPoint(Attacker, Target);
	const double Expected = Target.Definition->LengthMeters * 0.5 + World.Scale().ToWorldDistance(Attacker.GetMinWeaponRangeMeters()) * World.Rules().AttackStandOffFraction;
	TestEqual(TEXT("parks at stand-off range"), FVector::Distance(Point, Target.Position), Expected, 0.5);
	TestTrue(TEXT("on the attacker's side"), Point.Y < 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBroadsideFlagTest, "SUI.Combat.BroadsideShipCirclesOnlyWhenABeamBearsMoreGuns", SUI_TEST_FLAGS)
bool FSuiBroadsideFlagTest::RunTest(const FString& Parameters)
{
	// Circling is for a ship whose guns are mostly on its sides. With turrets that turn all the way round, a ship brings
	// everything to bear by holding, so it doesn't circle.
	FSimWorld World(Content());

	// A real content ship, the MC80B, is flagged broadside, but every gun is a full-rotation turret: it holds.
	FSimUnit* Mc80b = World.SpawnUnit(Ship(TEXT("ship.cruiser.mc80b")), Rep, FVector::ZeroVector, FQuat::Identity);
	if (!TestNotNull(TEXT("mc80b"), Mc80b)) return false;
	TestTrue(TEXT("the MC80B is flagged broadside"), Mc80b->Definition->bPrefersBroadside);
	TestFalse(TEXT("but its all-around turrets bear whichever way it faces, so it does NOT circle"), FSimWorld::OrbitsToBroadside(*Mc80b));

	// A genuinely side-gunned ship, most guns only on a beam, flagged broadside DOES circle.
	FShipDefinition SideDefinition = BoxFrigate(); // dorsal_01 forward + dorsal_02 aft + port + starboard: 1 gun ahead, 3 on a beam
	SideDefinition.Id = TEXT("ship.test.broadside");
	SideDefinition.bPrefersBroadside = true;
	FSimUnit* Side = World.SpawnUnit(SideDefinition, Rep, U(5000, 0, 0), FQuat::Identity);
	if (!TestNotNull(TEXT("side-gunned ship"), Side)) return false;
	TestTrue(TEXT("a beam bears more of its guns than its bow, so it circles"), FSimWorld::OrbitsToBroadside(*Side));

	// And in flight it both circles its target and fires.
	const double Range = World.Scale().ToWorldDistance(Side->GetMinWeaponRangeMeters());
	FSimUnit* Target = World.SpawnUnit(Ship(TEXT("ship.frigate.nebulon_b")), Sep, U(5000, 0, 0) + U(0, 0, Range), FQuat::Identity);
	Side->SetFireStance(EFireStance::FireAtWill);
	Target->SetFireStance(EFireStance::HoldFire);
	const FVector StartDirection = (Side->Position - Target->Position).GetSafeNormal();
	World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Side->Id, Target->Id));
	bool bFired = false;
	for (int32 i = 0; i < 30 * 30; ++i)
	{
		World.Step();
		for (const FSimProjectile& Projectile : World.Projectiles.GetActive()) if (Projectile.AttackerId == Side->Id) { bFired = true; break; }
	}
	const FVector EndDirection = (Side->Position - Target->Position).GetSafeNormal();
	const double OrbitedDegrees = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(StartDirection, EndDirection), -1.0, 1.0)));
	TestTrue(FString::Printf(TEXT("it circles the target (moved %.0f deg round it)"), OrbitedDegrees), OrbitedDegrees > 10.0);
	TestTrue(TEXT("and fires"), bFired);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAttackPursuitTest, "SUI.Combat.OrderedAttackerPursuesWhenTheTargetLeavesRange", SUI_TEST_FLAGS)
bool FSuiAttackPursuitTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Attacker = Frigate(World, Rep, FVector::ZeroVector);
	FSimUnit& Target = Frigate(World, Sep, U(0, 0, 700));
	const double Range = World.Scale().ToWorldDistance(Attacker.GetMaxWeaponRangeMeters());

	World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Attacker.Id, Target.Id));
	World.Step();
	if (!TestTrue(TEXT("attacking the target"), Attacker.GetOrderedTarget() == &Target)) return false;

	// The target jumps well beyond weapon range: the attacker must steer to a firing position near it, not hold where ordered.
	Target.PreviousPosition = Target.Position = U(0, 0, Range * 2.0 + 2000.0);
	World.Step();
	TestTrue(TEXT("navigating to pursue the target"), Attacker.Navigator.HasDestination());
	const double DestToTarget = FVector::Distance(Attacker.Navigator.GetDestination(), Target.Position);
	TestTrue(FString::Printf(TEXT("firing position within weapon range (%.0f m of the target)"), DestToTarget), DestToTarget <= Range + 50.0);

	const double Before = FVector::Distance(Attacker.Position, Target.Position);
	Step(World, 12.f);
	const double After = FVector::Distance(Attacker.Position, Target.Position);
	TestTrue(FString::Printf(TEXT("closes the gap (%.0f -> %.0f m)"), Before, After), After < Before - 200.0);

	// A move order cancels the pursuit.
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Attacker.Id, FVector::ZeroVector));
	World.Step();
	TestNull(TEXT("a move order drops the attack"), Attacker.GetOrderedTarget());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBringToBearTest, "SUI.Combat.OrderedAttackerBringsGunsToBearAndFires", SUI_TEST_FLAGS)
bool FSuiBringToBearTest::RunTest(const FString& Parameters)
{
	// Without the broadside flag an attacker turns to the facing with the most guns and holds it. The Lancer has 1 gun
	// forward and 3 on a beam, so it shows its broadside.
	FSimWorld World(Content());
	FSimUnit& Attacker = Frigate(World, Rep, FVector::ZeroVector, 90.0); // start facing away so it must turn to bear
	const double Range = World.Scale().ToWorldDistance(Attacker.GetMinWeaponRangeMeters());
	FSimUnit& Target = Frigate(World, Sep, U(0, 0, Range * 0.5));
	Attacker.SetFireStance(EFireStance::FireAtWill);
	Target.SetFireStance(EFireStance::HoldFire);

	const FVector StartDirection = (Attacker.Position - Target.Position).GetSafeNormal();
	World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Attacker.Id, Target.Id));
	World.Step();

	bool bFired = false;
	for (int32 i = 0; i < 30 * 30; ++i)
	{
		World.Step();
		for (const FSimProjectile& Projectile : World.Projectiles.GetActive()) if (Projectile.AttackerId == Attacker.Id) { bFired = true; break; }
	}
	TestTrue(TEXT("the attacker turns to bring its guns to bear and fires"), bFired);

	const FVector ToTarget = (Target.Position - Attacker.Position).GetSafeNormal();
	const double AlongForward = FVector::DotProduct(Attacker.Forward(), ToTarget);
	const double AlongBeam = FVector::DotProduct(Attacker.Rotation.GetRightVector(), ToTarget);
	// Side-gunned: it presents a beam - its side, not its nose - to the target, bringing its 3 broadside guns to bear ...
	TestTrue(FString::Printf(TEXT("presents its broadside (forward.toTarget = %.2f, beam.toTarget = %.2f)"), AlongForward, AlongBeam),
		FMath::Abs(AlongForward) < 0.5 && FMath::Abs(AlongBeam) > 0.7);
	// ... and holds that facing rather than circling round the target.
	const FVector EndDirection = (Attacker.Position - Target.Position).GetSafeNormal();
	const double OrbitedDegrees = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(StartDirection, EndDirection), -1.0, 1.0)));
	TestTrue(FString::Printf(TEXT("it holds position, not circling (moved %.0f deg round the target)"), OrbitedDegrees), OrbitedDegrees < 25.0);
	TestTrue(TEXT("stays within weapon range"), FVector::Distance(Attacker.Position, Target.Position) < Range * 1.6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAttackEnemyBelowTest, "SUI.Combat.OrderedAttackerMovesToTheTargetsAltitudeToFire", SUI_TEST_FLAGS)
bool FSuiAttackEnemyBelowTest::RunTest(const FString& Parameters)
{
	// An enemy straight below a capital ship: on a round world the attacker has to come down to the target's altitude to
	// bring its turrets to bear.
	FSimWorld World(Content());
	World.SpaceFrame.Configure({ Planet(3000.f) });
	World.BattleSpace.ConfigureShell(FVector::ZeroVector, 3000.0, 100.0, 4000.0);

	const FVector Direction = FVector(1, 0, 0);
	FSimUnit* Target = World.SpawnUnit(BoxFrigate(), Sep, Direction * 3400.0, FQuat::Identity);     // low
	FSimUnit* Attacker = World.SpawnUnit(BoxFrigate(), Rep, Direction * 4200.0, FQuat::Identity);   // directly above, 800 m higher
	if (!TestNotNull(TEXT("target"), Target) || !TestNotNull(TEXT("attacker"), Attacker)) return false;
	Attacker->SetFireStance(EFireStance::FireAtWill);
	Target->SetFireStance(EFireStance::HoldFire);

	const double StartAlt = World.SpaceFrame.Altitude(Attacker->Position);
	World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Attacker->Id, Target->Id));

	bool bFired = false;
	for (int32 i = 0; i < 30 * 30; ++i)
	{
		World.Step();
		for (const FSimProjectile& Projectile : World.Projectiles.GetActive()) if (Projectile.AttackerId == Attacker->Id) { bFired = true; break; }
	}
	const double EndAlt = World.SpaceFrame.Altitude(Attacker->Position);
	const double TargetAlt = World.SpaceFrame.Altitude(Target->Position);
	TestTrue(FString::Printf(TEXT("it descends toward the target's altitude (%.0f -> %.0f m, target %.0f m)"), StartAlt, EndAlt, TargetAlt),
		EndAlt < StartAlt - 200.0 && EndAlt < TargetAlt + 600.0);
	TestTrue(TEXT("and brings its guns to bear and fires"), bFired);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCorvetteAttackTest, "SUI.Combat.OrderedCorvetteBringsPointDefenceToBearAndFires", SUI_TEST_FLAGS)
bool FSuiCorvetteAttackTest::RunTest(const FString& Parameters)
{
	// The Crusader only carries point defence. Ordered onto a target one of its turrets can reach, it still fires.
	FSimWorld World(Content());
	FSimUnit* Corvette = World.SpawnUnit(Ship(TEXT("ship.corvette.crusader")), Rep, FVector::ZeroVector, UEuler(0, 0, 0));
	if (!TestNotNull(TEXT("corvette spawns"), Corvette)) return false;

	int32 PdGuns = 0, OtherGuns = 0;
	for (const TUniquePtr<FSimTurret>& Turret : Corvette->Turrets) { if (Turret->IsPointDefence()) ++PdGuns; else ++OtherGuns; }
	TestTrue(TEXT("the Crusader is an all-point-defence ship, as in Unity (turrets, but anti-fighter only)"), PdGuns > 0 && OtherGuns == 0);

	const double Range = World.Scale().ToWorldDistance(Corvette->GetMaxWeaponRangeMeters());
	FSimUnit& Target = Frigate(World, Sep, U(0, 0, Range * 0.5)); // in range, dead ahead of the nose, forward turret's arc
	Corvette->SetFireStance(EFireStance::FireAtWill);
	Target.SetFireStance(EFireStance::HoldFire);

	World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Corvette->Id, Target.Id));
	World.Step();
	if (!TestTrue(TEXT("attacking the target"), Corvette->GetOrderedTarget() == &Target)) return false;

	bool bFired = false;
	for (int32 i = 0; i < 30 * 15 && !bFired; ++i)
	{
		World.Step();
		for (const FSimProjectile& Projectile : World.Projectiles.GetActive()) if (Projectile.AttackerId == Corvette->Id) { bFired = true; break; }
	}
	TestTrue(TEXT("the ordered corvette brings its point defence to bear and fires"), bFired);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPdInterceptTest, "SUI.Combat.PointDefenceShootsDownIncomingTorpedoes", SUI_TEST_FLAGS)
bool FSuiPdInterceptTest::RunTest(const FString& Parameters)
{
	const FProjectileDefinition* Torp = Content().Find<FProjectileDefinition>(TEXT("projectile.torpedo.heavy"));
	if (!TestNotNull(TEXT("torpedo def"), Torp)) return false;

	auto LaunchAndStep = [&](FSimWorld& World, const TCHAR* DefenderId)
	{
		FSimUnit* Defender = World.SpawnUnit(Ship(DefenderId), Rep, FVector::ZeroVector, FQuat::Identity);
		FSimUnit* Attacker = World.SpawnUnit(Ship(TEXT("ship.bomber.ywing")), Sep, U(0, 0, 1200), UEuler(0, 180, 0));
		check(Defender && Attacker);
		Defender->SetFireStance(EFireStance::HoldFire); // isolate the one torpedo we launch
		Attacker->SetFireStance(EFireStance::HoldFire);
		const FVector Direction = (Defender->Position - Attacker->Position).GetSafeNormal();
		World.Projectiles.Spawn(*Torp, nullptr, Attacker->Id, Attacker->Position, Direction * World.Scale().ToWorldSpeed(Torp->Speed), Defender);
		Step(World, 7.f);
		return Defender;
	};

	// A screen ship with flak and point-defence shoots the torpedo down: it never lands.
	FSimWorld Screened(Content());
	const FSimUnit* Cr90 = LaunchAndStep(Screened, TEXT("ship.corvette.cr90"));
	TestEqual(TEXT("the torpedo was intercepted, leaving no projectile"), Screened.Projectiles.Num(), 0);
	TestTrue(TEXT("the screen ship is unharmed"), Cr90->CurrentShields >= Cr90->GetMaxShields() - 0.01f && Cr90->CurrentHull >= Cr90->GetMaxHull() - 0.01f);

	// Control: a ship without point-defence takes the hit.
	FSimWorld Unscreened(Content());
	const FSimUnit* Lancer = LaunchAndStep(Unscreened, TEXT("ship.frigate.lancer"));
	TestTrue(TEXT("without point-defence the torpedo gets through"),
		Lancer->CurrentShields < Lancer->GetMaxShields() - 0.01f || Lancer->CurrentHull < Lancer->GetMaxHull() - 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDeathTest, "SUI.Combat.DeathDespawnsAfterDelay", SUI_TEST_FLAGS)
bool FSuiDeathTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	int32 Destroyed = 0, Despawned = 0;
	World.Events.OnUnitDestroyed.AddLambda([&](const FUnitDestroyedEvent&) { ++Destroyed; });
	World.Events.OnUnitDespawned.AddLambda([&](const FUnitDespawnedEvent&) { ++Despawned; });
	FSimUnit& Unit = Frigate(World, Sep, FVector::ZeroVector);
	int32 WeaponSlots = 0;
	for (const FSimHardpoint& Hardpoint : Unit.Hardpoints) WeaponSlots += Hardpoint.Type == EHardpointType::Weapon && Hardpoint.Weapon ? 1 : 0;
	TestEqual(TEXT("one turret per weapon slot"), Unit.Turrets.Num(), WeaponSlots);

	Unit.Kill(FSimEntityId(9999));
	Unit.Kill(FSimEntityId(9999)); // a second kill is ignored
	TestEqual(TEXT("one destroyed event"), Destroyed, 1);
	TestFalse(TEXT("wrecks stop absorbing shots"), Unit.bHitVolumeEnabled);

	const int32 DelayTicks = FMath::CeilToInt(World.Rules().DeathDespawnDelaySeconds * FSimClock::TickRate);
	for (int32 i = 0; i < DelayTicks - 2; ++i) World.Step();
	TestNotNull(TEXT("still present during the death delay"), World.FindUnit(Unit.Id));
	for (int32 i = 0; i < 4; ++i) World.Step();
	TestNull(TEXT("despawned after the delay"), World.FindUnit(Unit.Id));
	TestEqual(TEXT("despawn event"), Despawned, 1);
	TestTrue(TEXT("the object stays valid but despawned"), Unit.IsDespawned());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEveryCapitalBearsTest, "SUI.Combat.EveryCapitalShipBringsItsGunsToBearOnARoundWorld", SUI_TEST_FLAGS)
bool FSuiEveryCapitalBearsTest::RunTest(const FString& Parameters)
{
	// Every armed capital ship, ordered onto a big target on a full-size round world while facing away from it, must turn
	// so its guns bear, and fire.
	const FShipDefinition& TargetDefinition = Ship(TEXT("ship.battleship.isd"));
	int32 Tested = 0;
	for (const FShipDefinition* Definition : Content().GetAll<FShipDefinition>())
	{
		if (Definition == nullptr || SuiSim::IsSmallCraft(Definition->ShipClass)) continue;
		if (Definition->ShipClass == EShipClass::Structure) continue; // ground structures can't turn to bring guns to bear, SUI.Surface.* covers them

		FSimWorld World(Content());
		World.SpaceFrame.Configure({ Planet(3000.f) });
		World.BattleSpace.ConfigureShell(FVector::ZeroVector, 3000.0, 300.0, 4000.0);

		// Both at 800 m altitude, 2.5 km apart along the surface, the planet02 fleets start about that far apart.
		const double Radius = 3800.0, Angle = 2500.0 / Radius;
		const FVector AttackerUp(1, 0, 0), TargetUp(FMath::Cos(Angle), FMath::Sin(Angle), 0);
		const FVector AwayFromTarget(0, -1, 0); // level, pointing directly away, so the attacker has to turn round
		FSimUnit* Attacker = World.SpawnUnit(*Definition, Rep, AttackerUp * Radius, FRotationMatrix::MakeFromXZ(AwayFromTarget, AttackerUp).ToQuat());
		FSimUnit* Target = World.SpawnUnit(TargetDefinition, Sep, TargetUp * Radius,
			FRotationMatrix::MakeFromXZ(FVector(-FMath::Sin(Angle), FMath::Cos(Angle), 0), TargetUp).ToQuat());
		if (!TestNotNull(TEXT("attacker spawns"), Attacker) || !TestNotNull(TEXT("target spawns"), Target)) return false;

		// The guns that count: the main battery, point defence picks its own targets, or every gun on a ship that
		// carries nothing else - the Crusader, the CR90, the anti-aircraft Lancer.
		TArray<FSimTurret*> Guns;
		for (const TUniquePtr<FSimTurret>& Turret : Attacker->Turrets) if (!Turret->IsPointDefence()) Guns.Add(Turret.Get());
		if (Guns.Num() == 0) for (const TUniquePtr<FSimTurret>& Turret : Attacker->Turrets) Guns.Add(Turret.Get());
		if (Guns.Num() == 0) continue; // unarmed

		Attacker->SetFireStance(EFireStance::FireAtWill);
		Target->SetFireStance(EFireStance::HoldFire);
		if (Target->Hangar) Target->Hangar->bAutoLaunch = false; // its fighters would knock the attacker's guns out
		int32 Shots = 0;
		const FSimEntityId AttackerId = Attacker->Id;
		World.Events.OnWeaponFired.AddLambda([&Shots, AttackerId](const FWeaponFiredEvent& E) { if (E.ShooterId == AttackerId) ++Shots; });
		World.Commands.Enqueue(MakeShared<FAttackCommand>(World.Clock.CurrentTick + 1, Attacker->Id, Target->Id));

		int32 Bearing = 0, MaxBearing = 0;
		double DeckElevationDegrees = 0.0, Range = 0.0;
		for (int32 i = 0; i < 30 * 240 && Attacker->IsAlive() && Target->IsAlive(); ++i)
		{
			World.Step();
			if (!Target->IsAlive()) break;
			Bearing = 0;
			for (const FSimTurret* Turret : Guns) Bearing += Turret->CanEngage(Target) ? 1 : 0;
			MaxBearing = FMath::Max(MaxBearing, Bearing);
			const FVector ToTarget = Target->Position - Attacker->Position;
			Range = ToTarget.Size();
			DeckElevationDegrees = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(FVector::DotProduct(ToTarget.GetSafeNormal(), Attacker->Up()), -1.0, 1.0)));
		}
		// The most guns this ship's arcs allow on one target, its best facing, worked out from the layout alone.
		FVector BestDirectionLocal;
		const int32 BestPossible = FSimWorld::BestBearingFacing(*Attacker, BestDirectionLocal);
		const TCHAR* Stance = FSimWorld::OrbitsToBroadside(*Attacker) ? TEXT("circles, beam on") : FMath::Abs(BestDirectionLocal.Z) > 0.2 ? TEXT("holds tilted")
			: FMath::Abs(BestDirectionLocal.Y) > 0.9 ? TEXT("holds beam on") : BestDirectionLocal.X > 0.9 ? TEXT("holds nose on") : TEXT("holds angled");
		UE_LOG(LogTemp, Display, TEXT("SUIGUNS %-28s %2d of %2d guns bear at the end (best possible %2d, most at once %2d), %4d shots, %-16s target %+5.1f deg off the deck at %4.0f m"),
			*Definition->Id.ToString(), Bearing, Guns.Num(), BestPossible, MaxBearing, Shots, Stance, DeckElevationDegrees, Range);
		TestTrue(FString::Printf(TEXT("%s: it fires on the ordered target (%d shots)"), *Definition->Id.ToString(), Shots), Shots > 0);
		TestTrue(FString::Printf(TEXT("%s: it brings every gun its arcs allow to bear (most at once %d of %d possible, %d fitted)"), *Definition->Id.ToString(), MaxBearing, BestPossible, Guns.Num()),
			BestPossible >= 1 && MaxBearing >= BestPossible);
		++Tested;
	}
	TestTrue(FString::Printf(TEXT("every armed capital ship was tried (%d)"), Tested), Tested >= 10);
	return true;
}

#endif
