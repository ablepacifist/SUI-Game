#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SimWorld.h"
#include "SuiSimSubsystem.generated.h"

/** Runs one simulation inside an Unreal world at a fixed 30 Hz, independent of the frame rate, with a capped backlog
 *  so a long hitch can't spiral. Everything engine-side reads the simulation through here and talks to it with
 *  commands. */
UCLASS()
class SUIPRESENTATION_API USuiSimSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableInEditor() const override { return false; }

	/** The simulation, always valid between Initialize and Deinitialize. */
	FSimWorld& GetSim() const { return *Sim; }
	const FContentRegistry& GetContent() const;

	/** While true the simulation does not advance - battle start screen, results, pause. */
	bool bPaused = false;
	/** Upper bound on sim ticks per rendered frame. */
	int32 MaxTicksPerFrame = 5;

	/** Sim time between the last two ticks (0..1), for interpolating presentation. */
	float GetInterpolationAlpha() const { return Sim->Clock.InterpolationAlpha; }

	/** Broadcast once per frame after the simulation advanced. */
	FSimpleMulticastDelegate OnFrameAdvanced;

	/** Loads the game's content once, Content/SUI/Data. Logs problems. */
	static const FContentRegistry& EnsureContentLoaded();

private:
	TUniquePtr<FSimWorld> Sim;
	double Accumulator = 0.0;
};
