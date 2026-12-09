#include "SuiBattleView.h"
#include "SuiHangarShell.h"
#include "HAL/PlatformTime.h"
#include "SUIPresentationModule.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "SuiEffects.h"
#include "EngineUtils.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "InteriorWorld.h"
#include "SimClock.h"
#include "SuiAudio.h"
#include "SuiDefinitions.h"
#include "SuiGlowBatch.h"
#include "SuiOutline.h"
#include "SuiSimSubsystem.h"
#include "SuiTroopAnim.h"
#include "SuiUnitActor.h"
#include "SuiUnits.h"

namespace
{
	const TCHAR* HullMaterialPath = TEXT("/Game/SUI/Materials/M_SUI_Hull.M_SUI_Hull");
	const TCHAR* PlanetMaterialPath = TEXT("/Game/SUI/Materials/M_SUI_Planet.M_SUI_Planet");
	const TCHAR* SkyMaterialPath = TEXT("/Game/SUI/Materials/M_SUI_Sky.M_SUI_Sky");
	const TCHAR* AtmosphereMaterialPath = TEXT("/Game/SUI/Materials/M_SUI_Atmosphere.M_SUI_Atmosphere");
	const TCHAR* ShieldMaterialPath = TEXT("/Game/SUI/Materials/M_SUI_ShieldBubble.M_SUI_ShieldBubble");
	const TCHAR* ZoneMaterialPath = TEXT("/Game/SUI/Materials/M_SUI_Zone.M_SUI_Zone");
	const TCHAR* OutlineMaterialPath = TEXT("/Game/SUI/Materials/M_SUI_Outline.M_SUI_Outline");
	const TCHAR* FallbackMaterialPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");

	/** Big enough to enclose any battle and the camera's furthest zoom, metres. */
	constexpr double SkyRadiusMeters = 200000.0;

	FAutoConsoleCommandWithWorldAndArgs OutlinesCommand(
		TEXT("sui.Outlines"),
		TEXT("Friend/foe outlines: sui.Outlines 1 shows them, 0 hides them, no argument toggles."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) return;
			for (TActorIterator<ASuiBattleView> It(World); It; ++It)
			{
				const bool bOn = Args.Num() > 0 ? FCString::Atoi(*Args[0]) != 0 : !It->AreOutlinesEnabled();
				It->SetOutlinesEnabled(bOn);
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs ShieldFlashCommand(
		TEXT("sui.Debug.ShieldFlash"),
		TEXT("Keeps lighting every ship's shield bubble for N seconds (default 10), to look at the shield effect."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) return;
			const float Seconds = Args.Num() > 0 ? FCString::Atof(*Args[0]) : 10.f;
			for (TActorIterator<ASuiBattleView> It(World); It; ++It) It->DebugFlashShields(Seconds);
		}));

	FAutoConsoleCommandWithWorldAndArgs CollisionOverlayCommand(
		TEXT("sui.Debug.Collision"),
		TEXT("Draws every ship's SOLID collision boxes as yellow wireframes: sui.Debug.Collision 1 shows them, 0 hides them, no argument toggles. What you see is exactly what the physics collides with."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World) return;
			for (TActorIterator<ASuiBattleView> It(World); It; ++It)
			{
				It->SetCollisionOverlay(Args.Num() > 0 ? FCString::Atoi(*Args[0]) != 0 : !It->IsCollisionOverlayOn());
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs VisualSetCommand(
		TEXT("sui.VisualSet"),
		TEXT("Swaps every ship's look to another visual set, live: sui.VisualSet visualset.greybox"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (!World || Args.Num() == 0) return;
			for (TActorIterator<ASuiBattleView> It(World); It; ++It) It->SetVisualSet(FName(*Args[0]));
		}));

	FAutoConsoleCommandWithWorld TurretReloadCommand(
		TEXT("sui.Turret.Reload"),
		TEXT("Re-reads turret mount positions from the active visual set's JSON and rebuilds every ship's turrets live, for hand-placing turrets (edit turretMounts/turretMountNormals, then run this)."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			if (!World) return;
			for (TActorIterator<ASuiBattleView> It(World); It; ++It) It->ReloadTurretsFromDisk();
		}));

	UStaticMesh* Shape(const TCHAR* Path) { return LoadObject<UStaticMesh>(nullptr, Path); }

	// The clip for a state, falling back toward idle when one is missing.
	FSoftObjectPath ClipForState(const FTroopVisualEntry& V, ESuiTroopAnimState S)
	{
		switch (S)
		{
		case ESuiTroopAnimState::Walk:  return !V.WalkAnim.IsNull() ? V.WalkAnim : V.IdleAnim;
		case ESuiTroopAnimState::Run:   return !V.RunAnim.IsNull() ? V.RunAnim : (!V.WalkAnim.IsNull() ? V.WalkAnim : V.IdleAnim);
		case ESuiTroopAnimState::Fire:  return !V.FireAnim.IsNull() ? V.FireAnim : V.IdleAnim;
		case ESuiTroopAnimState::Death: return !V.DeathAnim.IsNull() ? V.DeathAnim : V.IdleAnim;
		default:                        return V.IdleAnim;
		}
	}

	// A smooth 1 m sphere, made by Tools/ue/build_meshes.py, else the engine's coarse one.
	UStaticMesh* SmoothSphere()
	{
		if (UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/SUI/Meshes/SM_SUI_Sphere.SM_SUI_Sphere"))) return Mesh;
		return Shape(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	}
}

ASuiBattleView::ASuiBattleView()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	Glow = CreateDefaultSubobject<USuiGlowBatchComponent>(TEXT("Glow"));
	Glow->SetupAttachment(RootComponent);
	Effects = CreateDefaultSubobject<USuiEffectsComponent>(TEXT("Effects"));
	Audio = CreateDefaultSubobject<USuiAudioComponent>(TEXT("Audio"));

	Bubbles = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("ShieldBubbles"));
	Bubbles->SetupAttachment(RootComponent);
	Bubbles->NumCustomDataFloats = USuiEffectsComponent::BubbleFloats;
	Bubbles->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Bubbles->SetCastShadow(false);
	Bubbles->SetMobility(EComponentMobility::Movable);

	// Drop zones and the placement marker as translucent spheres, colour in custom data 0..2.
	Zones = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("DropZones"));
	Zones->SetupAttachment(RootComponent);
	Zones->NumCustomDataFloats = 3;
	Zones->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Zones->SetCastShadow(false);
	Zones->SetMobility(EComponentMobility::Movable);

	Sun = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Sun"));
	Sun->SetupAttachment(RootComponent);
	Sun->SetMobility(EComponentMobility::Movable);
	Sun->SetIntensity(3.5f); // lux. With fixed exposure the planet's day side washes out above about 4
	Sun->SetAtmosphereSunLight(true);
	Sun->ForwardShadingPriority = 1; // the sun, not the fill light, is the main light for translucency and fog

	// A dim light from the other side stands in for ambient, so shadow sides stay readable.
	Fill = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Fill"));
	Fill->SetupAttachment(RootComponent);
	Fill->SetMobility(EComponentMobility::Movable);
	Fill->SetIntensity(1.0f);
	Fill->SetCastShadows(false);
	Fill->SetLightColor(FLinearColor(0.55f, 0.65f, 1.f));

	// Ambient light captured from the star sky, nebula-tinted, so shadow sides read against the backdrop.
	SkyLight = CreateDefaultSubobject<USkyLightComponent>(TEXT("SkyLight"));
	SkyLight->SetupAttachment(RootComponent);
	SkyLight->SetMobility(EComponentMobility::Movable);
	SkyLight->bRealTimeCapture = true;
	SkyLight->SetIntensity(3.f);
	SkyLight->SetCastShadows(false);

	SkySphere = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Sky"));
	SkySphere->SetupAttachment(RootComponent);
	SkySphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SkySphere->SetCastShadow(false);
	SkySphere->SetMobility(EComponentMobility::Movable);

	PlanetMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Planet"));
	PlanetMesh->SetupAttachment(RootComponent);
	PlanetMesh->SetMobility(EComponentMobility::Movable);
	PlanetMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PlanetMesh->SetVisibility(false);

	// The atmosphere is an additive rim glow shell a little larger than the planet. Unreal's SkyAtmosphere is made for
	// full-size planets and fogs a 3 km world.
	Atmosphere = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Atmosphere"));
	Atmosphere->SetupAttachment(RootComponent);
	Atmosphere->SetMobility(EComponentMobility::Movable);
	Atmosphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Atmosphere->SetCastShadow(false);
	Atmosphere->SetVisibility(false);

	PostProcess = CreateDefaultSubobject<UPostProcessComponent>(TEXT("PostProcess"));
	PostProcess->SetupAttachment(RootComponent);
	PostProcess->bUnbound = true;
}

