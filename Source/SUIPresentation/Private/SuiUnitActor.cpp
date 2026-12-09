#include "SuiUnitActor.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "SuiDefinitions.h"
#include "SuiHangarShell.h"
#include "SuiUnits.h"
#include "SimUnit.h"
#include "SimTurret.h"
#include "SimHardpoint.h"
#include "SimTypes.h"

namespace
{
	// Lights along a bay's length, this far apart, each lighting the deck below it to about this many lux. The sun gives
	// the hulls 3.5.
	constexpr double HangarLightSpacing = 40.0;
	constexpr double HangarDeckLux = 2.5;

	UStaticMesh* BasicShape(EGreyboxShape Shape)
	{
		static UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		static UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
		static UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		switch (Shape)
		{
		case EGreyboxShape::Cylinder: return Cylinder;
		case EGreyboxShape::Sphere: return Sphere;
		default: return Cube;
		}
	}

	// Bounds in model space, metres, of a greybox: each 1 m shape scaled, rotated and placed.
	FBox GreyboxBounds(const FGreyboxSpec& Spec)
	{
		FBox Box(ForceInit);
		for (const FGreyboxPrimitive& P : Spec.Primitives)
		{
			const FTransform T(P.Rotation, P.Location, P.Scale);
			Box += FBox(FVector(-0.5), FVector(0.5)).TransformBy(T);
		}
		return Box;
	}

	// Mouse picking only. The simulation never uses Unreal physics.
	void SetPickable(UPrimitiveComponent* C)
	{
		C->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		C->SetCollisionResponseToAllChannels(ECR_Ignore);
		C->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block); // SUISelection
		C->SetGenerateOverlapEvents(false);
		C->SetCanEverAffectNavigation(false);
	}
}

ASuiUnitActor::ASuiUnitActor()
{
	PrimaryActorTick.bCanEverTick = false;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	VisualRoot = CreateDefaultSubobject<USceneComponent>(TEXT("Visual"));
	VisualRoot->SetupAttachment(Root);
}

void ASuiUnitActor::ClearModel()
{
	for (UPrimitiveComponent* C : ModelPrimitives)
	{
		if (C) C->DestroyComponent();
	}
	ModelPrimitives.Reset();
	for (UPrimitiveComponent* C : HangarPanels)
	{
		if (C) C->DestroyComponent();
	}
	HangarPanels.Reset();
	for (UPointLightComponent* Light : HangarLights)
	{
		if (Light) Light->DestroyComponent();
	}
	HangarLights.Reset();
	Markers.Reset();
}

UStaticMeshComponent* ASuiUnitActor::AddPrimitive(UStaticMesh* Mesh, const FTransform& Relative, UMaterialInterface* Material)
{
	UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(this);
	Component->SetStaticMesh(Mesh);
	Component->SetupAttachment(VisualRoot);
	Component->SetRelativeTransform(Relative);
	if (Material) Component->SetMaterial(0, Material);
	Component->SetMobility(EComponentMobility::Movable);
	SetPickable(Component);
	Component->SetRenderCustomDepth(OutlineStencil != 0);
	Component->SetCustomDepthStencilValue(OutlineStencil);
	Component->RegisterComponent();
	ModelPrimitives.Add(Component);
	return Component;
}

