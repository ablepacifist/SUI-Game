#include "SuiTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

namespace
{
	const FSquadronDefinition& Fighters() { return *Content().Find<FSquadronDefinition>(TEXT("squadron.fighter.dagger")); }

	FSimSquadron& Patrol(FSimWorld& World, FName Faction, const FVector& Position, const FVector& Direction)
	{
		FSimSquadron& Squadron = *World.CreateSquadron(Fighters(), Faction, Position, Direction, nullptr);
		Squadron.OrderPatrol(Position);
		return Squadron;
	}

	void Possess(FSimWorld& World, FSimUnit& Craft)
	{
		World.Commands.Enqueue(MakeShared<FPossessCommand>(World.Clock.CurrentTick + 1, FSimEntityId::Invalid(), Craft.Id));
		World.Step();
	}

	/** Constant pilot input, one flight command per tick like the controller - pilot convention: +pitch nose up. */
	void Fly(FSimWorld& World, FSimUnit& Craft, float Seconds, float Throttle, float Pitch = 0.f, float Yaw = 0.f, bool bFire = false, FSimUnit* Locked = nullptr, const FVector* Aim = nullptr)
	{
		const int32 Ticks = FMath::RoundToInt(Seconds * FSimClock::TickRate);
		for (int32 i = 0; i < Ticks; ++i)
		{
			World.Commands.Enqueue(MakeShared<FFlightInputCommand>(World.Clock.CurrentTick + 1, Craft.Id, Throttle, Pitch, Yaw, 0.f, false, bFire, false,
				Locked ? Locked->Id : FSimEntityId::Invalid(), Aim));
			World.Step();
		}
	}

	int32 ShotsBy(const FSimWorld& World, const FSimUnit& Craft)
	{
		int32 N = 0;
		for (const FSimProjectile& Projectile : World.Projectiles.GetActive()) N += Projectile.AttackerId == Craft.Id ? 1 : 0;
		return N;
	}

	FSimTurret* TurretOn(FSimUnit& Ship, const TCHAR* Slot)
	{
		for (const TUniquePtr<FSimTurret>& Turret : Ship.Turrets)
		{
			if (Turret->Hardpoint.SlotId == FName(Slot)) return Turret.Get();
		}
		return nullptr;
	}

	FSimUnit& SpawnShip(FSimWorld& World, const TCHAR* DefinitionId, FName Faction, const FVector& Position, const FQuat& Rotation = FQuat::Identity)
	{
		return *World.SpawnUnit(Ship(DefinitionId), Faction, Position, Rotation);
	}

	/** The classic four-turret test frigate, SuiTest::BoxFrigate, where these tests used to spawn the Lancer. */
	FSimUnit& SpawnFrigate(FSimWorld& World, FName Faction, const FVector& Position, double Yaw = 0.0)
	{
		return *World.SpawnUnit(BoxFrigate(), Faction, Position, UEuler(0, Yaw, 0));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPossessLeaderTest, "SUI.Possession.PossessedCraftLeadsItsSquadron", SUI_TEST_FLAGS)
bool FSuiPossessLeaderTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit& Craft = *Squadron.GetMembers()[3];
	Possess(World, Craft);
	TestTrue(TEXT("player controlled"), Craft.bIsPlayerControlled);
	TestTrue(TEXT("the squadron knows"), Squadron.GetPossessedCraft() == &Craft);
	TestTrue(TEXT("it leads the squadron"), Squadron.Leader() == &Craft);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPlayerInputTest, "SUI.Possession.PossessedCraftIsFlownByPlayerInput", SUI_TEST_FLAGS)
bool FSuiPlayerInputTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit& Craft = *Squadron.GetMembers()[0];
	Possess(World, Craft);
	Fly(World, Craft, 2.f, 0.37f, 0.2f, 1.f);
	const FControlIntent& Intent = Craft.Motor.GetIntent();
	TestEqual(TEXT("throttle"), Intent.Throttle, 0.37f, 0.001f);
	TestEqual(TEXT("yaw"), Intent.Yaw, 1.f, 0.001f);
	TestEqual(TEXT("pilot nose-up becomes motor -pitch"), Intent.Pitch, -0.2f, 0.001f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiReleaseTest, "SUI.Possession.ReleaseHandsTheCraftBackToTheAi", SUI_TEST_FLAGS)
