#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "SuiRtsCameraPawn.generated.h"

class UCameraComponent;

/** The player's eye in RTS mode: a camera the player controller places from the RTS camera rig every frame. */
UCLASS(NotBlueprintable)
class SUICONTROL_API ASuiRtsCameraPawn : public APawn
{
	GENERATED_BODY()

public:
	ASuiRtsCameraPawn();

	UCameraComponent* GetCamera() const { return Camera; }

private:
	UPROPERTY() TObjectPtr<UCameraComponent> Camera;
};