void ASuiBattleView::BeginPlay()
{
	Super::BeginPlay();
	SimSubsystem = GetWorld()->GetSubsystem<USuiSimSubsystem>();
	if (!SimSubsystem)
	{
		UE_LOG(LogSUIPresentation, Error, TEXT("No simulation subsystem in this world (only game and PIE worlds have one)."));
		return;
	}

	HullBaseMaterial = LoadObject<UMaterialInterface>(nullptr, HullMaterialPath);
	if (!HullBaseMaterial) HullBaseMaterial = LoadObject<UMaterialInterface>(nullptr, FallbackMaterialPath);

	// Fixed exposure, space must not auto-expose, and bloom for everything that glows.
	FPostProcessSettings& S = PostProcess->Settings;
	S.bOverride_AutoExposureMethod = true;
	S.AutoExposureMethod = AEM_Manual;
	S.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	S.AutoExposureApplyPhysicalCameraExposure = false;
	S.bOverride_AutoExposureBias = true;
	S.AutoExposureBias = 0.f;
	S.bOverride_BloomIntensity = true;
	S.BloomIntensity = 1.2f;
	S.bOverride_MotionBlurAmount = true;
	S.MotionBlurAmount = 0.f;
	if (UMaterialInterface* Outline = LoadObject<UMaterialInterface>(nullptr, OutlineMaterialPath))
	{
		OutlineMaterial = UMaterialInstanceDynamic::Create(Outline, this);
		S.WeightedBlendables.Array.Add(FWeightedBlendable(bOutlinesEnabled ? 1.f : 0.f, OutlineMaterial));
	}
	else
	{
		UE_LOG(LogSUIPresentation, Warning, TEXT("No outline material (run Tools/ue/build_materials.py); friend/foe outlines are off."));
	}

	FSimWorld& Sim = SimSubsystem->GetSim();
	SpawnedHandle = Sim.Events.OnUnitSpawned.AddUObject(this, &ASuiBattleView::HandleSpawned);
	DespawnedHandle = Sim.Events.OnUnitDespawned.AddUObject(this, &ASuiBattleView::HandleDespawned);
	OwnershipHandle = Sim.Events.OnOwnershipChanged.AddUObject(this, &ASuiBattleView::HandleOwnershipChanged);
	FrameHandle = SimSubsystem->OnFrameAdvanced.AddUObject(this, &ASuiBattleView::UpdateFrame);
	Bubbles->SetStaticMesh(Shape(TEXT("/Engine/BasicShapes/Sphere.Sphere")));
	if (UMaterialInterface* BubbleMat = LoadObject<UMaterialInterface>(nullptr, ShieldMaterialPath)) Bubbles->SetMaterial(0, BubbleMat);
	Zones->SetStaticMesh(Shape(TEXT("/Engine/BasicShapes/Sphere.Sphere")));
	if (UMaterialInterface* ZoneMat = LoadObject<UMaterialInterface>(nullptr, ZoneMaterialPath)) Zones->SetMaterial(0, ZoneMat);
	else if (UMaterialInterface* BubbleMat = LoadObject<UMaterialInterface>(nullptr, ShieldMaterialPath)) Zones->SetMaterial(0, BubbleMat);
	Effects->Initialize(Sim, Glow, Bubbles);
	Audio->Initialize(Sim.Content);
	Effects->SetAudio(Audio);
	// Muzzle flashes come off the nearest drawn turret, not the sim hardpoint.
	Effects->SetMuzzleRelocator([this](FSimEntityId Shooter, const FVector& MuzzleWorldCm, FVector& Out) -> bool
	{
		const ASuiUnitActor* Actor = FindUnitActor(Shooter);
		return Actor && Actor->GetNearestTurretMuzzleWorld(MuzzleWorldCm, Out);
	});
	// Use the map's visual set before binding any unit, greybox if unset.
	if (const FBattleMapDefinition* Map = Sim.Match.GetMap())
	{
		if (!Map->DefaultVisualSet.IsNone()) ActiveVisualSet = Map->DefaultVisualSet;
	}
	TurretCatalog = SimSubsystem->GetContent().Find<FTurretVisualCatalogDefinition>(FTurretVisualCatalogDefinition::DefaultId);
	TroopCatalog = SimSubsystem->GetContent().Find<FTroopVisualCatalogDefinition>(FTroopVisualCatalogDefinition::DefaultId);
	for (const FSimUnit* Unit : Sim.GetUnits()) SpawnUnitActor(Unit->Id);
	BuildEnvironment(Sim.Match.GetMap());
}

void ASuiBattleView::EndPlay(const EEndPlayReason::Type Reason)
{
	if (SimSubsystem)
	{
		FSimWorld& Sim = SimSubsystem->GetSim();
		Sim.Events.OnUnitSpawned.Remove(SpawnedHandle);
		Sim.Events.OnUnitDespawned.Remove(DespawnedHandle);
		Sim.Events.OnOwnershipChanged.Remove(OwnershipHandle);
		SimSubsystem->OnFrameAdvanced.Remove(FrameHandle);
		Effects->Shutdown();
	}
	Super::EndPlay(Reason);
}

void ASuiBattleView::BuildEnvironment(const FBattleMapDefinition* Map)
{
	// The map's sun direction is the way the light travels. The shaders want the direction toward the sun.
	const FVector SunDirection = Map ? Map->GetSunDirection() : FVector(0.7, -0.4, -0.6).GetSafeNormal();
	const FLinearColor ToSun(-SunDirection.X, -SunDirection.Y, -SunDirection.Z, 0.f);
	Sun->SetWorldRotation(SunDirection.Rotation()); // a directional light shines along its forward axis
	Fill->SetWorldRotation((-SunDirection + FVector(0, 0, 0.3)).GetSafeNormal().Rotation());

	// Star sky with the map's nebula colours and the sun's disc.
	SkySphere->SetStaticMesh(SmoothSphere());
	SkySphere->SetWorldScale3D(FVector(SkyRadiusMeters * 2.0));
	if (UMaterialInterface* SkyMat = LoadObject<UMaterialInterface>(nullptr, SkyMaterialPath))
	{
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(SkyMat, this);
		Material->SetVectorParameterValue(TEXT("SunDir"), ToSun);
		if (Map)
		{
			Material->SetVectorParameterValue(TEXT("NebulaA"), Map->GetNebulaColorA());
			Material->SetVectorParameterValue(TEXT("NebulaB"), Map->GetNebulaColorB());
			Material->SetScalarParameterValue(TEXT("StarDensity"), Map->StarDensity);
		}
		SkySphere->SetMaterial(0, Material);
	}

	// Every body on round maps, or the backdrop planet on flat ones, each with an atmosphere. Extra bodies use a pool of
	// components made on demand.
	const TArray<FCelestialBody>* Bodies = Map ? &Map->GetBodies() : nullptr;
	const int32 N = Bodies ? Bodies->Num() : 0;
	for (int32 i = ExtraPlanetMeshes.Num(); i < FMath::Max(0, N - 1); ++i)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
		Mesh->SetupAttachment(RootComponent); Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision); Mesh->SetCastShadow(false); Mesh->RegisterComponent();
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(this);
		Component->SetupAttachment(RootComponent); Component->SetCollisionEnabled(ECollisionEnabled::NoCollision); Component->SetCastShadow(false); Component->RegisterComponent();
		ExtraPlanetMeshes.Add(Mesh); ExtraAtmospheres.Add(Component);
	}
	DrawPlanet(N > 0 ? &(*Bodies)[0] : nullptr, ToSun, PlanetMesh, Atmosphere);
	for (int32 i = 1; i < N; ++i) DrawPlanet(&(*Bodies)[i], ToSun, ExtraPlanetMeshes[i - 1], ExtraAtmospheres[i - 1]);
	for (int32 i = FMath::Max(0, N - 1); i < ExtraPlanetMeshes.Num(); ++i) { DrawPlanet(nullptr, ToSun, ExtraPlanetMeshes[i], ExtraAtmospheres[i]); }
}

void ASuiBattleView::DrawPlanet(const FCelestialBody* Body, const FLinearColor& ToSun, UStaticMeshComponent* Mesh, UStaticMeshComponent* Air)
{
	if (!Mesh || !Air) return;
	Mesh->SetVisibility(Body != nullptr);
	Air->SetVisibility(Body != nullptr);
	if (!Body) return;

	Mesh->SetStaticMesh(SmoothSphere());
	Mesh->SetWorldLocationAndRotation(SUI::ToWorld(Body->Position), Body->GetOrientation());
	Mesh->SetWorldScale3D(FVector(Body->Radius * 2.0)); // the unit sphere is 1 m across
	if (UMaterialInterface* PlanetMat = LoadObject<UMaterialInterface>(nullptr, PlanetMaterialPath))
	{
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(PlanetMat, this);
		Material->SetVectorParameterValue(TEXT("SurfaceA"), Body->SurfaceA());
		Material->SetVectorParameterValue(TEXT("SurfaceB"), Body->SurfaceB());
		Mesh->SetMaterial(0, Material);
	}

	const float ShellRadius = Body->Radius + FMath::Max(Body->AtmosphereHeight, Body->Radius * 0.04f);
	Air->SetStaticMesh(SmoothSphere());
	Air->SetWorldLocation(SUI::ToWorld(Body->Position));
	Air->SetWorldScale3D(FVector(ShellRadius * 2.0));
	if (UMaterialInterface* AirMat = LoadObject<UMaterialInterface>(nullptr, AtmosphereMaterialPath))
	{
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(AirMat, this);
		Material->SetVectorParameterValue(TEXT("Glow"), Body->AtmosphereGlow());
		Material->SetVectorParameterValue(TEXT("SunDir"), ToSun);
		Air->SetMaterial(0, Material);
	}
}

void ASuiBattleView::UpdatePlanetPositions()
{
	if (!SimSubsystem) return;
	const TArray<FCelestialBody>& Body = SimSubsystem->GetSim().SpaceFrame.GetBodies();
	if (Body.Num() > 0 && PlanetMesh && Atmosphere)
	{
		PlanetMesh->SetWorldLocation(SUI::ToWorld(Body[0].Position));
		Atmosphere->SetWorldLocation(SUI::ToWorld(Body[0].Position));
	}
	for (int32 i = 1; i < Body.Num() && (i - 1) < ExtraPlanetMeshes.Num(); ++i)
	{
		if (ExtraPlanetMeshes[i - 1]) ExtraPlanetMeshes[i - 1]->SetWorldLocation(SUI::ToWorld(Body[i].Position));
		if (ExtraAtmospheres[i - 1]) ExtraAtmospheres[i - 1]->SetWorldLocation(SUI::ToWorld(Body[i].Position));
	}
}

