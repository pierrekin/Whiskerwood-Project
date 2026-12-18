#pragma once

#include "CoreMinimal.h"

DECLARE_LOG_CATEGORY_EXTERN(LogShoehorn, Log, All);

enum class EShoehornPropertyAccess : uint8
{
	None = 0,
	Readable = 1,
	Writable = 2,
};

struct FShoehornTypeChange
{
	FString From;
	FString To;
	FString Source;
};

struct FShoehornPropertyRule
{
	EShoehornPropertyAccess Access = EShoehornPropertyAccess::None;
	bool bEdit = false; // sets CPF_Edit, clears CPF_EditConst
	TArray<FShoehornTypeChange> Widens;
	TArray<FShoehornTypeChange> Retypes;
	TSet<FString> SetFlags;
	TSet<FString> ClearFlags;
	TArray<FString> Sources;
};

struct FShoehornFunctionRule
{
	bool bCallable = false;
	bool bPure = false;
	bool bOverrideable = false;
	TMap<FString, TArray<FShoehornTypeChange>> WidenParams;
	TSet<FString> SetFlags;
	TSet<FString> ClearFlags;
	TArray<FString> Sources;
};

struct FShoehornTypeRule
{
	bool bBlueprintType = false;
	bool bBlueprintable = false;
	TArray<FString> Sources;
};

struct FShoehornBulkPropertyRule
{
	FString Match; // Wildcard pattern matched against UStruct::GetPathName(), e.g. "/Script/MyGame.*"
	TSet<FString> WithFlags;
	TSet<FString> WithoutFlags;
	TOptional<bool> bBlueprintSupported;
	EShoehornPropertyAccess Access = EShoehornPropertyAccess::None;
	bool bEdit = false;
	TSet<FString> SetFlags;
	TSet<FString> ClearFlags;
	FString Source;
};

struct FShoehornRuleSet
{
	// Bulk pattern rules applied before explicit per-type overrides
	TArray<FShoehornBulkPropertyRule> Rules;
	// Keyed by canonicalized type path (e.g. "/Script/ProjectArco.House" or "/Game/UI/Foo.Foo_C")
	TMap<FString, TMap<FString, FShoehornPropertyRule>> Properties;
	TMap<FString, TMap<FString, FShoehornFunctionRule>> Functions;
	TMap<FString, FShoehornTypeRule> Types;
	TArray<FString> LoadedFiles;
	TArray<FString> ParseErrors;

	void Reset()
	{
		Rules.Reset();
		Properties.Reset();
		Functions.Reset();
		Types.Reset();
		LoadedFiles.Reset();
		ParseErrors.Reset();
	}

	bool IsEmpty() const
	{
		return Rules.Num() == 0 && Properties.Num() == 0 && Functions.Num() == 0 && Types.Num() == 0;
	}
};

struct FShoehornApplyStats
{
	int32 PropertiesApplied = 0;
	int32 FunctionsApplied = 0;
	int32 TypesApplied = 0;
	int32 NoOps = 0;
	int32 Warnings = 0;
	int32 Errors = 0;
};

namespace Shoehorn
{
	// Discover all shoehorn.jsonc files from UShoehornSettings
	TArray<FString> DiscoverConfigFiles();

	// Parse a single JSONC string and merge its rules monotonically into OutRuleSet
	bool ParseAndMergeJson(const FString& JsonText, const FString& SourceLabel, FShoehornRuleSet& OutRuleSet);

	// Load and merge all files from FilePaths
	FShoehornRuleSet LoadRuleSet(const TArray<FString>& FilePaths);

	// Apply all /Script/ rules and any already-loaded /Game/ rules.
	// AppliedKeys tracks rules already patched in this session so reloads do not trigger false no-op errors.
	FShoehornApplyStats ApplyRuleSet(const FShoehornRuleSet& RuleSet, TSet<FString>* AppliedKeys = nullptr);

	// Apply any rules matching a single newly-loaded UObject (e.g. UBlueprint or UBlueprintGeneratedClass)
	FShoehornApplyStats ApplyRulesToObject(const FShoehornRuleSet& RuleSet, UObject* LoadedObject, TSet<FString>* AppliedKeys = nullptr);

	// Resolve the most general ancestor among Widens after asserting every From matches OriginalClass
	UClass* ResolveWidestCommonAncestor(
		UClass* OriginalClass,
		const TArray<FShoehornTypeChange>& Widens,
		const FString& ContextLabel,
		FString& OutError,
		bool bSkipFromCheck = false);
}
