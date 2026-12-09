#include "SuiAudio.h"
#include "Components/AudioComponent.h"
#include "ContentRegistry.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ConfigCacheIni.h"
#include "Sound/SoundWaveProcedural.h"
#include "SuiDefinitions.h"
#include "SuiUnits.h"

// --- Synthesis ---

namespace SuiProceduralAudio
{
	float Duration(ESynthRecipe Recipe)
	{
		switch (Recipe)
		{
		case ESynthRecipe::Laser: return 0.22f;
		case ESynthRecipe::HeavyLaser: return 0.55f;
		case ESynthRecipe::Ion: return 0.45f;
		case ESynthRecipe::Torpedo: return 0.85f;
		case ESynthRecipe::ShieldHit: return 0.3f;
		case ESynthRecipe::HullHit: return 0.25f;
		case ESynthRecipe::ExplosionSmall: return 1.0f;
		case ESynthRecipe::ExplosionLarge: return 2.8f;
		case ESynthRecipe::Hyperspace: return 1.6f;
		case ESynthRecipe::Ability: return 0.75f;
		default: return 0.1f;
		}
	}

	void Synthesize(ESynthRecipe Recipe, TArray<float>& S)
	{
		constexpr float TwoPi = UE_TWO_PI;
		static const float AbilityNotes[] = { 660.f, 880.f, 1320.f };
		const int32 N = FMath::Max(1, FMath::RoundToInt(Duration(Recipe) * SampleRate));
		S.SetNumUninitialized(N);
		uint32 Seed = 0x12345u + static_cast<uint32>(Recipe) * 7919u;
		float Phase = 0.f, Phase2 = 0.f, Lp = 0.f, Lp2 = 0.f, Brown = 0.f;
		const float DeltaTime = 1.f / SampleRate;
		auto Exp = [](float X) { return FMath::Exp(X); };
		auto Sin = [](float X) { return FMath::Sin(X); };

		for (int32 i = 0; i < N; ++i)
		{
			const float T = i * DeltaTime;
			Seed ^= Seed << 13; Seed ^= Seed >> 17; Seed ^= Seed << 5;
			const float Noise = (Seed & 0xFFFF) / 32767.5f - 1.f;
			float V = 0.f;
			switch (Recipe)
			{
			case ESynthRecipe::Laser:
			{
				const float F = 320.f + 1700.f * Exp(-T * 18.f);
				Phase += F * DeltaTime;
				V = 0.7f * Sin(TwoPi * Phase) + 0.3f * Sin(2.f * TwoPi * Phase);
				V *= FMath::Min(1.f, T / 0.003f) * Exp(-T * 14.f);
				break;
			}
			case ESynthRecipe::HeavyLaser:
			{
				const float F = 110.f + 700.f * Exp(-T * 9.f);
				Phase += F * DeltaTime;
				Lp += (Noise - Lp) * 0.08f;
				V = 0.6f * Sin(TwoPi * Phase) + 0.4f * Sin(1.5f * TwoPi * Phase) + Lp * 0.9f * Exp(-T * 25.f);
				V *= FMath::Min(1.f, T / 0.004f) * Exp(-T * 5.5f);
				break;
			}
			case ESynthRecipe::Ion:
			{
				const float F = 520.f + 240.f * Sin(TwoPi * 38.f * T) - 300.f * T;
				Phase += F * DeltaTime;
				const float W = Sin(TwoPi * Phase);
				V = 0.7f * W + 0.3f * FMath::Sign(W);
				V *= FMath::Min(1.f, T / 0.01f) * Exp(-T * 6.f) * 0.8f;
				break;
			}
			case ESynthRecipe::Torpedo:
			{
				Lp += (Noise - Lp) * (0.03f + 0.1f * Exp(-T * 3.f));
				Phase2 += (80.f + 40.f * T) * DeltaTime;
				V = Lp * 3.f + 0.3f * Sin(TwoPi * Phase2);
				V *= FMath::Min(1.f, T / 0.05f) * Exp(-T * 3.2f);
				break;
			}
			case ESynthRecipe::ShieldHit:
			{
				Phase += 240.f * DeltaTime;
				Phase2 += 361.f * DeltaTime;
				V = (Sin(TwoPi * Phase) + Sin(TwoPi * Phase2)) * 0.5f * (0.6f + 0.4f * Sin(TwoPi * 30.f * T));
				V += Noise * 0.3f * Exp(-T * 60.f);
				V *= Exp(-T * 11.f);
				break;
			}
			case ESynthRecipe::HullHit:
			{
				Lp += (Noise - Lp) * 0.15f;
				Phase += (70.f * Exp(-T * 4.f) + 40.f) * DeltaTime;
				V = Lp * 1.5f + Sin(TwoPi * Phase) * 0.8f;
				V *= FMath::Min(1.f, T / 0.002f) * Exp(-T * 14.f);
				break;
			}
			case ESynthRecipe::ExplosionSmall:
			{
				const float Cutoff = 0.02f + 0.25f * Exp(-T * 8.f);
				Lp += (Noise - Lp) * Cutoff;
				Lp2 += (Lp - Lp2) * Cutoff;
				V = Lp2 * 4.f;
				V *= FMath::Min(1.f, T / 0.004f) * Exp(-T * 4.5f);
				break;
			}
			case ESynthRecipe::ExplosionLarge:
			{
				Brown = FMath::Clamp(Brown + Noise * 0.04f, -1.f, 1.f) * 0.998f;
				const float Cutoff = 0.01f + 0.2f * Exp(-T * 5.f);
				Lp += (Noise - Lp) * Cutoff;
				Phase += (38.f + 30.f * Exp(-T * 2.f)) * DeltaTime;
				V = Lp * 3.f + Brown * 1.2f + Sin(TwoPi * Phase) * 0.6f * Exp(-T * 1.2f) + Noise * 0.8f * Exp(-T * 40.f);
				V *= FMath::Min(1.f, T / 0.006f) * Exp(-T * 1.4f);
				break;
			}
			case ESynthRecipe::Hyperspace:
			{
				if (T < 1.f)
				{
					Phase += (150.f + 1800.f * T * T) * DeltaTime;
					V = Sin(TwoPi * Phase) * 0.5f * T + Noise * 0.1f * T;
				}
				else
				{
					const float Tb = T - 1.f;
					Phase += 1950.f * DeltaTime;
					Lp += (Noise - Lp) * (0.05f + 0.3f * Exp(-Tb * 10.f));
					V = Lp * 4.f * Exp(-Tb * 5.f) + Sin(TwoPi * Phase) * 0.5f * Exp(-Tb * 20.f);
				}
				break;
			}
			case ESynthRecipe::Ability:
			{
				for (int32 k = 0; k < UE_ARRAY_COUNT(AbilityNotes); ++k)
				{
					const float Start = k * 0.08f;
					if (T < Start) continue;
					const float Tk = T - Start;
					V += Sin(TwoPi * AbilityNotes[k] * Tk) * Exp(-Tk * 6.f);
				}
				V *= 0.5f;
				break;
			}
			default:
				break;
			}
			S[i] = V;
		}

		// Normalize to a safe peak and fade the last few milliseconds, no click at the end.
		float Peak = 0.f;
		for (float V : S) Peak = FMath::Max(Peak, FMath::Abs(V));
		const float Gain = Peak > 1e-5f ? 0.9f / Peak : 0.f;
		const int32 Fade = FMath::Min(N, SampleRate / 200);
		for (int32 i = 0; i < N; ++i)
		{
			S[i] *= Gain;
			const int32 FromEnd = N - 1 - i;
			if (FromEnd < Fade) S[i] *= FromEnd / static_cast<float>(Fade);
		}
	}
}

