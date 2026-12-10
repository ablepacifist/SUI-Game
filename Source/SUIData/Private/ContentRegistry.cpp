#include "ContentRegistry.h"
#include "SUIDataModule.h"
#include "Algo/BinarySearch.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	struct FDefinitionType
	{
		const TCHAR* Name;
		UScriptStruct* (*GetStruct)();
		TSharedRef<FSuiDefinition> (*Make)();
	};

	template <typename T>
	FDefinitionType MakeType(const TCHAR* Name)
	{
		return { Name, []() { return T::StaticStruct(); }, []() -> TSharedRef<FSuiDefinition> { return MakeShared<T>(); } };
	}

	/** The "type" value of each definition file and the struct it loads into. */
	const TArray<FDefinitionType>& DefinitionTypes()
	{
		static const TArray<FDefinitionType> Types = {
			MakeType<FShipDefinition>(TEXT("Ship")),
			MakeType<FHardpointLayoutDefinition>(TEXT("HardpointLayout")),
			MakeType<FWeaponDefinition>(TEXT("Weapon")),
			MakeType<FProjectileDefinition>(TEXT("Projectile")),
			MakeType<FAbilityDefinition>(TEXT("Ability")),
			MakeType<FFormationDefinition>(TEXT("Formation")),
			MakeType<FSquadronDefinition>(TEXT("Squadron")),
			MakeType<FFactionDefinition>(TEXT("Faction")),
			MakeType<FFleetRosterDefinition>(TEXT("FleetRoster")),
			MakeType<FAiProfileDefinition>(TEXT("AiProfile")),
			MakeType<FCombatRulesDefinition>(TEXT("CombatRules")),
			MakeType<FDamageTableDefinition>(TEXT("DamageTable")),
			MakeType<FScaleProfileDefinition>(TEXT("ScaleProfile")),
			MakeType<FBattleMapDefinition>(TEXT("BattleMap")),
			MakeType<FVisualSetDefinition>(TEXT("VisualSet")),
			MakeType<FProjectileVisualCatalogDefinition>(TEXT("ProjectileVisualCatalog")),
			MakeType<FTurretVisualCatalogDefinition>(TEXT("TurretVisualCatalog")),
			MakeType<FTroopVisualCatalogDefinition>(TEXT("TroopVisualCatalog")),
			MakeType<FEffectsCatalogDefinition>(TEXT("EffectsCatalog")),
			MakeType<FInteriorLayoutDefinition>(TEXT("InteriorLayout")),
			MakeType<FTroopDefinition>(TEXT("Troop")),
		};
		return Types;
	}

	const FProperty* FindPropertyForKey(const UStruct* Struct, const FString& Key)
	{
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			const FString Name = It->GetName();
			if (Name.Equals(Key, ESearchCase::IgnoreCase))
			{
				return *It;
			}
			// JSON "isHoming" maps to bIsHoming.
			if (It->IsA<FBoolProperty>() && Name.Len() == Key.Len() + 1 && Name[0] == TEXT('b') && Name.RightChop(1).Equals(Key, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}
		return nullptr;
	}

	TSharedPtr<FJsonValue> NormalizeValue(const TSharedPtr<FJsonValue>& Value, const FProperty* Property, const FString& Path, TArray<FString>& Warnings);

	// Copies a JSON object with its keys renamed to the C++ property names, recursing into structs. Unknown keys are
	// reported so typos in data show up.
	TSharedRef<FJsonObject> NormalizeObject(const TSharedRef<FJsonObject>& Object, const UStruct* Struct, const FString& Path, bool bTopLevel, TArray<FString>& Warnings)
	{
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		for (const auto& Pair : Object->Values)
		{
			const FString Key(*Pair.Key);
			if (bTopLevel && Key.Equals(TEXT("type"), ESearchCase::IgnoreCase))
			{
				continue;
			}
			// Keys starting with an underscore are notes, not fields.
			if (Key.StartsWith(TEXT("_")))
			{
				continue;
			}
			const FProperty* Property = FindPropertyForKey(Struct, Key);
			if (Property == nullptr)
			{
				Warnings.Add(FString::Printf(TEXT("%s: unknown key '%s' (ignored)"), *Path, *Key));
				continue;
			}
			Result->SetField(Property->GetName(), NormalizeValue(Pair.Value, Property, Path + TEXT(".") + Key, Warnings));
		}
		return Result;
	}

	TSharedPtr<FJsonValue> NormalizeValue(const TSharedPtr<FJsonValue>& Value, const FProperty* Property, const FString& Path, TArray<FString>& Warnings)
	{
		if (!Value.IsValid())
		{
			return Value;
		}
		if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
		{
			const TSharedPtr<FJsonObject>* Obj = nullptr;
			if (Value->TryGetObject(Obj) && Obj != nullptr && Obj->IsValid())
			{
				return MakeShared<FJsonValueObject>(NormalizeObject(Obj->ToSharedRef(), StructProp->Struct, Path, false, Warnings));
			}
			return Value;
		}
		if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
		{
			const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
			if (Value->TryGetArray(Items) && Items != nullptr)
			{
				TArray<TSharedPtr<FJsonValue>> Out;
				Out.Reserve(Items->Num());
				for (int32 i = 0; i < Items->Num(); ++i)
				{
					Out.Add(NormalizeValue((*Items)[i], ArrayProp->Inner, FString::Printf(TEXT("%s[%d]"), *Path, i), Warnings));
				}
				return MakeShared<FJsonValueArray>(Out);
			}
		}
		return Value;
	}

	bool LexicalLess(const FName& A, const FName& B)
	{
		return A.ToString().Compare(B.ToString(), ESearchCase::IgnoreCase) < 0;
	}

	const FCombatRulesDefinition& DefaultCombatRules()
	{
		static const FCombatRulesDefinition Defaults;
		return Defaults;
	}

	const FDamageTableDefinition& DefaultDamageTable()
	{
		static const FDamageTableDefinition Defaults;
		return Defaults;
	}
}

