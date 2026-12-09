#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SimEvents.h"
#include "SuiBattleView.generated.h"

class ASuiUnitActor;
class UDirectionalLightComponent;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPostProcessComponent;
class USkyLightComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class USuiSimSubsystem;
class USuiGlowBatchComponent;
class USuiEffectsComponent;
class USuiAudioComponent;
class FSimUnit;
class FInteriorUnit;
class FInteriorWorld;
struct FBattleMapDefinition;
struct FInteriorLayoutDefinition;
struct FTroopVisualCatalogDefinition;
struct FTroopVisualEntry;

/** One drawn trooper: a skeletal character when its troop visual has a mesh, otherwise a greybox cylinder animated in
 *  code from the same parameters. */
USTRUCT()
struct FSuiCrewFigure
{
	GENERATED_BODY()

	UPROPERTY() TObjectPtr<UStaticMeshComponent> Cyl = nullptr;    // greybox body
	UPROPERTY() TObjectPtr<USkeletalMeshComponent> Skel = nullptr; // made when needed
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Weapon = nullptr; // held blaster, attached to the right-hand bone
	uint8 WeaponKind = 0xFF;     // which blaster mesh is applied, 0xFF = none yet
	float WalkPhase = 0.f;       // greybox walk-bob cycle, radians
	float LastHealth = 100.f;    // to spot a hit between frames
	float Flinch = 0.f;          // greybox hit-flinch timer - seconds, counts down
	uint8 State = 0xFF;          // the ESuiTroopAnimState last applied, 0xFF = none yet
};

/** Draws the simulation: one actor per unit moved to the interpolated transform each frame, shots in one instanced
 *  draw, and the environment - sun, sky, planets, exposure. Only reads the simulation. */
UCLASS(NotBlueprintable)
class SUIPRESENTATION_API ASuiBattleView : public AActor
{
	GENERATED_BODY()

public:
	ASuiBattleView();

	/** Rebuilds the environment for a map, call after the match began. Null = plain space with a sun. */
	void BuildEnvironment(const FBattleMapDefinition* Map);

	/** Swaps every unit's look to another visual set, live. */
	void SetVisualSet(FName VisualSetId);

	/** Rereads turret mounts from the visual set on disk and rebuilds every ship's turrets, console command sui.Turret.Reload. */
	void ReloadTurretsFromDisk();
	FName GetVisualSet() const { return ActiveVisualSet; }

	/** The side the local player is on: its ships are outlined green, everyone else's red. */
	void SetLocalFaction(FName FactionId) { LocalFaction = FactionId; }
	FName GetLocalFaction() const { return LocalFaction; }

	/** Friend/foe outlines, on by default. Console: sui.Outlines 0|1. */
	void SetOutlinesEnabled(bool bEnabled);
	bool AreOutlinesEnabled() const { return bOutlinesEnabled; }

	/** Debug: draw every ship's solid collision boxes as wireframes, console command sui.Debug.Collision 0|1. */
	void SetCollisionOverlay(bool bOn) { bCollisionOverlay = bOn; }
	bool IsCollisionOverlayOn() const { return bCollisionOverlay; }

	/** Debug: keeps lighting every ship's shields for this long, console command sui.Debug.ShieldFlash <seconds>. */
	void DebugFlashShields(float Seconds) { ShieldFlashUntil = GetWorld()->GetTimeSeconds() + Seconds; }

	/** Units drawn with the brighter highlight outline - the selection, the locked target. */
	void SetHighlightedUnits(const TArray<FSimEntityId>& Ids);

	/** Drop zones - the player's green, the enemy's red - and the placement marker sphere, set by the player controller each
	 *  frame. */
	void SetReinforcementOverlay(bool bShowZones, bool bHasMarker, const FVector& MarkerSimPoint, double MarkerRadiusMeters, bool bMarkerOk);

	/** Hides the player's own figure in first person so it doesn't block the camera. */
	void SetInteriorAvatarHidden(bool bInHidden) { bHideInteriorAvatar = bInHidden; }

	ASuiUnitActor* FindUnitActor(FSimEntityId Id) const;
	USuiEffectsComponent* GetEffects() const { return Effects; }
	/** For the F3 readout: milliseconds of this frame's update, by part. */
	float PerfUnitsMilliseconds = 0.f, PerfInteriorsMilliseconds = 0.f, PerfEffectsMilliseconds = 0.f, PerfViewMilliseconds = 0.f;
	USuiAudioComponent* GetAudio() const { return Audio; }
	const TMap<FSimEntityId, TWeakObjectPtr<ASuiUnitActor>>& GetUnitActors() const { return UnitActors; }

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	/** Draws one body and its atmosphere. */
	void DrawPlanet(const struct FCelestialBody* Body, const FLinearColor& ToSun, class UStaticMeshComponent* Mesh, class UStaticMeshComponent* Air);
	/** Moves every body's mesh to its live position, orbiting bodies move. */
	void UpdatePlanetPositions();
	void UpdateInteriors(float Alpha, float DeltaTime);
	void BuildInterior(class ASuiUnitActor& Actor, const FInteriorLayoutDefinition& Layout);
	void TearDownInterior();
	void HandleSpawned(const FUnitSpawnedEvent& Event);
	void HandleDespawned(const FUnitDespawnedEvent& Event);
	void HandleOwnershipChanged(const FOwnershipChangedEvent& Event);
	void SpawnUnitActor(FSimEntityId Id);
	const struct FVisualEntry* BindUnit(ASuiUnitActor& Actor); // returns the entry it bound
	void UpdateFrame();
	void UpdateUnits(float Alpha);
	void DrawCollisionOverlay(float Alpha);
	/** Rebuilds the drop-zone and marker spheres from the sim and the state SetReinforcementOverlay last set. */
	void UpdateReinforcementOverlay();
	/** The camera this frame, world units, for billboards and minimum on-screen sizes. */
	bool GetViewPoint(FVector& OutLocation, FVector& OutUp) const;
	UMaterialInterface* HullMaterialFor(FName FactionId);
	uint8 OutlineStencilFor(const FSimUnit& Unit) const;

