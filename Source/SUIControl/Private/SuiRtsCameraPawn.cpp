#include "SuiRtsCameraPawn.h"
#include "Camera/CameraComponent.h"

ASuiRtsCameraPawn::ASuiRtsCameraPawn()
{
	PrimaryActorTick.bCanEverTick = false;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	RootComponent = Camera;
	Camera->bUsePawnControlRotation = false;
	Camera->SetFieldOfView(90.f);
	SetActorEnableCollision(false);
	bFindCameraComponentWhenViewTarget = true;
}