UMaterialInterface* ASuiBattleView::HullMaterialFor(FName FactionId)
{
	if (TObjectPtr<UMaterialInstanceDynamic>* Found = FactionMaterials.Find(FactionId)) return *Found;
	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(HullBaseMaterial, this);
	FLinearColor Color(0.6f, 0.6f, 0.6f);
	if (const FFactionDefinition* Faction = SimSubsystem->GetContent().Find<FFactionDefinition>(FactionId)) Color = Faction->PrimaryColor;
	Material->SetVectorParameterValue(TEXT("TeamColor"), Color);
	Material->SetVectorParameterValue(TEXT("Color"), Color); // the engine fallback material's parameter
	FactionMaterials.Add(FactionId, Material);
	return Material;
}

void ASuiBattleView::HandleSpawned(const FUnitSpawnedEvent& Event)
{
	SpawnUnitActor(Event.EntityId);
}

void ASuiBattleView::HandleDespawned(const FUnitDespawnedEvent& Event)
{
	TWeakObjectPtr<ASuiUnitActor> Actor;
	if (UnitActors.RemoveAndCopyValue(Event.EntityId, Actor) && Actor.IsValid()) Actor->Destroy();
}

void ASuiBattleView::HandleOwnershipChanged(const FOwnershipChangedEvent& Event)
{
	// A captured ship takes its new owner's colour, turrets included, BindVisual only rebuilds the hull. Craft in its
	// bay change side in the sim and re-tint through their own events.
	TWeakObjectPtr<ASuiUnitActor>* Actor = UnitActors.Find(Event.EntityId);
	if (Actor && Actor->IsValid())
	{
		BindUnit(**Actor);
		(*Actor)->RetintTurrets();
	}
}

void ASuiBattleView::SpawnUnitActor(FSimEntityId Id)
{
	const FSimUnit* Unit = SimSubsystem->GetSim().FindUnit(Id);
	if (!Unit || UnitActors.Contains(Id)) return;
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ASuiUnitActor* Actor = GetWorld()->SpawnActor<ASuiUnitActor>(ASuiUnitActor::StaticClass(), SUI::ToWorld(Unit->Position), Unit->Rotation.Rotator(), Params);
	if (!Actor) return;
	Actor->UnitId = Id;
	const FVisualEntry* Entry = BindUnit(*Actor);
	static const TArray<FVector> NoMounts;
	Actor->BuildTurrets(*Unit, TurretCatalog, Entry ? Entry->TurretMounts : NoMounts,
		Entry ? Entry->TurretMountNormals : NoMounts); // once on spawn
	UnitActors.Add(Id, Actor);
}

const FVisualEntry* ASuiBattleView::BindUnit(ASuiUnitActor& Actor)
{
	const FSimUnit* Unit = SimSubsystem->GetSim().FindUnit(Actor.UnitId);
	if (!Unit) return nullptr;
	const FVisualSetDefinition* Set = SimSubsystem->GetContent().Find<FVisualSetDefinition>(ActiveVisualSet);
	const FVisualEntry* Entry = Set ? Set->FindEntry(Unit->Definition->VisualKey) : nullptr;
	Actor.BindVisual(*Unit->Definition, Entry, HullMaterialFor(Unit->FactionId));
	return Entry;
}

void ASuiBattleView::SetVisualSet(FName VisualSetId)
{
	ActiveVisualSet = VisualSetId;
	for (const auto& Pair : UnitActors)
	{
		if (Pair.Value.IsValid()) BindUnit(*Pair.Value);
	}
}

void ASuiBattleView::ReloadTurretsFromDisk()
{
	if (!SimSubsystem) return;
	const FString Path = FPaths::ProjectContentDir() / TEXT("SUI/Data/visualsets") / (ActiveVisualSet.ToString() + TEXT(".json"));
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *Path))
	{
		UE_LOG(LogTemp, Warning, TEXT("sui.Turret.Reload: cannot read %s"), *Path);
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOG(LogTemp, Warning, TEXT("sui.Turret.Reload: %s is not valid JSON"), *Path);
		return;
	}

	auto ReadVecs = [](const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, TArray<FVector>& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (!Obj->TryGetArrayField(Field, Values)) return;
		for (const TSharedPtr<FJsonValue>& V : *Values)
		{
			const TSharedPtr<FJsonObject> O = V->AsObject();
			if (O.IsValid())
			{
				Out.Add(FVector(O->GetNumberField(TEXT("x")), O->GetNumberField(TEXT("y")), O->GetNumberField(TEXT("z"))));
			}
		}
	};

	TMap<FName, TPair<TArray<FVector>, TArray<FVector>>> ByKey;
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (Root->TryGetArrayField(TEXT("entries"), Entries))
	{
		for (const TSharedPtr<FJsonValue>& EV : *Entries)
		{
			const TSharedPtr<FJsonObject> E = EV->AsObject();
			FString Vk;
			if (!E.IsValid() || !E->TryGetStringField(TEXT("visualKey"), Vk)) continue;
			TArray<FVector> M, N;
			ReadVecs(E, TEXT("turretMounts"), M);
			ReadVecs(E, TEXT("turretMountNormals"), N);
			ByKey.Add(FName(*Vk), TPair<TArray<FVector>, TArray<FVector>>(MoveTemp(M), MoveTemp(N)));
		}
	}

	int32 Rebuilt = 0;
	for (const auto& Pair : UnitActors)
	{
		if (!Pair.Value.IsValid()) continue;
		const FSimUnit* Unit = SimSubsystem->GetSim().FindUnit(Pair.Value->UnitId);
		if (!Unit || !Unit->Definition) continue;
		if (const TPair<TArray<FVector>, TArray<FVector>>* MN = ByKey.Find(Unit->Definition->VisualKey))
		{
			Pair.Value->BuildTurrets(*Unit, TurretCatalog, MN->Key, MN->Value);
			++Rebuilt;
		}
	}
	UE_LOG(LogTemp, Display, TEXT("sui.Turret.Reload: rebuilt turrets on %d ships from %s"), Rebuilt, *Path);
}

void ASuiBattleView::SetOutlinesEnabled(bool bEnabled)
{
	bOutlinesEnabled = bEnabled;
	for (FWeightedBlendable& B : PostProcess->Settings.WeightedBlendables.Array)
	{
		if (B.Object == OutlineMaterial) B.Weight = bEnabled ? 1.f : 0.f;
	}
	// The stencils follow next frame in UpdateUnits.
}

void ASuiBattleView::SetHighlightedUnits(const TArray<FSimEntityId>& Ids)
{
	HighlightedUnits.Reset();
	HighlightedUnits.Append(Ids);
}

uint8 ASuiBattleView::OutlineStencilFor(const FSimUnit& Unit) const
{
	return SuiOutline::StencilFor(bOutlinesEnabled && OutlineMaterial != nullptr, Unit.IsAlive(), Unit.FactionId, LocalFaction, HighlightedUnits.Contains(Unit.Id));
}

ASuiUnitActor* ASuiBattleView::FindUnitActor(FSimEntityId Id) const
{
	const TWeakObjectPtr<ASuiUnitActor>* Found = UnitActors.Find(Id);
	return Found ? Found->Get() : nullptr;
}

void ASuiBattleView::UpdateFrame()
{
	const float Alpha = SimSubsystem->GetInterpolationAlpha();
	const double Now = GetWorld()->GetTimeSeconds();
	const float DeltaTime = LastFrameSeconds > 0.0 ? static_cast<float>(FMath::Clamp(Now - LastFrameSeconds, 0.0, 0.25)) : 0.f;
	LastFrameSeconds = Now;

	const double T0 = FPlatformTime::Seconds();
	UpdateUnits(Alpha);
	const double T1 = FPlatformTime::Seconds();
	UpdateInteriors(Alpha, DeltaTime);
	const double T2 = FPlatformTime::Seconds();
	UpdatePlanetPositions(); // orbiting bodies move every tick
	if (bCollisionOverlay) DrawCollisionOverlay(Alpha);

	if (Now < ShieldFlashUntil && Now >= NextShieldFlash)
	{
		Effects->DebugFlashShields();
		NextShieldFlash = Now + 0.4;
	}
	FVector CameraPosition, CameraUp;
	const double T3 = FPlatformTime::Seconds();
	if (GetViewPoint(CameraPosition, CameraUp)) Effects->Advance(DeltaTime, CameraPosition, CameraUp, Alpha);
	UpdateReinforcementOverlay();
	const double T4 = FPlatformTime::Seconds();
	PerfUnitsMilliseconds = static_cast<float>((T1 - T0) * 1000.0);
	PerfInteriorsMilliseconds = static_cast<float>((T2 - T1) * 1000.0);
	PerfEffectsMilliseconds = static_cast<float>((T4 - T3) * 1000.0);
	PerfViewMilliseconds = static_cast<float>((T4 - T0) * 1000.0);
}