bool FSuiReleaseTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit& Craft = *Squadron.GetMembers()[0];
	Possess(World, Craft);
	Fly(World, Craft, 1.f, 0.123f);
	World.Commands.Enqueue(MakeShared<FReleaseCommand>(World.Clock.CurrentTick + 1, Craft.Id));
	Step(World, 1.f);
	TestFalse(TEXT("released"), Craft.bIsPlayerControlled);
	TestNull(TEXT("squadron flies itself again"), Squadron.GetPossessedCraft());
	TestNotEqual(TEXT("the AI steers it"), Craft.Motor.GetIntent().Throttle, 0.123f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAnyShipPossessTest, "SUI.Possession.AnyShipCanBePossessedAndKeepsItsSpeed", SUI_TEST_FLAGS)
bool FSuiAnyShipPossessTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Frigate = SpawnFrigate(World, Rep, FVector::ZeroVector);
	FSimUnit& Carrier = SpawnShip(World, TEXT("ship.carrier.venator"), Rep, U(3000, 0, 0));
	Carrier.Hangar->bAutoLaunch = false;
	TestTrue(TEXT("frigates can be flown"), Frigate.CanBePossessed() && Frigate.IsCapitalShip());
	TestTrue(TEXT("carriers too"), Carrier.CanBePossessed());
	Frigate.Navigator.SetDestination(U(0, 0, 20000));
	Step(World, 10.f);
	const float Speed = Frigate.Motor.GetCurrentSpeed();
	TestTrue(TEXT("under way"), Speed > 5.f);
	Possess(World, Frigate);
	TestTrue(TEXT("possessed"), Frigate.bIsPlayerControlled);
	TestFalse(TEXT("the autopilot's order is dropped"), Frigate.Navigator.HasDestination());
	const FVector Aim = U(0, 0, 5000);
	Fly(World, Frigate, 0.5f, Speed / Frigate.Definition->MaxSpeed, 0.f, 0.f, false, nullptr, &Aim);
	TestEqual(TEXT("keeps its speed"), Frigate.Motor.GetCurrentSpeed(), Speed, Speed * 0.1f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPossessedOrdersTest, "SUI.Possession.PossessedShipTakesNoOrdersUntilReleased", SUI_TEST_FLAGS)
bool FSuiPossessedOrdersTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Frigate = SpawnFrigate(World, Rep, FVector::ZeroVector);
	const FVector Aim = U(0, 0, 5000);
	Possess(World, Frigate);
	Fly(World, Frigate, 4.f, 1.f, 0.f, 0.f, false, nullptr, &Aim);
	const float Flying = Frigate.Motor.GetCurrentSpeed();
	TestTrue(TEXT("flying"), Flying > 10.f);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Frigate.Id, U(-3000, 0, 0)));
	Fly(World, Frigate, 0.2f, 1.f, 0.f, 0.f, false, nullptr, &Aim);
	TestFalse(TEXT("no orders while the player flies it"), Frigate.Navigator.HasDestination());

	World.Commands.Enqueue(MakeShared<FReleaseCommand>(World.Clock.CurrentTick + 1, Frigate.Id));
	Step(World, 1.f);
	TestFalse(TEXT("released"), Frigate.bIsPlayerControlled);
	TestTrue(TEXT("coasts, slowing"), Frigate.Motor.GetCurrentSpeed() < Flying);
	TestTrue(TEXT("not an instant stop"), Frigate.Motor.GetCurrentSpeed() > 0.f);
	World.Commands.Enqueue(MakeShared<FMoveCommand>(World.Clock.CurrentTick + 1, Frigate.Id, U(-3000, 0, 0)));
	World.Step();
	World.Step();
	TestTrue(TEXT("back under orders"), Frigate.Navigator.HasDestination());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiCapitalTurretsTest, "SUI.Possession.CapitalTurretsFireAtTheCrosshairOnlyThoseThatBear", SUI_TEST_FLAGS)
