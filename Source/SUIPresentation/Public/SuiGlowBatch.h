#pragma once

#include "CoreMinimal.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "SuiGlowBatch.generated.h"

/** This frame's glow cards - flashes, rings, streaks - in one additive instanced draw with M_SUI_Billboard. Custom data:
 *  0..2 RGB, 3 shape - 0 flash, 1 ring, 2 streak, 4 ring thickness. Each frame: Begin(), Add...(), Commit(). */
UCLASS(ClassGroup = SUI, meta = (BlueprintSpawnableComponent))
class SUIPRESENTATION_API USuiGlowBatchComponent : public UInstancedStaticMeshComponent
{
	GENERATED_BODY()

public:
	static constexpr float ShapeFlash = 0.f;
	static constexpr float ShapeRing = 1.f;
	static constexpr float ShapeStreak = 2.f;

	USuiGlowBatchComponent();

	void Begin();
	/** A camera-facing disc, flash, or ring of the given radius, world units. */
	void AddBillboard(const FVector& Position, const FVector& CameraPosition, const FVector& CameraUp, double Radius, const FLinearColor& Color, float Shape, float Thickness = 0.15f);
	/** A streak centred on a point, lying along Direction and turned to face the camera, world units. */
	void AddStreak(const FVector& Centre, const FVector& Direction, double Length, double Width, const FVector& CameraPosition, const FLinearColor& Color);
	/** A card fixed in space in the plane of AxisX and AxisY, for lights on a surface like a hangar door. */
	void AddCard(const FVector& Centre, const FVector& AxisX, const FVector& AxisY, double HalfX, double HalfY, const FVector& CameraPosition, const FLinearColor& Color, float Shape, float Thickness = 0.15f);
	void Commit();

	int32 Num() const { return Transforms.Num(); }

private:
	void Add(const FTransform& Transform, const FLinearColor& Color, float Shape, float Thickness);

	TArray<FTransform> Transforms;
	TArray<float> Data;
};