void ASuiUnitActor::BindVisual(const FShipDefinition& InDefinition, const FVisualEntry* Entry, UMaterialInterface* HullMaterial)
{
	Definition = &InDefinition;
	TurretMaterial = HullMaterial; // turrets reuse the hull material so they match the tint
	ClearModel();

	// A ground site's anchor is invisible: no model and nothing to pick.
	if (InDefinition.bAnchorOnly) return;

	// The model, in model space - metres for greybox, centimetres for meshes.
	FBox ModelBoundsMeters(ForceInit);
	UStaticMesh* AssetMesh = Entry && !Entry->Mesh.IsNull() ? Cast<UStaticMesh>(Entry->Mesh.TryLoad()) : nullptr;
	if (AssetMesh)
	{
		AddPrimitive(AssetMesh, FTransform::Identity, nullptr);
		const FBox B = AssetMesh->GetBoundingBox();
		ModelBoundsMeters = FBox(SUI::ToSim(B.Min), SUI::ToSim(B.Max));
		for (const TObjectPtr<UStaticMeshSocket>& Socket : AssetMesh->Sockets)
		{
			if (Socket) Markers.Add(Socket->SocketName, FTransform(Socket->RelativeRotation, Socket->RelativeLocation, Socket->RelativeScale));
		}
	}
	else if (Entry && Entry->Greybox.Primitives.Num() > 0)
	{
		if (InDefinition.HasCollisionProxy())
		{
			// A greybox ship with a collision hull is drawn as that hull, so what is drawn is exactly what's solid. Fitted hulls
			// have hundreds of boxes, so they're instances of one cube.
			UInstancedStaticMeshComponent* Boxes = NewObject<UInstancedStaticMeshComponent>(this);
			Boxes->SetStaticMesh(BasicShape(EGreyboxShape::Cube));
			Boxes->SetupAttachment(VisualRoot);
			if (HullMaterial) Boxes->SetMaterial(0, HullMaterial);
			Boxes->SetMobility(EComponentMobility::Movable);
			SetPickable(Boxes);
			Boxes->SetRenderCustomDepth(OutlineStencil != 0);
			Boxes->SetCustomDepthStencilValue(OutlineStencil);
			Boxes->RegisterComponent();
			ModelPrimitives.Add(Boxes);
			for (const FCollisionBox& Box : InDefinition.CollisionBoxes)
			{
				Boxes->AddInstance(FTransform(FQuat::Identity, SUI::ToWorld(Box.Center), Box.HalfExtent * 2.0));
				ModelBoundsMeters += FBox(Box.Center - Box.HalfExtent, Box.Center + Box.HalfExtent);
			}
		}
		else
		{
			for (const FGreyboxPrimitive& P : Entry->Greybox.Primitives)
			{
				AddPrimitive(BasicShape(P.Shape), FTransform(P.Rotation, SUI::ToWorld(P.Location), P.Scale), HullMaterial);
			}
			ModelBoundsMeters = GreyboxBounds(Entry->Greybox);
		}
		for (const FVisualMarker& M : Entry->Greybox.Markers)
		{
			Markers.Add(M.Name, FTransform(M.Rotation, SUI::ToWorld(M.Location)));
		}
	}
	else
	{
		// No visual for this key: a box the size of the hit volume.
		AddPrimitive(BasicShape(EGreyboxShape::Cube), FTransform(FQuat::Identity, FVector::ZeroVector, InDefinition.HitVolumeSize()), HullMaterial);
		ModelBoundsMeters = FBox(-InDefinition.HitVolumeSize() * 0.5, InDefinition.HitVolumeSize() * 0.5);
	}

	// Fit: rotate, scale so the length matches the definition, then offset.
	const FRotator Correction = Entry ? Entry->RotationCorrection : FRotator::ZeroRotator;
	float Scale = Entry ? Entry->ManualScaleMultiplier : 1.f;
	if ((!Entry || Entry->bAutoFitToLength) && InDefinition.LengthMeters > 0.001f && ModelBoundsMeters.IsValid)
	{
		const FVector OrientedSize = Correction.RotateVector(ModelBoundsMeters.GetSize());
		const double EffectiveLength = FMath::Abs(OrientedSize.X);
		if (EffectiveLength > 0.001) Scale = static_cast<float>(InDefinition.LengthMeters / EffectiveLength) * (Entry ? Entry->ManualScaleMultiplier : 1.f);
	}
	FitScale = Scale;
	const FVector Offset = Entry ? SUI::ToWorld(Entry->OffsetCorrection) * Scale : FVector::ZeroVector;
	VisualRoot->SetRelativeTransform(FTransform(Correction, Offset, FVector(Scale)));
	BuildHangar(InDefinition);
}

