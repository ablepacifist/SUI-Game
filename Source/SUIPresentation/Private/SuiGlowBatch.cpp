#include "SuiGlowBatch.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
	constexpr int32 FloatsPerCard = 5;
	/** The engine plane is 100 cm across, lying in X/Y with its normal along +Z. */
	constexpr double PlaneSize = 100.0;
}

USuiGlowBatchComponent::USuiGlowBatchComponent()
{
	NumCustomDataFloats = FloatsPerCard;
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetCastShadow(false);
	SetMobility(EComponentMobility::Movable);
	bDisableCollision = true;
	SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
	if (UMaterialInterface* Mat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/SUI/Materials/M_SUI_Billboard.M_SUI_Billboard")))
	{
		SetMaterial(0, Mat);
	}
}

void USuiGlowBatchComponent::Begin()
{
	Transforms.Reset();
	Data.Reset();
}

void USuiGlowBatchComponent::Add(const FTransform& Transform, const FLinearColor& Color, float Shape, float Thickness)
{
	Transforms.Add(Transform);
	Data.Add(Color.R);
	Data.Add(Color.G);
	Data.Add(Color.B);
	Data.Add(Shape);
	Data.Add(Thickness);
}

void USuiGlowBatchComponent::AddBillboard(const FVector& Position, const FVector& CameraPosition, const FVector& CameraUp, double Radius, const FLinearColor& Color, float Shape, float Thickness)
{
	// The plane's normal +Z faces the camera. Its Y follows the camera's up so rings stay round.
	const FMatrix Basis = FRotationMatrix::MakeFromZY(CameraPosition - Position, CameraUp);
	const double D = Radius * 2.0 / PlaneSize;
	Add(FTransform(Basis.ToQuat(), Position, FVector(D, D, 1.0)), Color, Shape, Thickness);
}

void USuiGlowBatchComponent::AddStreak(const FVector& Centre, const FVector& Direction, double Length, double Width, const FVector& CameraPosition, const FLinearColor& Color)
{
	FVector Y = Direction.IsNearlyZero() ? FVector::UpVector : Direction.GetSafeNormal();
	FVector X = FVector::CrossProduct(Y, CameraPosition - Centre);
	if (X.SizeSquared() < 1e-8) X = FVector::CrossProduct(Y, FMath::Abs(Y.Z) < 0.9 ? FVector::UpVector : FVector::RightVector);
	X.Normalize();
	const FVector Z = FVector::CrossProduct(X, Y);
	const FMatrix Basis(X, Y, Z, FVector::ZeroVector);
	Add(FTransform(Basis.ToQuat(), Centre, FVector(Width / PlaneSize, Length / PlaneSize, 1.0)), Color, ShapeStreak, 0.f);
}

void USuiGlowBatchComponent::AddCard(const FVector& Centre, const FVector& AxisX, const FVector& AxisY, double HalfX, double HalfY, const FVector& CameraPosition, const FLinearColor& Color, float Shape, float Thickness)
{
	FVector X = AxisX.GetSafeNormal();
	const FVector Y = AxisY.GetSafeNormal();
	FVector Z = FVector::CrossProduct(X, Y);
	if (Z.SizeSquared() < 1e-8) return;
	if (FVector::DotProduct(Z, CameraPosition - Centre) < 0.0)
	{
		X = -X; // show the face the camera is on, the plane's front is +Z
		Z = -Z;
	}
	const FMatrix Basis(X, Y, Z.GetSafeNormal(), FVector::ZeroVector);
	Add(FTransform(Basis.ToQuat(), Centre, FVector(HalfX * 2.0 / PlaneSize, HalfY * 2.0 / PlaneSize, 1.0)), Color, Shape, Thickness);
}

void USuiGlowBatchComponent::Commit()
{
	ClearInstances();
	if (Transforms.Num() == 0)
	{
		MarkRenderStateDirty();
		return;
	}
	AddInstances(Transforms, false, true, false);
	for (int32 i = 0; i < Transforms.Num(); ++i)
	{
		SetCustomData(i, TArrayView<const float>(&Data[i * FloatsPerCard], FloatsPerCard), false);
	}
	MarkRenderStateDirty();
}