bool FSuiCapitalTurretsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	// Our frigate faces forward. The enemy is off the starboard side, so the port turret cannot bear.
	FSimUnit& Frigate = SpawnFrigate(World, Rep, FVector::ZeroVector);
	FSimUnit& Enemy = SpawnFrigate(World, Sep, U(900, 0, 0));
	Enemy.SetFireStance(EFireStance::HoldFire);
	Possess(World, Frigate);
	const FVector Aim = Enemy.Position;

	Fly(World, Frigate, 3.f, 0.f, 0.f, 0.f, false, nullptr, &Aim);
	TestEqual(TEXT("no trigger, no shots"), ShotsBy(World, Frigate), 0);
	TestTrue(TEXT("port turret out of arc"), TurretOn(Frigate, TEXT("turret_port"))->GetManualState() == EManualTurretState::OutOfArc);
	TestTrue(TEXT("starboard turret ready"), TurretOn(Frigate, TEXT("turret_starboard"))->GetManualState() == EManualTurretState::Ready);
	TestTrue(TEXT("forward dorsal ready"), TurretOn(Frigate, TEXT("turret_dorsal_01"))->GetManualState() == EManualTurretState::Ready);

	Fly(World, Frigate, 0.5f, 0.f, 0.f, 0.f, true, nullptr, &Aim);
	int32 Shots = 0;
	bool bAllAtCrosshair = true;
	for (const FSimProjectile& Projectile : World.Projectiles.GetActive())
	{
		if (Projectile.AttackerId != Frigate.Id) continue;
		++Shots;
		bAllAtCrosshair &= SimMath::AngleDegrees(Projectile.Velocity - Frigate.GetVelocity(), Aim - Projectile.Position) < 6.0;
	}
	TestTrue(TEXT("trigger held: the turrets that bear fire"), Shots > 0);
	TestTrue(TEXT("every shot flies at the crosshair"), bAllAtCrosshair);

	const FVector PortAim = U(-900, 0, 0);
	Fly(World, Frigate, 3.f, 0.f, 0.f, 0.f, false, nullptr, &PortAim);
	TestTrue(TEXT("port now bears"), TurretOn(Frigate, TEXT("turret_port"))->GetManualState() == EManualTurretState::Ready);
	TestTrue(TEXT("starboard does not"), TurretOn(Frigate, TEXT("turret_starboard"))->GetManualState() == EManualTurretState::OutOfArc);

	const FVector FarAim = U(20000, 0, 0);
	Fly(World, Frigate, 0.2f, 0.f, 0.f, 0.f, false, nullptr, &FarAim);
	TestTrue(TEXT("beyond range"), TurretOn(Frigate, TEXT("turret_starboard"))->GetManualState() == EManualTurretState::OutOfRange);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPointDefenceTest, "SUI.Possession.CapitalPointDefenceKeepsFiringWhileYouFly", SUI_TEST_FLAGS)
bool FSuiPointDefenceTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimUnit& Corvette = SpawnShip(World, TEXT("ship.corvette.crusader"), Rep, FVector::ZeroVector);
	FSimUnit& Fighter = SpawnShip(World, TEXT("ship.fighter.dagger"), Sep, U(0, 80, 400), UEuler(0, 180, 0));
	Fighter.SetFireStance(EFireStance::HoldFire);
	Possess(World, Corvette);
	const FVector Aim = U(0, 0, 3000);
	Fly(World, Corvette, 3.f, 0.f, 0.f, 0.f, false, nullptr, &Aim); // trigger never pulled
	TestTrue(TEXT("point defence stays automatic"), TurretOn(Corvette, TEXT("turret_01"))->GetManualState() == EManualTurretState::Automatic);
	TestTrue(TEXT("it shot the fighter on its own"), Fighter.CurrentHull + Fighter.CurrentShields < Fighter.GetMaxHull() + Fighter.GetMaxShields());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiWingmenFollowTest, "SUI.Possession.WingmenFollowMeHoldFormation", SUI_TEST_FLAGS)
bool FSuiWingmenFollowTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit& Leader = *Squadron.GetMembers()[0];
	Possess(World, Leader);
	Fly(World, Leader, 15.f, 0.6f, 0.f, 0.15f); // a gentle turn
	double Worst = 0.0;
	for (int32 i = 1; i < Squadron.GetMembers().Num(); ++i)
	{
		Worst = FMath::Max(Worst, FVector::Distance(Squadron.GetMembers()[i]->Position, Leader.TransformPoint(Fighters().Formation->GetOffset(i))));
	}
	TestTrue(FString::Printf(TEXT("wingmen stay in formation (worst %.0f m)"), Worst), Worst < 150.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiWingmenAttackTest, "SUI.Possession.WingmenAttackMyTarget", SUI_TEST_FLAGS)
