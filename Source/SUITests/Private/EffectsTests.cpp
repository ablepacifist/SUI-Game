#include "SuiTestUtils.h"
#include "SuiAudio.h"
#include "SuiEffects.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace SuiTest;

// The effects and sounds catalog covers everything the game asks for, synthesized sounds are audible and safe, battle
// events become effects, the effect pool never grows past its capacity, and audio culls by distance and spaces out
// repeats.

namespace
{
	const FEffectsCatalogDefinition& Catalog()
	{
		const FEffectsCatalogDefinition* C = Content().Find<FEffectsCatalogDefinition>(FEffectsCatalogDefinition::DefaultId);
		check(C);
		return *C;
	}

	/** An effects component on a test world, running headless - no glow batch: effects update, nothing draws. */
	TStrongObjectPtr<USuiEffectsComponent> MakeEffects(FSimWorld& World)
	{
		TStrongObjectPtr<USuiEffectsComponent> Fx(NewObject<USuiEffectsComponent>());
		Fx->Initialize(World, nullptr);
		return Fx;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEffectsCatalogTest, "SUI.Effects.AuthoredCatalogCoversEveryKeyTheGameUses", SUI_TEST_FLAGS)
bool FSuiEffectsCatalogTest::RunTest(const FString& Parameters)
{
	const FEffectsCatalogDefinition& C = Catalog();
	TArray<FString> Missing;
	auto Need = [&](FName Key) { if (!C.FindEffect(Key)) Missing.Add(TEXT("effect ") + Key.ToString()); };
	auto NeedSound = [&](FName Key) { if (!C.FindSound(Key)) Missing.Add(TEXT("sound ") + Key.ToString()); };

	const UEnum* Classes = StaticEnum<EShipClass>();
	for (int32 i = 0; i < Classes->NumEnums() - 1; ++i) Need(USuiEffectsComponent::ExplosionKey(static_cast<EShipClass>(Classes->GetValueByIndex(i))));
	const UEnum* Types = StaticEnum<EDamageType>();
	for (int32 i = 0; i < Types->NumEnums() - 1; ++i)
	{
		const EDamageType T = static_cast<EDamageType>(Types->GetValueByIndex(i));
		Need(USuiEffectsComponent::MuzzleKey(T));
		NeedSound(USuiEffectsComponent::FireSoundKey(T));
	}
	for (const TCHAR* Key : { TEXT("hit.shield"), TEXT("hit.hull"), TEXT("hit.planet"), TEXT("hardpoint.destroyed"), TEXT("hyperspace.arrival"), TEXT("ability.default"),
		TEXT("engine"), TEXT("engine.faction.republic"), TEXT("engine.faction.separatist"), TEXT("hyperspace.streak") })
	{
		Need(Key);
	}
	for (const TCHAR* Key : { TEXT("hit.shield"), TEXT("hit.hull"), TEXT("ability") }) NeedSound(Key);
	for (const FEffectEntry& E : C.Effects)
	{
		if (!E.SoundKey.IsNone()) NeedSound(E.SoundKey);
	}
	for (const FWeaponDefinition* Weapon : Content().GetAll<FWeaponDefinition>())
	{
		if (!Weapon->FireSoundKey.IsNone()) NeedSound(Weapon->FireSoundKey);
		if (!Weapon->MuzzleVfxKey.IsNone()) Need(Weapon->MuzzleVfxKey);
	}
	TestTrue(TEXT("Missing catalog entries:\n") + FString::Join(Missing, TEXT("\n")), Missing.Num() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEffectsSynthTest, "SUI.Effects.EverySynthesizedSoundIsAudibleSafeAndTheRightLength", SUI_TEST_FLAGS)
bool FSuiEffectsSynthTest::RunTest(const FString& Parameters)
{
	const UEnum* Recipes = StaticEnum<ESynthRecipe>();
	for (int32 i = 0; i < Recipes->NumEnums() - 1; ++i)
	{
		const ESynthRecipe R = static_cast<ESynthRecipe>(Recipes->GetValueByIndex(i));
		if (R == ESynthRecipe::None) continue;
		const FString Name = Recipes->GetNameStringByIndex(i);
		TArray<float> S;
		SuiProceduralAudio::Synthesize(R, S);
		TestNearlyEqual(Name + TEXT(": length"), static_cast<float>(S.Num()), SuiProceduralAudio::Duration(R) * SuiProceduralAudio::SampleRate, 2.f);
		float Peak = 0.f, SumSquared = 0.f;
		bool bFinite = true;
		for (float V : S)
		{
			bFinite &= FMath::IsFinite(V);
			Peak = FMath::Max(Peak, FMath::Abs(V));
			SumSquared += V * V;
		}
		const float Rms = FMath::Sqrt(SumSquared / S.Num());
		TestTrue(Name + TEXT(": every sample is a number"), bFinite);
		TestTrue(Name + TEXT(": no clipping"), Peak <= 0.91f);
		TestTrue(Name + TEXT(": normalized"), Peak > 0.5f);
		TestTrue(Name + TEXT(": audible, not a click"), Rms > 0.02f);
		TestTrue(Name + TEXT(": ends at silence (no click)"), FMath::Abs(S.Last()) < 0.01f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEffectsEventsTest, "SUI.Effects.BattleEventsBecomeEffects", SUI_TEST_FLAGS)
bool FSuiEffectsEventsTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	TStrongObjectPtr<USuiEffectsComponent> Fx = MakeEffects(World);
	FSimUnit& Ship = *World.SpawnUnit(SuiTest::Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);

	// A shield hit: a flash at the point and a bubble round the ship.
	FUnitDamagedEvent Hit;
	Hit.TargetId = Ship.Id;
	Hit.DamageAmount = 50.f;
	Hit.HitPoint = U(0, 0, 120);
	Hit.bShieldHit = true;
	World.Events.OnUnitDamaged.Broadcast(Hit);
	TestTrue(TEXT("Shield hit flash."), Fx->ActiveParticles() > 0);
	TestEqual(TEXT("The shield lights up round the ship."), Fx->ActiveBubbles(), 1);
	Hit.HitPoint = U(10, 0, 120);
	World.Events.OnUnitDamaged.Broadcast(Hit);
	TestEqual(TEXT("One bubble per ship: a new hit restarts it."), Fx->ActiveBubbles(), 1);

	// Destruction: explosion layers - flash, shockwave ring, secondary blasts, sparks, smoke.
	Fx->ClearAll();
	Ship.Kill(FSimEntityId(9999));
	int32 Expected = 0;
	for (const FEffectLayer& L : Catalog().FindEffect(TEXT("explosion.medium"))->Layers) Expected += FMath::Max(1, L.Count);
	TestEqual(TEXT("Every layer of the frigate's explosion is spawned."), Fx->ActiveParticles(), Expected);

	// Weapons: a muzzle flash per shot.
	Fx->ClearAll();
	FWeaponFiredEvent Shot;
	Shot.WeaponId = TEXT("weapon.turbolaser.heavy");
	World.Events.OnWeaponFired.Broadcast(Shot);
	TestTrue(TEXT("Muzzle flash."), Fx->ActiveParticles() > 0);

	// Everything fades away, and a dead ship's bubble goes with it.
	World.Events.OnUnitDamaged.Broadcast(Hit);
	for (int32 i = 0; i < 200; ++i) Fx->Advance(0.05f, FVector::ZeroVector, FVector::UpVector, 1.f);
	TestEqual(TEXT("No particles left."), Fx->ActiveParticles(), 0);
	TestEqual(TEXT("No bubbles left."), Fx->ActiveBubbles(), 0);
	Fx->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEffectsFloodTest, "SUI.Effects.AFloodStaysWithinCapacity", SUI_TEST_FLAGS)
bool FSuiEffectsFloodTest::RunTest(const FString& Parameters)
{
	FSimWorld World(Content());
	TStrongObjectPtr<USuiEffectsComponent> Fx = MakeEffects(World);
	for (int32 i = 0; i < 3000; ++i) Fx->Play(TEXT("explosion.large"), FVector(i, 0, 0), 600.f, FVector::ZeroVector);
	TestTrue(TEXT("Never past capacity."), Fx->ActiveParticles() <= USuiEffectsComponent::ParticleCapacity);
	TestTrue(TEXT("Still full of effects, not emptied."), Fx->ActiveParticles() > USuiEffectsComponent::ParticleCapacity / 2);
	Fx->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEffectsAudioTest, "SUI.Effects.AudioCullsFarSoundsAndSpacesOutRepeats", SUI_TEST_FLAGS)
bool FSuiEffectsAudioTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<USuiAudioComponent> Audio(NewObject<USuiAudioComponent>());
	Audio->Initialize(Content());
	Audio->SetListenerFocus(FVector::ZeroVector);
	if (USuiAudioComponent::GetMasterVolume() <= 0.f)
	{
		AddWarning(TEXT("Master volume is 0 in the user settings; the audio checks are skipped."));
		return true;
	}
	TestTrue(TEXT("A nearby explosion plays."), Audio->Play(TEXT("explosion.large"), FVector::ZeroVector));
	TestFalse(TEXT("The same sound right after is held back (minimum interval)."), Audio->Play(TEXT("explosion.large"), FVector::ZeroVector));
	TestFalse(TEXT("Too far away to hear."), Audio->Play(TEXT("laser.light"), U(0, 0, 1e6)));
	TestFalse(TEXT("Unknown sounds don't play."), Audio->Play(TEXT("no.such.sound"), FVector::ZeroVector));
	TestTrue(TEXT("Synthesized when there is no sound asset."), Audio->PcmFor(ESynthRecipe::Hyperspace).Num() > 0);

	// Voice limits: a sound never takes more than its MaxVoices, and the pool reuses the oldest voice when full.
	FSuiVoiceMixer Mixer(4);
	FSoundEntry Laser;
	Laser.Key = TEXT("laser");
	Laser.MaxVoices = 2;
	Laser.MinInterval = 0.f;
	TestTrue(TEXT("First laser."), Mixer.TryStart(Laser, 0.0, 0.0, 1.0) != INDEX_NONE);
	TestTrue(TEXT("Second laser."), Mixer.TryStart(Laser, 0.0, 0.1, 1.0) != INDEX_NONE);
	TestEqual(TEXT("A third laser at once is refused."), Mixer.TryStart(Laser, 0.0, 0.2, 1.0), INDEX_NONE);
	TestTrue(TEXT("Once one has finished, another can start."), Mixer.TryStart(Laser, 0.0, 1.05, 1.0) != INDEX_NONE);
	FSoundEntry Boom;
	Boom.Key = TEXT("boom");
	Boom.MaxVoices = 8;
	Boom.MinInterval = 0.f;
	for (int32 i = 0; i < 6; ++i) Mixer.TryStart(Boom, 0.0, 1.1 + i * 0.01, 5.0);
	TestEqual(TEXT("Every start was counted."), Mixer.Started, 3 + 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEffectsMaterialsTest, "SUI.Effects.MaterialsExist", SUI_TEST_FLAGS)
bool FSuiEffectsMaterialsTest::RunTest(const FString& Parameters)
{
	// Built by Tools/ue/build_materials.py. The rendered checks, Tools/check_visuals.ps1, show they compile.
	for (const TCHAR* Name : { TEXT("M_SUI_Glow"), TEXT("M_SUI_Billboard"), TEXT("M_SUI_Hull"), TEXT("M_SUI_Planet"), TEXT("M_SUI_Sky"),
		TEXT("M_SUI_Atmosphere"), TEXT("M_SUI_Outline"), TEXT("M_SUI_ShieldBubble") })
	{
		const FString Path = FString::Printf(TEXT("/Game/SUI/Materials/%s.%s"), Name, Name);
		TestNotNull(FString(Name) + TEXT(" exists"), LoadObject<UMaterialInterface>(nullptr, *Path));
	}
	TestNotNull(TEXT("SM_SUI_Sphere exists"), LoadObject<UStaticMesh>(nullptr, TEXT("/Game/SUI/Meshes/SM_SUI_Sphere.SM_SUI_Sphere")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSuiEffectsRideTheShipTest, "SUI.Effects.HitAndMuzzleFlashesStayOnAFastShip", SUI_TEST_FLAGS)
bool FSuiEffectsRideTheShipTest::RunTest(const FString& Parameters)
{
	// A hit or muzzle flash on a ship stays where it happened on the hull while the ship flies on, even at cruise speed
	// and while it turns, instead of hanging in space for the ship to fly through.
	FSimWorld World(Content());
	TStrongObjectPtr<USuiEffectsComponent> Fx = MakeEffects(World);
	FSimUnit& Ship = *World.SpawnUnit(SuiTest::Ship(TEXT("ship.frigate.lancer")), Rep, FVector::ZeroVector, FQuat::Identity);
	const FVector HitPoint = Ship.TransformPoint(FVector(Ship.Definition->LengthMeters * 0.4, 0.0, 0.0)); // near the bow
	FUnitDamagedEvent Hit;
	Hit.TargetId = Ship.Id;
	Hit.DamageAmount = 50.f;
	Hit.HitPoint = HitPoint;
	World.Events.OnUnitDamaged.Broadcast(Hit);
	FWeaponFiredEvent Shot;
	Shot.WeaponId = TEXT("weapon.turbolaser.heavy");
	Shot.ShooterId = Ship.Id;
	Shot.Muzzle = HitPoint;
	World.Events.OnWeaponFired.Broadcast(Shot);
	if (!TestTrue(TEXT("flashes spawned"), Fx->ActiveParticles() > 0)) return false;

	// The ship covers 600 m and turns a quarter round in one frame, about what a ship at cruise speed does in a second.
	Ship.PreviousPosition = Ship.Position = FVector(600.0, 0.0, 0.0);
	Ship.PreviousRotation = Ship.Rotation = FQuat(FVector::ZAxisVector, UE_DOUBLE_HALF_PI);
	Fx->Advance(0.01f, FVector::ZeroVector, FVector::UpVector, 1.f);
	const FVector HitNow = Ship.TransformPoint(FVector(Ship.Definition->LengthMeters * 0.4, 0.0, 0.0));
	double Worst = 0.0;
	for (int32 i = 0; i < Fx->ActiveParticles(); ++i) Worst = FMath::Max(Worst, FVector::Distance(Fx->DrawnParticlePosition(i, 1.f), HitNow));
	AddInfo(FString::Printf(TEXT("furthest flash from the hit point after the ship moved 600 m: %.1f m"), Worst));
	TestTrue(TEXT("every flash moved with the ship and stays at the hit point on its bow"), Worst < Ship.Definition->LengthMeters * 0.5);

	// When the ship blows up, its flashes go with it; only the explosion is left.
	Ship.Kill(FSimEntityId(9999));
	Fx->Advance(0.01f, FVector::ZeroVector, FVector::UpVector, 1.f);
	int32 Explosion = 0;
	for (const FEffectLayer& L : Catalog().FindEffect(TEXT("explosion.medium"))->Layers) Explosion += FMath::Max(1, L.Count);
	TestEqual(TEXT("only the explosion is left"), Fx->ActiveParticles(), Explosion);
	Fx->Shutdown();
	return true;
}

#endif