	UPROPERTY() TObjectPtr<USuiSimSubsystem> SimSubsystem;
	/** Unit actors by sim id. Weak, so a destroyed actor is never used. */
	TMap<FSimEntityId, TWeakObjectPtr<ASuiUnitActor>> UnitActors;
	UPROPERTY() TMap<FName, TObjectPtr<UMaterialInstanceDynamic>> FactionMaterials;
	UPROPERTY() TObjectPtr<USuiGlowBatchComponent> Glow;
	UPROPERTY() TObjectPtr<USuiEffectsComponent> Effects;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Bubbles;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Zones;
	UPROPERTY() TObjectPtr<USuiAudioComponent> Audio;
	UPROPERTY() TObjectPtr<UDirectionalLightComponent> Sun;
	UPROPERTY() TObjectPtr<UDirectionalLightComponent> Fill;
	UPROPERTY() TObjectPtr<USkyLightComponent> SkyLight;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> SkySphere;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> PlanetMesh;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Atmosphere;
	// Bodies beyond body 0, one mesh and atmosphere each, made in BuildEnvironment.
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> ExtraPlanetMeshes;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> ExtraAtmospheres;
	UPROPERTY() TObjectPtr<UPostProcessComponent> PostProcess;
	UPROPERTY() TObjectPtr<UMaterialInterface> HullBaseMaterial;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> OutlineMaterial;

	// The occupied ship's greybox interior, attached under its unit actor so it rides the ship.
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> InteriorParts;
	UPROPERTY() TArray<FSuiCrewFigure> CrewFigures; // one figure per person aboard
	/** A blaster bolt in flight, ship-local, drawn as a streak travelling from the muzzle to where the shot went. */
	struct FInteriorBolt
	{
		FVector From = FVector::ZeroVector;
		FVector To = FVector::ZeroVector;
		FLinearColor Color = FLinearColor::White;
		double Age = 0.0;
		bool bHit = false;
	};
	TArray<FInteriorBolt> InteriorBolts;
	uint32 LastInteriorShotTick = MAX_uint32;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CrewFriendlyMat;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CrewEnemyMat;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> WeaponMat;
	FSimEntityId InteriorShipId;
	bool bHideInteriorAvatar = false; // first person: the player's own figure would block the camera
	double CrewGroundRadius = 0.0; // above zero while the figures stand on a planet's curve
	/** Troops at every ground site, drawn all the time. One figure pool per site, keyed by its anchor id. */
	TMap<uint32, TArray<FSuiCrewFigure>> GroundFigures;
	void UpdateGroundSites(float Alpha, float DeltaTime, FSimEntityId OccupiedId);
	void DestroyFigures(TArray<FSuiCrewFigure>& Figures);
	/** On open ground, the rotation that stands a figure upright on the planet's curve. Identity aboard a ship. */
	FQuat GroundTiltAt(const FVector& Local) const;

	UMaterialInstanceDynamic* CrewMaterial(bool bFriendly);
	UMaterialInstanceDynamic* WeaponMaterial();
	void UpdateInteriorBolts(const FInteriorWorld& Interior, USceneComponent* Root, float DeltaTime);

	/** Builds and updates one trooper figure. */
	void UpdateCrewFigure(FSuiCrewFigure& Fig, const FInteriorUnit& Unit, float Alpha, float DeltaTime, USceneComponent* Root);
	const FTroopVisualEntry* TroopVisualFor(const FInteriorUnit& Unit) const;
	/** The "WeaponGrip" socket placed on any troop model, for models that don't have their own, they share the rig. */
	/** Where the blaster sits in a model's right hand, in hand-bone space, worked out from its reference skeleton. */
	bool HandGrip(const USkeletalMesh& Mesh, FName HandBone, FTransform& OutGrip) const;
	bool FindSharedGrip(FName& OutBone, FTransform& OutTransform);

	FName ActiveVisualSet = TEXT("visualset.greybox");
	const struct FTurretVisualCatalogDefinition* TurretCatalog = nullptr;
	const FTroopVisualCatalogDefinition* TroopCatalog = nullptr;
	bool bSharedGripSearched = false;
	bool bHasSharedGrip = false;
	FName SharedGripBone;
	FTransform SharedGripTransform;
	FName LocalFaction = TEXT("faction.republic");
	bool bOutlinesEnabled = true;
	bool bCollisionOverlay = false;
	TSet<FSimEntityId> HighlightedUnits;
	FDelegateHandle SpawnedHandle;
	FDelegateHandle DespawnedHandle;
	FDelegateHandle OwnershipHandle;
	FDelegateHandle FrameHandle;
	double LastFrameSeconds = 0.0;
	double ShieldFlashUntil = -1.0;
	double NextShieldFlash = 0.0;

	// Reinforcement overlay state, set by the player controller each frame.
	bool bShowZones = false;
	bool bHasZoneMarker = false;
	FVector ZoneMarkerPoint = FVector::ZeroVector;
	double ZoneMarkerRadius = 0.0;
	bool bZoneMarkerOk = false;
};
