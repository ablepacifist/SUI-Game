#include "SuiEffects.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "SuiAudio.h"
#include "SuiGlowBatch.h"
#include "SuiSimSubsystem.h"
#include "SuiUnits.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "NiagaraComponent.h"
#include "Engine/World.h"

namespace
{
	constexpr int32 MaxMuzzleFlashesPerFrame = 300;
	// Niagara effects cost more than the billboard, so only this many spawn per frame and only near the camera. The rest
	// use the billboard flash.
	constexpr int32 MaxNiagaraFlashesPerFrame = 4;
	constexpr int32 MaxNiagaraImpactsPerFrame = 4;
	// Further than this from the camera a flash is a few pixels and the billboard looks the same.
	constexpr double NiagaraRangeMeters = 800.0;
	// Fab muzzle flash, impact and explosion systems, if the packs are in the project.
	const TCHAR* MuzzleFxPath = TEXT("/Game/MuzzleFlash3D/FX/Futuristic/NS_MuzzleFlash_3_Futuristic.NS_MuzzleFlash_3_Futuristic");
	const TCHAR* ImpactFxPath = TEXT("/Game/Bullet_ImpactFX/FX/NS_Impact_Metal.NS_Impact_Metal");
	const TCHAR* ExplosionFxPath = TEXT("/Game/CarImpactFX/FX/NS_CarImpact_Large.NS_CarImpact_Large");
	/** Smallest flash radius as a fraction of its distance to the camera, a few pixels at 1080p. */
	constexpr double MinScreenRadius = 0.0025;
	/** Bolt glow brightness, HDR. */
	constexpr float BoltIntensity = 0.8f;

	float ShipLength(const FSimUnit* U) { return U && U->Definition ? U->Definition->LengthMeters : 30.f; }
}

USuiEffectsComponent::USuiEffectsComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void USuiEffectsComponent::Initialize(FSimWorld& InWorld, USuiGlowBatchComponent* InGlow, UInstancedStaticMeshComponent* InBubbles)
{
	SimWorld = &InWorld;
	Glow = InGlow;
	BubbleMesh = InBubbles;
	Particles.SetNumUninitialized(ParticleCapacity);
	Bubbles.SetNumUninitialized(BubbleCapacity);
	Count = 0;
	BubbleCount = 0;
	FSimEventBus& Ev = SimWorld->Events;
	Handles.Add(Ev.OnUnitDamaged.AddUObject(this, &USuiEffectsComponent::HandleDamaged));
	Handles.Add(Ev.OnProjectileBodyImpact.AddUObject(this, &USuiEffectsComponent::HandleBodyImpact));
	DomeHandle = Ev.OnPlanetaryShieldImpact.AddUObject(this, &USuiEffectsComponent::HandleShieldDomeImpact);
	Handles.Add(Ev.OnWeaponFired.AddUObject(this, &USuiEffectsComponent::HandleWeaponFired));
	Handles.Add(Ev.OnUnitDestroyed.AddUObject(this, &USuiEffectsComponent::HandleDestroyed));
	Handles.Add(Ev.OnHardpointDestroyed.AddUObject(this, &USuiEffectsComponent::HandleHardpointDestroyed));
	Handles.Add(Ev.OnHyperspaceArrival.AddUObject(this, &USuiEffectsComponent::HandleHyperspace));
	Handles.Add(Ev.OnAbilityActivated.AddUObject(this, &USuiEffectsComponent::HandleAbility));
}

void USuiEffectsComponent::Shutdown()
{
	if (!SimWorld) return;
	FSimEventBus& Ev = SimWorld->Events;
	Ev.OnUnitDamaged.Remove(Handles[0]);
	Ev.OnProjectileBodyImpact.Remove(Handles[1]);
	Ev.OnPlanetaryShieldImpact.Remove(DomeHandle);
	DomeFlashes.Reset();
	Ev.OnWeaponFired.Remove(Handles[2]);
	Ev.OnUnitDestroyed.Remove(Handles[3]);
	Ev.OnHardpointDestroyed.Remove(Handles[4]);
	Ev.OnHyperspaceArrival.Remove(Handles[5]);
	Ev.OnAbilityActivated.Remove(Handles[6]);
	Handles.Reset();
	SimWorld = nullptr;
}

const FEffectsCatalogDefinition& USuiEffectsComponent::Catalog() const
{
	static const FEffectsCatalogDefinition Empty;
	const FEffectsCatalogDefinition* C = SimWorld->Content.Find<FEffectsCatalogDefinition>(FEffectsCatalogDefinition::DefaultId);
	return C ? *C : Empty;
}

FName USuiEffectsComponent::ExplosionKey(EShipClass ShipClass)
{
	switch (ShipClass)
	{
	case EShipClass::Fighter:
	case EShipClass::Bomber:
	case EShipClass::Interceptor: return TEXT("explosion.small");
	case EShipClass::Corvette:
	case EShipClass::Frigate: return TEXT("explosion.medium");
	default: return TEXT("explosion.large");
	}
}

