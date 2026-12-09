#include "SimUnit.h"
#include "SimSquadron.h"
#include "SimTurret.h"
#include "SimWorld.h"

FSimUnit::FSimUnit(FSimWorld& InWorld)
	: World(InWorld), Motor(*this), Navigator(*this), Abilities(*this)
{
}

FSimUnit::~FSimUnit() = default;

void FSimUnit::Initialize(FSimEntityId InId, const FShipDefinition& InDefinition, FName InFactionId, const FVector& InPosition, const FQuat& InRotation)
{
	Id = InId;
	Definition = &InDefinition;
	CachedBoundingRadius = -1.f; // worked out again on first use
	FactionId = InFactionId;
	Position = PreviousPosition = InPosition;
	Rotation = PreviousRotation = InRotation.GetNormalized();

	CurrentHull = InDefinition.BaseHull;
	CurrentShields = InDefinition.BaseShields;
	bAlive = true;
	bDespawned = false;
	bHitVolumeEnabled = true;
	FireStance = EFireStance::FireAtWill;
	bHasBeenDamaged = false;
	LastDamagedTick = 0;
	ShieldRegenCooldown = 0.f;
	HullMultiplier = 1.f;
	OrderedTarget = nullptr;
	OrderedHardpoint = NAME_None;

	Hardpoints.Reset();
	if (InDefinition.Layout != nullptr)
	{
		for (const FHardpointSlot& Slot : InDefinition.Layout->Slots)
		{
			Hardpoints.Emplace(Slot, InDefinition.LengthMeters);
		}
	}
	Abilities.Initialize(InDefinition);

	Turrets.Reset();
	for (FSimHardpoint& Hardpoint : Hardpoints)
	{
		if (Hardpoint.Type == EHardpointType::Weapon && Hardpoint.Weapon != nullptr)
		{
			Turrets.Add(MakeUnique<FSimTurret>(*this, Hardpoint, Turrets.Num()));
		}
	}
	Hangar.Reset();
	if (InDefinition.HangarCapacity > 0)
	{
		Hangar = MakeUnique<FSimHangar>(*this, InDefinition);
	}

	ArrivalPhase = EArrivalPhase::None;
	PopulationCost = 0;
	bIsPlayerControlled = false;
	bPlayerPrimaryFire = false;
	bPlayerSecondaryFire = false;
	PlayerTarget = nullptr;
	bHasPlayerAimPoint = false;
	Squadron = nullptr;
	Motor.Stop();
	Navigator.Stop();
}

float FSimUnit::BoundingRadius() const
{
	if (CachedBoundingRadius >= 0.f) return CachedBoundingRadius;
	if (Definition == nullptr) return 5.f;
	// Encloses every collision box, so a box reaching past the nominal size is never missed by a radius check.
	CachedBoundingRadius = Definition->ProxyBoundingRadius();
	return CachedBoundingRadius;
}

void FSimUnit::SetArrivalPhase(EArrivalPhase Phase)
{
	ArrivalPhase = Phase;
	bHitVolumeEnabled = Phase != EArrivalPhase::InHyperspace && bAlive;
	if (Phase != EArrivalPhase::None) CurrentShields = 0.f; // arrive with shields down
}

bool FSimUnit::SetPlayerControlled(bool bControlled)
{
	if (bControlled && !CanBePossessed()) return false;
	if (bIsPlayerControlled == bControlled) return true;

	bIsPlayerControlled = bControlled;
	bPlayerPrimaryFire = false;
	bPlayerSecondaryFire = false;
	PlayerTarget = nullptr;
	bHasPlayerAimPoint = false;

	if (bControlled)
	{
		// Drop the autopilot's order but keep speed and heading: the pilot takes over in motion.
		Navigator.ClearDestination();
		// An attack order would otherwise keep steering the turrets. The pilot aims now.
		if (OrderedTarget != nullptr) SetOrderedTarget(nullptr);
		World.OnUnitPossessionChanged(*this, true);
	}
	else
	{
		// The pilot's last input must not keep flying the ship: idle the engines so it coasts.
		Motor.SetIntent(FControlIntent::Zero());
		World.OnUnitPossessionChanged(*this, false);
	}
	return true;
}