// --- Voice mixer ---

FSuiVoiceMixer::FSuiVoiceMixer(int32 VoiceCount)
{
	Voices.SetNum(VoiceCount);
}

bool FSuiVoiceMixer::IsPlaying(int32 Voice, double Now) const
{
	return Voices.IsValidIndex(Voice) && Voices[Voice].End > Now;
}

int32 FSuiVoiceMixer::TryStart(const FSoundEntry& Sound, double DistanceMeters, double Now, double ClipSeconds)
{
	if (DistanceMeters > Sound.MaxDistance) { ++Skipped; return INDEX_NONE; }
	if (const double* Last = LastStart.Find(Sound.Key); Last && Now - *Last < Sound.MinInterval) { ++Skipped; return INDEX_NONE; }

	int32 Playing = 0, Free = INDEX_NONE, Oldest = INDEX_NONE;
	double OldestStart = TNumericLimits<double>::Max();
	for (int32 i = 0; i < Voices.Num(); ++i)
	{
		const FVoice& V = Voices[i];
		if (V.End <= Now)
		{
			if (Free == INDEX_NONE) Free = i;
			continue;
		}
		if (V.Key == Sound.Key) ++Playing;
		if (V.Start < OldestStart) { OldestStart = V.Start; Oldest = i; }
	}
	if (Playing >= Sound.MaxVoices) { ++Skipped; return INDEX_NONE; }
	const int32 Slot = Free != INDEX_NONE ? Free : Oldest;
	if (Slot == INDEX_NONE) { ++Skipped; return INDEX_NONE; }

	Voices[Slot] = FVoice{ Sound.Key, Now, Now + ClipSeconds };
	LastStart.Add(Sound.Key, Now);
	++Started;
	return Slot;
}