FName USuiEffectsComponent::FireSoundKey(EDamageType Type)
{
	switch (Type)
	{
	case EDamageType::LightLaser: return TEXT("laser.light");
	case EDamageType::Ion: return TEXT("ion");
	case EDamageType::Torpedo:
	case EDamageType::Explosive: return TEXT("torpedo");
	default: return TEXT("laser.heavy");
	}
}

void USuiEffectsComponent::PlaySound(FName Key, const FVector& PositionMeters)
{
	if (Audio && !Key.IsNone()) Audio->Play(Key, PositionMeters);
}

FName USuiEffectsComponent::MuzzleKey(EDamageType Type)
{
	switch (Type)
	{
	case EDamageType::LightLaser: return TEXT("muzzle.lightlaser");
	case EDamageType::Ion: return TEXT("muzzle.ion");
	case EDamageType::Torpedo:
	case EDamageType::Explosive: return TEXT("muzzle.torpedo");
	default: return TEXT("muzzle.laser");
	}
}

float USuiEffectsComponent::Random01()
{
	Random ^= Random << 13;
	Random ^= Random >> 17;
	Random ^= Random << 5;
	return (Random & 0xFFFFFFu) / 16777216.f;
}

FVector USuiEffectsComponent::RandomInSphere()
{
	FVector V;
	do { V = FVector(Random01() * 2.f - 1.f, Random01() * 2.f - 1.f, Random01() * 2.f - 1.f); } while (V.SizeSquared() > 1.0);
	return V;
}

FLinearColor USuiEffectsComponent::EngineColor(FName FactionId)
{
	if (const FLinearColor* Found = EngineColors.Find(FactionId)) return *Found;
	const FEffectsCatalogDefinition& C = Catalog();
	const FEffectEntry* E = C.FindEffect(FName(*(FString(TEXT("engine.")) + FactionId.ToString())));
	if (!E) E = C.FindEffect(TEXT("engine"));
	const FLinearColor Color = E && E->Layers.Num() > 0 ? E->Layers[0].Color : FLinearColor(2.4f, 2.6f, 3.f);
	EngineColors.Add(FactionId, Color);
	return Color;
}

// --- Events ---

void USuiEffectsComponent::HandleDamaged(const FUnitDamagedEvent& E)
{
	if (E.HitPoint.IsZero()) return; // damage with no impact point
	const FSimUnit* Unit = SimWorld->FindUnit(E.TargetId);
	const float Size = FMath::Clamp(ShipLength(Unit) * 0.05f, 2.f, 40.f);
	PlayOn(E.bShieldHit ? FName(TEXT("hit.shield")) : FName(TEXT("hit.hull")), E.TargetId, E.HitPoint, Size);
	if (E.bShieldHit && Unit) AddBubble(*Unit, E.HitPoint);
	PlaySound(E.bShieldHit ? FName(TEXT("hit.shield")) : FName(TEXT("hit.hull")), E.HitPoint);
}

void USuiEffectsComponent::EnsureFxLoaded()
{
	if (bFxLoaded) return;
	bFxLoaded = true;
	MuzzleFlashFX = LoadObject<UNiagaraSystem>(nullptr, MuzzleFxPath);
	ImpactFX = LoadObject<UNiagaraSystem>(nullptr, ImpactFxPath);
	ExplosionFX = LoadObject<UNiagaraSystem>(nullptr, ExplosionFxPath);
}

void USuiEffectsComponent::HandleBodyImpact(const FProjectileBodyImpactEvent& E)
{
	Play(TEXT("hit.planet"), E.Point, 10.f, FVector::ZeroVector);
	EnsureFxLoaded();
	if (NiagaraImpactsThisFrame < MaxNiagaraImpactsPerFrame && ImpactFX.IsValid() && GetWorld() && NearCameraForNiagara(E.Point))
	{
		if (UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), ImpactFX.Get(), SUI::ToWorld(E.Point),
			FRotator::ZeroRotator, FVector(6.f), true, true, ENCPoolMethod::AutoRelease))
		{
			++NiagaraImpactsThisFrame;
		}
	}
}

void USuiEffectsComponent::HandleShieldDomeImpact(const FPlanetaryShieldImpactEvent& E)
{
	// The dome lights up where it was hit, with the shield hit flash and sound.
	for (const FSimWorld::FPlanetaryShield& Shield : SimWorld->GetPlanetaryShields())
	{
		if (Shield.GeneratorId != E.GeneratorId) continue;
		FDomeFlash& F = DomeFlashes.FindOrAdd(E.GeneratorId.Value);
		F.HitLocal = (E.Point - Shield.Center) / (Shield.Radius * 2.0);
		F.Age = 0.f;
		break;
	}
	Play(TEXT("hit.shield"), E.Point, 30.f, FVector::ZeroVector);
	PlaySound(TEXT("hit.shield"), E.Point);
}