FContentRegistry& FContentRegistry::Get()
{
	static FContentRegistry Registry;
	return Registry;
}

FString FContentRegistry::DefaultDataDirectory()
{
	return FPaths::Combine(FPaths::ProjectContentDir(), TEXT("SUI"), TEXT("Data"));
}

void FContentRegistry::Reset()
{
	Entries.Reset();
	SortedIds.Reset();
	DuplicateIdErrors.Reset();
	LinkErrors.Reset();
	bLoaded = false;
}

void FContentRegistry::Register(const TSharedRef<FSuiDefinition>& Definition, UScriptStruct* Struct, const FString& Source)
{
	const FName Id = Definition->Id;
	if (FEntry* Existing = Entries.Find(Id))
	{
		if (!Source.IsEmpty() && !Existing->Source.IsEmpty())
		{
			DuplicateIdErrors.Add(FString::Printf(TEXT("[Duplicate ID] '%s' is defined in both '%s' and '%s'."), *Id.ToString(), *Existing->Source, *Source));
		}
		*Existing = FEntry{ Definition, Struct, Source };
		return;
	}
	Entries.Add(Id, FEntry{ Definition, Struct, Source });
	const int32 Index = Algo::LowerBound(SortedIds, Id, LexicalLess);
	SortedIds.Insert(Id, Index);
}

bool FContentRegistry::LoadJson(const FString& JsonText, const FString& SourceName, TArray<FString>& OutErrors, TArray<FString>* OutWarnings)
{
	TArray<FString> LocalWarnings;
	TArray<FString>& Warnings = OutWarnings ? *OutWarnings : LocalWarnings;

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutErrors.Add(FString::Printf(TEXT("%s: not valid JSON (%s)"), *SourceName, *Reader->GetErrorMessage()));
		return false;
	}

	FString TypeName;
	if (!Root->TryGetStringField(TEXT("type"), TypeName))
	{
		OutErrors.Add(FString::Printf(TEXT("%s: missing \"type\""), *SourceName));
		return false;
	}
	const FDefinitionType* Type = DefinitionTypes().FindByPredicate([&TypeName](const FDefinitionType& T) { return TypeName.Equals(T.Name, ESearchCase::IgnoreCase); });
	if (Type == nullptr)
	{
		OutErrors.Add(FString::Printf(TEXT("%s: unknown definition type '%s'"), *SourceName, *TypeName));
		return false;
	}

	UScriptStruct* Struct = Type->GetStruct();
	TSharedRef<FSuiDefinition> Definition = Type->Make();
	const TSharedRef<FJsonObject> Normalized = NormalizeObject(Root.ToSharedRef(), Struct, SourceName, true, Warnings);
	FText FailReason;
	if (!FJsonObjectConverter::JsonObjectToUStruct(Normalized, Struct, &Definition.Get(), 0, 0, false, &FailReason))
	{
		OutErrors.Add(FString::Printf(TEXT("%s: %s"), *SourceName, *FailReason.ToString()));
		return false;
	}
	if (Definition->Id.IsNone())
	{
		OutErrors.Add(FString::Printf(TEXT("[Empty ID] %s has no \"id\"."), *SourceName));
		return false;
	}

	Register(Definition, Struct, SourceName);
	return true;
}