void FSimUnit::ApplyPlayerInput(const FControlIntent& Intent, bool bPrimary, bool bSecondary, FSimUnit* LockedTarget, const FVector* AimPoint)
{
	if (!bIsPlayerControlled) return;
	Motor.SetIntent(Intent);
	bPlayerPrimaryFire = bPrimary;
	bPlayerSecondaryFire = bSecondary;
	PlayerTarget = LockedTarget != nullptr && LockedTarget->IsAlive() && LockedTarget->FactionId != FactionId ? LockedTarget : nullptr;
	bHasPlayerAimPoint = AimPoint != nullptr;
	PlayerAimPoint = AimPoint ? *AimPoint : FVector::ZeroVector;
}

void FSimUnit::SetOrderedTarget(FSimUnit* Target, FName HardpointSlotId)
{
	OrderedTarget = Target;
	OrderedHardpoint = Target != nullptr ? HardpointSlotId : NAME_None;
	World.OnUnitOrderedTargetChanged(*this);
}

bool FSimUnit::WasDamagedWithin(float Seconds) const
{
	if (!bHasBeenDamaged) return false;
	const uint32 WindowTicks = static_cast<uint32>(FMath::CeilToInt(Seconds * FSimClock::TickRate));
	return World.Clock.CurrentTick - LastDamagedTick <= WindowTicks;
}

float FSimUnit::GetMaxWeaponRangeMeters() const
{
	float Max = 0.f;
	for (const FSimHardpoint& Hardpoint : Hardpoints)
	{
		if (Hardpoint.Type == EHardpointType::Weapon && !Hardpoint.bIsDestroyed && Hardpoint.Weapon != nullptr) Max = FMath::Max(Max, Hardpoint.Weapon->RangeMeters);
	}
	return Max;
}

float FSimUnit::GetMinWeaponRangeMeters() const
{
	float Min = TNumericLimits<float>::Max();
	for (const FSimHardpoint& Hardpoint : Hardpoints)
	{
		if (Hardpoint.Type == EHardpointType::Weapon && Hardpoint.Weapon != nullptr && Hardpoint.Weapon->RangeMeters > 0.f) Min = FMath::Min(Min, Hardpoint.Weapon->RangeMeters);
	}
	return Min == TNumericLimits<float>::Max() ? 0.f : Min;
}

FSimHardpoint* FSimUnit::FindHardpoint(FName SlotId)
{
	if (SlotId.IsNone()) return nullptr;
	return Hardpoints.FindByPredicate([SlotId](const FSimHardpoint& Hardpoint) { return Hardpoint.SlotId == SlotId; });
}

const FSimHardpoint* FSimUnit::FindHardpoint(FName SlotId) const
{
	return const_cast<FSimUnit*>(this)->FindHardpoint(SlotId);
}

FVector FSimUnit::GetHardpointAimPoint(const FSimHardpoint& Hardpoint) const
{
	FVector Local = Hardpoint.LocalPosition;
	if (Definition != nullptr)
	{
		const FVector Half = Definition->HitVolumeSize() * 0.45;
		Local = FVector(FMath::Clamp(Local.X, -Half.X, Half.X), FMath::Clamp(Local.Y, -Half.Y, Half.Y), FMath::Clamp(Local.Z, -Half.Z, Half.Z));
	}
	return TransformPoint(Local);
}

FSimHardpoint* FSimUnit::FindNearestHardpoint(const FVector& WorldPoint, float MaxDistance)
{
	FSimHardpoint* Best = nullptr;
	double BestSquared = static_cast<double>(MaxDistance) * MaxDistance;
	for (FSimHardpoint& Hardpoint : Hardpoints)
	{
		if (Hardpoint.bIsDestroyed) continue;
		const double DistanceSquared = FVector::DistSquared(GetHardpointWorldPosition(Hardpoint), WorldPoint);
		if (DistanceSquared <= BestSquared)
		{
			BestSquared = DistanceSquared;
			Best = &Hardpoint;
		}
	}
	return Best;
}

bool FSimUnit::IsSubsystemFunctional(EHardpointType Type) const
{
	// At least one hardpoint of the type survives, or the ship has none, then it is built into the hull.
	bool bHasAny = false;
	for (const FSimHardpoint& Hardpoint : Hardpoints)
	{
		if (Hardpoint.Type == Type)
		{
			bHasAny = true;
			if (!Hardpoint.bIsDestroyed) return true;
		}
	}
	return !bHasAny;
}

