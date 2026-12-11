#pragma once

#include "CoreMinimal.h"
#include "SimEntityId.h"

/** Every player and AI action is a command scheduled for a tick. Positions are in simulation metres. */
enum class ESimCommandType : uint8
{
	None = 0,
	Move = 1,
	Attack = 2,
	Stop = 3,
	Ability = 4,
	Launch = 5,
	Reinforce = 6,
	Possess = 7,
	Release = 8,
	FlightInput = 9,
	FireStance = 10,
	WingmanStance = 11,
	FormationMove = 12,
	AutoLaunch = 13,
	InteriorEnter = 14,
	InteriorExit = 15,
	InteriorMove = 16,
	InteriorPossess = 17,
	Board = 18,
	GroundDisembark = 19,
	GroundEmbark = 20,
	GroundSquadOrder = 21,
	JumpOut = 22
};

/** What a possessed craft's wingmen do. */
enum class EWingmanStance : uint8
{
	/** Hold formation on the player. Fire at anything in their arcs. */
	FollowMe = 0,
	/** Dogfight the player's locked target. */
	AttackMyTarget = 1,
	/** Pick their own targets near the player. */
	EngageAtWill = 2
};

/** When a ship's turrets are allowed to fire. */
enum class EFireStance : uint8
{
	/** Engage any hostile in range and arc. */
	FireAtWill = 0,
	/** Only fire after being attacked recently, or at an ordered target. */
	ReturnFire = 1,
	/** Never fire. */
	HoldFire = 2
};

/** Base of all commands: the tick it runs on and who issued it. */
struct FSimCommand
{
	uint32 TargetTick = 0;
	FSimEntityId IssuerId;

	virtual ~FSimCommand() = default;
	virtual ESimCommandType GetType() const = 0;

	/** Typed view of this command, or null when it is another type. */
	template <typename T>
	const T* As() const { return GetType() == T::StaticType ? static_cast<const T*>(this) : nullptr; }

protected:
	FSimCommand(uint32 InTargetTick, FSimEntityId InIssuerId) : TargetTick(InTargetTick), IssuerId(InIssuerId) {}
};

#define SUI_COMMAND_TYPE(TypeName) \
	static constexpr ESimCommandType StaticType = ESimCommandType::TypeName; \
	virtual ESimCommandType GetType() const override { return StaticType; }

struct FMoveCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Move)
	FVector TargetPosition = FVector::ZeroVector;
	bool bQueued = false;

	FMoveCommand(uint32 Tick, FSimEntityId Issuer, const FVector& InTarget, bool bInQueued = false)
		: FSimCommand(Tick, Issuer), TargetPosition(InTarget), bQueued(bInQueued) {}
};

/** Moves several ships together in formation. The simulation picks the slots and the leader. */
struct FFormationMoveCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(FormationMove)
	TArray<FSimEntityId> Members;
	FVector Destination = FVector::ZeroVector;
	bool bQueued = false;
	/** Optional formation definition ID; None = automatic wedge sized to the ships. */
	FName FormationId;

	FFormationMoveCommand(uint32 Tick, TArray<FSimEntityId> InMembers, const FVector& InDestination, bool bInQueued = false, FName InFormationId = NAME_None)
		: FSimCommand(Tick, InMembers.Num() > 0 ? InMembers[0] : FSimEntityId::Invalid())
		, Members(MoveTemp(InMembers)), Destination(InDestination), bQueued(bInQueued), FormationId(InFormationId) {}
};

struct FAttackCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Attack)
	FSimEntityId TargetEntityId;
	FName TargetHardpointSlotId;
	bool bQueued = false;

	FAttackCommand(uint32 Tick, FSimEntityId Issuer, FSimEntityId InTarget, FName InHardpoint = NAME_None, bool bInQueued = false)
		: FSimCommand(Tick, Issuer), TargetEntityId(InTarget), TargetHardpointSlotId(InHardpoint), bQueued(bInQueued) {}
};

struct FStopCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Stop)
	FStopCommand(uint32 Tick, FSimEntityId Issuer) : FSimCommand(Tick, Issuer) {}
};

struct FFireStanceCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(FireStance)
	EFireStance Stance = EFireStance::FireAtWill;

	FFireStanceCommand(uint32 Tick, FSimEntityId Issuer, EFireStance InStance) : FSimCommand(Tick, Issuer), Stance(InStance) {}
};

