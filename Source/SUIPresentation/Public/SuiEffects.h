#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "SimEvents.h"
#include "SuiEnums.h"
#include "SuiEffects.generated.h"

class UInstancedStaticMeshComponent;
class USuiAudioComponent;
class USuiGlowBatchComponent;
class FSimWorld;
struct FEffectsCatalogDefinition;
class FSimUnit;

/** Every battle effect, driven by simulation events: impacts, muzzle flashes, explosions, hyperspace, engine glows,
 *  laser bolts and shield bubbles. Looks come from the effects catalog. Everything draws as one instanced glow batch. */
UCLASS(ClassGroup = SUI)
class SUIPRESENTATION_API USuiEffectsComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	static constexpr int32 ParticleCapacity = 8192;
	static constexpr int32 BubbleCapacity = 256;
	/** Custom data floats per bubble instance: colour (3), hit direction in bubble space (3). */
	static constexpr int32 BubbleFloats = 6;

	USuiEffectsComponent();

	/** Without a glow batch, tests, effects still run, but nothing is drawn. Bubbles draw into InBubbles. */
	void Initialize(FSimWorld& InWorld, USuiGlowBatchComponent* InGlow, UInstancedStaticMeshComponent* InBubbles = nullptr);
	void Shutdown();

	/** Advances and draws every effect for this frame - world units. The camera keeps small flashes visible. */
	void Advance(float DeltaSeconds, const FVector& CameraPosition, const FVector& CameraUp, float InterpolationAlpha);

	/** Glow drawn for something outside the space battle, blaster bolts inside a ship, in world units. Queue before
	 *  Advance. */
	void QueueStreak(const FVector& WorldCentre, const FVector& WorldDirection, double LengthWorld, double WidthWorld, const FLinearColor& Color);
	void QueueFlash(const FVector& WorldPosition, double RadiusWorld, const FLinearColor& Color);
	/** The Niagara muzzle flash at hand-weapon size, attached to the interior root so it rides the ship. */
	void SpawnSmallArmsFlash(USceneComponent* Attach, const FVector& LocalPosition, const FVector& LocalDirection);
	void SpawnSmallArmsImpact(USceneComponent* Attach, const FVector& LocalPosition, const FVector& LocalNormal);

	/** Battle sounds go here, optional. */
	void SetAudio(USuiAudioComponent* InAudio) { Audio = InAudio; }

	/** Moves a ship's muzzle flash from the sim hardpoint to the barrel tip of its nearest drawn turret. Takes the shooter
	 *  and the sim muzzle, world cm, writes the new point and returns true when a turret was found. */
	using FMuzzleRelocator = TFunction<bool(FSimEntityId, const FVector&, FVector&)>;
	void SetMuzzleRelocator(FMuzzleRelocator In) { MuzzleRelocator = MoveTemp(In); }
	/** Finds the drawn actor of a unit, so a Niagara flash on a ship can be attached to it and fly with it. */
	using FUnitAnchor = TFunction<USceneComponent*(FSimEntityId)>;
	void SetUnitAnchor(FUnitAnchor In) { UnitAnchor = MoveTemp(In); }

	/** Plays a catalog effect at a point, sim metres. SubjectSize scales every layer, ship length for ships. */
	bool Play(FName Key, const FVector& PositionMeters, float SubjectSize, const FVector& InheritVelocity, bool bWithSound = false);
	/** The same on a unit: the effect rides it, so a moving ship never flies on through its own hit or muzzle flash. */
	bool PlayOn(FName Key, FSimEntityId UnitId, const FVector& PositionMeters, float SubjectSize, bool bWithSound = false);

	int32 ActiveParticles() const { return Count; }
	/** Where particle Index is drawn this frame, sim metres. For tests. */
	FVector DrawnParticlePosition(int32 Index, float Alpha) const;
	int32 ActiveBubbles() const { return BubbleCount; }
	/** Debug: lights every ship's shield bubble at a random point, console command sui.Debug.ShieldFlash. */
	void DebugFlashShields();

	/** For tests and tools: clears every live effect. */
	void ClearAll() { Count = 0; BubbleCount = 0; BayLooks.Reset(); }
	int32 LastDrawn() const { return Drawn; }

	static FName ExplosionKey(EShipClass ShipClass);
	static FName MuzzleKey(EDamageType Type);
	static FName FireSoundKey(EDamageType Type);

