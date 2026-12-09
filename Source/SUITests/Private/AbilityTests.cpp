#include "SuiTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	FAbilityDefinition MakeAbility(const TCHAR* Id, float Cooldown, float Duration, float Speed = 1.f, float ShieldRecharge = 1.f, float Damage = 1.f)
	{
		FAbilityDefinition Ability;
		Ability.Id = Id;
		Ability.CooldownSeconds = Cooldown;
		Ability.DurationSeconds = Duration;
		Ability.TargetType = EAbilityTargetType::Self;
		Ability.StatModifiers.SpeedMultiplier = Speed;
		Ability.StatModifiers.ShieldRechargeMultiplier = ShieldRecharge;
		Ability.StatModifiers.DamageMultiplier = Damage;
		return Ability;
	}

	FSimUnit& Frigate(FSimWorld& World, FName Faction, const FVector& Position)
	{
		return *World.SpawnUnit(Ship(TEXT("ship.frigate.lancer")), Faction, Position, FQuat::Identity);
	}

	void TickUnit(FSimWorld& World, FSimUnit& Unit, float Seconds)
	{
		const int32 Ticks = FMath::RoundToInt(Seconds / FSimClock::DeltaTime);
		for (int32 i = 0; i < Ticks; ++i)
		{
			World.Clock.AdvanceTick();
			Unit.SimTick(FSimClock::DeltaTime);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAbilityDurationTest, "SUI.Abilities.SelfAbilityModifiersLastForTheDuration", SUI_TEST_FLAGS)
bool FSuiAbilityDurationTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Rep, FVector::ZeroVector);
	const FAbilityDefinition Ability = MakeAbility(TEXT("ability.test_speed"), 5.f, 1.f, 2.f);
	Unit.Abilities.Grant(Ability);
	TestTrue(TEXT("activates"), Unit.TryActivateAbility(Ability.Id) == EAbilityActivationResult::Activated);
	TestEqual(TEXT("speed doubled"), Unit.GetModifiers().SpeedMultiplier, 2.f, 0.001f);
	TickUnit(World, Unit, 1.1f);
	TestEqual(TEXT("modifier ends with the duration"), Unit.GetModifiers().SpeedMultiplier, 1.f, 0.001f);
	TestFalse(TEXT("no longer active"), Unit.Abilities.Find(Ability.Id)->IsActive());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAbilityCooldownTest, "SUI.Abilities.CooldownBlocksReuseUntilElapsed", SUI_TEST_FLAGS)
bool FSuiAbilityCooldownTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Rep, FVector::ZeroVector);
	const FAbilityDefinition Ability = MakeAbility(TEXT("ability.test_cd"), 3.f, 0.5f, 1.5f);
	Unit.Abilities.Grant(Ability);
	TestTrue(TEXT("first use"), Unit.TryActivateAbility(Ability.Id) == EAbilityActivationResult::Activated);
	TestTrue(TEXT("on cooldown"), Unit.TryActivateAbility(Ability.Id) == EAbilityActivationResult::OnCooldown);
	TickUnit(World, Unit, 2.5f);
	TestTrue(TEXT("still on cooldown"), Unit.TryActivateAbility(Ability.Id) == EAbilityActivationResult::OnCooldown);
	TickUnit(World, Unit, 0.6f);
	TestTrue(TEXT("ready again"), Unit.TryActivateAbility(Ability.Id) == EAbilityActivationResult::Activated);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAbilityRefusalsTest, "SUI.Abilities.UnknownAbilityAndDeadCasterRefused", SUI_TEST_FLAGS)
bool FSuiAbilityRefusalsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Rep, FVector::ZeroVector);
	TestTrue(TEXT("unknown"), Unit.TryActivateAbility(TEXT("ability.does_not_exist")) == EAbilityActivationResult::UnknownAbility);
	Unit.Kill(FSimEntityId(9999));
	TestTrue(TEXT("dead caster"), Unit.TryActivateAbility(TEXT("ability.boost_engines")) == EAbilityActivationResult::CasterDead);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAbilityStackingTest, "SUI.Abilities.ModifiersStackMultiplicatively", SUI_TEST_FLAGS)
