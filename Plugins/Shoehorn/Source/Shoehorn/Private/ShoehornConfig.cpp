#include "ShoehornTypes.h"
#include "ShoehornSettings.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	// Strip // and /* */ comments while preserving string literals and newlines
	FString StripJsonComments(const FString& Input)
	{
		FString Out;
		Out.Reserve(Input.Len());

		bool bInString = false;
		bool bEscaped = false;
		const int32 Len = Input.Len();

		for (int32 i = 0; i < Len; ++i)
		{
			const TCHAR C = Input[i];
			const TCHAR Next = (i + 1 < Len) ? Input[i + 1] : TEXT('\0');

			if (bInString)
			{
				Out.AppendChar(C);
				if (bEscaped)
				{
					bEscaped = false;
				}
				else if (C == TEXT('\\'))
				{
					bEscaped = true;
				}
				else if (C == TEXT('"'))
				{
					bInString = false;
				}
				continue;
			}

			if (C == TEXT('"'))
			{
				bInString = true;
				Out.AppendChar(C);
			}
			else if (C == TEXT('/') && Next == TEXT('/'))
			{
				i += 2;
				while (i < Len && Input[i] != TEXT('\n'))
				{
					++i;
				}
				if (i < Len)
				{
					Out.AppendChar(TEXT('\n'));
				}
			}
			else if (C == TEXT('/') && Next == TEXT('*'))
			{
				i += 2;
				while (i + 1 < Len && !(Input[i] == TEXT('*') && Input[i + 1] == TEXT('/')))
				{
					if (Input[i] == TEXT('\n'))
					{
						Out.AppendChar(TEXT('\n'));
					}
					++i;
				}
				++i; // skip '/'
			}
			else
			{
				Out.AppendChar(C);
			}
		}

		return Out;
	}

	void ExpandPatternSegments(
		const FString& CurrentDir,
		const TArray<FString>& Segments,
		int32 Index,
		TArray<FString>& OutFiles)
	{
		if (Index >= Segments.Num())
		{
			return;
		}

		IFileManager& FM = IFileManager::Get();
		const FString& Seg = Segments[Index];
		const bool bIsLast = (Index == Segments.Num() - 1);

		if (bIsLast)
		{
			if (!FM.DirectoryExists(*CurrentDir))
			{
				return;
			}
			TArray<FString> Found;
			FM.FindFiles(Found, *(CurrentDir / Seg), true, false);
			Found.Sort();
			for (const FString& Name : Found)
			{
				OutFiles.AddUnique(FPaths::ConvertRelativePathToFull(CurrentDir / Name));
			}
			return;
		}

		if (Seg.Contains(TEXT("*")) || Seg.Contains(TEXT("?")))
		{
			if (!FM.DirectoryExists(*CurrentDir))
			{
				return;
			}
			TArray<FString> SubDirs;
			FM.FindFiles(SubDirs, *(CurrentDir / Seg), false, true);
			SubDirs.Sort();
			for (const FString& SubDir : SubDirs)
			{
				ExpandPatternSegments(CurrentDir / SubDir, Segments, Index + 1, OutFiles);
			}
		}
		else
		{
			ExpandPatternSegments(CurrentDir / Seg, Segments, Index + 1, OutFiles);
		}
	}

	void ApplyPropertyShorthand(const FString& Token, FShoehornPropertyRule& Rule, const FString& SourceLabel, FShoehornRuleSet& OutRuleSet)
	{
		const FString Lower = Token.ToLower();
		if (Lower == TEXT("readable"))
		{
			if (Rule.Access < EShoehornPropertyAccess::Readable)
			{
				Rule.Access = EShoehornPropertyAccess::Readable;
			}
		}
		else if (Lower == TEXT("writable"))
		{
			Rule.Access = EShoehornPropertyAccess::Writable;
		}
		else if (Lower == TEXT("edit") || Lower == TEXT("editable") || Lower == TEXT("stripeditconst"))
		{
			Rule.bEdit = true;
		}
		else
		{
			OutRuleSet.ParseErrors.Add(FString::Printf(
				TEXT("%s: unknown property shorthand '%s'"), *SourceLabel, *Token));
		}
	}

	void ApplyFunctionShorthand(const FString& Token, FShoehornFunctionRule& Rule, const FString& SourceLabel, FShoehornRuleSet& OutRuleSet)
	{
		const FString Lower = Token.ToLower();
		if (Lower == TEXT("callable"))
		{
			Rule.bCallable = true;
		}
		else if (Lower == TEXT("pure"))
		{
			Rule.bCallable = true;
			Rule.bPure = true;
		}
		else if (Lower == TEXT("overrideable") || Lower == TEXT("event"))
		{
			Rule.bOverrideable = true;
		}
		else
		{
			OutRuleSet.ParseErrors.Add(FString::Printf(
				TEXT("%s: unknown function shorthand '%s'"), *SourceLabel, *Token));
		}
	}

	void ApplyTypeShorthand(const FString& Token, FShoehornTypeRule& Rule, const FString& SourceLabel, FShoehornRuleSet& OutRuleSet)
	{
		const FString Lower = Token.ToLower();
		if (Lower == TEXT("blueprinttype"))
		{
			Rule.bBlueprintType = true;
		}
		else if (Lower == TEXT("blueprintable"))
		{
			Rule.bBlueprintable = true;
		}
		else
		{
			OutRuleSet.ParseErrors.Add(FString::Printf(
				TEXT("%s: unknown type shorthand '%s'"), *SourceLabel, *Token));
		}
	}

	bool ParseTypeChangeObject(
		const TSharedPtr<FJsonValue>& FieldVal,
		const FString& FieldName,
		const FString& SourceLabel,
		FShoehornTypeChange& OutChange,
		FShoehornRuleSet& OutRuleSet)
	{
		if (!FieldVal.IsValid() || FieldVal->Type != EJson::Object)
		{
			OutRuleSet.ParseErrors.Add(FString::Printf(
				TEXT("%s: '%s' must be an object with 'from' and 'to'"), *SourceLabel, *FieldName));
			return false;
		}
		const TSharedPtr<FJsonObject> Obj = FieldVal->AsObject();
		if (!Obj->TryGetStringField(TEXT("from"), OutChange.From) || OutChange.From.IsEmpty()
			|| !Obj->TryGetStringField(TEXT("to"), OutChange.To) || OutChange.To.IsEmpty())
		{
			OutRuleSet.ParseErrors.Add(FString::Printf(
				TEXT("%s: '%s' requires non-empty 'from' and 'to' strings"), *SourceLabel, *FieldName));
			return false;
		}
		OutChange.Source = SourceLabel;
		return true;
	}

	void MergePropertyRule(const TSharedPtr<FJsonValue>& Val, FShoehornPropertyRule& Rule, const FString& SourceLabel, FShoehornRuleSet& OutRuleSet)
	{
		Rule.Sources.AddUnique(SourceLabel);

		if (Val->Type == EJson::String)
		{
			ApplyPropertyShorthand(Val->AsString(), Rule, SourceLabel, OutRuleSet);
			return;
		}

		if (Val->Type == EJson::Array)
		{
			for (const TSharedPtr<FJsonValue>& Item : Val->AsArray())
			{
				if (Item.IsValid() && Item->Type == EJson::String)
				{
					ApplyPropertyShorthand(Item->AsString(), Rule, SourceLabel, OutRuleSet);
				}
			}
			return;
		}

		if (Val->Type == EJson::Object)
		{
			const TSharedPtr<FJsonObject> Obj = Val->AsObject();
			FString AccessStr;
			if (Obj->TryGetStringField(TEXT("access"), AccessStr))
			{
				ApplyPropertyShorthand(AccessStr, Rule, SourceLabel, OutRuleSet);
			}
			bool bEditVal = false;
			if (Obj->TryGetBoolField(TEXT("edit"), bEditVal) && bEditVal)
			{
				Rule.bEdit = true;
			}
			bool bStripEditConst = false;
			if (Obj->TryGetBoolField(TEXT("stripEditConst"), bStripEditConst) && bStripEditConst)
			{
				Rule.bEdit = true;
			}
			if (const TSharedPtr<FJsonValue>* WidenVal = Obj->Values.Find(TEXT("widen")))
			{
				FShoehornTypeChange Change;
				if (ParseTypeChangeObject(*WidenVal, TEXT("widen"), SourceLabel, Change, OutRuleSet))
				{
					Rule.Widens.Add(MoveTemp(Change));
				}
			}
			if (const TSharedPtr<FJsonValue>* RetypeVal = Obj->Values.Find(TEXT("retype")))
			{
				FShoehornTypeChange Change;
				if (ParseTypeChangeObject(*RetypeVal, TEXT("retype"), SourceLabel, Change, OutRuleSet))
				{
					Rule.Retypes.Add(MoveTemp(Change));
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* SetArr = nullptr;
			if (Obj->TryGetArrayField(TEXT("setFlags"), SetArr))
			{
				for (const TSharedPtr<FJsonValue>& Item : *SetArr)
				{
					if (Item.IsValid() && Item->Type == EJson::String)
					{
						Rule.SetFlags.Add(Item->AsString());
					}
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* ClearArr = nullptr;
			if (Obj->TryGetArrayField(TEXT("clearFlags"), ClearArr))
			{
				for (const TSharedPtr<FJsonValue>& Item : *ClearArr)
				{
					if (Item.IsValid() && Item->Type == EJson::String)
					{
						Rule.ClearFlags.Add(Item->AsString());
					}
				}
			}
			return;
		}

		OutRuleSet.ParseErrors.Add(FString::Printf(
			TEXT("%s: property rule must be a string, array, or object"), *SourceLabel));
	}

	void MergeFunctionRule(const TSharedPtr<FJsonValue>& Val, FShoehornFunctionRule& Rule, const FString& SourceLabel, FShoehornRuleSet& OutRuleSet)
	{
		Rule.Sources.AddUnique(SourceLabel);

		if (Val->Type == EJson::String)
		{
			ApplyFunctionShorthand(Val->AsString(), Rule, SourceLabel, OutRuleSet);
			return;
		}

		if (Val->Type == EJson::Array)
		{
			for (const TSharedPtr<FJsonValue>& Item : Val->AsArray())
			{
				if (Item.IsValid() && Item->Type == EJson::String)
				{
					ApplyFunctionShorthand(Item->AsString(), Rule, SourceLabel, OutRuleSet);
				}
			}
			return;
		}

		if (Val->Type == EJson::Object)
		{
			const TSharedPtr<FJsonObject> Obj = Val->AsObject();
			bool bFlag = false;
			if (Obj->TryGetBoolField(TEXT("callable"), bFlag) && bFlag)
			{
				Rule.bCallable = true;
			}
			if (Obj->TryGetBoolField(TEXT("pure"), bFlag) && bFlag)
			{
				Rule.bCallable = true;
				Rule.bPure = true;
			}
			if (Obj->TryGetBoolField(TEXT("overrideable"), bFlag) && bFlag)
			{
				Rule.bOverrideable = true;
			}

			const TSharedPtr<FJsonObject>* WidenParams = nullptr;
			if (Obj->TryGetObjectField(TEXT("widenParams"), WidenParams))
			{
				for (const auto& Pair : (*WidenParams)->Values)
				{
					FShoehornTypeChange Change;
					if (ParseTypeChangeObject(Pair.Value, TEXT("widenParams"), SourceLabel, Change, OutRuleSet))
					{
						Rule.WidenParams.FindOrAdd(FString(Pair.Key)).Add(MoveTemp(Change));
					}
				}
			}

			const TArray<TSharedPtr<FJsonValue>>* SetArr = nullptr;
			if (Obj->TryGetArrayField(TEXT("setFlags"), SetArr))
			{
				for (const TSharedPtr<FJsonValue>& Item : *SetArr)
				{
					if (Item.IsValid() && Item->Type == EJson::String)
					{
						Rule.SetFlags.Add(Item->AsString());
					}
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* ClearArr = nullptr;
			if (Obj->TryGetArrayField(TEXT("clearFlags"), ClearArr))
			{
				for (const TSharedPtr<FJsonValue>& Item : *ClearArr)
				{
					if (Item.IsValid() && Item->Type == EJson::String)
					{
						Rule.ClearFlags.Add(Item->AsString());
					}
				}
			}
			return;
		}

		OutRuleSet.ParseErrors.Add(FString::Printf(
			TEXT("%s: function rule must be a string, array, or object"), *SourceLabel));
	}
}

TArray<FString> Shoehorn::DiscoverConfigFiles()
{
	TArray<FString> Files;
	const UShoehornSettings* Settings = GetDefault<UShoehornSettings>();
	if (!Settings)
	{
		return Files;
	}

	const FString ProjectRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	TArray<FString> Patterns;
	if (Settings->bLoadProjectConfig)
	{
		Patterns.Add(TEXT("Config/Shoehorn.jsonc"));
	}
	Patterns.Append(Settings->OverridePaths);

	for (const FString& RawPattern : Patterns)
	{
		FString Pattern = RawPattern;
		Pattern.ReplaceInline(TEXT("\\"), TEXT("/"));
		Pattern.TrimStartAndEndInline();
		if (Pattern.IsEmpty())
		{
			continue;
		}

		TArray<FString> Segments;
		Pattern.ParseIntoArray(Segments, TEXT("/"), true);
		if (Segments.Num() == 0)
		{
			continue;
		}

		ExpandPatternSegments(ProjectRoot, Segments, 0, Files);
	}

	return Files;
}

bool Shoehorn::ParseAndMergeJson(const FString& JsonText, const FString& SourceLabel, FShoehornRuleSet& OutRuleSet)
{
	const FString Stripped = StripJsonComments(JsonText);
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Stripped);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutRuleSet.ParseErrors.Add(FString::Printf(
			TEXT("%s: invalid JSON (%s)"), *SourceLabel, *Reader->GetErrorMessage()));
		return false;
	}

	OutRuleSet.LoadedFiles.AddUnique(SourceLabel);

	const TArray<TSharedPtr<FJsonValue>>* RulesSection = nullptr;
	if (Root->TryGetArrayField(TEXT("rules"), RulesSection))
	{
		for (int32 RuleIndex = 0; RuleIndex < RulesSection->Num(); ++RuleIndex)
		{
			const TSharedPtr<FJsonValue>& Item = (*RulesSection)[RuleIndex];
			if (!Item.IsValid() || Item->Type != EJson::Object)
			{
				OutRuleSet.ParseErrors.Add(FString::Printf(
					TEXT("%s: rules[%d] must be an object"), *SourceLabel, RuleIndex));
				continue;
			}

			const TSharedPtr<FJsonObject> Obj = Item->AsObject();
			FShoehornBulkPropertyRule Rule;
			Rule.Source = SourceLabel;

			if (!Obj->TryGetStringField(TEXT("match"), Rule.Match) || Rule.Match.IsEmpty())
			{
				OutRuleSet.ParseErrors.Add(FString::Printf(
					TEXT("%s: rules[%d] requires a non-empty 'match' string"), *SourceLabel, RuleIndex));
				continue;
			}

			const TSharedPtr<FJsonObject>* WhereObj = nullptr;
			if (Obj->TryGetObjectField(TEXT("where"), WhereObj))
			{
				const TArray<TSharedPtr<FJsonValue>>* WithArr = nullptr;
				if ((*WhereObj)->TryGetArrayField(TEXT("withFlags"), WithArr))
				{
					for (const TSharedPtr<FJsonValue>& FlagItem : *WithArr)
					{
						if (FlagItem.IsValid() && FlagItem->Type == EJson::String)
						{
							Rule.WithFlags.Add(FlagItem->AsString());
						}
					}
				}
				const TArray<TSharedPtr<FJsonValue>>* WithoutArr = nullptr;
				if ((*WhereObj)->TryGetArrayField(TEXT("withoutFlags"), WithoutArr))
				{
					for (const TSharedPtr<FJsonValue>& FlagItem : *WithoutArr)
					{
						if (FlagItem.IsValid() && FlagItem->Type == EJson::String)
						{
							Rule.WithoutFlags.Add(FlagItem->AsString());
						}
					}
				}
				bool bBpSupported = true;
				if ((*WhereObj)->TryGetBoolField(TEXT("blueprintSupported"), bBpSupported))
				{
					Rule.bBlueprintSupported = bBpSupported;
				}
			}

			FString AccessStr;
			if (Obj->TryGetStringField(TEXT("access"), AccessStr))
			{
				FShoehornPropertyRule Temp;
				ApplyPropertyShorthand(AccessStr, Temp, SourceLabel, OutRuleSet);
				Rule.Access = Temp.Access;
				Rule.bEdit = Rule.bEdit || Temp.bEdit;
			}
			bool bEditVal = false;
			if (Obj->TryGetBoolField(TEXT("edit"), bEditVal) && bEditVal)
			{
				Rule.bEdit = true;
			}
			bool bStripEditConst = false;
			if (Obj->TryGetBoolField(TEXT("stripEditConst"), bStripEditConst) && bStripEditConst)
			{
				Rule.bEdit = true;
			}

			const TArray<TSharedPtr<FJsonValue>>* SetArr = nullptr;
			if (Obj->TryGetArrayField(TEXT("setFlags"), SetArr))
			{
				for (const TSharedPtr<FJsonValue>& FlagItem : *SetArr)
				{
					if (FlagItem.IsValid() && FlagItem->Type == EJson::String)
					{
						Rule.SetFlags.Add(FlagItem->AsString());
					}
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* ClearArr = nullptr;
			if (Obj->TryGetArrayField(TEXT("clearFlags"), ClearArr))
			{
				for (const TSharedPtr<FJsonValue>& FlagItem : *ClearArr)
				{
					if (FlagItem.IsValid() && FlagItem->Type == EJson::String)
					{
						Rule.ClearFlags.Add(FlagItem->AsString());
					}
				}
			}

			if (Rule.Access == EShoehornPropertyAccess::None && !Rule.bEdit
				&& Rule.SetFlags.Num() == 0 && Rule.ClearFlags.Num() == 0)
			{
				OutRuleSet.ParseErrors.Add(FString::Printf(
					TEXT("%s: rules[%d] ('%s') has no action (set access, edit, setFlags, or clearFlags)"),
					*SourceLabel, RuleIndex, *Rule.Match));
				continue;
			}

			OutRuleSet.Rules.Add(MoveTemp(Rule));
		}
	}

	const TSharedPtr<FJsonObject>* PropsSection = nullptr;
	if (Root->TryGetObjectField(TEXT("properties"), PropsSection))
	{
		for (const auto& TypePair : (*PropsSection)->Values)
		{
			if (!TypePair.Value.IsValid() || TypePair.Value->Type != EJson::Object)
			{
				continue;
			}
			TMap<FString, FShoehornPropertyRule>& PropMap = OutRuleSet.Properties.FindOrAdd(FString(TypePair.Key));
			for (const auto& PropPair : TypePair.Value->AsObject()->Values)
			{
				if (PropPair.Value.IsValid())
				{
					MergePropertyRule(PropPair.Value, PropMap.FindOrAdd(FString(PropPair.Key)), SourceLabel, OutRuleSet);
				}
			}
		}
	}

	const TSharedPtr<FJsonObject>* FuncsSection = nullptr;
	if (Root->TryGetObjectField(TEXT("functions"), FuncsSection))
	{
		for (const auto& TypePair : (*FuncsSection)->Values)
		{
			if (!TypePair.Value.IsValid() || TypePair.Value->Type != EJson::Object)
			{
				continue;
			}
			TMap<FString, FShoehornFunctionRule>& FuncMap = OutRuleSet.Functions.FindOrAdd(FString(TypePair.Key));
			for (const auto& FuncPair : TypePair.Value->AsObject()->Values)
			{
				if (FuncPair.Value.IsValid())
				{
					MergeFunctionRule(FuncPair.Value, FuncMap.FindOrAdd(FString(FuncPair.Key)), SourceLabel, OutRuleSet);
				}
			}
		}
	}

	const TSharedPtr<FJsonObject>* TypesSection = nullptr;
	if (Root->TryGetObjectField(TEXT("types"), TypesSection))
	{
		for (const auto& TypePair : (*TypesSection)->Values)
		{
			if (!TypePair.Value.IsValid())
			{
				continue;
			}
			FShoehornTypeRule& Rule = OutRuleSet.Types.FindOrAdd(FString(TypePair.Key));
			Rule.Sources.AddUnique(SourceLabel);
			if (TypePair.Value->Type == EJson::String)
			{
				ApplyTypeShorthand(TypePair.Value->AsString(), Rule, SourceLabel, OutRuleSet);
			}
			else if (TypePair.Value->Type == EJson::Array)
			{
				for (const TSharedPtr<FJsonValue>& Item : TypePair.Value->AsArray())
				{
					if (Item.IsValid() && Item->Type == EJson::String)
					{
						ApplyTypeShorthand(Item->AsString(), Rule, SourceLabel, OutRuleSet);
					}
				}
			}
		}
	}

	return true;
}

FShoehornRuleSet Shoehorn::LoadRuleSet(const TArray<FString>& FilePaths)
{
	FShoehornRuleSet RuleSet;
	for (const FString& Path : FilePaths)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			RuleSet.ParseErrors.Add(FString::Printf(TEXT("%s: failed to read file"), *Path));
			continue;
		}
		ParseAndMergeJson(Text, Path, RuleSet);
	}
	return RuleSet;
}