void USuiEffectsComponent::HandleWeaponFired(const FWeaponFiredEvent& E)
{
	const FWeaponDefinition* Weapon = SimWorld->Content.Find<FWeaponDefinition>(E.WeaponId);
	const EDamageType Type = Weapon && Weapon->ProjectileDefinition ? Weapon->ProjectileDefinition->DamageType : EDamageType::Laser;
	// Move the flash to the barrel tip of the nearest drawn turret, or keep the sim point if there's none.
	FVector Muzzle = E.Muzzle;
	if (MuzzleRelocator)
	{
		FVector Relocated;
		if (MuzzleRelocator(E.ShooterId, SUI::ToWorld(E.Muzzle), Relocated)) Muzzle = SUI::ToSim(Relocated);
	}
	const float Size = Type == EDamageType::LightLaser ? 4.f : Type == EDamageType::Torpedo ? 10.f : 14.f;
	// The Niagara flash near the camera, otherwise the billboard.
	EnsureFxLoaded();
	bool bNiagara = false;
	if (NiagaraFlashesThisFrame < MaxNiagaraFlashesPerFrame && MuzzleFlashFX.IsValid() && GetWorld() && NearCameraForNiagara(Muzzle))
	{
		const FVector Direction = E.Direction.GetSafeNormal();
		const FRotator Rotation = Direction.IsNearlyZero() ? FRotator::ZeroRotator : Direction.Rotation();
		// The flash is made for hand weapons. Turbolasers need a much bigger one.
		const float FlashScale = FMath::Max(Size, 6.f) * 4.0f;
		if (SpawnNiagaraOn(MuzzleFlashFX.Get(), E.ShooterId, SUI::ToWorld(Muzzle), Rotation, FlashScale))
		{
			++NiagaraFlashesThisFrame;
			bNiagara = true;
		}
	}
	if (!bNiagara && MuzzleFlashesThisFrame < MaxMuzzleFlashesPerFrame)
	{
		++MuzzleFlashesThisFrame;
		const FName Key = Weapon && !Weapon->MuzzleVfxKey.IsNone() ? Weapon->MuzzleVfxKey : MuzzleKey(Type);
		PlayOn(Key, E.ShooterId, Muzzle, Size);
	}
	PlaySound(Weapon && !Weapon->FireSoundKey.IsNone() ? Weapon->FireSoundKey : FireSoundKey(Type), Muzzle);
}

void USuiEffectsComponent::HandleDestroyed(const FUnitDestroyedEvent& E)
{
	const FSimUnit* Unit = SimWorld->FindUnit(E.EntityId);
	if (!Unit || !Unit->Definition) return;
	Play(ExplosionKey(Unit->Definition->ShipClass), Unit->Position, ShipLength(Unit), Unit->GetVelocity(), /*bWithSound*/ true);
	// Niagara explosion scaled to the ship. Deaths are rare, so no cap.
	EnsureFxLoaded();
	if (ExplosionFX.IsValid() && GetWorld())
	{
		UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), ExplosionFX.Get(), SUI::ToWorld(Unit->Position),
			FRotator::ZeroRotator, FVector(FMath::Max(ShipLength(Unit) * 0.5f, 20.f)), true, true, ENCPoolMethod::AutoRelease);
	}
}

void USuiEffectsComponent::HandleHardpointDestroyed(const FHardpointDestroyedEvent& E)
{
	const FSimUnit* Unit = SimWorld->FindUnit(E.EntityId);
	const FSimHardpoint* Hardpoint = Unit ? Unit->FindHardpoint(E.SlotId) : nullptr;
	if (Hardpoint) PlayOn(TEXT("hardpoint.destroyed"), E.EntityId, Unit->GetHardpointWorldPosition(*Hardpoint), ShipLength(Unit), /*bWithSound*/ true);
}

void USuiEffectsComponent::HandleHyperspace(const FHyperspaceArrivalEvent& E)
{
	// The streak is drawn every frame while in hyperspace. The flash marks where the ship joins or leaves normal space.
	if (E.bLeaving)
	{
		if (!E.bCompleted) Play(TEXT("hyperspace.arrival"), E.From, ShipLength(SimWorld->FindUnit(E.EntityId)), FVector::ZeroVector, /*bWithSound*/ true);
		return;
	}
	if (!E.bCompleted) return;
	Play(TEXT("hyperspace.arrival"), E.To, ShipLength(SimWorld->FindUnit(E.EntityId)), FVector::ZeroVector, /*bWithSound*/ true);
}

void USuiEffectsComponent::HandleAbility(const FAbilityActivatedEvent& E)
{
	const FSimUnit* Unit = SimWorld->FindUnit(E.CasterId);
	if (!Unit) return;
	const FAbilityDefinition* Ability = SimWorld->Content.Find<FAbilityDefinition>(E.AbilityId);
	const FName Key = Ability && !Ability->VfxKey.IsNone() && Catalog().FindEffect(Ability->VfxKey) ? Ability->VfxKey : FName(TEXT("ability.default"));
	const float Height = Unit->Definition ? Unit->Definition->HeightMeters : 10.f;
	const FVector At = Unit->Position + Unit->Up() * Height; // above the hull, so the burst doesn't hide the ship
	Play(Key, At, ShipLength(Unit), Unit->GetVelocity());
	PlaySound(Ability && !Ability->ActivationSoundKey.IsNone() ? Ability->ActivationSoundKey : FName(TEXT("ability")), At);
}