void ASuiBattleView::DrawCollisionOverlay(float Alpha)
{
	// sui.Debug.Collision: draws the simulation's hull boxes in yellow where the physics has them this frame.
	const FSimWorld& Sim = SimSubsystem->GetSim();
	for (const FSimUnit* Unit : Sim.GetUnits())
	{
		if (!Unit || !Unit->IsAlive() || !Unit->Definition) continue;
		const FShipDefinition& Definition = *Unit->Definition;
		const FVector Position = FMath::Lerp(Unit->PreviousPosition, Unit->Position, static_cast<double>(Alpha));
		const FQuat Rotation = FQuat::Slerp(Unit->PreviousRotation, Unit->Rotation, Alpha);
		const int32 Count = FMath::Max(1, Definition.CollisionBoxes.Num());
		for (int32 i = 0; i < Count; ++i)
		{
			const FVector Center = Definition.CollisionBoxes.Num() ? FVector(Definition.CollisionBoxes[i].Center) : FVector::ZeroVector;
			const FVector Half = Definition.CollisionBoxes.Num() ? FVector(Definition.CollisionBoxes[i].HalfExtent) : Definition.HitVolumeSize() * 0.5;
			DrawDebugBox(GetWorld(), SUI::ToWorld(Position + Rotation.RotateVector(Center)), SUI::ToWorld(Half), Rotation, FColor::Yellow, false, -1.f, SDPG_Foreground, 0.f);
		}
	}
}

void ASuiBattleView::SetReinforcementOverlay(bool bInShowZones, bool bInHasMarker, const FVector& MarkerSimPoint, double MarkerRadiusMeters, bool bInMarkerOk)
{
	bShowZones = bInShowZones;
	bHasZoneMarker = bInHasMarker;
	ZoneMarkerPoint = MarkerSimPoint;
	ZoneMarkerRadius = MarkerRadiusMeters;
	bZoneMarkerOk = bInMarkerOk;
}

void ASuiBattleView::UpdateReinforcementOverlay()
{
	if (!Zones) return;
	// Colours kept near LDR so the additive rim doesn't bloom: the player's green, the enemy's red.
	const FLinearColor Friendly(0.25f, 0.9f, 0.4f);
	const FLinearColor Enemy(0.95f, 0.3f, 0.22f);

	TArray<FTransform> Transforms;
	TArray<float> Data; // 3 floats, RGB, per instance
	auto AddSphere = [&](const FVector& SimCenter, double RadiusMeters, const FLinearColor& Color)
	{
		// The sphere is 1 m across, so scale by the diameter in metres.
		Transforms.Add(FTransform(FQuat::Identity, SUI::ToWorld(SimCenter), FVector(2.0 * RadiusMeters)));
		Data.Append({ Color.R, Color.G, Color.B });
	};

	if (bShowZones && SimSubsystem)
	{
		const FSimWorld& Sim = SimSubsystem->GetSim();
		if (Sim.Reinforcements.IsConfigured())
		{
			for (const FName& Faction : Sim.Match.GetFactions())
			{
				const FBattleSide* Side = Sim.Reinforcements.GetSide(Faction);
				if (!Side) continue;
				const FLinearColor Color = Faction == LocalFaction ? Friendly : Enemy;
				for (const FDropZone& Zone : Side->DropZones) AddSphere(Zone.Center, Zone.Radius, Color);
			}
		}
	}
	if (bHasZoneMarker)
	{
		AddSphere(ZoneMarkerPoint, ZoneMarkerRadius, bZoneMarkerOk ? FLinearColor(0.35f, 1.f, 0.5f) : FLinearColor(1.f, 0.35f, 0.28f));
	}

	Zones->ClearInstances();
	if (Transforms.Num() > 0)
	{
		Zones->AddInstances(Transforms, false, true, false);
		for (int32 i = 0; i < Transforms.Num(); ++i)
		{
			Zones->SetCustomData(i, TArrayView<const float>(&Data[i * 3], 3), false);
		}
	}
	Zones->MarkRenderStateDirty();
}

bool ASuiBattleView::GetViewPoint(FVector& OutLocation, FVector& OutUp) const
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC || !PC->PlayerCameraManager) return false;
	OutLocation = PC->PlayerCameraManager->GetCameraLocation();
	OutUp = PC->PlayerCameraManager->GetCameraRotation().Quaternion().GetUpVector();
	return true;
}

void ASuiBattleView::UpdateUnits(float Alpha)
{
	const FSimWorld& Sim = SimSubsystem->GetSim();
	for (const auto& Pair : UnitActors)
	{
		const FSimUnit* Unit = Sim.FindUnit(Pair.Key);
		if (!Unit || !Pair.Value.IsValid()) continue;
		const FVector Position = FMath::Lerp(Unit->PreviousPosition, Unit->Position, static_cast<double>(Alpha));
		const FQuat Rotation = FQuat::Slerp(Unit->PreviousRotation, Unit->Rotation, Alpha);
		Pair.Value->SetActorLocationAndRotation(SUI::ToWorld(Position), Rotation, false, nullptr, ETeleportType::TeleportPhysics);
		Pair.Value->SetOutlineStencil(OutlineStencilFor(*Unit));
		Pair.Value->UpdateTurrets(*Unit); // aim turrets after the hull has moved
	}
}

// --- Interiors ---

void ASuiBattleView::DestroyFigures(TArray<FSuiCrewFigure>& Figures)
{
	for (FSuiCrewFigure& F : Figures)
	{
		if (F.Weapon) F.Weapon->DestroyComponent();
		if (F.Cyl) F.Cyl->DestroyComponent();
		if (F.Skel) F.Skel->DestroyComponent();
	}
	Figures.Reset();
}

void ASuiBattleView::UpdateGroundSites(float Alpha, float DeltaTime, FSimEntityId OccupiedId)
{
	if (!SimSubsystem) return;
	const FSimWorld& Sim = SimSubsystem->GetSim();
	TSet<uint32> Live;
	const bool bWasHidden = bHideInteriorAvatar;
	const double WasRadius = CrewGroundRadius;
	bHideInteriorAvatar = false; // nobody is in first person at these sites
	for (const auto& Pair : Sim.GetInteriors())
	{
		const FInteriorWorld& Site = *Pair.Value;
		if (!Site.IsGround() || Pair.Key == OccupiedId) continue; // the site the player stands in is drawn by UpdateInteriors
		ASuiUnitActor* Anchor = FindUnitActor(Pair.Key);
		if (Anchor == nullptr) continue;
		Live.Add(Pair.Key.Value);
		TArray<FSuiCrewFigure>& Figures = GroundFigures.FindOrAdd(Pair.Key.Value);
		const TArray<TUniquePtr<FInteriorUnit>>& Units = Site.GetUnits();
		while (Figures.Num() < Units.Num()) Figures.AddDefaulted();
		CrewGroundRadius = Site.GetGroundRadius();
		for (int32 i = 0; i < Figures.Num(); ++i)
		{
			FSuiCrewFigure& Fig = Figures[i];
			if (i >= Units.Num())
			{
				if (Fig.Cyl) Fig.Cyl->SetVisibility(false);
				if (Fig.Skel) Fig.Skel->SetVisibility(false);
				if (Fig.Weapon) Fig.Weapon->SetVisibility(false); // otherwise a fallen trooper's gun floats where it stood
				continue;
			}
			UpdateCrewFigure(Fig, *Units[i], Alpha, DeltaTime, Anchor->GetRootComponent());
		}
	}
	bHideInteriorAvatar = bWasHidden;
	CrewGroundRadius = WasRadius;
	for (auto It = GroundFigures.CreateIterator(); It; ++It)
	{
		if (!Live.Contains(It->Key)) { DestroyFigures(It->Value); It.RemoveCurrent(); } // the site is gone, or the player is in it now
	}
}

void ASuiBattleView::TearDownInterior()
{
	for (UStaticMeshComponent* Part : InteriorParts) { if (Part) Part->DestroyComponent(); }
	InteriorParts.Reset();
	DestroyFigures(CrewFigures); // guns too, or they'd hang where each trooper stood
	InteriorBolts.Reset();
	LastInteriorShotTick = MAX_uint32;
	if (ASuiUnitActor* Actor = FindUnitActor(InteriorShipId)) // show the ship's hull again
	{
		for (const TObjectPtr<UPrimitiveComponent>& Prim : Actor->GetModelPrimitives()) { if (Prim) Prim->SetVisibility(true); }
		for (const TObjectPtr<UPrimitiveComponent>& Panel : Actor->GetHangarPanels()) { if (Panel) Panel->SetVisibility(true); }
	}
	InteriorShipId = FSimEntityId::Invalid();
}

