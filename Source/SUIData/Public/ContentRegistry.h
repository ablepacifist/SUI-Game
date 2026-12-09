#pragma once

#include "CoreMinimal.h"
#include "SuiDefinitions.h"

/** Result of a content validation pass. */
struct FContentValidationReport
{
	TArray<FString> Errors;
	TArray<FString> Warnings;
	TArray<FString> Passed;

	bool HasErrors() const { return Errors.Num() > 0; }
};

/**
 * Every content definition by id. Loads Content/SUI/Data/**.json, links the references between definitions and
 * validates them. Definitions don't change once loaded and their pointers stay valid until Reset.
 */
class SUIDATA_API FContentRegistry
{
public:
	FContentRegistry() = default;
	FContentRegistry(const FContentRegistry&) = delete;
	FContentRegistry& operator=(const FContentRegistry&) = delete;

	/** The registry the game uses, loaded once at startup. */
	static FContentRegistry& Get();

	/** Content/SUI/Data under the project's content directory. */
	static FString DefaultDataDirectory();

	/** Loads every .json file under Directory, recursively, and links. False when anything failed. See OutErrors. */
	bool LoadDirectory(const FString& Directory, TArray<FString>& OutErrors, TArray<FString>* OutWarnings = nullptr);

	/** Parses one definition from JSON text and registers it, no linking. SourceName is used in messages. */
	bool LoadJson(const FString& JsonText, const FString& SourceName, TArray<FString>& OutErrors, TArray<FString>* OutWarnings = nullptr);

	/** Registers an in-memory definition - tests, generated content. Replaces any definition with the same ID. */
	template <typename T>
	T& Add(const T& Definition)
	{
		TSharedRef<T> Copy = MakeShared<T>(Definition);
		Register(Copy, T::StaticStruct());
		return *Copy;
	}

	/** Resolves ID references between definitions. Unresolved ones are reported as errors. */
	void Link(TArray<FString>* OutErrors = nullptr);

	void Reset();

	bool IsLoaded() const { return bLoaded; }
	int32 Num() const { return Entries.Num(); }

	template <typename T>
	const T* Find(FName Id) const
	{
		const FEntry* Entry = Id.IsNone() ? nullptr : Entries.Find(Id);
		return Entry != nullptr && Entry->Struct->IsChildOf(T::StaticStruct()) ? static_cast<const T*>(&Entry->Definition.Get()) : nullptr;
	}

	/** Every definition of type T, or derived, sorted by ID so iteration order never depends on load order. */
	template <typename T>
	TArray<const T*> GetAll() const
	{
		TArray<const T*> Result;
		for (const FName& Id : SortedIds)
		{
			const FEntry& Entry = Entries.FindChecked(Id);
			if (Entry.Struct->IsChildOf(T::StaticStruct()))
			{
				Result.Add(static_cast<const T*>(&Entry.Definition.Get()));
			}
		}
		return Result;
	}

	/** The registered combat rules, or the built-in defaults when none is loaded. */
	const FCombatRulesDefinition& GetCombatRules() const;
	/** The registered damage table, or an empty one, every multiplier 1. */
	const FDamageTableDefinition& GetDamageTable() const;

	/** Checks ids, references, greybox coverage, hardpoints, weapons and projectiles. */
	FContentValidationReport Validate() const;

	/** Where a loaded definition came from, file path, for messages. */
	FString GetSource(FName Id) const;

private:
	struct FEntry
	{
		TSharedRef<FSuiDefinition> Definition;
		UScriptStruct* Struct = nullptr;
		FString Source;
	};

	void Register(const TSharedRef<FSuiDefinition>& Definition, UScriptStruct* Struct, const FString& Source = FString());

	TMap<FName, FEntry> Entries;
	TArray<FName> SortedIds;
	TArray<FString> DuplicateIdErrors;
	TArray<FString> LinkErrors;
	bool bLoaded = false;
};