float FSuiVoiceMixer::NextPitch(const FSoundEntry& Sound)
{
	Random ^= Random << 13; Random ^= Random >> 17; Random ^= Random << 5;
	const float Jitter = ((Random & 0xFFFF) / 32767.5f - 1.f) * Sound.PitchJitter;
	return FMath::Max(0.1f, Sound.Pitch * (1.f + Jitter));
}

// --- Component ---

namespace
{
	const TCHAR* VolumeSection = TEXT("SUI.Audio");
	const TCHAR* VolumeKey = TEXT("MasterVolume");
	TOptional<float> GMasterVolume;
}

USuiAudioComponent::USuiAudioComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void USuiAudioComponent::Initialize(const FContentRegistry& InContent)
{
	Content = &InContent;
	SynthPcm.SetNum(static_cast<int32>(ESynthRecipe::Ability) + 1);
}

void USuiAudioComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	for (UAudioComponent* V : Voices)
	{
		if (V) V->Stop();
	}
	Super::EndPlay(Reason);
}

float USuiAudioComponent::GetMasterVolume()
{
	if (!GMasterVolume.IsSet())
	{
		float Saved = 0.8f;
		if (GConfig) GConfig->GetFloat(VolumeSection, VolumeKey, Saved, GGameUserSettingsIni);
		GMasterVolume = FMath::Clamp(Saved, 0.f, 1.f);
	}
	return GMasterVolume.GetValue();
}

void USuiAudioComponent::SetMasterVolume(float Volume)
{
	GMasterVolume = FMath::Clamp(Volume, 0.f, 1.f);
	if (GConfig)
	{
		GConfig->SetFloat(VolumeSection, VolumeKey, GMasterVolume.GetValue(), GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
}

const FEffectsCatalogDefinition* USuiAudioComponent::Catalog() const
{
	return Content ? Content->Find<FEffectsCatalogDefinition>(FEffectsCatalogDefinition::DefaultId) : nullptr;
}

void USuiAudioComponent::SetListenerFocus(TOptional<FVector> FocusMeters)
{
	ListenerFocus = FocusMeters;
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC) return;
	if (FocusMeters.IsSet())
	{
		const FRotator CameraRotation = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation() : FRotator::ZeroRotator;
		PC->SetAudioListenerOverride(nullptr, SUI::ToWorld(FocusMeters.GetValue()), CameraRotation);
	}
	else
	{
		PC->ClearAudioListenerOverride();
	}
}

bool USuiAudioComponent::ListenerPosition(FVector& OutMeters) const
{
	if (ListenerFocus.IsSet())
	{
		OutMeters = ListenerFocus.GetValue();
		return true;
	}
	const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC) return false;
	FVector Location, Front, Right;
	PC->GetAudioListenerPosition(Location, Front, Right);
	OutMeters = SUI::ToSim(Location);
	return true;
}