// --- Spawning ---

bool USuiEffectsComponent::Play(FName Key, const FVector& PositionMeters, float SubjectSize, const FVector& InheritVelocity, bool bWithSound)
{
	return PlayEffect(Key, PositionMeters, SubjectSize, InheritVelocity, bWithSound, nullptr);
}

bool USuiEffectsComponent::PlayOn(FName Key, FSimEntityId UnitId, const FVector& PositionMeters, float SubjectSize, bool bWithSound)
{
	const FSimUnit* Unit = SimWorld ? SimWorld->FindUnit(UnitId) : nullptr;
	return PlayEffect(Key, PositionMeters, SubjectSize, FVector::ZeroVector, bWithSound, Unit && Unit->IsAlive() ? Unit : nullptr);
}

FVector USuiEffectsComponent::DrawnParticlePosition(int32 Index, float Alpha) const
{
	if (!Particles.IsValidIndex(Index) || Index >= Count) return FVector::ZeroVector;
	const FParticle& P = Particles[Index];
	const FSimUnit* Rider = P.Rider.IsValid() && SimWorld ? SimWorld->FindUnit(P.Rider) : nullptr;
	return Rider ? DrawnTransform(*Rider, Alpha).TransformPosition(P.Position) : P.Position;
}

FTransform USuiEffectsComponent::DrawnTransform(const FSimUnit& Unit, float Alpha)
{
	return FTransform(FQuat::Slerp(Unit.PreviousRotation, Unit.Rotation, Alpha).GetNormalized(), FMath::Lerp(Unit.PreviousPosition, Unit.Position, static_cast<double>(Alpha)));
}

bool USuiEffectsComponent::SpawnNiagaraOn(UNiagaraSystem* System, FSimEntityId UnitId, const FVector& WorldCm, const FRotator& Rotation, float Scale)
{
	if (System == nullptr || GetWorld() == nullptr) return false;
	if (USceneComponent* Anchor = UnitAnchor ? UnitAnchor(UnitId) : nullptr)
	{
		return UNiagaraFunctionLibrary::SpawnSystemAttached(System, Anchor, NAME_None, WorldCm, Rotation, FVector(Scale), EAttachLocation::KeepWorldPosition,
			/*bAutoDestroy*/ true, ENCPoolMethod::AutoRelease) != nullptr;
	}
	return UNiagaraFunctionLibrary::SpawnSystemAtLocation(GetWorld(), System, WorldCm, Rotation, FVector(Scale), true, true, ENCPoolMethod::AutoRelease) != nullptr;
}

bool USuiEffectsComponent::PlayEffect(FName Key, const FVector& PositionMeters, float SubjectSize, const FVector& InheritVelocity, bool bWithSound, const FSimUnit* Rider)
{
	const FEffectEntry* Effect = Catalog().FindEffect(Key);
	if (!Effect) return false;
	for (const FEffectLayer& Layer : Effect->Layers)
	{
		if (Layer.Duration <= 0.f) continue; // colour-only entries, engines
		const int32 Copies = FMath::Max(1, Layer.Count);
		for (int32 c = 0; c < Copies; ++c)
		{
			const FVector At = PositionMeters + (Layer.Scatter > 0.f ? RandomInSphere() * (Layer.Scatter * SubjectSize) : FVector::ZeroVector);
			FVector Velocity = InheritVelocity * 0.4;
			float Life = Layer.Duration;
			if (Layer.Shape == EEffectShape::Sparks)
			{
				FVector Direction = RandomInSphere();
				if (Direction.SizeSquared() < 1e-4) Direction = FVector::UpVector;
				Velocity += Direction.GetSafeNormal() * (Layer.Speed * SubjectSize * (0.45f + 0.55f * Random01()));
				Life *= 0.6f + 0.4f * Random01();
			}
			else if (Copies > 1)
			{
				Life *= 0.75f + 0.5f * Random01();
			}
			const float Delay = Layer.Delay + (Copies > 1 && Layer.Shape != EEffectShape::Sparks ? Random01() * Layer.Duration * 0.6f : 0.f);
			if (Rider)
			{
				// Kept in the unit's own frame from here on, where the ship's motion doesn't move it.
				AddParticle(Layer.Shape, Rider->Rotation.UnrotateVector(At - Rider->Position), Rider->Rotation.UnrotateVector(Velocity), Layer.Color,
					Layer.StartSize * SubjectSize, Layer.EndSize * SubjectSize, Life, Delay, Layer.Thickness, Rider->Id);
				continue;
			}
			AddParticle(Layer.Shape, At, Velocity, Layer.Color, Layer.StartSize * SubjectSize, Layer.EndSize * SubjectSize, Life, Delay, Layer.Thickness);
		}
	}
	if (bWithSound) PlaySound(Effect->SoundKey, PositionMeters);
	return true;
}