bool FContentRegistry::LoadDirectory(const FString& Directory, TArray<FString>& OutErrors, TArray<FString>* OutWarnings)
{
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*.json"), true, false);
	Files.Sort(); // deterministic load order

	if (Files.Num() == 0)
	{
		OutErrors.Add(FString::Printf(TEXT("No definition files found under %s"), *Directory));
	}

	bool bAllOk = Files.Num() > 0;
	for (const FString& File : Files)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *File))
		{
			OutErrors.Add(FString::Printf(TEXT("%s: could not be read"), *File));
			bAllOk = false;
			continue;
		}
		bAllOk &= LoadJson(Text, File, OutErrors, OutWarnings);
	}

	OutErrors.Append(DuplicateIdErrors);
	bAllOk &= DuplicateIdErrors.Num() == 0;

	Link(&OutErrors);
	bAllOk &= LinkErrors.Num() == 0;

	bLoaded = true;
	UE_LOG(LogSUIData, Log, TEXT("Content registry: %d definitions from %s (%s)."), Entries.Num(), *Directory, bAllOk ? TEXT("ok") : TEXT("with errors"));
	return bAllOk;
}

void FContentRegistry::Link(TArray<FString>* OutErrors)
{
	LinkErrors.Reset();

	auto Resolve = [this](FName RefId, auto*& OutPtr, const FString& Where)
	{
		using TTarget = std::remove_const_t<std::remove_pointer_t<std::remove_reference_t<decltype(OutPtr)>>>;
		OutPtr = nullptr;
		if (RefId.IsNone()) return;
		OutPtr = Find<TTarget>(RefId);
		if (OutPtr == nullptr)
		{
			LinkErrors.Add(FString::Printf(TEXT("[Missing Reference] %s refers to '%s', which is not a loaded %s."), *Where, *RefId.ToString(), *TTarget::StaticStruct()->GetName()));
		}
	};

	for (auto& Pair : Entries)
	{
		FSuiDefinition& Definition = Pair.Value.Definition.Get();
		UScriptStruct* Struct = Pair.Value.Struct;
		const FString Id = Definition.Id.ToString();

		if (Struct == FShipDefinition::StaticStruct())
		{
			FShipDefinition& Ship = static_cast<FShipDefinition&>(Definition);
			Resolve(Ship.HardpointLayout, Ship.Layout, Id + TEXT(".hardpointLayout"));
			Resolve(Ship.InteriorKey, Ship.Interior, Id + TEXT(".interiorKey"));
			Ship.CarveHangarBay();
			Ship.FitInteriorToBay();
			if (!Ship.HasCollisionGroups()) Ship.BuildCollisionGroups();
			for (FSuiTroopSlot& Slot : Ship.TroopComplement)
			{
				Resolve(Slot.TroopId, Slot.Troop, Id + TEXT(".troopComplement/") + Slot.TroopId.ToString());
			}
		}
		else if (Struct == FHardpointLayoutDefinition::StaticStruct())
		{
			for (FHardpointSlot& Slot : static_cast<FHardpointLayoutDefinition&>(Definition).Slots)
			{
				Resolve(Slot.DefaultWeapon, Slot.Weapon, Id + TEXT("/") + Slot.SlotId.ToString() + TEXT(".defaultWeapon"));
			}
		}
		else if (Struct == FWeaponDefinition::StaticStruct())
		{
			FWeaponDefinition& Weapon = static_cast<FWeaponDefinition&>(Definition);
			Resolve(Weapon.Projectile, Weapon.ProjectileDefinition, Id + TEXT(".projectile"));
		}
		else if (Struct == FAbilityDefinition::StaticStruct())
		{
			FAbilityDefinition& Ability = static_cast<FAbilityDefinition&>(Definition);
			Resolve(Ability.Projectile, Ability.ProjectileDefinition, Id + TEXT(".projectile"));
		}
		else if (Struct == FSquadronDefinition::StaticStruct())
		{
			FSquadronDefinition& Squadron = static_cast<FSquadronDefinition&>(Definition);
			Resolve(Squadron.CraftDefinition, Squadron.Craft, Id + TEXT(".craftDefinition"));
			Resolve(Squadron.DefaultFormation, Squadron.Formation, Id + TEXT(".defaultFormation"));
		}
		else if (Struct == FFleetRosterDefinition::StaticStruct())
		{
			for (FFleetRosterEntry& Entry : static_cast<FFleetRosterDefinition&>(Definition).Entries)
			{
				Resolve(Entry.Ship, Entry.ShipDefinition, Id + TEXT(".entries.ship"));
				Resolve(Entry.Squadron, Entry.SquadronDefinition, Id + TEXT(".entries.squadron"));
			}
		}
		else if (Struct == FBattleMapDefinition::StaticStruct())
		{
			FBattleMapDefinition& Map = static_cast<FBattleMapDefinition&>(Definition);
			for (FBattleSide& Side : Map.Sides)
			{
				Resolve(Side.Roster, Side.RosterDefinition, Id + TEXT(".sides.") + Side.FactionId.ToString() + TEXT(".roster"));
				if (!Side.HomeJumpPoint.IsNone() && !Map.JumpPoints.ContainsByPredicate([&Side](const FJumpPoint& Point) { return Point.Id == Side.HomeJumpPoint; }))
				{
					LinkErrors.Add(FString::Printf(TEXT("[Missing Reference] %s.sides.%s.homeJumpPoint refers to '%s', which is not one of the map's jump points."), *Id, *Side.FactionId.ToString(), *Side.HomeJumpPoint.ToString()));
				}
			}
			Map.ResolveBodies();
			for (const FJumpPoint& Point : Map.JumpPoints)
			{
				if (!Point.BodyId.IsNone() && !Map.GetBodies().ContainsByPredicate([&Point](const FCelestialBody& Body) { return Body.Id == Point.BodyId; }))
				{
					LinkErrors.Add(FString::Printf(TEXT("[Missing Reference] %s.jumpPoints.%s.bodyId refers to '%s', which is not one of the map's bodies."), *Id, *Point.Id.ToString(), *Point.BodyId.ToString()));
				}
			}
		}
		else if (Struct == FVisualSetDefinition::StaticStruct())
		{
			FVisualSetDefinition& Set = static_cast<FVisualSetDefinition&>(Definition);
			Resolve(Set.FallbackSet, Set.Fallback, Id + TEXT(".fallbackSet"));
		}
	}

	if (OutErrors)
	{
		OutErrors->Append(LinkErrors);
	}
}

