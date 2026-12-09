#pragma once

#include "CoreMinimal.h"

class FContentRegistry;
class FSimWorld;
class FSimUnit;
struct FShipDefinition;

/** Predicts where a ship will fly by flying a copy of it through the same navigator and motor in a scratch world,
 *  so the preview shows real turns and the way around the planet. Other ships aren't in it, so there is no avoidance. */
class SUISIM_API FSimPathPredictor
{
public:
	explicit FSimPathPredictor(const FContentRegistry& InContent);
	~FSimPathPredictor();

	/** The ship's path under its current orders, from where it is now, until it arrives, or MaxSeconds. */
	bool Predict(const FSimWorld& Source, const FSimUnit& Unit, TArray<FVector>& OutPath, float MaxSeconds = 150.f);
	/** The path it would fly if ordered to Destination now, move-order preview. */
	bool PredictTo(const FSimWorld& Source, const FSimUnit& Unit, const FVector& Destination, TArray<FVector>& OutPath, float MaxSeconds = 150.f);

	/** One sample every this many ticks, 6 = five per second. */
	int32 SampleEveryTicks = 6;

private:
	FSimUnit* Ghost(const FSimWorld& Source, const FSimUnit& Unit);
	void Run(FSimUnit& G, TArray<FVector>& OutPath, float MaxSeconds) const;

	const FContentRegistry& Content;
	TUniquePtr<FSimWorld> Scratch;
	TMap<const FShipDefinition*, FSimUnit*> Ghosts;
};