void FSimUnit::ApplyDamage(float RawDamage, FSimEntityId AttackerId, EDamageType DamageType, FName HardpointSlotId)
{
	if (!bAlive || RawDamage <= 0.f) return;
	FSimHardpoint* Hardpoint = FindHardpoint(HardpointSlotId);
	const bool bHitsHardpoint = Hardpoint != nullptr && !Hardpoint->bIsDestroyed;
	const FDamageResult Result = DamageResolver::Resolve(RawDamage, DamageType, false, CurrentShields, EArmorType::Medium,
		bHitsHardpoint, bHitsHardpoint ? Hardpoint->ArmorType : EArmorType::Medium, nullptr, 1.f);
	ApplyResult(Result, AttackerId, bHitsHardpoint ? Hardpoint : nullptr, Position);
}

void FSimUnit::ApplyHit(const FDamageHit& Hit, const FDamageTableDefinition* TableOverride)
{
	if (!bAlive || Hit.RawDamage <= 0.f) return;
	FSimHardpoint* Hardpoint = FindHardpoint(Hit.HardpointSlotId);
	const bool bHitsHardpoint = Hardpoint != nullptr && !Hardpoint->bIsDestroyed;
	const EArmorType HullArmor = Definition ? Definition->ArmorType : EArmorType::Medium;
	const FDamageResult Result = DamageResolver::Resolve(Hit.RawDamage, Hit.DamageType, Hit.bBypassesShields, CurrentShields,
		HullArmor, bHitsHardpoint, bHitsHardpoint ? Hardpoint->ArmorType : EArmorType::Medium,
		TableOverride ? TableOverride : World.Damage(), World.Rules().HardpointHitHullShare);
	ApplyResult(Result, Hit.AttackerId, bHitsHardpoint ? Hardpoint : nullptr, Hit.HitPoint);
	if (Hit.IonDisableSeconds > 0.f && bAlive) IonDisable(Hit.IonDisableSeconds);
}

void FSimUnit::IonDisable(float Seconds)
{
	if (Seconds <= 0.f || IonDisabledSeconds > 0.f || IonImmuneSeconds > 0.f) return; // no stacking, and immune right after one
	IonDisabledSeconds = Seconds;
	Motor.SetIntent(FControlIntent::Zero());
}

void FSimUnit::ApplyResult(const FDamageResult& Result, FSimEntityId AttackerId, FSimHardpoint* Hardpoint, const FVector& HitPoint)
{
	bHasBeenDamaged = true;
	LastDamagedTick = World.Clock.CurrentTick;

	// Damage restarts the wait before shields recharge - hull hits always, shield hits by the rules.
	const FCombatRulesDefinition& Rules = World.Rules();
	if (Result.HullDamage > 0.f || (Rules.bShieldHitsDelayRegen && Result.ShieldDamage > 0.f))
	{
		ShieldRegenCooldown = Rules.GetShieldRegenDelaySeconds(Definition && SuiSim::IsSmallCraft(Definition->ShipClass));
	}

	CurrentShields = FMath::Max(0.f, CurrentShields - Result.ShieldDamage);
	CurrentHull = FMath::Max(0.f, CurrentHull - Result.HullDamage);

	if (Hardpoint != nullptr && Result.HardpointDamage > 0.f)
	{
		DamageHardpoint(*Hardpoint, Result.HardpointDamage, AttackerId);
	}

	FUnitDamagedEvent Event;
	Event.TargetId = Id;
	Event.AttackerId = AttackerId;
	Event.DamageAmount = Result.ShieldDamage + Result.HullDamage;
	Event.RemainingShields = CurrentShields;
	Event.RemainingHull = CurrentHull;
	Event.Tick = World.Clock.CurrentTick;
	Event.HitPoint = HitPoint;
	Event.HardpointSlotId = Hardpoint ? Hardpoint->SlotId : NAME_None;
	Event.bShieldHit = Result.bShieldTookHit;
	World.Events.OnUnitDamaged.Broadcast(Event);

	if (CurrentHull <= 0.001f) Kill(AttackerId);
}

void FSimUnit::DamageHardpoint(FSimHardpoint& Hardpoint, float Amount, FSimEntityId AttackerId)
{
	if (Hardpoint.bIsDestroyed || Amount <= 0.f) return;
	Hardpoint.CurrentHealth = FMath::Max(0.f, Hardpoint.CurrentHealth - Amount);
	if (Hardpoint.CurrentHealth <= 0.001f)
	{
		Hardpoint.bIsDestroyed = true;
		World.Events.OnHardpointDestroyed.Broadcast({ Id, Hardpoint.SlotId, AttackerId, World.Clock.CurrentTick });
	}
}