struct FWingmanStanceCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(WingmanStance)
	EWingmanStance Stance = EWingmanStance::FollowMe;

	FWingmanStanceCommand(uint32 Tick, FSimEntityId Issuer, EWingmanStance InStance) : FSimCommand(Tick, Issuer), Stance(InStance) {}
};

struct FAbilityCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Ability)
	FName AbilityId;
	FSimEntityId TargetEntityId;
	FVector TargetPosition = FVector::ZeroVector;

	FAbilityCommand(uint32 Tick, FSimEntityId Issuer, FName InAbilityId, FSimEntityId InTarget, const FVector& InTargetPosition)
		: FSimCommand(Tick, Issuer), AbilityId(InAbilityId), TargetEntityId(InTarget), TargetPosition(InTargetPosition) {}
};

struct FLaunchCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Launch)
	FName SquadronDefinitionId;

	FLaunchCommand(uint32 Tick, FSimEntityId Issuer, FName InSquadronId) : FSimCommand(Tick, Issuer), SquadronDefinitionId(InSquadronId) {}
};

/** A ship with a hangar keeps launching squadrons from its complement until it runs out, on, or holds them, off. */
struct FAutoLaunchCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(AutoLaunch)
	bool bEnabled = true;

	FAutoLaunchCommand(uint32 Tick, FSimEntityId Issuer, bool bInEnabled) : FSimCommand(Tick, Issuer), bEnabled(bInEnabled) {}
};

struct FReinforceCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Reinforce)
	FName ShipDefinitionId;
	FName FactionId;
	FVector SpawnPosition = FVector::ZeroVector;
	FQuat SpawnRotation = FQuat::Identity;

	FReinforceCommand(uint32 Tick, FSimEntityId Issuer, FName InShipId, FName InFactionId, const FVector& InPosition, const FQuat& InRotation)
		: FSimCommand(Tick, Issuer), ShipDefinitionId(InShipId), FactionId(InFactionId), SpawnPosition(InPosition), SpawnRotation(InRotation) {}
};

/** The issuing ship flies to the nearest jump point and leaves the system, back to its side's reserve. */
struct FJumpOutCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(JumpOut)

	FJumpOutCommand(uint32 Tick, FSimEntityId Issuer) : FSimCommand(Tick, Issuer) {}
};

struct FPossessCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Possess)
	FSimEntityId TargetId;

	FPossessCommand(uint32 Tick, FSimEntityId Issuer, FSimEntityId InTarget) : FSimCommand(Tick, Issuer), TargetId(InTarget) {}
};

struct FReleaseCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Release)
	FReleaseCommand(uint32 Tick, FSimEntityId Issuer) : FSimCommand(Tick, Issuer) {}
};

/** One tick of pilot input for a possessed craft. */
struct FFlightInputCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(FlightInput)
	float Throttle = 0.f;
	/** +1 = nose up. */
	float Pitch = 0.f;
	/** +1 = turn right. */
	float Yaw = 0.f;
	/** +1 = roll right, clockwise seen from behind. */
	float Roll = 0.f;
	bool bBoost = false;
	bool bPrimaryFire = false;
	bool bSecondaryFire = false;
	/** The pilot's locked target - aim assist, torpedo homing, "attack my target" wingmen. Invalid = none. */
	FSimEntityId LockedTargetId;
	/** Capital ships: the point under the pilot's crosshair, which the turrets bear on, when bHasAimPoint. */
	FVector AimPoint = FVector::ZeroVector;
	bool bHasAimPoint = false;

	FFlightInputCommand(uint32 Tick, FSimEntityId Issuer, float InThrottle, float InPitch, float InYaw, float InRoll,
		bool bInBoost, bool bInPrimary, bool bInSecondary, FSimEntityId InLocked = FSimEntityId::Invalid(),
		const FVector* InAimPoint = nullptr)
		: FSimCommand(Tick, Issuer), Throttle(InThrottle), Pitch(InPitch), Yaw(InYaw), Roll(InRoll)
		, bBoost(bInBoost), bPrimaryFire(bInPrimary), bSecondaryFire(bInSecondary), LockedTargetId(InLocked)
		, AimPoint(InAimPoint ? *InAimPoint : FVector::ZeroVector), bHasAimPoint(InAimPoint != nullptr) {}
};

/** Go aboard a ship and take control of a crew member. Getting out of a craft parked in the ship's hangar names that
 *  craft, so the crew member starts on the deck beside it. */