const FCombatRulesDefinition& FContentRegistry::GetCombatRules() const
{
	const FCombatRulesDefinition* Rules = Find<FCombatRulesDefinition>(FCombatRulesDefinition::DefaultId);
	return Rules ? *Rules : DefaultCombatRules();
}

const FDamageTableDefinition& FContentRegistry::GetDamageTable() const
{
	const FDamageTableDefinition* Table = Find<FDamageTableDefinition>(FDamageTableDefinition::DefaultId);
	return Table ? *Table : DefaultDamageTable();
}

FString FContentRegistry::GetSource(FName Id) const
{
	const FEntry* Entry = Entries.Find(Id);
	return Entry ? Entry->Source : FString();
}

FContentValidationReport FContentRegistry::Validate() const
{
	FContentValidationReport Report;
	Report.Errors.Append(DuplicateIdErrors);
	Report.Errors.Append(LinkErrors);

	// IDs: lowercase dotted, and matching their file name.
	for (const FName& Id : SortedIds)
	{
		const FString IdString = Id.ToString();
		const FEntry& Entry = Entries.FindChecked(Id);
		if (IdString != IdString.ToLower() || IdString.Contains(TEXT(" ")))
		{
			Report.Errors.Add(FString::Printf(TEXT("[ID] '%s' must be lowercase with no spaces."), *IdString));
		}
		if (!Entry.Source.IsEmpty() && FPaths::GetBaseFilename(Entry.Source) != IdString)
		{
			Report.Warnings.Add(FString::Printf(TEXT("[ID] '%s' lives in '%s'; the file name should match the ID."), *IdString, *Entry.Source));
		}
		Report.Passed.Add(FString::Printf(TEXT("Valid ID: %s"), *IdString));
	}

	// Every ship has a greybox look.
	const FVisualSetDefinition* Greybox = nullptr;
	for (const FVisualSetDefinition* Set : GetAll<FVisualSetDefinition>())
	{
		if (Set->Id.ToString().Contains(TEXT("greybox")))
		{
			Greybox = Set;
			break;
		}
	}
	if (Greybox == nullptr)
	{
		Report.Warnings.Add(TEXT("No visual set with 'greybox' in its ID was found."));
	}
	else
	{
		for (const FShipDefinition* Ship : GetAll<FShipDefinition>())
		{
			if (Ship->VisualKey.IsNone())
			{
				Report.Errors.Add(FString::Printf(TEXT("[Missing VisualKey] Ship '%s' has no visualKey."), *Ship->Id.ToString()));
				continue;
			}
			const FVisualEntry* Entry = Greybox->FindEntry(Ship->VisualKey);
			if (Entry == nullptr)
			{
				Report.Errors.Add(FString::Printf(TEXT("[Missing Greybox Entry] Ship '%s' uses visualKey '%s', which is missing from '%s'."),
					*Ship->Id.ToString(), *Ship->VisualKey.ToString(), *Greybox->Id.ToString()));
				continue;
			}
			if (Entry->Mesh.IsNull() && Entry->Greybox.Primitives.Num() == 0)
			{
				Report.Warnings.Add(FString::Printf(TEXT("Greybox entry '%s' has neither a mesh nor primitives."), *Ship->VisualKey.ToString()));
			}
			Report.Passed.Add(FString::Printf(TEXT("Greybox mapping for '%s' exists."), *Ship->VisualKey.ToString()));
		}
	}
	for (const FVisualSetDefinition* Set : GetAll<FVisualSetDefinition>())
	{
		for (const FVisualEntry& Entry : Set->Entries)
		{
			for (const FVisualMarker& Marker : Entry.Greybox.Markers)
			{
				const FString Name = Marker.Name.ToString();
				if (!Name.StartsWith(TEXT("HP_"), ESearchCase::CaseSensitive) && !Name.StartsWith(TEXT("ENG_"), ESearchCase::CaseSensitive)
					&& !Name.StartsWith(TEXT("HANGAR_"), ESearchCase::CaseSensitive) && !Name.StartsWith(TEXT("CAM_"), ESearchCase::CaseSensitive))
				{
					Report.Warnings.Add(FString::Printf(TEXT("Marker '%s' on '%s/%s' does not follow the naming prefixes (HP_, ENG_, HANGAR_, CAM_)."),
						*Name, *Set->Id.ToString(), *Entry.VisualKey.ToString()));
				}
			}
		}
	}

	// Combat data: layouts, weapons, projectiles.
	for (const FHardpointLayoutDefinition* Layout : GetAll<FHardpointLayoutDefinition>())
	{
		TSet<FName> Seen;
		for (const FHardpointSlot& Slot : Layout->Slots)
		{
			const FString Where = Layout->Id.ToString() + TEXT("/") + Slot.SlotId.ToString();
			if (Slot.SlotId.IsNone())
			{
				Report.Errors.Add(FString::Printf(TEXT("[Hardpoint] Layout '%s' has a slot with no slotId."), *Layout->Id.ToString()));
				continue;
			}
			bool bAlreadySeen = false;
			Seen.Add(Slot.SlotId, &bAlreadySeen);
			if (bAlreadySeen)
			{
				Report.Errors.Add(FString::Printf(TEXT("[Hardpoint] Layout '%s' has duplicate slotId '%s'."), *Layout->Id.ToString(), *Slot.SlotId.ToString()));
			}
			if (Slot.YawMin >= Slot.YawMax || Slot.PitchMin >= Slot.PitchMax)
			{
				Report.Errors.Add(FString::Printf(TEXT("[Hardpoint] '%s' has an empty firing arc (min must be below max)."), *Where));
			}
			if (Slot.Type == EHardpointType::Weapon)
			{
				if (Slot.Weapon == nullptr)
				{
					Report.Errors.Add(FString::Printf(TEXT("[Hardpoint] Weapon slot '%s' has no weapon."), *Where));
				}
				else if (Slot.Weapon->ProjectileDefinition == nullptr)
				{
					Report.Errors.Add(FString::Printf(TEXT("[Weapon] '%s' (used by '%s') has no projectile."), *Slot.Weapon->Id.ToString(), *Where));
				}
			}
		}
		Report.Passed.Add(FString::Printf(TEXT("Hardpoint layout checked: %s"), *Layout->Id.ToString()));
	}
	for (const FWeaponDefinition* Weapon : GetAll<FWeaponDefinition>())
	{
		if (Weapon->RangeMeters <= 0.f) Report.Errors.Add(FString::Printf(TEXT("[Weapon] '%s' has no range."), *Weapon->Id.ToString()));
		if (Weapon->FireRateRoundsPerSec <= 0.f) Report.Errors.Add(FString::Printf(TEXT("[Weapon] '%s' has a fire rate of 0."), *Weapon->Id.ToString()));
	}
	for (const FProjectileDefinition* Projectile : GetAll<FProjectileDefinition>())
	{
		if (Projectile->Speed <= 0.f) Report.Errors.Add(FString::Printf(TEXT("[Projectile] '%s' has speed 0."), *Projectile->Id.ToString()));
		if (Projectile->LifetimeSeconds <= 0.f) Report.Errors.Add(FString::Printf(TEXT("[Projectile] '%s' has lifetime 0."), *Projectile->Id.ToString()));
	}

	return Report;
}
