#include "SimPathPredictor.h"
#include "SimSquadron.h"
#include "SimWorld.h"

FSimPathPredictor::FSimPathPredictor(const FContentRegistry& InContent)
	: Content(InContent), Scratch(MakeUnique<FSimWorld>(InContent))
{
}

FSimPathPredictor::~FSimPathPredictor() = default;

FSimUnit* FSimPathPredictor::Ghost(const FSimWorld& Source, const FSimUnit& Unit)
{
	if (!Unit.Definition) return nullptr;
	// The same bodies, where they are now, and the same bounds as the battle. Cheap to copy.
	Scratch->SpaceFrame.Configure(Source.SpaceFrame.GetBodies());
	Scratch->BattleSpace.CopySettingsFrom(Source.BattleSpace);

	// One stand-in per ship type, reused.
	FSimUnit*& G = Ghosts.FindOrAdd(Unit.Definition);
	if (!G)
	{
		G = Scratch->SpawnUnit(*Unit.Definition, TEXT("faction.prediction"), Unit.Position, Unit.Rotation);
		if (G && G->Hangar) G->Hangar->bAutoLaunch = false;
	}
	if (!G) return nullptr;
	G->Position = G->PreviousPosition = Unit.Position;
	G->Rotation = G->PreviousRotation = Unit.Rotation;
	G->Motor.CopyStateFrom(Unit.Motor);
	return G;
}

void FSimPathPredictor::Run(FSimUnit& Generator, TArray<FVector>& OutPath, float MaxSeconds) const
{
	OutPath.Reset();
	OutPath.Add(Generator.Position);
	const int32 MaxTicks = FMath::RoundToInt(MaxSeconds * FSimClock::TickRate);
	for (int32 Tick = 1; Tick <= MaxTicks; ++Tick)
	{
		Generator.PreviousPosition = Generator.Position;
		Generator.PreviousRotation = Generator.Rotation;
		Generator.Navigator.SimStep(FSimClock::DeltaTime);
		Generator.Motor.SimStep(FSimClock::DeltaTime);
		const bool bDone = !Generator.Navigator.HasDestination() && !Generator.Navigator.IsAligning();
		if (Tick % SampleEveryTicks == 0 || bDone) OutPath.Add(Generator.Position);
		if (bDone) break;
	}
}

bool FSimPathPredictor::Predict(const FSimWorld& Source, const FSimUnit& Unit, TArray<FVector>& OutPath, float MaxSeconds)
{
	FSimUnit* Generator = Ghost(Source, Unit);
	if (!Generator) return false;
	Generator->Navigator.CopyOrderFrom(Unit.Navigator);
	Run(*Generator, OutPath, MaxSeconds);
	return OutPath.Num() > 1;
}

bool FSimPathPredictor::PredictTo(const FSimWorld& Source, const FSimUnit& Unit, const FVector& Destination, TArray<FVector>& OutPath, float MaxSeconds)
{
	FSimUnit* Generator = Ghost(Source, Unit);
	if (!Generator) return false;
	Generator->Navigator.ClearDestination();
	Generator->Navigator.SetDestination(Destination);
	Run(*Generator, OutPath, MaxSeconds);
	return OutPath.Num() > 1;
}