void ASuiUnitActor::BuildHangar(const FShipDefinition& InDefinition)
{
	const FHangarBay& Bay = InDefinition.HangarBay;
	if (!Bay.IsSet()) return;

	// The ship material hides the hull inside these two boxes, given in the model's own space: the room and its door.
	FBox Room, Shaft;
	SuiHangarShell::CutBoxes(Bay, Room, Shaft);
	const FTransform ToModel = VisualRoot->GetRelativeTransform().Inverse();
	auto InModel = [&ToModel](const FBox& ShipBox)
	{
		return ShipBox.IsValid ? FBox(SUI::ToWorld(ShipBox.Min), SUI::ToWorld(ShipBox.Max)).TransformBy(ToModel) : FBox(ForceInit);
	};
	const FBox Cuts[2] = { InModel(Room), InModel(Shaft) };
	for (UPrimitiveComponent* Component : ModelPrimitives)
	{
		if (Component == nullptr || Component->IsA<UInstancedStaticMeshComponent>()) continue;
		for (int32 Box = 0; Box < 2; ++Box)
		{
			const FVector Center = Cuts[Box].IsValid ? Cuts[Box].GetCenter() : FVector::ZeroVector;
			const FVector Half = Cuts[Box].IsValid ? Cuts[Box].GetExtent() : FVector::ZeroVector;
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Component->SetCustomPrimitiveDataFloat(Box * 6 + Axis, static_cast<float>(Center[Axis]));
				Component->SetCustomPrimitiveDataFloat(Box * 6 + 3 + Axis, static_cast<float>(Half[Axis]));
			}
		}
	}

	// The room behind the door: kit walls and deck, in the ship's frame.
	TArray<FSuiHangarPanel> Panels;
	SuiHangarShell::Build(Bay, /*bRoom*/ true, /*bShaft*/ true, Panels);
	UMaterialInterface* WallMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Spaceship_Kit/Materials/MI_cargo_Bay.MI_cargo_Bay"));
	UMaterialInterface* FloorMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Spaceship_Kit/Materials/MI_floor_.MI_floor_"));
	if (FloorMaterial == nullptr) FloorMaterial = WallMaterial;
	for (const FSuiHangarPanel& Panel : Panels)
	{
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(this);
		Component->SetStaticMesh(BasicShape(EGreyboxShape::Cube));
		Component->SetupAttachment(Root);
		Component->SetRelativeTransform(FTransform(FQuat::Identity, SUI::ToWorld(Panel.Center), Panel.Size)); // the cube is 1 m
		if (UMaterialInterface* Material = Panel.bFloor ? FloorMaterial : WallMaterial) Component->SetMaterial(0, Material);
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetCastShadow(false);
		// Part of the ship's outline, so the friend/foe outline doesn't trace the edges of the cut inside the bay.
		Component->SetRenderCustomDepth(OutlineStencil != 0);
		Component->SetCustomDepthStencilValue(OutlineStencil);
		Component->RegisterComponent();
		HangarPanels.Add(Component);
	}

	// Lit inside, so the bay reads from outside and the deck isn't dark aboard: a row of lamps under the roof along its
	// longer side.
	const int32 Long = Bay.HalfExtent.X >= Bay.HalfExtent.Y ? 0 : 1;
	const int32 Count = FMath::Clamp(FMath::RoundToInt32(2.0 * Bay.HalfExtent[Long] / HangarLightSpacing), 1, 6);
	const double Drop = FMath::Max(Bay.HalfExtent.Z * 1.6, Bay.HalfExtent[1 - Long]); // lamp to the deck and the walls
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FVector Where = Bay.Center + FVector(0.0, 0.0, Bay.HalfExtent.Z * 0.6);
		Where[Long] += (Index + 0.5 - 0.5 * Count) * (2.0 * Bay.HalfExtent[Long] / Count);
		UPointLightComponent* Light = NewObject<UPointLightComponent>(this);
		Light->SetupAttachment(Root);
		Light->SetRelativeLocation(SUI::ToWorld(Where));
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetIntensity(static_cast<float>(HangarDeckLux * Drop * Drop));
		Light->SetAttenuationRadius(static_cast<float>(SUI::ToWorld(Drop + HangarLightSpacing)));
		Light->SetLightColor(FLinearColor(0.85f, 0.92f, 1.f));
		Light->SetCastShadows(false);
		Light->RegisterComponent();
		HangarLights.Add(Light);
	}
}

void ASuiUnitActor::SetOutlineStencil(uint8 Value)
{
	if (Value == OutlineStencil) return;
	OutlineStencil = Value;
	for (const TArray<TObjectPtr<UPrimitiveComponent>>* Parts : { &ModelPrimitives, &HangarPanels })
	{
		for (UPrimitiveComponent* C : *Parts)
		{
			if (!C) continue;
			C->SetRenderCustomDepth(Value != 0);
			C->SetCustomDepthStencilValue(Value);
		}
	}
}