void FSimUnit::Kill(FSimEntityId KillerId)
{
	if (!bAlive) return;
	bAlive = false;
	CurrentHull = 0.f;
	CurrentShields = 0.f;
	World.Events.OnUnitDestroyed.Broadcast({ Id, KillerId, World.Clock.CurrentTick });
}

void FSimUnit::SetFaction(FName NewFactionId)
{
	if (FactionId == NewFactionId) return;
	const FName Old = FactionId;
	FactionId = NewFactionId;
	World.Events.OnOwnershipChanged.Broadcast({ Id, Old, NewFactionId, World.Clock.CurrentTick });
}

void FSimUnit::SetHullMultiplier(float Multiplier)
{
	Multiplier = FMath::Max(0.01f, Multiplier);
	const float Fraction = CurrentHull / FMath::Max(0.01f, GetMaxHull());
	HullMultiplier = Multiplier;
	CurrentHull = Fraction * GetMaxHull();
}

void FSimUnit::SimTick(float DeltaTime)
{
	if (!bAlive) return;
	Abilities.SimTick(DeltaTime);
	// The ion disable wears off, then a spell of immunity so the next blast can't knock it out straight away.
	if (IonDisabledSeconds > 0.f)
	{
		IonDisabledSeconds -= DeltaTime;
		if (IonDisabledSeconds <= 0.f) { IonDisabledSeconds = 0.f; IonImmuneSeconds = World.Rules().IonDisableImmunitySeconds; }
	}
	else if (IonImmuneSeconds > 0.f)
	{
		IonImmuneSeconds = FMath::Max(0.f, IonImmuneSeconds - DeltaTime);
	}

	if (ArrivalPhase != EArrivalPhase::None)
	{
		CurrentShields = 0.f; // arriving ships keep their shields down
		return;
	}
	if (!IsShieldGeneratorFunctional())
	{
		CurrentShields = 0.f;
	}
	else if (ShieldRegenCooldown > 0.f)
	{
		ShieldRegenCooldown -= DeltaTime; // recently hit: wait before recharging
	}
	else if (Definition && CurrentShields < Definition->BaseShields && Definition->ShieldRegenRate > 0.f)
	{
		const float Regen = Definition->ShieldRegenRate * GetModifiers().ShieldRechargeMultiplier;
		CurrentShields = FMath::Min(Definition->BaseShields, CurrentShields + Regen * DeltaTime);
	}
}

// --- Damage ---

FDamageResult DamageResolver::Resolve(float RawDamage, EDamageType DamageType, bool bBypassesShields, float CurrentShields,
	EArmorType HullArmor, bool bHitsHardpoint, EArmorType HardpointArmor, const FDamageTableDefinition* Table, float HullShare)
{
	FDamageResult Result;
	if (RawDamage <= 0.f) return Result;
	float Remaining = RawDamage;

	if (!bBypassesShields && CurrentShields > 0.f)
	{
		const float ShieldMult = Table ? Table->GetShieldMultiplier(DamageType) : 1.f;
		Result.bShieldTookHit = true;
		if (ShieldMult <= 0.f) return Result; // shields fully block this damage type

		const float Effective = Remaining * ShieldMult;
		const float Absorbed = FMath::Min(CurrentShields, Effective);
		Result.ShieldDamage = Absorbed;
		Remaining = (Effective - Absorbed) / ShieldMult;
	}
	if (Remaining <= 0.f) return Result;

	const float HullMult = Table ? Table->GetMultiplier(DamageType, HullArmor) : 1.f;
	if (bHitsHardpoint)
	{
		const float HardpointMultiplier = Table ? Table->GetMultiplier(DamageType, HardpointArmor) : 1.f;
		Result.HardpointDamage = Remaining * HardpointMultiplier;
		Result.HullDamage = Remaining * HullMult * FMath::Max(0.f, HullShare);
	}
	else
	{
		Result.HullDamage = Remaining * HullMult;
	}
	return Result;
}

// --- Abilities ---