bool FSuiAbilityStackingTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Rep, FVector::ZeroVector);
	const FAbilityDefinition A = MakeAbility(TEXT("ability.test_a"), 10.f, 5.f, 1.5f);
	const FAbilityDefinition B = MakeAbility(TEXT("ability.test_b"), 10.f, 5.f, 2.f);
	Unit.Abilities.Grant(A);
	Unit.Abilities.Grant(B);
	Unit.TryActivateAbility(A.Id);
	Unit.TryActivateAbility(B.Id);
	TestEqual(TEXT("1.5 x 2 = 3"), Unit.GetModifiers().SpeedMultiplier, 3.f, 0.001f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAuthoredAbilitiesTest, "SUI.Abilities.AuthoredFrigateHasItsAbilities", SUI_TEST_FLAGS)
bool FSuiAuthoredAbilitiesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Unit = Frigate(World, Rep, FVector::ZeroVector);
	TestNotNull(TEXT("boost engines"), Unit.Abilities.Find(TEXT("ability.boost_engines")));
	TestNotNull(TEXT("power to shields"), Unit.Abilities.Find(TEXT("ability.power_to_shields")));
	TestNotNull(TEXT("ion cannon shot"), Unit.Abilities.Find(TEXT("ability.ion_cannon_shot")));
	const FAbilityDefinition* Overcharge = Content().Find<FAbilityDefinition>(TEXT("ability.overcharge_weapons"));
	if (TestNotNull(TEXT("overcharge is authored"), Overcharge))
	{
		TestNull(TEXT("overcharge is pure data (no projectile)"), Overcharge->ProjectileDefinition);
		TestTrue(TEXT("overcharge raises damage"), Overcharge->StatModifiers.DamageMultiplier > 1.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiBoostEnginesTest, "SUI.Abilities.BoostEnginesRaisesTopSpeed", SUI_TEST_FLAGS)
bool FSuiBoostEnginesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Normal = Frigate(World, Rep, FVector::ZeroVector);
	FSimUnit& Boosted = Frigate(World, Rep, U(500, 0, 0));
	TestTrue(TEXT("activates"), Boosted.TryActivateAbility(TEXT("ability.boost_engines")) == EAbilityActivationResult::Activated);
	FControlIntent Full;
	Full.Throttle = 1.f;
	Normal.Motor.SetIntent(Full);
	Boosted.Motor.SetIntent(Full);
	for (int32 i = 0; i < 240; ++i) // 8 s, within the 10 s duration
	{
		Normal.Motor.SimStep(FSimClock::DeltaTime);
		Boosted.Motor.SimStep(FSimClock::DeltaTime);
	}
	const float Mult = Boosted.Abilities.Find(TEXT("ability.boost_engines"))->Definition->StatModifiers.SpeedMultiplier;
	TestEqual(TEXT("normal top speed"), Normal.Motor.GetCurrentSpeed(), Normal.Definition->MaxSpeed, 0.5f);
	TestEqual(TEXT("boosted top speed"), Boosted.Motor.GetCurrentSpeed(), Boosted.Definition->MaxSpeed * Mult, 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiShieldDelayTest, "SUI.Abilities.ShieldsWaitBeforeRechargingAndHitsRestartTheWait", SUI_TEST_FLAGS)
bool FSuiShieldDelayTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Ship = Frigate(World, Rep, FVector::ZeroVector);
	const float Delay = World.Rules().GetShieldRegenDelaySeconds();
	TestTrue(TEXT("a delay of a few seconds"), Delay > 1.f);
	Ship.ApplyDamage(Ship.GetMaxShields() + 200.f, FSimEntityId(9999)); // shields gone, hull hit
	TestEqual(TEXT("no shields"), Ship.CurrentShields, 0.f, 0.01f);
	TickUnit(World, Ship, Delay - 0.5f);
	TestEqual(TEXT("no recharge during the delay"), Ship.CurrentShields, 0.f, 0.01f);
	Ship.ApplyDamage(10.f, FSimEntityId(9999));
	TickUnit(World, Ship, Delay - 0.5f);
	TestEqual(TEXT("a new hit restarts the delay"), Ship.CurrentShields, 0.f, 0.01f);
	TickUnit(World, Ship, 1.5f);
	TestTrue(TEXT("recharges once left alone"), Ship.CurrentShields > 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiFighterShieldsTest, "SUI.Abilities.FighterShieldsComeBackSoonerAndFaster", SUI_TEST_FLAGS)
bool FSuiFighterShieldsTest::RunTest(const FString& Parameters)
{
	// A fighter waits a moment, not the big ships' few seconds, then is full again in about ten seconds.
	FSimWorld World(Content());
	FSimUnit* Fighter = World.SpawnUnit(TEXT("ship.fighter.xwing"), Rep, FVector::ZeroVector, FQuat::Identity);
	FSimUnit& Ship = Frigate(World, Rep, U(500, 0, 0));
	if (!TestNotNull(TEXT("an X-wing"), Fighter)) return false;
	TestTrue(TEXT("fighters wait less than big ships"), World.Rules().GetShieldRegenDelaySeconds(true) < World.Rules().GetShieldRegenDelaySeconds());
	Fighter->ApplyDamage(Fighter->GetMaxShields(), FSimEntityId(9999));
	Ship.ApplyDamage(Ship.GetMaxShields(), FSimEntityId(9999));
	TickUnit(World, *Fighter, 2.f);
	TickUnit(World, Ship, 2.f);
	TestTrue(TEXT("the fighter's shields are already coming back after 2 s"), Fighter->CurrentShields > 0.f);
	TestEqual(TEXT("the big ship is still waiting"), Ship.CurrentShields, 0.f, 0.01f);
	TickUnit(World, *Fighter, 10.f);
	TestEqual(TEXT("the fighter is full again within 12 s"), Fighter->CurrentShields, Fighter->GetMaxShields(), 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPowerToShieldsTest, "SUI.Abilities.PowerToShieldsRaisesRegen", SUI_TEST_FLAGS)
bool FSuiPowerToShieldsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Normal = Frigate(World, Rep, FVector::ZeroVector);
	FSimUnit& Powered = Frigate(World, Rep, U(500, 0, 0));
	Normal.ApplyDamage(1500.f, FSimEntityId(9999));
	Powered.ApplyDamage(1500.f, FSimEntityId(9999));
	TestTrue(TEXT("activates"), Powered.TryActivateAbility(TEXT("ability.power_to_shields")) == EAbilityActivationResult::Activated);
	const float Delay = World.Rules().GetShieldRegenDelaySeconds() + 0.1f;
	TickUnit(World, Normal, Delay);
	TickUnit(World, Powered, Delay);
	const float NormalStart = Normal.CurrentShields, PoweredStart = Powered.CurrentShields;
	TickUnit(World, Normal, 1.f);
	TickUnit(World, Powered, 1.f);
	const float Mult = Powered.Abilities.Find(TEXT("ability.power_to_shields"))->Definition->StatModifiers.ShieldRechargeMultiplier;
	const float NormalGain = Normal.CurrentShields - NormalStart;
	TestEqual(TEXT("normal regen rate"), NormalGain, Normal.Definition->ShieldRegenRate, 1.f);
	TestEqual(TEXT("powered regen rate"), Powered.CurrentShields - PoweredStart, NormalGain * Mult, 2.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiIonShotTest, "SUI.Abilities.IonCannonShotChecksTargetAndRangeThenFires", SUI_TEST_FLAGS)
bool FSuiIonShotTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Caster = Frigate(World, Rep, FVector::ZeroVector);
	FSimUnit& Friend = Frigate(World, Rep, U(0, 0, 800));
	FSimUnit& Far = Frigate(World, Sep, U(0, 0, 6000));
	FSimUnit& Near = Frigate(World, Sep, U(0, 0, 1500));
	const FName Ion(TEXT("ability.ion_cannon_shot"));
	TestTrue(TEXT("no target"), Caster.TryActivateAbility(Ion, nullptr) == EAbilityActivationResult::InvalidTarget);
	TestTrue(TEXT("friendly target"), Caster.TryActivateAbility(Ion, &Friend) == EAbilityActivationResult::InvalidTarget);
	TestTrue(TEXT("out of range"), Caster.TryActivateAbility(Ion, &Far) == EAbilityActivationResult::OutOfRange);
	TestEqual(TEXT("refusals fire nothing"), World.Projectiles.Num(), 0);

	TestTrue(TEXT("fires"), Caster.TryActivateAbility(Ion, &Near) == EAbilityActivationResult::Activated);
	TestEqual(TEXT("one bolt"), World.Projectiles.Num(), 1);
	TestTrue(TEXT("heavy ion bolt"), World.Projectiles.Num() == 1 && World.Projectiles.GetActive()[0].Definition->Id == FName(TEXT("projectile.ion.heavy")));
	TestTrue(TEXT("then on cooldown"), Caster.TryActivateAbility(Ion, &Near) == EAbilityActivationResult::OnCooldown);

	// The friendly frigate sits in the line of fire: no friendly fire, the bolt passes through it.
	const float Before = Near.CurrentShields, FriendBefore = Friend.CurrentShields;
	for (int32 i = 0; i < 90; ++i) World.Projectiles.SimStepAll(FSimClock::DeltaTime);
	TestEqual(TEXT("no friendly fire"), Friend.CurrentShields, FriendBefore);
	TestTrue(TEXT("strips over 1000 shields"), Near.CurrentShields < Before - 1000.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAbilityCommandTest, "SUI.Abilities.AbilityCommandAndEvent", SUI_TEST_FLAGS)
bool FSuiAbilityCommandTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Caster = Frigate(World, Rep, FVector::ZeroVector);
	FName Seen;
	World.Events.OnAbilityActivated.AddLambda([&Seen](const FAbilityActivatedEvent& E) { Seen = E.AbilityId; });
	World.Commands.Enqueue(MakeShared<FAbilityCommand>(1, Caster.Id, TEXT("ability.boost_engines"), FSimEntityId::Invalid(), FVector::ZeroVector));
	World.Step();
	TestTrue(TEXT("activated through the queue"), Caster.Abilities.Find(TEXT("ability.boost_engines"))->IsActive());
	TestEqual(TEXT("event raised"), Seen, FName(TEXT("ability.boost_engines")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiDataOnlyAbilityTest, "SUI.Abilities.DataOnlyDamageMultiplierScalesTurretHits", SUI_TEST_FLAGS)
bool FSuiDataOnlyAbilityTest::RunTest(const FString& Parameters)
{
	// An ability that exists purely as data, no code for it anywhere: double damage.
	const FAbilityDefinition Overcharge = MakeAbility(TEXT("ability.test_double_damage"), 30.f, 20.f, 1.f, 1.f, 2.f);
	auto FirstHit = [&Overcharge](bool bWithAbility)
	{
		FSimWorld World(Content());
		FSimUnit& Shooter = Frigate(World, Rep, FVector::ZeroVector);
		FSimUnit& Target = Frigate(World, Sep, U(0, 0, 600));
		if (bWithAbility)
		{
			Shooter.Abilities.Grant(Overcharge);
			Shooter.TryActivateAbility(Overcharge.Id);
		}
		FTestGun Gun(Shooter, ETargetPriority::Any);
		float Damage = 0.f;
		World.Events.OnUnitDamaged.AddLambda([&](const FUnitDamagedEvent& E) { if (E.TargetId == Target.Id && Damage == 0.f) Damage = E.DamageAmount; });
		for (int32 i = 0; i < 120 && Damage == 0.f; ++i)
		{
			World.Clock.AdvanceTick();
			Gun.Turret->SimStep(FSimClock::DeltaTime);
			World.Projectiles.SimStepAll(FSimClock::DeltaTime);
		}
		return Damage;
	};
	const float Normal = FirstHit(false);
	TestTrue(TEXT("a normal hit lands"), Normal > 0.f);
	TestEqual(TEXT("overcharged hit is double"), FirstHit(true), Normal * 2.f, 0.01f);
	return true;
}

#endif