const TArray<uint8>& USuiAudioComponent::PcmFor(ESynthRecipe Recipe)
{
	if (SynthPcm.Num() <= static_cast<int32>(Recipe)) SynthPcm.SetNum(static_cast<int32>(Recipe) + 1);
	TArray<uint8>& Pcm = SynthPcm[static_cast<int32>(Recipe)];
	if (Pcm.Num() == 0 && Recipe != ESynthRecipe::None)
	{
		TArray<float> Samples;
		SuiProceduralAudio::Synthesize(Recipe, Samples);
		Pcm.SetNumUninitialized(Samples.Num() * sizeof(int16));
		int16* Out = reinterpret_cast<int16*>(Pcm.GetData());
		for (int32 i = 0; i < Samples.Num(); ++i) Out[i] = static_cast<int16>(FMath::Clamp(Samples[i], -1.f, 1.f) * 32767.f);
	}
	return Pcm;
}

UAudioComponent* USuiAudioComponent::Voice(int32 Index)
{
	AActor* Owner = GetOwner();
	if (!Owner || !GetWorld() || !GetWorld()->GetAudioDeviceRaw()) return nullptr; // no audio - tests, -nosound
	if (Voices.Num() < VoiceCount) Voices.SetNum(VoiceCount);
	if (!Voices[Index])
	{
		UAudioComponent* C = NewObject<UAudioComponent>(Owner);
		C->bAutoActivate = false;
		C->bAutoDestroy = false;
		C->bAllowSpatialization = true;
		C->bOverrideAttenuation = true;
		C->SetupAttachment(Owner->GetRootComponent());
		C->RegisterComponent();
		Voices[Index] = C;
	}
	return Voices[Index];
}

bool USuiAudioComponent::Play(FName Key, const FVector& PositionMeters, float VolumeScale)
{
	const FEffectsCatalogDefinition* C = Catalog();
	const FSoundEntry* Sound = C ? C->FindSound(Key) : nullptr;
	if (!Sound || GetMasterVolume() <= 0.f) return false;

	USoundBase* Asset = Sound->Sound.IsValid() ? Cast<USoundBase>(Sound->Sound.TryLoad()) : nullptr;
	if (!Asset && Sound->Synth == ESynthRecipe::None) return false;
	const double ClipSeconds = Asset ? Asset->GetDuration() : SuiProceduralAudio::Duration(Sound->Synth);

	FVector Listener;
	const double Distance = ListenerPosition(Listener) ? FVector::Distance(Listener, PositionMeters) : 0.0;
	const float Pitch = Mixer.NextPitch(*Sound);
	const int32 Slot = Mixer.TryStart(*Sound, Distance, FPlatformTime::Seconds(), ClipSeconds / Pitch);
	if (Slot == INDEX_NONE) return false;

	UAudioComponent* V = Voice(Slot);
	if (!V) return true; // decided and counted. Nothing to hear without an audio device
	if (!Asset)
	{
		const TArray<uint8>& Pcm = PcmFor(Sound->Synth);
		USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(this);
		Wave->SetSampleRate(SuiProceduralAudio::SampleRate);
		Wave->NumChannels = 1;
		Wave->Duration = SuiProceduralAudio::Duration(Sound->Synth);
		Wave->bLooping = false;
		Wave->QueueAudio(Pcm.GetData(), Pcm.Num());
		Asset = Wave;
	}
	FSoundAttenuationSettings& A = V->AttenuationOverrides;
	A.bAttenuate = true;
	A.bSpatialize = true;
	A.DistanceAlgorithm = EAttenuationDistanceModel::Logarithmic;
	A.AttenuationShape = EAttenuationShape::Sphere;
	const float MinDistance = FMath::Max(1.f, Sound->MaxDistance * 0.1f);
	A.AttenuationShapeExtents = FVector(SUI::ToWorld(MinDistance), 0.0, 0.0);
	A.FalloffDistance = SUI::ToWorld(Sound->MaxDistance - MinDistance);

	V->Stop();
	V->SetSound(Asset);
	V->SetWorldLocation(SUI::ToWorld(PositionMeters));
	V->SetVolumeMultiplier(Sound->Volume * VolumeScale * GetMasterVolume());
	V->SetPitchMultiplier(Pitch);
	V->Play();
	return true;
}