bool FSuiWingmenAttackTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimSquadron& Enemy = Patrol(World, Sep, U(0, 0, 6000), U(0, 0, -1)); // far beyond engage range
	FSimUnit& Leader = *Squadron.GetMembers()[0];
	Possess(World, Leader);
	World.Commands.Enqueue(MakeShared<FWingmanStanceCommand>(World.Clock.CurrentTick + 1, Leader.Id, EWingmanStance::AttackMyTarget));
	FSimUnit* Locked = Enemy.GetMembers()[0];
	Fly(World, Leader, 0.5f, 0.5f, 0.f, 0.f, false, Locked);
	TestTrue(TEXT("stance"), Squadron.GetWingmanStance() == EWingmanStance::AttackMyTarget);
	TestTrue(TEXT("squadron target = the lock"), Squadron.GetTarget() == Locked);
	for (int32 i = 1; i < Squadron.GetMembers().Num(); ++i)
	{
		for (const TUniquePtr<FSimTurret>& Turret : Squadron.GetMembers()[i]->Turrets) TestTrue(TEXT("wingman guns on the lock"), Turret->GetOrderedTarget() == Locked);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiWingmenAtWillTest, "SUI.Possession.WingmenEngageAtWillPickTheirOwnTargets", SUI_TEST_FLAGS)
bool FSuiWingmenAtWillTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	Patrol(World, Sep, U(0, 0, 1500), U(0, 0, -1));
	FSimUnit& Leader = *Squadron.GetMembers()[0];
	Possess(World, Leader);
	World.Commands.Enqueue(MakeShared<FWingmanStanceCommand>(World.Clock.CurrentTick + 1, Leader.Id, EWingmanStance::EngageAtWill));
	Fly(World, Leader, 0.5f, 0.5f);
	TestNotNull(TEXT("wingmen choose a target without a lock"), Squadron.GetTarget());
	World.Commands.Enqueue(MakeShared<FWingmanStanceCommand>(World.Clock.CurrentTick + 1, Leader.Id, EWingmanStance::FollowMe));
	Fly(World, Leader, 0.5f, 0.5f);
	TestNull(TEXT("follow me: no squadron target"), Squadron.GetTarget());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTriggerTest, "SUI.Possession.PossessedGunsFireOnlyWhileTheTriggerIsHeld", SUI_TEST_FLAGS)
bool FSuiTriggerTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit& Craft = *Squadron.GetMembers()[0];
	FSimUnit& Enemy = SpawnFrigate(World, Sep, U(0, 0, 600));
	Enemy.SetFireStance(EFireStance::HoldFire);
	Possess(World, Craft);
	Fly(World, Craft, 2.f, 0.f);
	TestEqual(TEXT("no trigger, no shots"), ShotsBy(World, Craft), 0);
	Fly(World, Craft, 1.f, 0.f, 0.f, 0.f, true);
	TestTrue(TEXT("trigger: shots"), ShotsBy(World, Craft) > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiAimAssistTest, "SUI.Possession.AimAssistBendsShotsTowardTheLock", SUI_TEST_FLAGS)
bool FSuiAimAssistTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit& Craft = *Squadron.GetMembers()[0];
	Craft.Position = FVector::ZeroVector;
	Craft.Rotation = FQuat::Identity;
	// About 2.9 degrees right of the boresight: inside the aim-assist cone.
	FSimUnit& Enemy = SpawnFrigate(World, Sep, U(30, 0, 600));
	Enemy.SetFireStance(EFireStance::HoldFire);
	Possess(World, Craft);
	Fly(World, Craft, 0.2f, 0.f, 0.f, 0.f, true, &Enemy);
	const FSimProjectile* Shot = World.Projectiles.GetActive().FindByPredicate([&](const FSimProjectile& Projectile) { return Projectile.AttackerId == Craft.Id; });
	if (!TestNotNull(TEXT("fired"), Shot)) return false;
	const FVector ToTarget = (Enemy.Position - Craft.Position).GetSafeNormal();
	const double ShotToTarget = SimMath::AngleDegrees(Shot->Velocity - Craft.GetVelocity(), ToTarget);
	const double BoresightToTarget = SimMath::AngleDegrees(Craft.Forward(), ToTarget);
	TestTrue(FString::Printf(TEXT("bends toward the lock (shot %.2f vs boresight %.2f deg)"), ShotToTarget, BoresightToTarget), ShotToTarget < BoresightToTarget * 0.5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiPilotDiesTest, "SUI.Possession.PossessedCraftDiesSquadronResumesAi", SUI_TEST_FLAGS)
bool FSuiPilotDiesTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	FSimSquadron& Squadron = Patrol(World, Rep, FVector::ZeroVector, U(0, 0, 1));
	FSimUnit& Craft = *Squadron.GetMembers()[0];
	Possess(World, Craft);
	Craft.Kill(FSimEntityId(9999));
	World.Step();
	TestNull(TEXT("the AI takes the squadron back"), Squadron.GetPossessedCraft());
	TestTrue(TEXT("a living wingman leads"), Squadron.Leader() && Squadron.Leader()->IsAlive() && Squadron.Leader() != &Craft);
	return true;
}

#endif