void USuiEffectsComponent::AddParticle(EEffectShape Shape, const FVector& Position, const FVector& Velocity, const FLinearColor& Color, float StartSize, float EndSize, float Life, float Delay, float Thickness, FSimEntityId Rider)
{
	if (Count >= ParticleCapacity)
	{
		// Full: replace a random slot.
		const int32 Victim = static_cast<int32>(Random01() * ParticleCapacity) % ParticleCapacity;
		Particles[Victim] = Particles[--Count];
	}
	Particles[Count++] = FParticle{ Position, Velocity, FLinearColor(Color.R, Color.G, Color.B, 1.f), StartSize, EndSize, -Delay, FMath::Max(0.01f, Life), Thickness, Shape, Rider };
}

// --- Per frame ---

bool USuiEffectsComponent::NearCameraForNiagara(const FVector& SimPoint) const
{
	return bHaveCamera && FVector::DistSquared(SUI::ToWorld(SimPoint), LastCameraWorld) <= FMath::Square(SUI::ToWorld(FVector(NiagaraRangeMeters, 0.0, 0.0)).X);
}

void USuiEffectsComponent::Advance(float DeltaTime, const FVector& CameraPosition, const FVector& CameraUp, float Alpha)
{
	if (!SimWorld) return;
	LastCameraWorld = CameraPosition;
	bHaveCamera = true;
	MuzzleFlashesThisFrame = 0;
	NiagaraFlashesThisFrame = 0;
	NiagaraImpactsThisFrame = 0;
	TimeSeconds += DeltaTime;

	// Age and move particles, dropping finished ones, swap with the last.
	for (int32 i = Count - 1; i >= 0; --i)
	{
		FParticle& P = Particles[i];
		P.Age += DeltaTime;
		const FSimUnit* Rider = P.Rider.IsValid() ? SimWorld->FindUnit(P.Rider) : nullptr;
		if (P.Age >= P.Life || (P.Rider.IsValid() && (Rider == nullptr || !Rider->IsAlive()))) // a flash on a ship goes with it
		{
			Particles[i] = Particles[--Count];
			continue;
		}
		if (P.Age < 0.f) continue; // a delayed layer, not born yet
		P.Position += P.Velocity * DeltaTime;
		if (P.Shape == EEffectShape::Sparks) P.Velocity *= FMath::Max(0.f, 1.f - 1.2f * DeltaTime);
	}
	// Shield bubbles: one per ship, gone when it fades or the ship dies.
	for (int32 i = BubbleCount - 1; i >= 0; --i)
	{
		FBubble& B = Bubbles[i];
		B.Age += DeltaTime;
		const FSimUnit* Other = SimWorld->FindUnit(B.Unit);
		if (B.Age >= B.Life || !Other || !Other->IsAlive()) Bubbles[i] = Bubbles[--BubbleCount];
	}
	for (auto& Pair : DomeFlashes) Pair.Value.Age += DeltaTime;
	if (!Glow) return; // headless: effects run but nothing is drawn

	Glow->Begin();

	for (int32 i = 0; i < Count; ++i)
	{
		const FParticle& P = Particles[i];
		if (P.Age < 0.f) continue;
		const float T = P.Age / P.Life;
		const float Grow = 1.f - (1.f - T) * (1.f - T); // fast, then easing out
		double Size = FMath::Lerp(P.StartSize, P.EndSize, Grow);
		FVector SimPosition = P.Position, SimVelocity = P.Velocity;
		if (const FSimUnit* Rider = P.Rider.IsValid() ? SimWorld->FindUnit(P.Rider) : nullptr)
		{
			const FTransform RiderTransform = DrawnTransform(*Rider, Alpha);
			SimPosition = RiderTransform.TransformPosition(P.Position);
			SimVelocity = RiderTransform.TransformVector(P.Velocity);
		}
		const FVector World = SUI::ToWorld(SimPosition);
		const float Fade = 1.f - T;
		switch (P.Shape)
		{
		case EEffectShape::Ring:
			Glow->AddBillboard(World, CameraPosition, CameraUp, SUI::ToWorld(Size), P.Color * Fade, USuiGlowBatchComponent::ShapeRing, P.Thickness);
			break;
		case EEffectShape::Sparks:
		case EEffectShape::Streak:
		{
			const double Speed = SimVelocity.Size();
			Glow->AddStreak(World, SimVelocity, SUI::ToWorld(Size + Speed * 0.12), SUI::ToWorld(Size * 0.35), CameraPosition, P.Color * (Fade * Fade));
			break;
		}
		default:
			// Small flashes - impacts, muzzle flashes - keep a minimum size on screen.
			Size = FMath::Max(Size, SUI::ToSim(FVector::Distance(World, CameraPosition)) * MinScreenRadius);
			Glow->AddBillboard(World, CameraPosition, CameraUp, SUI::ToWorld(Size), P.Color * (Fade * FMath::Sqrt(Fade)), USuiGlowBatchComponent::ShapeFlash);
			break;
		}
	}

	DrawShips(CameraPosition, Alpha);
	DrawBolts(CameraPosition, Alpha);
	for (const FQueuedGlow& Q : QueuedGlow)
	{
		if (Q.Direction.IsNearlyZero()) Glow->AddBillboard(Q.Centre, CameraPosition, CameraUp, Q.Width, Q.Color, USuiGlowBatchComponent::ShapeFlash);
		else Glow->AddStreak(Q.Centre, Q.Direction, Q.Length, Q.Width, CameraPosition, Q.Color);
	}
	QueuedGlow.Reset();
	Drawn = Glow->Num();
	Glow->Commit();
	DrawBubbles(Alpha);
}