void ASuiBattleView::BuildInterior(ASuiUnitActor& Actor, const FInteriorLayoutDefinition& Layout)
{
	UStaticMesh* Cube = Shape(TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* FlatMat = LoadObject<UMaterialInterface>(nullptr, FallbackMaterialPath);
	// Spaceship Kit materials and props dress the greybox rooms. Each one is optional, so the interior always builds.
	UMaterialInterface* WallMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Spaceship_Kit/Materials/MI_cargo_Bay.MI_cargo_Bay"));
	UMaterialInterface* FloorMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Spaceship_Kit/Materials/MI_floor_.MI_floor_"));
	if (!WallMat) WallMat = FlatMat;
	if (!FloorMat) FloorMat = WallMat;
	USceneComponent* Root = Actor.GetRootComponent();
	constexpr double WallT = 0.2; // wall and floor thickness, metres

	auto AddBox = [&](const FVector& CenterM, const FVector& SizeM, UMaterialInterface* BoxMat)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
		Mesh->SetStaticMesh(Cube);
		if (BoxMat) Mesh->SetMaterial(0, BoxMat);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
		Mesh->SetRelativeLocation(CenterM * 100.0); // ship-local metres to cm
		Mesh->SetRelativeScale3D(SizeM); // the 1 m cube scales straight to metres
		Mesh->RegisterComponent();
		InteriorParts.Add(Mesh);
	};

	// A kit prop standing on the deck at a ship-local point, facing YawDegrees.
	auto AddProp = [&](const TCHAR* Path, const FVector& LocationMeters, float YawDegrees)
	{
		UStaticMesh* M = LoadObject<UStaticMesh>(nullptr, Path);
		if (!M) return;
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
		Mesh->SetStaticMesh(M);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
		Mesh->SetRelativeLocationAndRotation(LocationMeters * 100.0, FRotator(0.f, YawDegrees, 0.f).Quaternion());
		Mesh->RegisterComponent();
		InteriorParts.Add(Mesh);
	};

	// A wall on axis A - 0: a Y-Z wall at X = P, 1: an X-Z wall at Y = P - spanning [Bl, Bh] and [Zl, Zh]. Tiny slivers
	// are skipped.
	constexpr double MinSeg = 0.1;
	auto AddWall = [&](int32 A, double P, double Bl, double Bh, double Zl, double Zh)
	{
		if (Bh - Bl < MinSeg || Zh - Zl < MinSeg) return;
		const double Bc = 0.5 * (Bl + Bh), Zc = 0.5 * (Zl + Zh), Bs = Bh - Bl, Zs = Zh - Zl;
		if (A == 0) AddBox(FVector(P, Bc, Zc), FVector(WallT, Bs, Zs), WallMat);
		else        AddBox(FVector(Bc, P, Zc), FVector(Bs, WallT, Zs), WallMat);
	};
	// [Lo, Hi] minus the gaps, as the solid intervals left.
	auto SolidIntervals = [&](double Lo, double Hi, TArray<FVector2D> Gaps)
	{
		TArray<FVector2D> Out;
		Gaps.Sort([](const FVector2D& X, const FVector2D& Y) { return X.X < Y.X; });
		double Cursor = Lo;
		for (const FVector2D& G : Gaps)
		{
			const double g0 = FMath::Max(Lo, G.X), g1 = FMath::Min(Hi, G.Y);
			if (g1 <= g0) continue;
			if (g0 > Cursor + MinSeg) Out.Add(FVector2D(Cursor, g0));
			Cursor = FMath::Max(Cursor, g1);
		}
		if (Hi > Cursor + MinSeg) Out.Add(FVector2D(Cursor, Hi));
		return Out;
	};

	constexpr double DoorEps = 0.05; // a neighbouring room must cross the wall by this much
	constexpr double WinTol = 2.0; // how close a window must be to the wall to belong to it
	const int32 WallAxis[4] = { 0, 0, 1, 1 };
	const double WallSign[4] = { +1.0, -1.0, +1.0, -1.0 };
	struct FWinRect { double B0, B1, Z0, Z1; };

	for (int32 i = 0; i < Layout.Rooms.Num(); ++i)
	{
		const FInteriorRoom& Room = Layout.Rooms[i];
		const FVector Mesh = Room.Center, E = Room.Extent;
		const double Zl = Mesh.Z - E.Z, Zh = Mesh.Z + E.Z;
		// The floor, drawn round any hole in it, a hangar door in the deck.
		TArray<FBox2D> FloorPieces = { FBox2D(FVector2D(Mesh.X - E.X, Mesh.Y - E.Y), FVector2D(Mesh.X + E.X, Mesh.Y + E.Y)) };
		for (const FBox2D& Hole : Layout.FloorHoles)
		{
			TArray<FBox2D> Left;
			for (const FBox2D& Piece : FloorPieces)
			{
				const FVector2D CutMin = Piece.Min.ComponentMax(Hole.Min), CutMax = Piece.Max.ComponentMin(Hole.Max);
				if (CutMin.X >= CutMax.X || CutMin.Y >= CutMax.Y) { Left.Add(Piece); continue; }
				if (CutMin.X > Piece.Min.X) Left.Add(FBox2D(Piece.Min, FVector2D(CutMin.X, Piece.Max.Y)));
				if (CutMax.X < Piece.Max.X) Left.Add(FBox2D(FVector2D(CutMax.X, Piece.Min.Y), Piece.Max));
				if (CutMin.Y > Piece.Min.Y) Left.Add(FBox2D(FVector2D(CutMin.X, Piece.Min.Y), FVector2D(CutMax.X, CutMin.Y)));
				if (CutMax.Y < Piece.Max.Y) Left.Add(FBox2D(FVector2D(CutMin.X, CutMax.Y), FVector2D(CutMax.X, Piece.Max.Y)));
			}
			FloorPieces = MoveTemp(Left);
		}
		for (const FBox2D& Piece : FloorPieces)
		{
			const FVector2D Size = Piece.GetSize();
			if (Size.X > MinSeg && Size.Y > MinSeg) AddBox(FVector(Piece.GetCenter().X, Piece.GetCenter().Y, Zl + WallT * 0.5), FVector(Size.X, Size.Y, WallT), FloorMat);
		}
		AddBox(FVector(Mesh.X, Mesh.Y, Zh - WallT * 0.5), FVector(2 * E.X, 2 * E.Y, WallT), WallMat); // ceiling

		// Put a few props along the walls of the bigger rooms.
		if (E.X > 4.0 && E.Y > 4.0)
		{
			const double Fz = Zl + WallT;
			AddProp(TEXT("/Game/Spaceship_Kit/Meshes/Ship_computer/SM_computer_01.SM_computer_01"), FVector(Mesh.X, Mesh.Y + E.Y - 0.7, Fz), 180.f);
			AddProp(TEXT("/Game/Spaceship_Kit/Meshes/Ship_computer/SM_computer_02.SM_computer_02"), FVector(Mesh.X, Mesh.Y - E.Y + 0.7, Fz), 0.f);
			AddProp(TEXT("/Game/Spaceship_Kit/Meshes/Crate/SM_crate_01.SM_crate_01"), FVector(Mesh.X - E.X + 0.9, Mesh.Y - E.Y + 0.9, Fz), 0.f);
			AddProp(TEXT("/Game/Spaceship_Kit/Meshes/Crate/SM_crate_02.SM_crate_02"), FVector(Mesh.X + E.X - 0.9, Mesh.Y + E.Y - 0.9, Fz), 0.f);
		}

		for (int32 k = 0; k < 4; ++k)
		{
			const int32 A = WallAxis[k], Bax = 1 - A;
			const double s = WallSign[k];
			const double P = (A == 0 ? Mesh.X : Mesh.Y) + s * (A == 0 ? E.X : E.Y);
			const double Bl = (Bax == 0 ? Mesh.X - E.X : Mesh.Y - E.Y);
			const double Bh = (Bax == 0 ? Mesh.X + E.X : Mesh.Y + E.Y);

			// Doorways: each room crossing this wall opens a gap, but only over the height both rooms share, so a tall hangar
			// next to a corridor keeps solid wall above the door.
			struct FDoorRect { double B0, B1, ZBot, ZTop; };
			TArray<FVector2D> DoorBs;
			TArray<FDoorRect> DoorRects;
			for (int32 j = 0; j < Layout.Rooms.Num(); ++j)
			{
				if (j == i) continue;
				const FInteriorRoom& OtherRoom = Layout.Rooms[j];
				const double Alo = (A == 0 ? OtherRoom.Center.X - OtherRoom.Extent.X : OtherRoom.Center.Y - OtherRoom.Extent.Y);
				const double Ahi = (A == 0 ? OtherRoom.Center.X + OtherRoom.Extent.X : OtherRoom.Center.Y + OtherRoom.Extent.Y);
				if (!(Alo < P - DoorEps && Ahi > P + DoorEps)) continue; // must cross the wall, not just touch it
				const double Bjl = (Bax == 0 ? OtherRoom.Center.X - OtherRoom.Extent.X : OtherRoom.Center.Y - OtherRoom.Extent.Y);
				const double Bjh = (Bax == 0 ? OtherRoom.Center.X + OtherRoom.Extent.X : OtherRoom.Center.Y + OtherRoom.Extent.Y);
				const double g0 = FMath::Max(Bl, Bjl), g1 = FMath::Min(Bh, Bjh);
				const double zBot = FMath::Max(Zl, OtherRoom.Center.Z - OtherRoom.Extent.Z), zTop = FMath::Min(Zh, OtherRoom.Center.Z + OtherRoom.Extent.Z);
				if (g1 - g0 > MinSeg && zTop - zBot > MinSeg) { DoorBs.Add(FVector2D(g0, g1)); DoorRects.Add({ g0, g1, zBot, zTop }); }
			}

			// Windows here become openings with a sill below and a header above.
			TArray<FWinRect> Wins;
			for (const FInteriorWindow& Window : Layout.Windows)
			{
				const FVector F = Window.Forward.GetSafeNormal();
				const double Comp = (A == 0 ? F.X : F.Y);
				if (Comp * s < 0.8) continue;
				const double Wp = (A == 0 ? Window.Position.X : Window.Position.Y);
				if (FMath::Abs(Wp - P) > WinTol) continue;
				const double Wb = (Bax == 0 ? Window.Position.X : Window.Position.Y);
				if (Wb < Bl - 0.1 || Wb > Bh + 0.1) continue;
				Wins.Add({ Wb - Window.Size.X * 0.5, Wb + Window.Size.X * 0.5, Window.Position.Z - Window.Size.Y * 0.5, Window.Position.Z + Window.Size.Y * 0.5 });
			}

			for (const FVector2D& Seg : SolidIntervals(Bl, Bh, DoorBs))
			{
				TArray<FWinRect> SegWins;
				for (const FWinRect& Wn : Wins) { if (Wn.B1 > Seg.X + MinSeg && Wn.B0 < Seg.Y - MinSeg) SegWins.Add(Wn); }
				SegWins.Sort([](const FWinRect& X, const FWinRect& Y) { return X.B0 < Y.B0; });
				if (SegWins.Num() == 0) { AddWall(A, P, Seg.X, Seg.Y, Zl, Zh); continue; }
				double Cursor = Seg.X;
				for (const FWinRect& Wn : SegWins)
				{
					const double wb0 = FMath::Clamp(Wn.B0, Seg.X, Seg.Y), wb1 = FMath::Clamp(Wn.B1, Seg.X, Seg.Y);
					if (wb0 > Cursor + MinSeg) AddWall(A, P, Cursor, wb0, Zl, Zh); // pillar before the window
					const double wz0 = FMath::Clamp(Wn.Z0, Zl, Zh), wz1 = FMath::Clamp(Wn.Z1, Zl, Zh);
					AddWall(A, P, wb0, wb1, Zl, wz0); // sill below
					AddWall(A, P, wb0, wb1, wz1, Zh); // header above
					Cursor = FMath::Max(Cursor, wb1);
				}
				if (Seg.Y > Cursor + MinSeg) AddWall(A, P, Cursor, Seg.Y, Zl, Zh); // pillar after the last window
			}

			// Fill in the wall above and below each doorway where the other room doesn't reach.
			for (const FDoorRect& D : DoorRects)
			{
				AddWall(A, P, D.B0, D.B1, Zl, D.ZBot); // below the opening
				AddWall(A, P, D.B0, D.B1, D.ZTop, Zh);  // above the opening
			}
		}
	}
	// The walls of the door's shaft, from the hangar out through the hull.
	if (Actor.Definition != nullptr && Actor.Definition->HangarBay.HasMouth())
	{
		TArray<FSuiHangarPanel> Shaft;
		SuiHangarShell::Build(Actor.Definition->HangarBay, /*bRoom*/ false, /*bShaft*/ true, Shaft);
		for (const FSuiHangarPanel& Panel : Shaft) AddBox(Panel.Center, Panel.Size, WallMat);
	}
	// Crew figures are pooled in UpdateInteriors.
}