bool ASuiUnitActor::GetMarker(FName Name, FTransform& OutTransform) const
{
	if (const FTransform* M = Markers.Find(Name))
	{
		OutTransform = *M * VisualRoot->GetRelativeTransform();
		return true;
	}
	return false;
}

// --- Turrets ---

namespace
{
	// The turret class for a weapon, see FTurretVisualCatalogDefinition::ClassForWeapon.
	FName ClassifyTurret(const FSimTurret& Turret)
	{
		return FTurretVisualCatalogDefinition::ClassForWeapon(Turret.IsPointDefence(), Turret.Weapon ? Turret.Weapon->RangeMeters : 0.f);
	}

	UStaticMesh* LoadTurretMesh(const FSoftObjectPath& P)
	{
		return P.IsValid() ? Cast<UStaticMesh>(P.TryLoad()) : nullptr;
	}
}

void ASuiUnitActor::BuildTurrets(const FSimUnit& Unit, const FTurretVisualCatalogDefinition* Catalog, const TArray<FVector>& Mounts, const TArray<FVector>& Normals)
{
	for (FSuiTurretRig& R : TurretRigs)
	{
		if (R.Base) R.Base->DestroyComponent();
		if (R.Barrel) R.Barrel->DestroyComponent();
	}
	TurretRigs.Reset();
	// Only ships have turrets. Small craft have fixed guns.
	if (Catalog == nullptr || !Unit.IsCapitalShip()) return;

	USceneComponent* RootC = GetRootComponent();
	UStaticMesh* CubeFallback = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

	auto MakeComp = [&](UStaticMesh* Mesh, const FVector& Scale) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(this);
		Component->SetStaticMesh(Mesh);
		if (TurretMaterial)
		{
			for (int32 s = 0; s < Component->GetNumMaterials(); ++s) Component->SetMaterial(s, TurretMaterial);
		}
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetCastShadow(false);
		Component->AttachToComponent(RootC, FAttachmentTransformRules::KeepRelativeTransform);
		Component->SetRelativeScale3D(Scale);
		Component->RegisterComponent();
		return Component;
	};

	const int32 NumSim = Unit.Turrets.Num();
	if (NumSim == 0) return;

	// With mounts from the model, one turret per mount, each driven by a sim turret in turn. Otherwise one per sim weapon
	// hardpoint.
	const int32 Count = Mounts.Num() > 0 ? Mounts.Num() : NumSim;

	// Drop each mount onto the rendered hull with a line trace, keeping its x/y and fixing z and the normal. The hull
	// gets query collision just for the traces - visual only. The sim has its own boxes.
	TArray<ECollisionEnabled::Type> SavedCollision;
	for (UPrimitiveComponent* Component : ModelPrimitives)
	{
		SavedCollision.Add(Component ? Component->GetCollisionEnabled() : ECollisionEnabled::NoCollision);
		if (Component) Component->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	}
	const FTransform ActorX = GetActorTransform();
	int32 SnapHits = 0, SnapTotal = 0;
	auto SnapToHull = [&](const FVector& MountM, FVector& OutNormal) -> FVector
	{
		++SnapTotal;
		const FVector RootLocal = SUI::ToWorld(MountM); // cm, relative to the actor root
		const double Reach = 500000.0;
		const FVector Start = ActorX.TransformPosition(RootLocal + FVector(0, 0, Reach));
		const FVector End = ActorX.TransformPosition(RootLocal - FVector(0, 0, Reach));
		FCollisionQueryParams P; P.bTraceComplex = true;
		double BestZ = TNumericLimits<double>::Lowest(); FVector BestN = FVector::UpVector; bool bHit = false;
		for (UPrimitiveComponent* Component : ModelPrimitives)
		{
			if (!Component) continue;
			FHitResult Hit;
			if (Component->LineTraceComponent(Hit, Start, End, P))
			{
				const FVector LocalHit = ActorX.InverseTransformPosition(Hit.Location);
				if (LocalHit.Z > BestZ) { BestZ = LocalHit.Z; BestN = ActorX.InverseTransformVector(Hit.Normal); bHit = true; }
			}
		}
		if (bHit)
		{
			++SnapHits;
			OutNormal = BestN.GetSafeNormal();
			if (OutNormal.Z < 0.35f) OutNormal = FVector::UpVector;
			return FVector(MountM.X, MountM.Y, SUI::ToSim(BestZ));
		}
		return MountM;
	};

	for (int32 i = 0; i < Count; ++i)
	{
		const int32 Driver = i % NumSim;
		const FSimTurret* Turret = Unit.Turrets[Driver].Get();
		if (Turret == nullptr) continue;
		const FTurretVisualEntry& E = Catalog->Find(ClassifyTurret(*Turret));
		UStaticMesh* BaseMesh = LoadTurretMesh(E.BaseMesh);
		UStaticMesh* BarrelMesh = LoadTurretMesh(E.BarrelMesh);
		const bool bWhole = E.bWholeMesh && BaseMesh != nullptr;
		if (!BaseMesh) BaseMesh = CubeFallback;
		if (!BarrelMesh) BarrelMesh = CubeFallback;

		FSuiTurretRig Rig;
		Rig.TurretIndex = Driver;
		Rig.BarrelLengthMeters = E.BarrelScale;
		Rig.BarrelPivotHeight = E.BarrelPivotHeight;
		Rig.DestroyedMesh = E.DestroyedMesh;
		if (Mounts.Num() > 0)
		{
			Rig.bFixedMount = true;
			if (Normals.IsValidIndex(i) && !Normals[i].IsNearlyZero())
			{
				Rig.MountNormal = Normals[i].GetSafeNormal();
			}
			Rig.MountLocalMeters = SnapToHull(Mounts[i], Rig.MountNormal); // drop onto the hull
		}
		if (bWhole)
		{
			// A full turret model with barrels: scaled to BaseScale across, standing on the mount, with no separate barrel.
			const FBox B = BaseMesh->GetBoundingBox();
			const FVector Sz = B.GetSize();
			const double MaxHorizontalMeters = FMath::Max(Sz.X, Sz.Y) / SUI::WorldUnitsPerMeter;
			const float Scale = MaxHorizontalMeters > 1.0 ? static_cast<float>(E.BaseScale / MaxHorizontalMeters) : 1.f;
			Rig.bWholeMesh = true;
			Rig.MeshScale = Scale;
			Rig.MeshYawCorrectionDeg = E.MeshYawCorrectionDeg;
			Rig.MeshZOffsetCm = -B.Min.Z * Scale; // the base rests on the mount
			Rig.MeshTipForwardCm = (Sz.Y * 0.5f) * Scale; // barrels run along local +Y. The tip is half a length out
			Rig.MeshBarrelHeightCm = (Sz.Z * 0.6f) * Scale; // barrels sit near the top
			Rig.BarrelLengthMeters = 0.f;
			Rig.Base = MakeComp(BaseMesh, FVector(Scale));
			Rig.Barrel = MakeComp(CubeFallback, FVector(0.01f)); // invisible muzzle marker
			Rig.Barrel->SetVisibility(false);
		}
		else
		{
			// Greybox: a squat drum with a long thin barrel along +X.
			Rig.Base = MakeComp(BaseMesh, FVector(E.BaseScale, E.BaseScale, E.BaseScale * 0.5f));
			Rig.Barrel = MakeComp(BarrelMesh, FVector(E.BarrelScale, E.BaseScale * 0.22f, E.BaseScale * 0.22f));
		}
		TurretRigs.Add(Rig);
	}

	// Put the hull's collision back now the traces are done.
	for (int32 i = 0; i < ModelPrimitives.Num(); ++i)
	{
		if (ModelPrimitives[i] && SavedCollision.IsValidIndex(i)) ModelPrimitives[i]->SetCollisionEnabled(SavedCollision[i]);
	}
	if (Mounts.Num() > 0)
	{
		UE_LOG(LogTemp, Display, TEXT("SUI.TurretSnap: %s hull-prims=%d snapped %d/%d mounts onto the mesh"),
			Unit.Definition ? *Unit.Definition->VisualKey.ToString() : TEXT("?"), ModelPrimitives.Num(), SnapHits, SnapTotal);
	}
}