FVector USuiEffectsComponent::BubbleScale(const FSimUnit& Unit)
{
	// An ellipsoid around the hull, the unit sphere is 1 m across.
	const FShipDefinition* ShipDefinition = Unit.Definition;
	const float Length = ShipDefinition ? ShipDefinition->LengthMeters : 30.f;
	const float Width = ShipDefinition ? ShipDefinition->WidthMeters : 15.f;
	const float Height = ShipDefinition ? ShipDefinition->HeightMeters : 10.f;
	const float Pad = Length * 0.12f;
	return FVector(Length + Pad, Width + Pad, Height + Pad) * 1.15;
}

void USuiEffectsComponent::AddBubble(const FSimUnit& Unit, const FVector& HitPoint)
{
	// One bubble per ship: a new hit restarts it and moves the bright spot.
	int32 Slot = INDEX_NONE;
	for (int32 i = 0; i < BubbleCount; ++i)
	{
		if (Bubbles[i].Unit == Unit.Id) { Slot = i; break; }
	}
	if (Slot == INDEX_NONE)
	{
		if (BubbleCount >= BubbleCapacity) return;
		Slot = BubbleCount++;
	}
	const FEffectEntry* Effect = Catalog().FindEffect(TEXT("hit.shield"));
	const FLinearColor C = Effect && Effect->Layers.Num() > 0 ? Effect->Layers[0].Color : FLinearColor(1.f, 2.f, 3.f);
	const FVector Local = Unit.Rotation.UnrotateVector(HitPoint - Unit.Position) / BubbleScale(Unit);
	Bubbles[Slot] = FBubble{ Unit.Id, Local, FLinearColor(C.R, C.G, C.B, 1.f), 0.f, 0.6f };
}

void USuiEffectsComponent::DebugFlashShields()
{
	for (const FSimUnit* Unit : SimWorld->GetUnits())
	{
		if (!Unit->IsAlive() || !Unit->Definition) continue;
		AddBubble(*Unit, Unit->Position + Unit->Rotation.RotateVector(RandomInSphere().GetSafeNormal() * Unit->Definition->LengthMeters * 0.5));
	}
}

void USuiEffectsComponent::DrawBubbles(float Alpha)
{
	if (!BubbleMesh) return;
	BubbleTransforms.Reset();
	BubbleData.Reset();
	for (int32 i = 0; i < BubbleCount; ++i)
	{
		const FBubble& B = Bubbles[i];
		const FSimUnit* Other = SimWorld->FindUnit(B.Unit);
		if (!Other) continue;
		const FVector Position = FMath::Lerp(Other->PreviousPosition, Other->Position, static_cast<double>(Alpha));
		const FQuat Rotation = FQuat::Slerp(Other->PreviousRotation, Other->Rotation, Alpha);
		BubbleTransforms.Add(FTransform(Rotation, SUI::ToWorld(Position), BubbleScale(*Other)));
		const float Fade = 1.f - B.Age / B.Life;
		const FLinearColor C = B.Color * (Fade * Fade);
		BubbleData.Append({ C.R, C.G, C.B, static_cast<float>(B.HitLocal.X), static_cast<float>(B.HitLocal.Y), static_cast<float>(B.HitLocal.Z) });
	}
	// Planetary shield domes: faint all the time, flaring where the last shot hit.
	{
		const FEffectEntry* Effect = Catalog().FindEffect(TEXT("hit.shield"));
		const FLinearColor Base = Effect && Effect->Layers.Num() > 0 ? Effect->Layers[0].Color : FLinearColor(1.f, 2.f, 3.f);
		for (const FSimWorld::FPlanetaryShield& Shield : SimWorld->GetPlanetaryShields())
		{
			const FDomeFlash* F = DomeFlashes.Find(Shield.GeneratorId.Value);
			const float Fade = F ? FMath::Max(0.f, 1.f - F->Age / 0.8f) : 0.f;
			const FLinearColor C = Base * (0.12f + 0.88f * Fade * Fade);
			const FVector Hit = F ? F->HitLocal : FVector(0.0, 0.0, 0.5);
			BubbleTransforms.Add(FTransform(FQuat::Identity, SUI::ToWorld(Shield.Center), FVector(Shield.Radius * 2.0)));
			BubbleData.Append({ C.R, C.G, C.B, static_cast<float>(Hit.X), static_cast<float>(Hit.Y), static_cast<float>(Hit.Z) });
		}
	}
	BubbleMesh->ClearInstances();
	if (BubbleTransforms.Num() > 0)
	{
		BubbleMesh->AddInstances(BubbleTransforms, false, true, false);
		for (int32 i = 0; i < BubbleTransforms.Num(); ++i)
		{
			BubbleMesh->SetCustomData(i, TArrayView<const float>(&BubbleData[i * BubbleFloats], BubbleFloats), false);
		}
	}
	BubbleMesh->MarkRenderStateDirty();
}