private:
	struct FParticle
	{
		FVector Position;  // metres
		FVector Velocity;  // metres/second
		FLinearColor Color;
		float StartSize, EndSize; // metres
		float Age, Life;
		float Thickness;
		EEffectShape Shape;
		FSimEntityId Rider; // set: Position and Velocity are in this unit's own frame and move with it
	};

	struct FBubble
	{
		FSimEntityId Unit;
		FVector HitLocal; // hit point in bubble space, unit-sphere coordinates
		FLinearColor Color;
		float Age, Life;
	};

	const FEffectsCatalogDefinition& Catalog() const;
	/** Each planetary shield dome's last hit, keyed by generator id. */
	struct FDomeFlash { FVector HitLocal = FVector::ZeroVector; float Age = 99.f; };
	TMap<uint32, FDomeFlash> DomeFlashes;
	FDelegateHandle DomeHandle;
	void HandleShieldDomeImpact(const FPlanetaryShieldImpactEvent& E);
	static FVector BubbleScale(const FSimUnit& Unit);
	void AddBubble(const FSimUnit& Unit, const FVector& HitPoint);
	void DrawBubbles(float Alpha);
	void PlaySound(FName Key, const FVector& PositionMeters);
	void AddParticle(EEffectShape Shape, const FVector& Position, const FVector& Velocity, const FLinearColor& Color, float StartSize, float EndSize, float Life, float Delay, float Thickness, FSimEntityId Rider = FSimEntityId::Invalid());
	bool PlayEffect(FName Key, const FVector& PositionMeters, float SubjectSize, const FVector& InheritVelocity, bool bWithSound, const FSimUnit* Rider);
	/** Where a unit is drawn this frame, between its last two sim steps. */
	static FTransform DrawnTransform(const FSimUnit& Unit, float Alpha);
	/** Spawns a Niagara system at a world point, attached to the unit's actor when it has one. */
	bool SpawnNiagaraOn(class UNiagaraSystem* System, FSimEntityId UnitId, const FVector& WorldCm, const FRotator& Rotation, float Scale);
	float Random01();
	FVector RandomInSphere();
	FLinearColor EngineColor(FName FactionId);
	void DrawShips(const FVector& CameraPosition, float Alpha);
	void DrawBolts(const FVector& CameraPosition, float Alpha);

	/** A ship's hangar bay mouth in the ship's own frame, found once per ship: where its entrance lights are drawn. */
	struct FBayLook
	{
		bool bHasBay = false;
		FVector Mouth = FVector::ZeroVector;
		FVector Normal = FVector::ZeroVector;
		FVector AxisU = FVector::ZeroVector;
		FVector AxisV = FVector::ZeroVector;
		FVector2D HalfSize = FVector2D::ZeroVector;
	};
	const FBayLook& BayLookFor(const FSimUnit& Unit);
	TMap<FSimEntityId, FBayLook> BayLooks;

	void HandleDamaged(const FUnitDamagedEvent& E);
	void HandleBodyImpact(const FProjectileBodyImpactEvent& E);
	void HandleWeaponFired(const FWeaponFiredEvent& E);
	void HandleDestroyed(const FUnitDestroyedEvent& E);
	void HandleHardpointDestroyed(const FHardpointDestroyedEvent& E);
	void HandleHyperspace(const FHyperspaceArrivalEvent& E);
	void HandleAbility(const FAbilityActivatedEvent& E);

	FSimWorld* SimWorld = nullptr; // owned by the simulation subsystem or a test
	UPROPERTY() TObjectPtr<USuiGlowBatchComponent> Glow;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> BubbleMesh;
	UPROPERTY() TObjectPtr<USuiAudioComponent> Audio;
	TArray<FBubble> Bubbles;
	int32 BubbleCount = 0;
	TArray<FTransform> BubbleTransforms;
	TArray<float> BubbleData;
	TArray<FParticle> Particles;
	int32 Count = 0;
	int32 Drawn = 0;
	int32 MuzzleFlashesThisFrame = 0;
	int32 NiagaraFlashesThisFrame = 0;
	int32 NiagaraImpactsThisFrame = 0;
	/** The camera this frame, Unreal world units: the heavy Niagara flashes are only spawned close to it. */
	FVector LastCameraWorld = FVector::ZeroVector;
	bool bHaveCamera = false;
	/** True when a world point, sim metres, is close enough to the camera for the full Niagara effect. */
	bool NearCameraForNiagara(const FVector& SimPoint) const;
	// Niagara effects from the Fab packs, loaded on first use. Null if a pack isn't there.
	bool bFxLoaded = false;
	TWeakObjectPtr<class UNiagaraSystem> MuzzleFlashFX;
	TWeakObjectPtr<class UNiagaraSystem> ImpactFX;
	TWeakObjectPtr<class UNiagaraSystem> ExplosionFX;
	void EnsureFxLoaded();
	uint32 Random = 0x9E3779B9u;
	double TimeSeconds = 0.0;
	TMap<FName, FLinearColor> EngineColors;
	TArray<FDelegateHandle> Handles;
	FMuzzleRelocator MuzzleRelocator;
	FUnitAnchor UnitAnchor;

	struct FQueuedGlow
	{
		FVector Centre;
		FVector Direction; // zero = a round flash
		double Length, Width;
		FLinearColor Color;
	};
	TArray<FQueuedGlow> QueuedGlow;
};
