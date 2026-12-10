#include "SuiTestUtils.h"
#include "HardpointMath.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiContentLoadsTest, "SUI.Content.AllDefinitionsLoad", SUI_TEST_FLAGS)
bool FSuiContentLoadsTest::RunTest(const FString& Parameters)
{
	FContentRegistry Registry;
	TArray<FString> Errors, Warnings;
	const bool bOk = Registry.LoadDirectory(FContentRegistry::DefaultDataDirectory(), Errors, &Warnings);
	for (const FString& E : Errors) AddError(E);
	for (const FString& W : Warnings) AddError(TEXT("Unexpected warning: ") + W);
	TestTrue(TEXT("loaded without errors"), bOk);
	// The original definitions must all load. New content adds to them, so check the baseline is there rather than an
	// exact count.
	TestTrue(TEXT("at least the 47 Unity definitions converted"), Registry.Num() >= 47);
	TestTrue(TEXT("at least the 6 Unity ships present"), Registry.GetAll<FShipDefinition>().Num() >= 6);
	TestTrue(TEXT("at least the 2 Unity maps present"), Registry.GetAll<FBattleMapDefinition>().Num() >= 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiContentValidatorTest, "SUI.Content.ValidatorAllRulesPass", SUI_TEST_FLAGS)
bool FSuiContentValidatorTest::RunTest(const FString& Parameters)
{
	const FContentValidationReport Report = SuiTest::Content().Validate();
	for (const FString& E : Report.Errors) AddError(E);
	for (const FString& W : Report.Warnings) AddError(TEXT("Warning: ") + W);
	TestFalse(TEXT("no errors"), Report.HasErrors());
	TestEqual(TEXT("no warnings"), Report.Warnings.Num(), 0);
	TestTrue(TEXT("checks passed"), Report.Passed.Num() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiContentReferencesTest, "SUI.Content.ReferencesResolveAndAxesConverted", SUI_TEST_FLAGS)
bool FSuiContentReferencesTest::RunTest(const FString& Parameters)
{
	const FContentRegistry& Content = SuiTest::Content();

	const FShipDefinition* Lancer = Content.Find<FShipDefinition>(TEXT("ship.frigate.lancer"));
	if (!TestNotNull(TEXT("lancer loaded"), Lancer)) return false;
	TestEqual(TEXT("length"), Lancer->LengthMeters, 250.f);
	TestTrue(TEXT("class enum"), Lancer->ShipClass == EShipClass::Frigate);
	TestTrue(TEXT("armour enum"), Lancer->ArmorType == EArmorType::Heavy);
	TestEqual(TEXT("3 abilities"), Lancer->AbilityIds.Num(), 3);
	TestEqual(TEXT("frigate population default"), Lancer->GetPopulationCost(), 2);
	TestEqual(TEXT("missing field keeps Unity default (pitch rate 0)"), Lancer->PitchRateDeg, 0.f);
	if (!TestNotNull(TEXT("layout resolved"), Lancer->Layout)) return false;

	// The Lancer's guns are the turrets on its model, Tools/sync_turret_hardpoints.py: the first stands on the hull's
	// back, on the centreline, mounted on the surface there and free to turn all the way round.
	const FHardpointSlot* Dorsal = Lancer->Layout->FindSlot(TEXT("turret_01"));
	if (!TestNotNull(TEXT("first turret"), Dorsal)) return false;
	TestTrue(TEXT("it is a weapon slot"), Dorsal->Type == EHardpointType::Weapon);
	TestTrue(TEXT("it stands on the hull's back, on the centreline"), FMath::Abs(Dorsal->NormalizedPosition.Y) < 0.01 && Dorsal->NormalizedPosition.Z > 0.0);
	TestTrue(TEXT("it is mounted on the hull surface (mountUp given, pointing mostly up)"), Dorsal->MountUp.Z > 0.9);
	TestTrue(TEXT("it turns all the way round"), Dorsal->YawMin <= -180.f && Dorsal->YawMax >= 180.f);
	TestEqual(TEXT("hardpoint local position = normalised position x ship length"), HardpointMath::LocalPosition(*Dorsal, Lancer->LengthMeters),
		Dorsal->NormalizedPosition * Lancer->LengthMeters, 1e-3f);
	TestTrue(TEXT("the mount frame's up is the hull surface direction"), FVector::Distance(HardpointMath::LocalRotation(*Dorsal).GetUpVector(), Dorsal->MountUp.GetSafeNormal()) < 1e-3);
	if (TestNotNull(TEXT("weapon resolved"), Dorsal->Weapon))
	{
		TestNotNull(TEXT("projectile resolved"), Dorsal->Weapon->ProjectileDefinition);
	}

	const FSquadronDefinition* Daggers = Content.Find<FSquadronDefinition>(TEXT("squadron.fighter.dagger"));
	if (TestNotNull(TEXT("dagger squadron"), Daggers))
	{
		TestNotNull(TEXT("craft resolved"), Daggers->Craft);
		TestEqual(TEXT("missing populationCost keeps Unity default 1"), Daggers->GetPopulationCost(), 1);
	}

	// Combat rules: fields missing from the file keep their defaults.
	const FCombatRulesDefinition& Rules = Content.GetCombatRules();
	TestEqual(TEXT("saved field"), Rules.ProjectileHitRadiusMeters, 1.5f);
	TestEqual(TEXT("unsaved field default: planet clearance"), Rules.PlanetRouteClearanceMeters, 400.f);
	TestEqual(TEXT("unsaved field default: grid cell"), Rules.GetSpatialGridCellMeters(), 500.f);

	const FBattleMapDefinition* Planet02 = Content.Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
	if (TestNotNull(TEXT("planet02"), Planet02))
	{
		TestTrue(TEXT("shell bounds"), Planet02->BoundsMode == EBattleBoundsMode::PlanetShell);
		// The moon we fight over, body 0, plus the big planet it orbits. Both set the up near them, so fleets can fight
		// round either.
		TestTrue(TEXT("moon plus the planet it orbits"), Planet02->GetBodies().Num() >= 2);
		TestTrue(TEXT("body 0 (the moon) defines up"), Planet02->GetBodies().Num() > 0 && Planet02->GetBodies()[0].bDefinesLocalFrame);
		for (const FCelestialBody& OtherBody : Planet02->GetBodies())
		{
			if (OtherBody.Kind == ECelestialBodyKind::Planet || OtherBody.Kind == ECelestialBodyKind::Moon) TestTrue(FString::Printf(TEXT("%s defines up"), *OtherBody.Id.ToString()), OtherBody.bDefinesLocalFrame);
		}
		TestTrue(TEXT("both victory conditions"), Planet02->HasVictoryCondition(EVictoryConditions::FleetDestroyed) && Planet02->HasVictoryCondition(EVictoryConditions::FlagshipDestroyed));
		const FBattleSide* Republic = Planet02->FindSide(TEXT("faction.republic"));
		if (TestNotNull(TEXT("republic side"), Republic))
		{
			TestNotNull(TEXT("roster resolved"), Republic->RosterDefinition);
			// The Republic's home jump point, (0, 0, 4500) in the old layout, is (4500, 0, 0) here.
			const int32 Home = Planet02->HomeJumpPointIndex(Republic->FactionId);
			TestTrue(TEXT("home jump point in Unreal axes"), Home != INDEX_NONE && Planet02->JumpPoints[Home].Center.Equals(FVector(4500, 0, 0), 1e-3));
			TestTrue(TEXT("more than one jump point"), Planet02->JumpPoints.Num() > 1);
			TestTrue(TEXT("first starter is the flagship"), Republic->StartingFleet.Num() > 0 && Republic->StartingFleet[0].bIsFlagship);
			TestTrue(TEXT("orientation enum"), Republic->StartingFleet.Num() > 0 && Republic->StartingFleet[0].Orientation == EStartingOrientation::FaceEnemyTangent);
		}
	}

	const FBattleMapDefinition* Planet01 = Content.Find<FBattleMapDefinition>(TEXT("map.orbit.planet01"));
	if (TestNotNull(TEXT("planet01"), Planet01))
	{
		// Legacy map: its backdrop planet becomes an obstacle that does not define up.
		TestEqual(TEXT("legacy planet body"), Planet01->GetBodies().Num(), 1);
		TestTrue(TEXT("legacy planet does not define up"), Planet01->GetBodies().Num() == 1 && !Planet01->GetBodies()[0].bDefinesLocalFrame);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiContentManualRegistrationTest, "SUI.Content.RegistryManualRegistrationAndRetrieval", SUI_TEST_FLAGS)
bool FSuiContentManualRegistrationTest::RunTest(const FString& Parameters)
{
	FContentRegistry Registry;
	FShipDefinition Ship;
	Ship.Id = TEXT("ship.test.alpha");
	Ship.LengthMeters = 123.f;
	Registry.Add(Ship);

	const FShipDefinition* Found = Registry.Find<FShipDefinition>(TEXT("ship.test.alpha"));
	if (TestNotNull(TEXT("found by id"), Found))
	{
		TestEqual(TEXT("fields kept"), Found->LengthMeters, 123.f);
	}
	TestNull(TEXT("wrong type is not returned"), Registry.Find<FWeaponDefinition>(TEXT("ship.test.alpha")));
	TestNotNull(TEXT("IDs are case-insensitive"), Registry.Find<FShipDefinition>(TEXT("SHIP.TEST.ALPHA")));
	TestEqual(TEXT("one ship"), Registry.GetAll<FShipDefinition>().Num(), 1);
	TestEqual(TEXT("base type finds it too"), Registry.GetAll<FSuiDefinition>().Num(), 1);

	Registry.Reset();
	TestNull(TEXT("gone after reset"), Registry.Find<FShipDefinition>(TEXT("ship.test.alpha")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiContentJsonErrorsTest, "SUI.Content.BadJsonIsReported", SUI_TEST_FLAGS)
bool FSuiContentJsonErrorsTest::RunTest(const FString& Parameters)
{
	FContentRegistry Registry;
	TArray<FString> Errors, Warnings;
	TestFalse(TEXT("broken JSON fails"), Registry.LoadJson(TEXT("{ not json"), TEXT("broken.json"), Errors, &Warnings));
	TestFalse(TEXT("unknown type fails"), Registry.LoadJson(TEXT("{\"type\":\"Spaceship\",\"id\":\"x\"}"), TEXT("x.json"), Errors, &Warnings));
	TestEqual(TEXT("two errors"), Errors.Num(), 2);

	// A typo is a warning, and the rest of the file still loads.
	TestTrue(TEXT("typo still loads"), Registry.LoadJson(TEXT("{\"type\":\"Projectile\",\"id\":\"projectile.t\",\"sped\":5,\"isHoming\":true}"), TEXT("t.json"), Errors, &Warnings));
	TestEqual(TEXT("one warning for the typo"), Warnings.Num(), 1);
	const FProjectileDefinition* Projectile = Registry.Find<FProjectileDefinition>(TEXT("projectile.t"));
	if (TestNotNull(TEXT("loaded"), Projectile))
	{
		TestTrue(TEXT("isHoming maps to bIsHoming"), Projectile->bIsHoming);
		TestEqual(TEXT("misspelt speed keeps its default"), Projectile->Speed, 600.f);
	}

	// A dangling reference is a link error.
	Errors.Reset();
	Registry.LoadJson(TEXT("{\"type\":\"Weapon\",\"id\":\"weapon.t\",\"projectile\":\"projectile.missing\"}"), TEXT("w.json"), Errors, &Warnings);
	Registry.Link(&Errors);
	TestEqual(TEXT("missing reference reported"), Errors.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiVisualSetFallbackTest, "SUI.Content.VisualSetFindsEntriesAndFallbacks", SUI_TEST_FLAGS)
bool FSuiVisualSetFallbackTest::RunTest(const FString& Parameters)
{
	const FContentRegistry& Content = SuiTest::Content();
	const FVisualSetDefinition* Greybox = Content.Find<FVisualSetDefinition>(TEXT("visualset.greybox"));
	const FVisualSetDefinition* Mismatched = Content.Find<FVisualSetDefinition>(TEXT("visualset.test_mismatched"));
	if (!TestNotNull(TEXT("greybox set"), Greybox) || !TestNotNull(TEXT("mismatched set"), Mismatched)) return false;

	const FVisualEntry* Gb = Greybox->FindEntry(TEXT("frigate_lancer"));
	if (TestNotNull(TEXT("greybox has the frigate"), Gb))
	{
		TestTrue(TEXT("greybox frigate has primitives"), Gb->Greybox.Primitives.Num() > 0);
		TestTrue(TEXT("greybox frigate has HP_ markers"), Gb->Greybox.Markers.ContainsByPredicate([](const FVisualMarker& M) { return M.Name.ToString().StartsWith(TEXT("HP_")); }));
	}
	TestNotNull(TEXT("mismatched has the frigate"), Mismatched->FindEntry(TEXT("frigate_lancer")));
	TestTrue(TEXT("mismatched falls back to greybox"), Mismatched->Fallback == Greybox);
	TestNull(TEXT("unknown key"), Greybox->FindEntry(TEXT("no_such_ship")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiHeroVisualSetTest, "SUI.Content.SwHeroVisualSetResolvesFleet", SUI_TEST_FLAGS)
bool FSuiHeroVisualSetTest::RunTest(const FString& Parameters)
{
	const FContentRegistry& Content = SuiTest::Content();
	const FVisualSetDefinition* Hero = Content.Find<FVisualSetDefinition>(TEXT("visualset.swhero"));
	const FVisualSetDefinition* Greybox = Content.Find<FVisualSetDefinition>(TEXT("visualset.greybox"));
	if (!TestNotNull(TEXT("swhero set"), Hero) || !TestNotNull(TEXT("greybox set"), Greybox)) return false;
	TestTrue(TEXT("swhero falls back to greybox"), Hero->Fallback == Greybox);

	// Each starting-fleet ship resolves to its own real mesh in swhero, and has a greybox entry, validator rule.
	const TPair<const TCHAR*, const TCHAR*> Fleet[] = {
		{ TEXT("carrier_venator"), TEXT("SM_Venator") },
		{ TEXT("frigate_nebulon_b"), TEXT("SM_NebulonB") },
		{ TEXT("frigate_mc40a"), TEXT("SM_MC40a") },
		{ TEXT("corvette_cr90"), TEXT("SM_CR90") },
		{ TEXT("frigate_acclamator"), TEXT("SM_Acclamator") },
		{ TEXT("frigate_victory"), TEXT("SM_Victory") },
		{ TEXT("frigate_lancer"), TEXT("SM_Lancer") },
		{ TEXT("corvette_carrack"), TEXT("SM_Carrack") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& F : Fleet)
	{
		const FVisualEntry* Entry = Hero->FindEntry(FName(F.Key));
		if (TestNotNull(*FString::Printf(TEXT("swhero has %s"), F.Key), Entry))
		{
			TestFalse(*FString::Printf(TEXT("%s has a mesh"), F.Key), Entry->Mesh.IsNull());
			TestTrue(*FString::Printf(TEXT("%s mesh is %s"), F.Key, F.Value),
				Entry->Mesh.ToString().Contains(F.Value));
		}
		TestNotNull(*FString::Printf(TEXT("greybox has %s"), F.Key), Greybox->FindEntry(FName(F.Key)));
	}

	// planet02 opens on the hero set.
	const FBattleMapDefinition* Planet02 = Content.Find<FBattleMapDefinition>(TEXT("map.orbit.planet02"));
	if (TestNotNull(TEXT("planet02"), Planet02))
	{
		TestEqual(TEXT("planet02 default visual set"), Planet02->DefaultVisualSet, FName(TEXT("visualset.swhero")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiTurretCatalogTest, "SUI.Content.TurretCatalogResolvesClasses", SUI_TEST_FLAGS)
bool FSuiTurretCatalogTest::RunTest(const FString& Parameters)
{
	const FContentRegistry& Content = SuiTest::Content();
	const FTurretVisualCatalogDefinition* Cat = Content.Find<FTurretVisualCatalogDefinition>(FTurretVisualCatalogDefinition::DefaultId);
	if (!TestNotNull(TEXT("turret catalog"), Cat)) return false;

	for (const TCHAR* K : { TEXT("heavy"), TEXT("medium"), TEXT("light"), TEXT("point_defence") })
	{
		const FTurretVisualEntry& E = Cat->Find(FName(K));
		TestEqual(*FString::Printf(TEXT("%s resolves to its own entry"), K), E.VisualKey, FName(K));
		TestTrue(*FString::Printf(TEXT("%s has a base mesh"), K), E.BaseMesh.IsValid());
		TestTrue(*FString::Printf(TEXT("%s base scale is positive"), K), E.BaseScale > 0.f);
		// A whole-mesh turret, real model incl. barrels, needs no separate barrel. A greybox one does.
		if (!E.bWholeMesh)
		{
			TestTrue(*FString::Printf(TEXT("%s has a barrel mesh"), K), E.BarrelMesh.IsValid());
			TestTrue(*FString::Printf(TEXT("%s barrel scale is positive"), K), E.BarrelScale > 0.f);
		}
	}
	TestEqual(TEXT("unknown class falls back"), Cat->Find(FName(TEXT("no_such_turret"))).VisualKey, FName(TEXT("default")));

	// Classification is pure and deterministic: point-defence by role, otherwise by range.
	using C = FTurretVisualCatalogDefinition;
	TestEqual(TEXT("PD by role"), C::ClassForWeapon(true, 5000.f), FName(TEXT("point_defence")));
	TestEqual(TEXT("long range = heavy"), C::ClassForWeapon(false, 3200.f), FName(TEXT("heavy")));
	TestEqual(TEXT("mid range = medium"), C::ClassForWeapon(false, 2000.f), FName(TEXT("medium")));
	TestEqual(TEXT("short range = light"), C::ClassForWeapon(false, 1200.f), FName(TEXT("light")));
	return true;
}

#endif