void ASuiUnitActor::RetintTurrets()
{
	if (!TurretMaterial) return;
	for (FSuiTurretRig& Rig : TurretRigs)
	{
		if (Rig.Base) for (int32 s = 0; s < Rig.Base->GetNumMaterials(); ++s) Rig.Base->SetMaterial(s, TurretMaterial);
		if (Rig.Barrel) for (int32 s = 0; s < Rig.Barrel->GetNumMaterials(); ++s) Rig.Barrel->SetMaterial(s, TurretMaterial);
	}
}

void ASuiUnitActor::UpdateTurrets(const FSimUnit& Unit)
{
	for (FSuiTurretRig& Rig : TurretRigs)
	{
		if (!Rig.Base || !Rig.Barrel || !Unit.Turrets.IsValidIndex(Rig.TurretIndex)) continue;
		const FSimTurret* Turret = Unit.Turrets[Rig.TurretIndex].Get();
		if (Turret == nullptr) continue;
		const FSimHardpoint& Hardpoint = Turret->Hardpoint;

		if (Hardpoint.bIsDestroyed)
		{
			if (!Rig.bDestroyed)
			{
				Rig.bDestroyed = true;
				if (UStaticMesh* Wreck = LoadTurretMesh(Rig.DestroyedMesh)) Rig.Base->SetStaticMesh(Wreck);
				if (TurretMaterial)
				{
					for (int32 s = 0; s < Rig.Base->GetNumMaterials(); ++s) Rig.Base->SetMaterial(s, TurretMaterial);
				}
				Rig.Barrel->SetVisibility(false);
			}
			continue; // wrecks don't aim
		}

		// A turret on a model mount stands at its hull point. Otherwise it rides its sim hardpoint. The base yaws and the
		// barrel pitches to the sim turret's aim.
		const FVector LocCm = SUI::ToWorld(Rig.bFixedMount ? Rig.MountLocalMeters : Hardpoint.LocalPosition);
		// Tilt a model mount flush with the hull.
		const FQuat Tilt = Rig.bFixedMount ? FQuat::FindBetweenNormals(FVector::UpVector, Rig.MountNormal) : FQuat::Identity;
		if (Rig.bWholeMesh)
		{
			// Whole turret model: tilt to the hull, then yaw to the target.
			const FQuat Yaw(FRotator(0.f, Turret->GetCurrentYaw() + Rig.MeshYawCorrectionDeg, 0.f));
			const FQuat BaseRotation = Tilt * Yaw;
			const FVector Position = LocCm + Rig.MountNormal * Rig.MeshZOffsetCm;
			Rig.Base->SetRelativeLocationAndRotation(Position, BaseRotation);
			// Muzzle marker at the tip: up to barrel height, then out to the end.
			Rig.Barrel->SetRelativeLocation(Position + Rig.MountNormal * Rig.MeshBarrelHeightCm + BaseRotation.GetAxisX() * Rig.MeshTipForwardCm);
			continue;
		}
		const FQuat MountQ = Rig.bFixedMount ? Tilt : Hardpoint.LocalRotation;
		const FQuat BaseRotation = MountQ * FQuat(FRotator(0.f, Turret->GetCurrentYaw(), 0.f));
		const FQuat BarrelRotation = MountQ * FQuat(FRotator(Turret->GetCurrentPitch(), Turret->GetCurrentYaw(), 0.f));
		Rig.Base->SetRelativeLocationAndRotation(LocCm, BaseRotation);
		const FVector Pivot = LocCm + BaseRotation.GetAxisZ() * SUI::ToWorld(static_cast<double>(Rig.BarrelPivotHeight));
		const FVector BarrelPosition = Pivot + BarrelRotation.GetAxisX() * SUI::ToWorld(static_cast<double>(Rig.BarrelLengthMeters) * 0.5);
		Rig.Barrel->SetRelativeLocationAndRotation(BarrelPosition, BarrelRotation);
	}
}

bool ASuiUnitActor::GetNearestTurretMuzzleWorld(const FVector& NearWorldCm, FVector& OutWorldCm) const
{
	double Best = -1.0;
	for (const FSuiTurretRig& Rig : TurretRigs)
	{
		if (!Rig.Barrel || Rig.bDestroyed) continue;
		// The barrel is centred on itself, so the tip is half its length along +X.
		const FVector Tip = Rig.Barrel->GetComponentLocation() + Rig.Barrel->GetForwardVector() * SUI::ToWorld(static_cast<double>(Rig.BarrelLengthMeters) * 0.5);
		const double DistanceSquared = FVector::DistSquared(Tip, NearWorldCm);
		if (Best < 0.0 || DistanceSquared < Best) { Best = DistanceSquared; OutWorldCm = Tip; }
	}
	return Best >= 0.0;
}