UMaterialInstanceDynamic* ASuiBattleView::CrewMaterial(bool bFriendly)
{
	TObjectPtr<UMaterialInstanceDynamic>& Slot = bFriendly ? CrewFriendlyMat : CrewEnemyMat;
	if (!Slot && HullBaseMaterial)
	{
		Slot = UMaterialInstanceDynamic::Create(HullBaseMaterial, this);
		const FLinearColor Color = bFriendly ? FLinearColor(0.3f, 0.95f, 0.45f) : FLinearColor(0.95f, 0.35f, 0.3f);
		Slot->SetVectorParameterValue(TEXT("Color"), Color);      // the engine fallback material's parameter
		Slot->SetVectorParameterValue(TEXT("TeamColor"), Color);
	}
	return Slot;
}

UMaterialInstanceDynamic* ASuiBattleView::WeaponMaterial()
{
	if (!WeaponMat && HullBaseMaterial)
	{
		WeaponMat = UMaterialInstanceDynamic::Create(HullBaseMaterial, this);
		// Gunmetal light enough to read in the dim interior.
		const FLinearColor Gunmetal(0.28f, 0.29f, 0.33f);
		WeaponMat->SetVectorParameterValue(TEXT("Color"), Gunmetal);
		WeaponMat->SetVectorParameterValue(TEXT("TeamColor"), Gunmetal);
	}
	return WeaponMat;
}

void ASuiBattleView::UpdateInteriors(float Alpha, float DeltaTime)
{
	if (!SimSubsystem) return;
	const FSimWorld& Sim = SimSubsystem->GetSim();

	// The interior the local player is in.
	const FInteriorWorld* Occupied = nullptr;
	for (const auto& Pair : Sim.GetInteriors())
	{
		if (Pair.Value->GetPlayerAvatar()) { Occupied = Pair.Value.Get(); break; }
	}
	// Troops at every other ground site are drawn too. They're out in the battle.
	UpdateGroundSites(Alpha, DeltaTime, Occupied ? Occupied->GetShipId() : FSimEntityId::Invalid());
	if (!Occupied) { if (InteriorShipId.IsValid()) TearDownInterior(); return; }

	const FSimEntityId ShipId = Occupied->GetShipId();
	ASuiUnitActor* Actor = FindUnitActor(ShipId);
	if (!Actor) { if (InteriorShipId.IsValid()) TearDownInterior(); return; }

	CrewGroundRadius = Occupied->GetGroundRadius();
	if (InteriorShipId != ShipId)
	{
		TearDownInterior();
		if (!Occupied->GetLayout().bOpenGround) BuildInterior(*Actor, Occupied->GetLayout()); // open ground: the planet is the floor
		InteriorShipId = ShipId;
		for (const TObjectPtr<UPrimitiveComponent>& Prim : Actor->GetModelPrimitives()) { if (Prim) Prim->SetVisibility(false); } // hide the hull from inside
		for (const TObjectPtr<UPrimitiveComponent>& Panel : Actor->GetHangarPanels()) { if (Panel) Panel->SetVisibility(false); } // the deck draws its own hangar
	}

	// One figure per person, friend/foe tinted. The player's own is hidden in first person. Skeletal when the troop visual has
	// a mesh, otherwise the greybox cylinder animated in code.
	const TArray<TUniquePtr<FInteriorUnit>>& Units = Occupied->GetUnits();
	USceneComponent* Root = Actor->GetRootComponent();
	while (CrewFigures.Num() < Units.Num()) CrewFigures.AddDefaulted();
	for (int32 i = 0; i < CrewFigures.Num(); ++i)
	{
		FSuiCrewFigure& Fig = CrewFigures[i];
		if (i >= Units.Num())
		{
			if (Fig.Cyl) Fig.Cyl->SetVisibility(false);
			if (Fig.Skel) Fig.Skel->SetVisibility(false);
			if (Fig.Weapon) Fig.Weapon->SetVisibility(false); // otherwise a fallen trooper's gun floats where it stood
			continue;
		}
		UpdateCrewFigure(Fig, *Units[i], Alpha, DeltaTime, Root);
	}

	UpdateInteriorBolts(*Occupied, Root, DeltaTime);
}

void ASuiBattleView::UpdateInteriorBolts(const FInteriorWorld& Interior, USceneComponent* Root, float DeltaTime)
{
	// Blaster bolts. The sim resolves a shot at once. Here each shot becomes a glowing streak that flies from the muzzle
	// at a speed the eye can follow, with a muzzle flash and a spark where it lands.
	constexpr double BoltSpeed = 55.0; // metres per second, slow enough to watch cross a room
	constexpr double MinFlightSeconds = 0.14; // a point-blank shot still shows for this long
	constexpr double BoltLength = 1.3;      // metres
	constexpr double BoltWidth = 0.30; // metres. The bright core is about a third of this
	constexpr double FlashSeconds = 0.09;   // how long the muzzle glow lasts
	constexpr double MuzzleForward = 0.6; // metres ahead of the chest, about the end of the weapon
	if (!Effects || !Root || !SimSubsystem) return;
	const FTransform ShipToWorld = Root->GetComponentTransform();
	auto ToWorldPoint = [&ShipToWorld](const FVector& ShipLocalMetres) { return ShipToWorld.TransformPosition(SUI::ToWorld(ShipLocalMetres)); };

	// New shots, once per sim tick.
	const uint32 Tick = SimSubsystem->GetSim().Clock.CurrentTick;
	if (Tick != LastInteriorShotTick)
	{
		LastInteriorShotTick = Tick;
		for (const FInteriorWorld::FInteriorShot& Shot : Interior.GetShotsThisTick())
		{
			const FVector Direction = Shot.To - Shot.From;
			const double Length = Direction.Size();
			if (Length < 0.5 || InteriorBolts.Num() >= 96) continue;
			const FVector UnitDirection = Direction / Length;
			// The bolt leaves the blaster's muzzle, not the chest point the sim fires from: forward along the aim, out to the
			// right hand and down to weapon height.
			const FVector FlatDirection = FVector(UnitDirection.X, UnitDirection.Y, 0.0).GetSafeNormal();
			const FVector RightHand = FVector::CrossProduct(FVector::UpVector, FlatDirection);
			FInteriorBolt Bolt;
			Bolt.From = Shot.From + FlatDirection * MuzzleForward + RightHand * 0.20 - FVector(0.0, 0.0, 0.14);
			Bolt.To = Shot.To;
			Bolt.bHit = Shot.bHit;
			// Rebel red, Imperial green, Republic and Separatist in the data.
			Bolt.Color = Shot.FactionId == FName(TEXT("faction.separatist")) ? FLinearColor(0.35f, 3.2f, 0.5f) : FLinearColor(3.4f, 0.45f, 0.25f);
			InteriorBolts.Add(Bolt);
			Effects->SpawnSmallArmsFlash(Root, SUI::ToWorld(Bolt.From), UnitDirection); // ship-local, so the flash rides the ship
		}
	}

	// Fly and draw them.
	for (int32 i = InteriorBolts.Num() - 1; i >= 0; --i)
	{
		FInteriorBolt& Bolt = InteriorBolts[i];
		const FVector Direction = Bolt.To - Bolt.From;
		const double Length = Direction.Size();
		const FVector UnitDirection = Direction / FMath::Max(Length, 1e-3);
		const FVector WorldDirection = ShipToWorld.TransformVectorNoScale(UnitDirection);
		if (Bolt.Age < FlashSeconds)
		{
			const float Fade = static_cast<float>(1.0 - Bolt.Age / FlashSeconds);
			Effects->QueueFlash(ToWorldPoint(Bolt.From), SUI::ToWorld(0.55), Bolt.Color * (2.0f * Fade));
		}
		const double Speed = FMath::Min(BoltSpeed, Length / MinFlightSeconds);
		const double Nose = Bolt.Age * Speed;
		if (Nose >= Length)
		{
			// Arrived: a spark where it landed, then it's gone.
			Effects->SpawnSmallArmsImpact(Root, SUI::ToWorld(Bolt.To), -UnitDirection); // ship-local, so the spark rides the ship
			Effects->QueueFlash(ToWorldPoint(Bolt.To), SUI::ToWorld(Bolt.bHit ? 0.6 : 0.4), Bolt.Color * 1.2f);
			InteriorBolts.RemoveAtSwap(i);
			continue;
		}
		const double Tail = FMath::Max(0.0, Nose - FMath::Min(BoltLength, Length * 0.6));
		const FVector Centre = Bolt.From + UnitDirection * ((Nose + Tail) * 0.5);
		Effects->QueueStreak(ToWorldPoint(Centre), WorldDirection, SUI::ToWorld(FMath::Max(0.4, Nose - Tail)), SUI::ToWorld(BoltWidth), Bolt.Color * 1.6f);
		Bolt.Age += DeltaTime;
	}
}