struct FInteriorEnterCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(InteriorEnter)
	FSimEntityId ShipId;
	FSimEntityId BesideCraftId;
	FInteriorEnterCommand(uint32 Tick, FSimEntityId Issuer, FSimEntityId InShipId, FSimEntityId InBesideCraftId = FSimEntityId::Invalid())
		: FSimCommand(Tick, Issuer), ShipId(InShipId), BesideCraftId(InBesideCraftId) {}
};

/** Leave a ship's interior, hand the avatar back / return to the fleet view. */
struct FInteriorExitCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(InteriorExit)
	FSimEntityId ShipId;
	FInteriorExitCommand(uint32 Tick, FSimEntityId Issuer, FSimEntityId InShipId) : FSimCommand(Tick, Issuer), ShipId(InShipId) {}
};

/** One tick of a trooper's movement inside a ship, in ship-local axes. */
struct FInteriorMoveCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(InteriorMove)
	FSimEntityId ShipId;
	float Forward = 0.f;
	float Right = 0.f;
	bool bRun = false;
	bool bFire = false; // left mouse
	bool bSabotage = false; // hold E in a system room
	/** Absolute facing in ship-local degrees - 0 = toward the bow, +X. */
	double YawDegrees = 0.0;

	FInteriorMoveCommand(uint32 Tick, FSimEntityId Issuer, FSimEntityId InShipId, float InForward, float InRight, bool bInRun, double InYawDegrees, bool bInFire = false, bool bInSabotage = false)
		: FSimCommand(Tick, Issuer), ShipId(InShipId), Forward(InForward), Right(InRight), bRun(bInRun), bFire(bInFire), bSabotage(bInSabotage), YawDegrees(InYawDegrees) {}
};

/** The issuer craft flies into the target's hangar and puts a boarding party aboard. */
struct FBoardCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(Board)
	FSimEntityId TargetShipId;
	FName AttackerFaction;
	int32 PartySize = 6;
	bool bKeepCraft = false; // the craft stays docked in the hangar instead of being removed
	bool bPossessFirstBoarder = false; // only for the player's own breach, so AI boarders never take the camera
	FBoardCommand(uint32 Tick, FSimEntityId Issuer, FSimEntityId InTargetShipId, FName InAttackerFaction, int32 InPartySize, bool bInKeepCraft = false, bool bInPossessFirstBoarder = false)
		: FSimCommand(Tick, Issuer), TargetShipId(InTargetShipId), AttackerFaction(InAttackerFaction), PartySize(InPartySize), bKeepCraft(bInKeepCraft), bPossessFirstBoarder(bInPossessFirstBoarder) {}
};

/** Take control of a specific crew member aboard a ship. */
struct FInteriorPossessCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(InteriorPossess)
	FSimEntityId ShipId;
	FSimEntityId TroopId;
	FInteriorPossessCommand(uint32 Tick, FSimEntityId Issuer, FSimEntityId InShipId, FSimEntityId InTroopId)
		: FSimCommand(Tick, Issuer), ShipId(InShipId), TroopId(InTroopId) {}
};

/** A craft landed on a planet puts its troops out onto the surface. Issuer = the landed craft. */
struct FGroundDisembarkCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(GroundDisembark)
	FName Faction;
	int32 PartySize = 1;
	bool bPossessFirst = false;
	FGroundDisembarkCommand(uint32 Tick, FSimEntityId Issuer, FName InFaction, int32 InPartySize, bool bInPossessFirst)
		: FSimCommand(Tick, Issuer), Faction(InFaction), PartySize(InPartySize), bPossessFirst(bInPossessFirst) {}
};

/** A trooper on the surface gets back into a landed craft. Issuer = the craft. */
struct FGroundEmbarkCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(GroundEmbark)
	FSimEntityId SiteId;
	FSimEntityId TroopId;
	FGroundEmbarkCommand(uint32 Tick, FSimEntityId Issuer, FSimEntityId InSiteId, FSimEntityId InTroopId)
		: FSimCommand(Tick, Issuer), SiteId(InSiteId), TroopId(InTroopId) {}
};

/** Standing order for a side's AI troopers at a ground site: 0 guard, 1 take the objective, 2 follow the player. */
struct FGroundSquadOrderCommand final : FSimCommand
{
	SUI_COMMAND_TYPE(GroundSquadOrder)
	FName Faction;
	uint8 Order = 0;
	FGroundSquadOrderCommand(uint32 Tick, FSimEntityId SiteId, FName InFaction, uint8 InOrder)
		: FSimCommand(Tick, SiteId), Faction(InFaction), Order(InOrder) {}
};

#undef SUI_COMMAND_TYPE

using FSimCommandRef = TSharedRef<FSimCommand>;