const USuiEffectsComponent::FBayLook& USuiEffectsComponent::BayLookFor(const FSimUnit& Unit)
{
	if (const FBayLook* Known = BayLooks.Find(Unit.Id)) return *Known;
	FBayLook Look;
	FResolvedBay Bay;
	// Entrance lights only where the bay was placed from the ship's model, an authored hangarBay.
	if (Unit.Definition && Unit.Definition->HangarBay.IsSet() && SimWorld->ResolveBay(Unit, Bay))
	{
		Look.bHasBay = true;
		Look.Mouth = Unit.InverseTransformPoint(Bay.Mouth.Center);
		Look.Normal = Unit.InverseTransformDirection(Bay.Mouth.Normal);
		Look.AxisU = Unit.InverseTransformDirection(Bay.Mouth.TangentU);
		Look.AxisV = Unit.InverseTransformDirection(Bay.Mouth.TangentV);
		Look.HalfSize = Bay.Mouth.HalfSize;
	}
	return BayLooks.Add(Unit.Id, Look);
}

void USuiEffectsComponent::DrawShips(const FVector& CameraPosition, float Alpha)
{
	// Engine glows - by speed. Flickering with the engines destroyed - and hyperspace streaks.
	const FEffectEntry* Hyper = Catalog().FindEffect(TEXT("hyperspace.streak"));
	const FLinearColor HyperColor = Hyper && Hyper->Layers.Num() > 0 ? Hyper->Layers[0].Color : FLinearColor(4.f, 5.f, 6.f);
	int32 Index = 0;
	for (const FSimUnit* Unit : SimWorld->GetUnits())
	{
		++Index;
		if (!Unit->IsAlive() || !Unit->Definition) continue;
		const float Length = Unit->Definition->LengthMeters;
		const FVector Position = FMath::Lerp(Unit->PreviousPosition, Unit->Position, static_cast<double>(Alpha));
		const FVector World = SUI::ToWorld(Position);

		if (Unit->ArrivalPhase == EArrivalPhase::InHyperspace)
		{
			const FVector V = (Unit->Position - Unit->PreviousPosition) / FSimClock::DeltaTime; // moved by the reinforcement system
			const double Speed = V.Size();
			if (Speed > 1.0)
			{
				const double Streak = FMath::Max(Length * 3.0, Speed * 0.35);
				Glow->AddStreak(SUI::ToWorld(Position - V / Speed * (Streak * 0.5)), V, SUI::ToWorld(Streak), SUI::ToWorld(FMath::Max(4.0, Length * 0.25)), CameraPosition, HyperColor);
			}
			continue;
		}

		const bool bSmall = SuiSim::IsSmallCraft(Unit->Definition->ShipClass);
		if (!bSmall)
		{
			// Hangar entrance lights: a lit frame and a faint field across the bay door, the same rectangle the physics uses.
			const FBayLook& Bay = BayLookFor(*Unit);
			if (Bay.bHasBay)
			{
				const FQuat ShipRotation = FQuat::Slerp(Unit->PreviousRotation, Unit->Rotation, Alpha);
				const FVector Centre = SUI::ToWorld(Position + ShipRotation.RotateVector(Bay.Mouth + Bay.Normal * 0.5));
				const FVector AxisU = ShipRotation.RotateVector(Bay.AxisU), AxisV = ShipRotation.RotateVector(Bay.AxisV);
				const float Pulse = 0.85f + 0.15f * FMath::Sin(static_cast<float>(TimeSeconds) * 2.f + Index);
				const FLinearColor Field(0.35f, 0.75f, 1.6f);
				Glow->AddCard(Centre, AxisU, AxisV, SUI::ToWorld(Bay.HalfSize.X), SUI::ToWorld(Bay.HalfSize.Y), CameraPosition, Field * (1.6f * Pulse), USuiGlowBatchComponent::ShapeRing, 0.14f);
				Glow->AddCard(Centre, AxisU, AxisV, SUI::ToWorld(Bay.HalfSize.X), SUI::ToWorld(Bay.HalfSize.Y), CameraPosition, Field * (0.22f * Pulse), USuiGlowBatchComponent::ShapeFlash);
			}
		}

		const float Throttle = FMath::Clamp(Unit->Motor.GetCurrentSpeed() / FMath::Max(1.f, Unit->Definition->MaxSpeed), 0.f, 1.f);
		if (Throttle < 0.02f) continue;
		float Brightness = 0.35f + 0.65f * Throttle;
		if (!Unit->AreEnginesFunctional()) Brightness *= 0.25f + 0.25f * FMath::Sin(static_cast<float>(TimeSeconds) * 23.f + Index);
		const double Width = FMath::Max(Length * (bSmall ? 0.28 : 0.14), SUI::ToSim(FVector::Distance(World, CameraPosition)) * MinScreenRadius);
		const double Plume = Width * (1.2 + 2.5 * Throttle);
		const FQuat Rotation = FQuat::Slerp(Unit->PreviousRotation, Unit->Rotation, Alpha);
		const FVector Back = -Rotation.GetForwardVector();
		const FVector Stern = Position + Back * (Length * 0.5);
		Glow->AddStreak(SUI::ToWorld(Stern + Back * (Plume * 0.4)), Back, SUI::ToWorld(Plume), SUI::ToWorld(Width), CameraPosition, EngineColor(Unit->FactionId) * Brightness);
	}
}