const FTroopVisualEntry* ASuiBattleView::TroopVisualFor(const FInteriorUnit& Unit) const
{
	if (!TroopCatalog) return nullptr;
	// Prefer the faction's character model so each side looks different, else the troop's own visual key.
	const FTroopVisualEntry& ByFaction = TroopCatalog->Find(Unit.FactionId);
	if (!ByFaction.SkeletalMesh.IsNull())
		return &ByFaction;
	return &TroopCatalog->Find(Unit.Definition ? Unit.Definition->VisualKey : NAME_None);
}

bool ASuiBattleView::FindSharedGrip(FName& OutBone, FTransform& OutTransform)
{
	if (!bSharedGripSearched && TroopCatalog)
	{
		bSharedGripSearched = true;
		for (const FTroopVisualEntry& Entry : TroopCatalog->Entries)
		{
			const USkeletalMesh* Mesh = Entry.SkeletalMesh.IsNull() ? nullptr : Cast<USkeletalMesh>(Entry.SkeletalMesh.TryLoad());
			const USkeletalMeshSocket* Socket = Mesh ? Mesh->FindSocket(TEXT("WeaponGrip")) : nullptr;
			if (Socket == nullptr) continue;
			SharedGripBone = Socket->BoneName;
			SharedGripTransform = FTransform(Socket->RelativeRotation, Socket->RelativeLocation, Socket->RelativeScale);
			bHasSharedGrip = true;
			break;
		}
	}
	OutBone = SharedGripBone;
	OutTransform = SharedGripTransform;
	return bHasSharedGrip;
}

namespace
{
	const TCHAR* BlasterMeshPath = TEXT("/Game/ThirdParty/SW/Weapons/SM_Blaster.SM_Blaster");
	// SM_Blaster: the muzzle is at -Y and the top is +Z. This point, cm, the top of the handle, goes in the middle of the palm.
	const FVector BlasterHandle(-0.8, 6.0, -0.5);
	constexpr double BlasterScale = 1.4;

	TAutoConsoleVariable<int32> CVarWeaponUseSocket(TEXT("sui.Weapon.UseSocket"), 0,
		TEXT("1: hold the gun at the WeaponGrip socket placed in the skeleton editor. 0: the grip worked out from the hand."));
	// Nudges for the worked-out grip, in the gun's own frame: forward along the barrel, right, up, cm, and turns, degrees.
	TAutoConsoleVariable<float> CVarWeaponForward(TEXT("sui.Weapon.Forward"), 0.f, TEXT("Moves the held gun along its barrel (cm)."));
	TAutoConsoleVariable<float> CVarWeaponRight(TEXT("sui.Weapon.Right"), 0.f, TEXT("Moves the held gun to its right (cm)."));
	TAutoConsoleVariable<float> CVarWeaponUp(TEXT("sui.Weapon.Up"), 0.f, TEXT("Moves the held gun up (cm)."));
	TAutoConsoleVariable<float> CVarWeaponPitch(TEXT("sui.Weapon.Pitch"), 0.f, TEXT("Tips the held gun's barrel up or down (degrees)."));
	TAutoConsoleVariable<float> CVarWeaponYaw(TEXT("sui.Weapon.Yaw"), 0.f, TEXT("Turns the held gun's barrel left or right (degrees)."));
	TAutoConsoleVariable<float> CVarWeaponRoll(TEXT("sui.Weapon.Roll"), 0.f, TEXT("Rolls the held gun about its barrel (degrees)."));
	TAutoConsoleVariable<float> CVarWeaponScale(TEXT("sui.Weapon.Scale"), 0.f, TEXT("Size of the held gun (0 = the usual)."));
}

bool ASuiBattleView::HandGrip(const USkeletalMesh& Mesh, FName HandBone, FTransform& OutGrip) const
{
	// From the reference skeleton: the finger roots are the hand bone's children. The barrel points from the wrist to the
	// knuckles, the gun's top towards the index finger, so the handle runs down through the palm to the little finger,
	// and the handle sits half way along the palm.
	const FReferenceSkeleton& Skeleton = Mesh.GetRefSkeleton();
	const int32 Hand = Skeleton.FindBoneIndex(HandBone);
	if (Hand == INDEX_NONE) return false;
	FVector Knuckles = FVector::ZeroVector, Index = FVector::ZeroVector, Little = FVector::ZeroVector;
	int32 Fingers = 0;
	bool bIndex = false, bLittle = false;
	for (int32 Bone = 0; Bone < Skeleton.GetNum(); ++Bone)
	{
		if (Skeleton.GetParentIndex(Bone) != Hand) continue;
		const FString Name = Skeleton.GetBoneName(Bone).ToString();
		if (Name.Contains(TEXT("Thumb"))) continue;
		const FVector Root = Skeleton.GetRefBonePose()[Bone].GetTranslation();
		Knuckles += Root;
		++Fingers;
		if (Name.Contains(TEXT("Index"))) { Index = Root; bIndex = true; }
		if (Name.Contains(TEXT("Pinky"))) { Little = Root; bLittle = true; }
	}
	if (Fingers == 0) return false;
	Knuckles /= Fingers;
	const FVector Along = Knuckles.GetSafeNormal();
	FVector Top = bIndex && bLittle ? Index - Little : FVector::UpVector;
	Top = (Top - Along * FVector::DotProduct(Top, Along)).GetSafeNormal();
	if (Along.IsNearlyZero() || Top.IsNearlyZero()) return false;

	const FQuat Nudge = FRotator(CVarWeaponPitch.GetValueOnGameThread(), CVarWeaponYaw.GetValueOnGameThread(), CVarWeaponRoll.GetValueOnGameThread()).Quaternion();
	const FQuat Rotation = FRotationMatrix::MakeFromYZ(-Along, Top).ToQuat() * Nudge; // muzzle -Y along the hand
	const float ScaleSetting = CVarWeaponScale.GetValueOnGameThread();
	const double Scale = ScaleSetting > 0.f ? ScaleSetting : BlasterScale;
	// Gun frame: forward is -Y, right +X, top +Z.
	const FVector Shift(CVarWeaponRight.GetValueOnGameThread(), -CVarWeaponForward.GetValueOnGameThread(), CVarWeaponUp.GetValueOnGameThread());
	const FVector Palm = Knuckles * 0.5;
	OutGrip = FTransform(Rotation, Palm - Rotation.RotateVector((BlasterHandle - Shift) * Scale), FVector(Scale));
	return true;
}

FQuat ASuiBattleView::GroundTiltAt(const FVector& Local) const
{
	if (CrewGroundRadius <= 0.0) return FQuat::Identity;
	// The body's centre is one radius straight below the site's centre. Up is away from it.
	const FVector LocalUp = (Local - FVector(0.0, 0.0, -CrewGroundRadius)).GetSafeNormal();
	return FQuat::FindBetweenNormals(FVector::ZAxisVector, LocalUp);
}

