#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SimEntityId.h"
#include "SuiUnitActor.generated.h"

struct FShipDefinition;
struct FVisualEntry;
struct FVisualMarker;
struct FTurretVisualCatalogDefinition;
class FSimUnit;
class UMaterialInterface;
class UPointLightComponent;
class UStaticMeshComponent;

/** One drawn turret: a base that yaws and a barrel that pitches, driven by its sim turret. */
USTRUCT()
struct FSuiTurretRig
{
	GENERATED_BODY()

	UPROPERTY() TObjectPtr<UStaticMeshComponent> Base = nullptr;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Barrel = nullptr;
	int32 TurretIndex = 0;          // the sim turret in FSimUnit::Turrets that drives this one's aim/fire/death
	float BarrelLengthMeters = 5.f; // for the forward offset of the, centre-pivoted, barrel box
	float BarrelPivotHeight = 1.5f;
	FSoftObjectPath DestroyedMesh;
	bool bDestroyed = false;
	/** Sits at MountLocalMeters, a mount on the model, rather than on its sim hardpoint. */
	bool bFixedMount = false;
	FVector MountLocalMeters = FVector::ZeroVector;
	/** A full turret model with barrels. The Barrel component is just an invisible muzzle marker. */
	bool bWholeMesh = false;
	float MeshScale = 1.f;              // uniform auto-fit scale applied to the Base model
	float MeshYawCorrectionDeg = 0.f;  // turn the model so its barrels face +X at rest
	float MeshZOffsetCm = 0.f;         // lift so the model's base sits on the mount
	float MeshTipForwardCm = 0.f; // mount to gun tip, for the muzzle marker
	float MeshBarrelHeightCm = 0.f; // barrel height above the mount
	FVector MountNormal = FVector::UpVector; // hull normal at the mount
};

/**
 * The look of one unit. Only renderers: the simulation owns everything else and the battle view moves this actor to
 * the interpolated transform each frame. The model comes from the active visual set, with rotation, length fit,
 * offset and scale per entry so a model from anywhere lines up without editing it.
 */
UCLASS(NotBlueprintable)
class SUIPRESENTATION_API ASuiUnitActor : public AActor
{
	GENERATED_BODY()

public:
	ASuiUnitActor();

	FSimEntityId UnitId;
	const FShipDefinition* Definition = nullptr;

	/** Builds, or rebuilds, the model from a visual entry, applying fit and correction. Null entry = a plain box. */
	void BindVisual(const FShipDefinition& InDefinition, const FVisualEntry* Entry, UMaterialInterface* HullMaterial);

	/** Marker transform in actor space, centimetres, when the model has it. */
	bool GetMarker(FName Name, FTransform& OutTransform) const;
	const TMap<FName, FTransform>& GetMarkers() const { return Markers; }

	/** The visual root, fit and correction applied. Its children are the model's primitives. */
	USceneComponent* GetVisualRoot() const { return VisualRoot; }
	const TArray<TObjectPtr<UPrimitiveComponent>>& GetModelPrimitives() const { return ModelPrimitives; }
	/** The walls, floor and roof of the hangar bay as seen from outside - hidden while the player is aboard, which draws its own. */
	const TArray<TObjectPtr<UPrimitiveComponent>>& GetHangarPanels() const { return HangarPanels; }

	/** The custom depth stencil every model part writes for the friend/foe outline, 0 = none. */
	void SetOutlineStencil(uint8 Value);
	uint8 GetOutlineStencil() const { return OutlineStencil; }

	/** The fitted model's uniform scale, definition length / model length; 1 for a correctly sized model. */
	float GetFitScale() const { return FitScale; }

	/** Builds the turrets once on spawn. Mounts, ship-local metres, place them on the model's hull. Empty = one per sim
	 *  weapon hardpoint. */
	void BuildTurrets(const FSimUnit& Unit, const FTurretVisualCatalogDefinition* Catalog, const TArray<FVector>& Mounts, const TArray<FVector>& Normals);
	/** Aim each turret to its sim yaw/pitch and swap to a wreck when its hardpoint dies. Call each frame. */
	void UpdateTurrets(const FSimUnit& Unit);
	/** Re-tints the existing turrets, for example when the ship is captured. */
	void RetintTurrets();

	/** Muzzle tip, world cm, of the living turret nearest a point. False without one. */
	bool GetNearestTurretMuzzleWorld(const FVector& NearWorldCm, FVector& OutWorldCm) const;

private:
	void ClearModel();
	UStaticMeshComponent* AddPrimitive(UStaticMesh* Mesh, const FTransform& Relative, UMaterialInterface* Material);
	/** Opens the hull at the hangar bay and builds the lit room behind the door, so it can be seen into and flown into. */
	void BuildHangar(const FShipDefinition& InDefinition);

	UPROPERTY() TObjectPtr<USceneComponent> Root;
	UPROPERTY() TObjectPtr<USceneComponent> VisualRoot;
	UPROPERTY() TArray<TObjectPtr<UPrimitiveComponent>> ModelPrimitives;
	UPROPERTY() TArray<TObjectPtr<UPrimitiveComponent>> HangarPanels;
	UPROPERTY() TArray<TObjectPtr<UPointLightComponent>> HangarLights;
	UPROPERTY() TArray<FSuiTurretRig> TurretRigs;
	UPROPERTY() TObjectPtr<UMaterialInterface> TurretMaterial = nullptr;
	TMap<FName, FTransform> Markers;
	float FitScale = 1.f;
	uint8 OutlineStencil = 0;
};