void USuiEffectsComponent::QueueStreak(const FVector& WorldCentre, const FVector& WorldDirection, double LengthWorld, double WidthWorld, const FLinearColor& Color)
{
	if (QueuedGlow.Num() < 512) QueuedGlow.Add({ WorldCentre, WorldDirection.GetSafeNormal(), LengthWorld, WidthWorld, Color });
}

void USuiEffectsComponent::QueueFlash(const FVector& WorldPosition, double RadiusWorld, const FLinearColor& Color)
{
	if (QueuedGlow.Num() < 512) QueuedGlow.Add({ WorldPosition, FVector::ZeroVector, RadiusWorld, RadiusWorld, Color });
}

void USuiEffectsComponent::SpawnSmallArmsFlash(USceneComponent* Attach, const FVector& LocalPosition, const FVector& LocalDirection)
{
	EnsureFxLoaded();
	if (!MuzzleFlashFX.IsValid() || !Attach || NiagaraFlashesThisFrame >= MaxNiagaraFlashesPerFrame) return;
	const FVector Direction = LocalDirection.GetSafeNormal();
	// Attached to the interior root so the flash rides the ship.
	if (UNiagaraFunctionLibrary::SpawnSystemAttached(MuzzleFlashFX.Get(), Attach, NAME_None, LocalPosition,
		Direction.IsNearlyZero() ? FRotator::ZeroRotator : Direction.Rotation(), EAttachLocation::KeepRelativeOffset,
		/*bAutoDestroy*/ true, /*bAutoActivate*/ true, ENCPoolMethod::AutoRelease))
	{
		++NiagaraFlashesThisFrame;
	}
}

void USuiEffectsComponent::SpawnSmallArmsImpact(USceneComponent* Attach, const FVector& LocalPosition, const FVector& LocalNormal)
{
	EnsureFxLoaded();
	if (!ImpactFX.IsValid() || !Attach || NiagaraImpactsThisFrame >= MaxNiagaraImpactsPerFrame) return;
	const FVector N = LocalNormal.GetSafeNormal();
	// Attached to the interior root so the spark rides the ship.
	if (UNiagaraFunctionLibrary::SpawnSystemAttached(ImpactFX.Get(), Attach, NAME_None, LocalPosition,
		N.IsNearlyZero() ? FRotator::ZeroRotator : N.Rotation(), EAttachLocation::KeepRelativeOffset,
		/*bAutoDestroy*/ true, /*bAutoActivate*/ true, ENCPoolMethod::AutoRelease))
	{
		++NiagaraImpactsThisFrame;
	}
}

void USuiEffectsComponent::DrawBolts(const FVector& CameraPosition, float Alpha)
{
	// Laser bolts: glow streaks from the projectile visuals, never thinner than a few pixels.
	const FSimWorld& World = *SimWorld;
	static const FProjectileVisualCatalogDefinition EmptyCatalog;
	const FProjectileVisualCatalogDefinition* Looks = World.Content.Find<FProjectileVisualCatalogDefinition>(FProjectileVisualCatalogDefinition::DefaultId);
	if (!Looks) Looks = &EmptyCatalog;
	for (const FSimProjectile& Projectile : World.Projectiles.GetActive())
	{
		const FProjectileVisualEntry& Look = Looks->Find(Projectile.Definition->VisualKey);
		const FVector Position = SUI::ToWorld(FMath::Lerp(Projectile.PreviousPosition, Projectile.Position, static_cast<double>(Alpha)));
		const double MinWidth = SUI::ToSim(FVector::Distance(Position, CameraPosition)) * MinScreenRadius * 0.6;
		const double Width = FMath::Max(static_cast<double>(Look.WidthMeters) * 2.0, MinWidth);
		const double Length = FMath::Max(static_cast<double>(Look.LengthMeters), Width * 4.0);
		// The bolt's tip is the shot itself and the glow trails behind it, so a shot about to hit never pokes into the hull.
		const FVector Back = -Projectile.Velocity.GetSafeNormal();
		Glow->AddStreak(Position + Back * SUI::ToWorld(Length * 0.5), Projectile.Velocity, SUI::ToWorld(Length), SUI::ToWorld(Width), CameraPosition, Look.Color * (BoltIntensity * 4.f));
	}
}