void ASuiBattleView::UpdateCrewFigure(FSuiCrewFigure& Fig, const FInteriorUnit& Person, float Alpha, float DeltaTime, USceneComponent* Root)
{
	const FVector Local = Person.InterpolatedPosition(Alpha);
	const double Yaw = Person.InterpolatedYawDegrees(Alpha);
	const bool bFriendly = Person.FactionId == LocalFaction;
	const bool bHide = Person.bAlive && Person.bPlayerControlled && bHideInteriorAvatar; // it would block the first-person camera

	// Animation parameters from the sim step, previous to current is one tick at any frame rate.
	const bool bFiring = Person.bPlayerControlled ? Person.bPlayerFire : (Person.FireCooldown > 0.f && Person.TargetId.IsValid());
	const FSuiTroopAnimParams P = SuiTroopAnim::Compute(Person.PreviousPosition, Person.Position, Person.PreviousFacingYawDegrees, Person.FacingYawDegrees,
		Fig.LastHealth, Person.Health, bFiring, Person.TargetId.IsValid(), Person.bAlive, FSimClock::DeltaTime);
	const ESuiTroopAnimState DesiredState = SuiTroopAnim::SelectState(P, Person.WalkSpeed, Person.RunSpeed);
	if (P.bJustHit) Fig.Flinch = 0.18f;
	Fig.Flinch = FMath::Max(0.f, Fig.Flinch - DeltaTime);
	Fig.LastHealth = Person.Health;

	const FTroopVisualEntry* Visual = TroopVisualFor(Person);
	USkeletalMesh* SkelMesh = (Visual && !Visual->SkeletalMesh.IsNull()) ? Cast<USkeletalMesh>(Visual->SkeletalMesh.TryLoad()) : nullptr;

	if (SkelMesh)
	{
		// Skeletal character: plays its own clip per state.
		if (!Fig.Skel)
		{
			USkeletalMeshComponent* S = NewObject<USkeletalMeshComponent>(this);
			S->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			S->SetCastShadow(false);
			S->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
			S->SetSkeletalMesh(SkelMesh);
			S->SetAnimationMode(EAnimationMode::AnimationSingleNode);
			// Keep animating even when the engine thinks it's off screen, so the clips never freeze.
			S->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
			S->RegisterComponent();
			Fig.Skel = S;
			Fig.State = 0xFF;
		}
		else if (Fig.Skel->GetSkeletalMeshAsset() != SkelMesh)
		{
			// Figures are pooled: one that was someone else, another side's pilot, takes this person's body and gun.
			Fig.Skel->SetSkeletalMesh(SkelMesh);
			Fig.State = 0xFF;
			Fig.WeaponKind = 0;
		}
		if (Fig.Cyl) Fig.Cyl->SetVisibility(false);

		// Height-fit the mesh and stand it on the deck, faced to its yaw plus the mesh's forward correction.
		const FBoxSphereBounds MeshBounds = SkelMesh->GetBounds();
		const float MeshHeightM = FMath::Max(0.1f, static_cast<float>(MeshBounds.BoxExtent.Z * 2.0 / SUI::WorldUnitsPerMeter));
		const float Fit = (Visual->HeightMeters > 0.01f ? Visual->HeightMeters / MeshHeightM : 1.f) * FMath::Max(0.01f, Visual->MeshScale);
		const FRotator Rotation(0.0, Yaw + Visual->YawCorrectionDeg, 0.0);
		Fig.Skel->SetRelativeScale3D(FVector(Fit));
		// Plant the feet on the deck by the mesh's lowest point, whatever the import pivot, Mixamo pivots at the hips.
		const double FeetLocalZcm = MeshBounds.Origin.Z - MeshBounds.BoxExtent.Z;
		const double FloorZcm = (Local.Z + Visual->FootZOffsetMeters) * SUI::WorldUnitsPerMeter;
		const double CompZcm = FloorZcm - FeetLocalZcm * Fit;
		const FQuat Tilt = GroundTiltAt(Local); // upright on a planet's curve
		Fig.Skel->SetRelativeLocationAndRotation(
			Local * SUI::WorldUnitsPerMeter + Tilt.RotateVector(FVector(0.0, 0.0, CompZcm - Local.Z * SUI::WorldUnitsPerMeter)), Tilt * Rotation.Quaternion());

		if (Fig.State != static_cast<uint8>(DesiredState))
		{
			Fig.State = static_cast<uint8>(DesiredState);
			UAnimSequence* Clip = Cast<UAnimSequence>(ClipForState(*Visual, DesiredState).TryLoad());
			if (Clip) Fig.Skel->PlayAnimation(Clip, /*bLoop*/ DesiredState != ESuiTroopAnimState::Death);
		}
		const float RefSpeed = DesiredState == ESuiTroopAnimState::Run ? FMath::Max(1.f, Person.RunSpeed) : FMath::Max(1.f, Person.WalkSpeed);
		Fig.Skel->GlobalAnimRateScale = (DesiredState == ESuiTroopAnimState::Walk || DesiredState == ESuiTroopAnimState::Run)
			? FMath::Clamp(P.Speed / RefSpeed, 0.5f, 1.8f) : 1.f;
		// Use the mesh's own material, so the pooled component doesn't show the engine default.
		if (const USkeletalMesh* Sk = Fig.Skel->GetSkeletalMeshAsset())
		{
			const TArray<FSkeletalMaterial>& AssetMats = Sk->GetMaterials();
			for (int32 s = 0; s < AssetMats.Num(); ++s)
			{
				if (AssetMats[s].MaterialInterface) Fig.Skel->SetMaterial(s, AssetMats[s].MaterialInterface);
			}
		}
		// The blaster in the right hand, at a grip worked out from the model's own skeleton, HandGrip, so it sits in the palm
		// in every pose. sui.Weapon.UseSocket 1 uses a "WeaponGrip" socket placed in the skeleton editor instead.
		{
			FName HandBone(TEXT("RightHand"));
			if (Fig.Skel->GetBoneIndex(HandBone) == INDEX_NONE) HandBone = FName(TEXT("mixamorig:RightHand"));
			const FName GripName(TEXT("WeaponGrip"));
			FName SharedBone;
			FTransform SharedGrip;
			const bool bWantSocket = CVarWeaponUseSocket.GetValueOnGameThread() != 0;
			const bool bOwnSocket = bWantSocket && (Fig.Skel->DoesSocketExist(GripName) || Fig.Skel->GetBoneIndex(GripName) != INDEX_NONE);
			const bool bSharedSocket = bWantSocket && !bOwnSocket && FindSharedGrip(SharedBone, SharedGrip) && Fig.Skel->GetBoneIndex(SharedBone) != INDEX_NONE;
			FTransform Grip;
			const bool bComputed = !bOwnSocket && !bSharedSocket && HandGrip(*SkelMesh, HandBone, Grip);
			// 1 = on the hand bone, 2 = on the socket.
			const uint8 Want = bOwnSocket ? 2 : (bSharedSocket || bComputed) ? 1 : 0;
			if (Want != 0 && Fig.WeaponKind != Want)
			{
				if (!Fig.Weapon)
				{
					UStaticMeshComponent* WeaponMesh = NewObject<UStaticMeshComponent>(this);
					WeaponMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
					WeaponMesh->SetCastShadow(false);
					WeaponMesh->RegisterComponent();
					if (UStaticMesh* Gun = LoadObject<UStaticMesh>(nullptr, BlasterMeshPath)) WeaponMesh->SetStaticMesh(Gun); // keeps its own material
					Fig.Weapon = WeaponMesh;
				}
				Fig.Weapon->AttachToComponent(Fig.Skel, FAttachmentTransformRules::KeepRelativeTransform, Want == 2 ? GripName : bSharedSocket ? SharedBone : HandBone);
				Fig.WeaponKind = Want;
			}
			if (Fig.Weapon)
			{
				if (bOwnSocket) Fig.Weapon->SetRelativeTransform(FTransform::Identity); // the socket places and sizes the gun
				else if (bSharedSocket) Fig.Weapon->SetRelativeTransform(SharedGrip);
				else if (bComputed) Fig.Weapon->SetRelativeTransform(Grip);
				Fig.Weapon->SetVisibility(Want != 0 && !bHide && Person.bAlive); // a fallen trooper's gun goes with them
			}
		}

		Fig.Skel->SetVisibility(!bHide);
		return;
	}

	// Greybox cylinder, animated from the same parameters.
	if (Fig.Skel) Fig.Skel->SetVisibility(false);
	if (Fig.Weapon) Fig.Weapon->SetVisibility(false);
	if (!Fig.Cyl)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(this);
		Mesh->SetStaticMesh(Shape(TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->AttachToComponent(Root, FAttachmentTransformRules::KeepRelativeTransform);
		Mesh->SetRelativeScale3D(FVector(0.5, 0.5, 1.8)); // about 0.5 m wide, 1.8 m tall
		Mesh->RegisterComponent();
		Fig.Cyl = Mesh;
	}
	if (UMaterialInstanceDynamic* Mat = CrewMaterial(bFriendly)) Fig.Cyl->SetMaterial(0, Mat);

	if (Person.bAlive)
	{
		const double Now = GetWorld()->GetTimeSeconds();
		// Walk-bob: a vertical cycle whose cadence and height grow with speed.
		Fig.WalkPhase += P.Speed * 3.2f * DeltaTime;
		const float Bob = FMath::Sin(Fig.WalkPhase) * FMath::Min(P.Speed * 0.02f, 0.07f);
		// Lean into the movement - forward/back and sideways, relative to the facing, with a fire twitch and hit flinch.
		float LeanPitch = FMath::Clamp(-P.ForwardSpeed * 2.2f, -16.f, 16.f);
		float LeanRoll = FMath::Clamp(P.StrafeSpeed * 2.2f, -16.f, 16.f);
		if (P.bFiring) LeanPitch += 3.5f * FMath::Sin(static_cast<float>(Now) * 42.f); // recoil
		if (Fig.Flinch > 0.f) LeanRoll += (Fig.Flinch / 0.18f) * 11.f; // jolt when hit
		const FQuat Q = FQuat(FRotator(0.0, Yaw, 0.0)) * FQuat(FRotator(LeanPitch, 0.0, LeanRoll));
		const FQuat Tilt = GroundTiltAt(Local);
		Fig.Cyl->SetRelativeLocationAndRotation((Local + Tilt.RotateVector(FVector(0.0, 0.0, 0.9 + Bob))) * 100.0, Tilt * Q);
	}
	else
	{
		const FQuat Tilt = GroundTiltAt(Local);
		Fig.Cyl->SetRelativeLocationAndRotation((Local + Tilt.RotateVector(FVector(0.0, 0.0, 0.25))) * 100.0, Tilt * FRotator(90.0, Yaw, 0.0).Quaternion()); // down: lying on the deck
	}
	Fig.Cyl->SetVisibility(!bHide);
}