void FUnitAbilities::Initialize(const FShipDefinition& Definition)
{
	States.Reset();
	Combined = FAbilityStatModifiers();
	for (const FName& AbilityId : Definition.AbilityIds)
	{
		if (const FAbilityDefinition* Ability = Owner.World.Content.Find<FAbilityDefinition>(AbilityId))
		{
			States.Add({ Ability });
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("'%s' lists unknown ability '%s'."), *Definition.Id.ToString(), *AbilityId.ToString());
		}
	}
}

FSimAbilityState& FUnitAbilities::Grant(const FAbilityDefinition& Ability)
{
	if (FSimAbilityState* Existing = Find(Ability.Id)) return *Existing;
	return States.Add_GetRef({ &Ability });
}

FSimAbilityState* FUnitAbilities::Find(FName AbilityId)
{
	return States.FindByPredicate([AbilityId](const FSimAbilityState& S) { return S.Definition->Id == AbilityId; });
}

EAbilityActivationResult FUnitAbilities::CanActivate(FName AbilityId, const FSimUnit* Target)
{
	const FSimAbilityState* State = Find(AbilityId);
	if (State == nullptr) return EAbilityActivationResult::UnknownAbility;
	if (!Owner.IsAlive()) return EAbilityActivationResult::CasterDead;
	if (!State->IsReady()) return EAbilityActivationResult::OnCooldown;

	const FAbilityDefinition& Definition = *State->Definition;
	if (Definition.NeedsTargetUnit())
	{
		if (Target == nullptr || !Target->IsAlive() || Target == &Owner) return EAbilityActivationResult::InvalidTarget;
		const bool bHostile = Target->FactionId != Owner.FactionId;
		if (Definition.TargetType == EAbilityTargetType::Enemy && !bHostile) return EAbilityActivationResult::InvalidTarget;
		if (Definition.TargetType == EAbilityTargetType::Friendly && bHostile) return EAbilityActivationResult::InvalidTarget;
		if (Definition.RangeMeters > 0.f)
		{
			const double Range = Owner.World.Scale().ToWorldDistance(Definition.RangeMeters);
			if (FVector::DistSquared(Target->Position, Owner.Position) > Range * Range) return EAbilityActivationResult::OutOfRange;
		}
	}
	return EAbilityActivationResult::Activated;
}

EAbilityActivationResult FUnitAbilities::TryActivate(FName AbilityId, FSimUnit* Target)
{
	const EAbilityActivationResult Result = CanActivate(AbilityId, Target);
	if (Result != EAbilityActivationResult::Activated) return Result;

	FSimAbilityState& State = *Find(AbilityId);
	const FAbilityDefinition& Definition = *State.Definition;
	State.CooldownRemaining = Definition.CooldownSeconds;
	if (Definition.HasTimedModifiers())
	{
		State.ActiveRemaining = Definition.DurationSeconds;
		RecomputeModifiers();
	}
	if (Definition.ProjectileDefinition != nullptr && Target != nullptr)
	{
		FireProjectiles(Definition, *Target);
	}
	Owner.World.Events.OnAbilityActivated.Broadcast({ Owner.Id, Definition.Id, Target ? Target->Id : FSimEntityId::Invalid(), Owner.World.Clock.CurrentTick });
	return EAbilityActivationResult::Activated;
}

void FUnitAbilities::SimTick(float DeltaTime)
{
	bool bExpired = false;
	for (FSimAbilityState& S : States)
	{
		if (S.CooldownRemaining > 0.f) S.CooldownRemaining = FMath::Max(0.f, S.CooldownRemaining - DeltaTime);
		if (S.ActiveRemaining > 0.f)
		{
			S.ActiveRemaining = FMath::Max(0.f, S.ActiveRemaining - DeltaTime);
			if (S.ActiveRemaining <= 0.f) bExpired = true;
		}
	}
	if (bExpired) RecomputeModifiers();
}

void FUnitAbilities::RecomputeModifiers()
{
	FAbilityStatModifiers C;
	for (const FSimAbilityState& S : States)
	{
		if (S.IsActive()) C = FAbilityStatModifiers::Combine(C, S.Definition->StatModifiers);
	}
	Combined = C;
}

void FUnitAbilities::FireProjectiles(const FAbilityDefinition& Definition, FSimUnit& Target)
{
	Owner.World.FireAbilitySalvo(Owner, Definition, Target, Combined.DamageMultiplier);
}
