#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SuiEnums.h"
#include "SuiAudio.generated.h"

class FContentRegistry;
class UAudioComponent;
struct FEffectsCatalogDefinition;
struct FSoundEntry;

/** Synthesizes the default battle sounds, so no audio files are needed. A real asset replaces its recipe. */
namespace SuiProceduralAudio
{
	constexpr int32 SampleRate = 22050;

	SUIPRESENTATION_API float Duration(ESynthRecipe Recipe);

	/** Mono samples in -0.9..0.9, peak-normalized, fading to silence at the end, no click. */
	SUIPRESENTATION_API void Synthesize(ESynthRecipe Recipe, TArray<float>& OutSamples);
}

/** Picks a voice for a sound: a fixed pool, at most MaxVoices of one sound, MinInterval between starts of the same
 *  sound, nothing past MaxDistance. When every voice is busy the oldest is reused. No audio device needed. */
class SUIPRESENTATION_API FSuiVoiceMixer
{
public:
	explicit FSuiVoiceMixer(int32 VoiceCount = 32);

	/** A voice for the sound, to play for ClipSeconds from Now, or INDEX_NONE if it was culled or limited. */
	int32 TryStart(const FSoundEntry& Sound, double DistanceMeters, double Now, double ClipSeconds);
	/** The sound's pitch with its random jitter, deterministic sequence. */
	float NextPitch(const FSoundEntry& Sound);
	bool IsPlaying(int32 Voice, double Now) const;
	int32 NumVoices() const { return Voices.Num(); }

	/** Sounds started, and refused - too far, too soon after the same sound, or that sound's voices all busy. */
	int32 Started = 0;
	int32 Skipped = 0;

private:
	struct FVoice
	{
		FName Key;
		double Start = -1.0;
		double End = -1.0;
	};
	TArray<FVoice> Voices;
	TMap<FName, double> LastStart;
	uint32 Random = 0x2545F491u;
};

/** Battle audio: plays catalog sounds through a fixed pool of 3D voices. The listener is the camera or a focus point
 *  - the camera pivot, the flown ship, so what the camera looks at is heard even when zoomed out. */
UCLASS(ClassGroup = SUI)
class SUIPRESENTATION_API USuiAudioComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	static constexpr int32 VoiceCount = 32;

	USuiAudioComponent();

	void Initialize(const FContentRegistry& InContent);

	/** Plays a catalog sound at a point, sim metres. False if unknown, muted, culled or limited. */
	bool Play(FName Key, const FVector& PositionMeters, float VolumeScale = 1.f);

	/** Where the listener is, sim metres: a focus point, or unset for the camera. */
	void SetListenerFocus(TOptional<FVector> FocusMeters);

	static float GetMasterVolume();
	static void SetMasterVolume(float Volume);

	int32 Started() const { return Mixer.Started; }
	int32 Skipped() const { return Mixer.Skipped; }
	const FSuiVoiceMixer& GetMixer() const { return Mixer; }

	/** 16-bit PCM of a recipe, made once. */
	const TArray<uint8>& PcmFor(ESynthRecipe Recipe);

protected:
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	const FEffectsCatalogDefinition* Catalog() const;
	bool ListenerPosition(FVector& OutMeters) const;
	UAudioComponent* Voice(int32 Index);

	const FContentRegistry* Content = nullptr;
	FSuiVoiceMixer Mixer{ VoiceCount };
	TOptional<FVector> ListenerFocus;
	UPROPERTY() TArray<TObjectPtr<UAudioComponent>> Voices;
	TArray<TArray<uint8>> SynthPcm;
};
