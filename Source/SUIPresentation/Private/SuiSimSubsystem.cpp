#include "SuiSimSubsystem.h"
#include "SUIPresentationModule.h"
#include "Engine/World.h"

const FContentRegistry& USuiSimSubsystem::EnsureContentLoaded()
{
	FContentRegistry& Registry = FContentRegistry::Get();
	if (!Registry.IsLoaded())
	{
		TArray<FString> Errors, Warnings;
		Registry.LoadDirectory(FContentRegistry::DefaultDataDirectory(), Errors, &Warnings);
		for (const FString& E : Errors) UE_LOG(LogSUIPresentation, Error, TEXT("Content: %s"), *E);
		for (const FString& W : Warnings) UE_LOG(LogSUIPresentation, Warning, TEXT("Content: %s"), *W);
	}
	return Registry;
}

bool USuiSimSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void USuiSimSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Sim = MakeUnique<FSimWorld>(EnsureContentLoaded());
}

void USuiSimSubsystem::Deinitialize()
{
	Sim.Reset();
	Super::Deinitialize();
}

const FContentRegistry& USuiSimSubsystem::GetContent() const
{
	return Sim->Content;
}

TStatId USuiSimSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(USuiSimSubsystem, STATGROUP_Tickables);
}

void USuiSimSubsystem::Tick(float DeltaTime)
{
	if (!Sim) return;
	if (bPaused)
	{
		Accumulator = 0.0;
		OnFrameAdvanced.Broadcast();
		return;
	}
	Accumulator += DeltaTime;
	int32 Ticks = 0;
	while (Accumulator >= FSimClock::DeltaTime)
	{
		if (Ticks++ >= MaxTicksPerFrame)
		{
			Accumulator = 0.0; // drop the backlog rather than spiralling
			break;
		}
		Accumulator -= FSimClock::DeltaTime;
		Sim->Step();
	}
	Sim->Clock.InterpolationAlpha = static_cast<float>(FMath::Clamp(Accumulator / FSimClock::DeltaTime, 0.0, 1.0));
	OnFrameAdvanced.Broadcast();
}
