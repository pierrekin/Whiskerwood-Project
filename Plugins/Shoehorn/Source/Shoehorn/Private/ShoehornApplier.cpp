#include "ShoehornTypes.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "UObject/UnrealType.h"

namespace
{
	bool ParsePropertyFlag(const FString& Name, EPropertyFlags& OutFlag)
	{
		static const TMap<FString, EPropertyFlags> FlagMap = {
			{ TEXT("CPF_Edit"), CPF_Edit },
			{ TEXT("CPF_ConstParm"), CPF_ConstParm },
			{ TEXT("CPF_BlueprintVisible"), CPF_BlueprintVisible },
			{ TEXT("CPF_BlueprintReadOnly"), CPF_BlueprintReadOnly },
			{ TEXT("CPF_EditConst"), CPF_EditConst },
			{ TEXT("CPF_DisableEditOnInstance"), CPF_DisableEditOnInstance },
			{ TEXT("CPF_DisableEditOnTemplate"), CPF_DisableEditOnTemplate },
			{ TEXT("CPF_Protected"), CPF_Protected },
			{ TEXT("CPF_ExposeOnSpawn"), CPF_ExposeOnSpawn },
			{ TEXT("CPF_BlueprintAssignable"), CPF_BlueprintAssignable },
			{ TEXT("CPF_BlueprintCallable"), CPF_BlueprintCallable },
		};
		if (const EPropertyFlags* Found = FlagMap.Find(Name))
		{
			OutFlag = *Found;
			return true;
		}
		return false;
	}

	bool ParseFunctionFlag(const FString& Name, EFunctionFlags& OutFlag)
	{
		static const TMap<FString, EFunctionFlags> FlagMap = {
			{ TEXT("FUNC_Public"), FUNC_Public },
			{ TEXT("FUNC_Private"), FUNC_Private },
			{ TEXT("FUNC_Protected"), FUNC_Protected },
			{ TEXT("FUNC_BlueprintCallable"), FUNC_BlueprintCallable },
			{ TEXT("FUNC_BlueprintPure"), FUNC_BlueprintPure },
			{ TEXT("FUNC_BlueprintEvent"), FUNC_BlueprintEvent },
			{ TEXT("FUNC_Const"), FUNC_Const },
			{ TEXT("FUNC_Static"), FUNC_Static },
		};
		if (const EFunctionFlags* Found = FlagMap.Find(Name))
		{
			OutFlag = *Found;
			return true;
		}
		return false;
	}

	UClass* FindClassByPath(const FString& Path)
	{
		if (Path.IsEmpty())
		{
			return nullptr;
		}
		if (UClass* Found = FindObject<UClass>(nullptr, *Path))
		{
			return Found;
		}
		if (UClass* Found = FindFirstObject<UClass>(*Path, EFindFirstObjectOptions::EnsureIfAmbiguous))
		{
			return Found;
		}
		return LoadObject<UClass>(nullptr, *Path);
	}

	UStruct* FindStructOrClassByPath(const FString& Path, bool bAllowLoad)
	{
		if (UStruct* Found = FindObject<UStruct>(nullptr, *Path))
		{
			return Found;
		}
		// Handle "/Game/Foo/Bar" shorthand for "/Game/Foo/Bar.Bar_C"
		if (Path.StartsWith(TEXT("/Game/")) && !Path.Contains(TEXT(".")))
		{
			const FString AssetName = FPaths::GetBaseFilename(Path);
			const FString GeneratedPath = FString::Printf(TEXT("%s.%s_C"), *Path, *AssetName);
			if (UStruct* Found = FindObject<UStruct>(nullptr, *GeneratedPath))
			{
				return Found;
			}
		}
		if (bAllowLoad)
		{
			return LoadObject<UStruct>(nullptr, *Path);
		}
		return nullptr;
	}

	FProperty* FindPropertyCaseInsensitive(UStruct* Struct, const FString& PropName)
	{
		if (!Struct)
		{
			return nullptr;
		}
		if (FProperty* Exact = Struct->FindPropertyByName(FName(*PropName)))
		{
			return Exact;
		}
		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			if (It->GetName().Equals(PropName, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}
		return nullptr;
	}

	UFunction* FindFunctionCaseInsensitive(UClass* Class, const FString& FuncName)
	{
		if (!Class)
		{
			return nullptr;
		}
		if (UFunction* Exact = Class->FindFunctionByName(FName(*FuncName)))
		{
			return Exact;
		}
		for (TFieldIterator<UFunction> It(Class, EFieldIteratorFlags::IncludeSuper); It; ++It)
		{
			if (It->GetName().Equals(FuncName, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}
		return nullptr;
	}

	bool WidenPropertyClass(
		FProperty* Prop,
		const TArray<FString>& Candidates,
		const TArray<FString>& Sources,
		const FString& ContextLabel,
		FShoehornApplyStats& Stats)
	{
		if (Candidates.Num() == 0)
		{
			return false;
		}

		// Unwrap containers (TArray / TSet / TMap value) to their element property if applicable
		FProperty* TargetProp = Prop;
		if (FArrayProperty* Arr = CastField<FArrayProperty>(Prop))
		{
			TargetProp = Arr->Inner;
		}
		else if (FSetProperty* SetProp = CastField<FSetProperty>(Prop))
		{
			TargetProp = SetProp->ElementProp;
		}
		else if (FMapProperty* MapProp = CastField<FMapProperty>(Prop))
		{
			TargetProp = MapProp->ValueProp;
		}

		if (FClassProperty* ClassProp = CastField<FClassProperty>(TargetProp))
		{
			FString Error;
			UClass* Target = Shoehorn::ResolveWidestCommonAncestor(ClassProp->MetaClass, Candidates, Sources, ContextLabel, Error);
			if (!Target)
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s"), *Error);
				++Stats.Errors;
				return false;
			}
			ClassProp->MetaClass = Target;
			return true;
		}

		if (FSoftClassProperty* SoftClassProp = CastField<FSoftClassProperty>(TargetProp))
		{
			FString Error;
			UClass* Target = Shoehorn::ResolveWidestCommonAncestor(SoftClassProp->MetaClass, Candidates, Sources, ContextLabel, Error);
			if (!Target)
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s"), *Error);
				++Stats.Errors;
				return false;
			}
			SoftClassProp->MetaClass = Target;
			return true;
		}

		if (FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(TargetProp))
		{
			FString Error;
			UClass* Target = Shoehorn::ResolveWidestCommonAncestor(ObjProp->PropertyClass, Candidates, Sources, ContextLabel, Error);
			if (!Target)
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s"), *Error);
				++Stats.Errors;
				return false;
			}
			ObjProp->PropertyClass = Target;
			return true;
		}

		UE_LOG(LogShoehorn, Warning, TEXT("%s: cannot widen non-object property type '%s'"),
			*ContextLabel, *Prop->GetClass()->GetName());
		++Stats.Warnings;
		return false;
	}

	enum class EShoehornScalarTarget : uint8
	{
		None = 0,
		Int32,
		Int64,
		Float,
		Double,
	};

	bool ParseScalarTarget(const FString& Name, EShoehornScalarTarget& OutTarget)
	{
		const FString Lower = Name.ToLower();
		if (Lower == TEXT("intproperty") || Lower == TEXT("int") || Lower == TEXT("int32"))
		{
			OutTarget = EShoehornScalarTarget::Int32;
			return true;
		}
		if (Lower == TEXT("int64property") || Lower == TEXT("int64"))
		{
			OutTarget = EShoehornScalarTarget::Int64;
			return true;
		}
		if (Lower == TEXT("floatproperty") || Lower == TEXT("float"))
		{
			OutTarget = EShoehornScalarTarget::Float;
			return true;
		}
		if (Lower == TEXT("doubleproperty") || Lower == TEXT("double"))
		{
			OutTarget = EShoehornScalarTarget::Double;
			return true;
		}
		return false;
	}

	bool IsWhitelistedScalarSource(const FProperty* Prop, EShoehornScalarTarget Target)
	{
		if (!Prop)
		{
			return false;
		}
		if (Target == EShoehornScalarTarget::Int32)
		{
			return CastField<FInt8Property>(Prop) != nullptr
				|| CastField<FInt16Property>(Prop) != nullptr
				|| CastField<FUInt16Property>(Prop) != nullptr
				|| CastField<FUInt32Property>(Prop) != nullptr
				|| CastField<FIntProperty>(Prop) != nullptr;
		}
		if (Target == EShoehornScalarTarget::Int64)
		{
			return CastField<FInt8Property>(Prop) != nullptr
				|| CastField<FInt16Property>(Prop) != nullptr
				|| CastField<FUInt16Property>(Prop) != nullptr
				|| CastField<FIntProperty>(Prop) != nullptr
				|| CastField<FUInt32Property>(Prop) != nullptr
				|| CastField<FUInt64Property>(Prop) != nullptr
				|| CastField<FInt64Property>(Prop) != nullptr;
		}
		if (Target == EShoehornScalarTarget::Float || Target == EShoehornScalarTarget::Double)
		{
			return CastField<FFloatProperty>(Prop) != nullptr
				|| CastField<FDoubleProperty>(Prop) != nullptr;
		}
		return false;
	}

	FProperty* RetypePropertyInStruct(
		UStruct* Struct,
		FProperty* OldProp,
		const TArray<FString>& Candidates,
		const TArray<FString>& Sources,
		const FString& ContextLabel,
		FShoehornApplyStats& Stats)
	{
		if (Candidates.Num() == 0 || !Struct || !OldProp)
		{
			return OldProp;
		}

		// Resolve target monotonically across candidates (Int64 > Int32, Double > Float)
		EShoehornScalarTarget Target = EShoehornScalarTarget::None;
		for (int32 Idx = 0; Idx < Candidates.Num(); ++Idx)
		{
			EShoehornScalarTarget Cand = EShoehornScalarTarget::None;
			const FString Source = Sources.IsValidIndex(Idx) ? Sources[Idx] : TEXT("<unknown>");
			if (!ParseScalarTarget(Candidates[Idx], Cand))
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s: unsupported retype target '%s' (from %s)"),
					*ContextLabel, *Candidates[Idx], *Source);
				++Stats.Errors;
				return OldProp;
			}
			if (Target == EShoehornScalarTarget::None)
			{
				Target = Cand;
			}
			else if ((Target == EShoehornScalarTarget::Int32 && Cand == EShoehornScalarTarget::Int64)
				|| (Target == EShoehornScalarTarget::Int64 && Cand == EShoehornScalarTarget::Int32))
			{
				Target = EShoehornScalarTarget::Int64;
			}
			else if ((Target == EShoehornScalarTarget::Float && Cand == EShoehornScalarTarget::Double)
				|| (Target == EShoehornScalarTarget::Double && Cand == EShoehornScalarTarget::Float))
			{
				Target = EShoehornScalarTarget::Double;
			}
			else if (Target != Cand)
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s: incompatible retype targets (from %s)"),
					*ContextLabel, *Source);
				++Stats.Errors;
				return OldProp;
			}
		}

		if (!IsWhitelistedScalarSource(OldProp, Target))
		{
			UE_LOG(LogShoehorn, Error, TEXT("%s: refusing unsafe retype from '%s'"),
				*ContextLabel, *OldProp->GetClass()->GetName());
			++Stats.Errors;
			return OldProp;
		}

		// Only replace properties owned directly by Struct
		FField** PrevChildNext = &Struct->ChildProperties;
		while (*PrevChildNext && *PrevChildNext != OldProp)
		{
			PrevChildNext = &((*PrevChildNext)->Next);
		}
		if (*PrevChildNext != OldProp)
		{
			UE_LOG(LogShoehorn, Warning, TEXT("%s: cannot retype inherited property; declare retype on the owning struct '%s'"),
				*ContextLabel, *OldProp->GetOwnerStruct()->GetPathName());
			++Stats.Warnings;
			return OldProp;
		}

		FProperty* NewProp = nullptr;
		switch (Target)
		{
		case EShoehornScalarTarget::Int32:
			NewProp = new FIntProperty(Struct, OldProp->GetFName());
			break;
		case EShoehornScalarTarget::Int64:
			NewProp = new FInt64Property(Struct, OldProp->GetFName());
			break;
		case EShoehornScalarTarget::Float:
			NewProp = new FFloatProperty(Struct, OldProp->GetFName());
			break;
		case EShoehornScalarTarget::Double:
			NewProp = new FDoubleProperty(Struct, OldProp->GetFName());
			break;
		default:
			return OldProp;
		}

		struct FPropertyOffsetHelper : public FProperty
		{
			static void SetOffset(FProperty* Prop, int32 InOffset)
			{
				static_cast<FPropertyOffsetHelper*>(Prop)->SetOffset_Internal(InOffset);
			}
		};

		NewProp->PropertyFlags = OldProp->PropertyFlags;
		NewProp->ArrayDim = OldProp->ArrayDim;
		NewProp->RepIndex = OldProp->RepIndex;
		FPropertyOffsetHelper::SetOffset(NewProp, OldProp->GetOffset_ForInternal());

		// Splice into ChildProperties
		NewProp->Next = OldProp->Next;
		*PrevChildNext = NewProp;

		// Splice into PropertyLink
		FProperty** PrevLink = &Struct->PropertyLink;
		while (*PrevLink && *PrevLink != OldProp)
		{
			PrevLink = &((*PrevLink)->PropertyLinkNext);
		}
		if (*PrevLink == OldProp)
		{
			NewProp->PropertyLinkNext = OldProp->PropertyLinkNext;
			*PrevLink = NewProp;
		}

		return NewProp;
	}

	bool ApplyPropertyRule(UStruct* Struct, const FString& PropName, const FShoehornPropertyRule& Rule, FShoehornApplyStats& Stats)
	{
		const FString ContextLabel = FString::Printf(TEXT("%s:%s"), *Struct->GetPathName(), *PropName);
		FProperty* Prop = FindPropertyCaseInsensitive(Struct, PropName);
		if (!Prop)
		{
			UE_LOG(LogShoehorn, Warning, TEXT("%s not found (from %s)"),
				*ContextLabel, *FString::Join(Rule.Sources, TEXT(", ")));
			++Stats.Warnings;
			return false;
		}

		bool bModified = false;

		if (Rule.RetypeCandidates.Num() > 0)
		{
			FProperty* Replaced = RetypePropertyInStruct(Struct, Prop, Rule.RetypeCandidates, Rule.RetypeSources, ContextLabel, Stats);
			if (Replaced != Prop)
			{
				Prop = Replaced;
				bModified = true;
			}
		}

		if (Rule.Access == EShoehornPropertyAccess::Readable)
		{
			if (!Prop->HasAnyPropertyFlags(CPF_BlueprintVisible))
			{
				Prop->SetPropertyFlags(CPF_BlueprintVisible | CPF_BlueprintReadOnly);
				bModified = true;
			}
		}
		else if (Rule.Access == EShoehornPropertyAccess::Writable)
		{
			Prop->SetPropertyFlags(CPF_BlueprintVisible);
			Prop->ClearPropertyFlags(CPF_BlueprintReadOnly | CPF_Protected);
			bModified = true;
		}

		if (Rule.bEdit)
		{
			Prop->SetPropertyFlags(CPF_Edit);
			Prop->ClearPropertyFlags(CPF_EditConst | CPF_DisableEditOnInstance | CPF_DisableEditOnTemplate);
			bModified = true;
		}

		for (const FString& FlagName : Rule.SetFlags)
		{
			EPropertyFlags Flag = CPF_None;
			if (ParsePropertyFlag(FlagName, Flag))
			{
				Prop->SetPropertyFlags(Flag);
				bModified = true;
			}
			else
			{
				UE_LOG(LogShoehorn, Warning, TEXT("%s: unknown property flag '%s'"), *ContextLabel, *FlagName);
				++Stats.Warnings;
			}
		}

		for (const FString& FlagName : Rule.ClearFlags)
		{
			EPropertyFlags Flag = CPF_None;
			if (ParsePropertyFlag(FlagName, Flag))
			{
				Prop->ClearPropertyFlags(Flag);
				bModified = true;
			}
			else
			{
				UE_LOG(LogShoehorn, Warning, TEXT("%s: unknown property flag '%s'"), *ContextLabel, *FlagName);
				++Stats.Warnings;
			}
		}

		if (Rule.WidenCandidatePaths.Num() > 0)
		{
			if (WidenPropertyClass(Prop, Rule.WidenCandidatePaths, Rule.WidenSources, ContextLabel, Stats))
			{
				bModified = true;
			}
		}

		if (bModified)
		{
			++Stats.PropertiesApplied;
		}
		return bModified;
	}

	bool ApplyFunctionRule(UClass* Class, const FString& FuncName, const FShoehornFunctionRule& Rule, FShoehornApplyStats& Stats)
	{
		const FString ContextLabel = FString::Printf(TEXT("%s::%s"), *Class->GetPathName(), *FuncName);
		UFunction* Func = FindFunctionCaseInsensitive(Class, FuncName);
		if (!Func)
		{
			UE_LOG(LogShoehorn, Warning, TEXT("%s not found (from %s)"),
				*ContextLabel, *FString::Join(Rule.Sources, TEXT(", ")));
			++Stats.Warnings;
			return false;
		}

		bool bModified = false;

		if (Rule.bCallable)
		{
			Func->FunctionFlags |= (FUNC_BlueprintCallable | FUNC_Public);
			Func->FunctionFlags &= ~(FUNC_Private | FUNC_Protected);
			bModified = true;
		}
		if (Rule.bPure)
		{
			Func->FunctionFlags |= FUNC_BlueprintPure;
			bModified = true;
		}
		if (Rule.bOverrideable)
		{
			Func->FunctionFlags |= FUNC_BlueprintEvent;
			bModified = true;
		}

		for (const FString& FlagName : Rule.SetFlags)
		{
			EFunctionFlags Flag = FUNC_None;
			if (ParseFunctionFlag(FlagName, Flag))
			{
				Func->FunctionFlags |= Flag;
				bModified = true;
			}
			else
			{
				UE_LOG(LogShoehorn, Warning, TEXT("%s: unknown function flag '%s'"), *ContextLabel, *FlagName);
				++Stats.Warnings;
			}
		}

		for (const FString& FlagName : Rule.ClearFlags)
		{
			EFunctionFlags Flag = FUNC_None;
			if (ParseFunctionFlag(FlagName, Flag))
			{
				Func->FunctionFlags &= ~Flag;
				bModified = true;
			}
			else
			{
				UE_LOG(LogShoehorn, Warning, TEXT("%s: unknown function flag '%s'"), *ContextLabel, *FlagName);
				++Stats.Warnings;
			}
		}

		for (const auto& ParamPair : Rule.WidenParamCandidates)
		{
			FProperty* ParamProp = FindPropertyCaseInsensitive(Func, ParamPair.Key);
			if (!ParamProp)
			{
				UE_LOG(LogShoehorn, Warning, TEXT("%s(%s): parameter not found"), *ContextLabel, *ParamPair.Key);
				++Stats.Warnings;
				continue;
			}
			const TArray<FString>& ParamSources = Rule.WidenParamSources.FindChecked(ParamPair.Key);
			if (WidenPropertyClass(ParamProp, ParamPair.Value, ParamSources,
				FString::Printf(TEXT("%s(%s)"), *ContextLabel, *ParamPair.Key), Stats))
			{
				bModified = true;
			}
		}

		if (bModified)
		{
			++Stats.FunctionsApplied;
		}
		return bModified;
	}

	bool ApplyTypeRule(UStruct* Struct, const FShoehornTypeRule& Rule, FShoehornApplyStats& Stats)
	{
		bool bModified = false;
#if WITH_METADATA
		if (Rule.bBlueprintType)
		{
			Struct->SetMetaData(TEXT("BlueprintType"), TEXT("true"));
			bModified = true;
		}
		if (Rule.bBlueprintable)
		{
			if (UClass* Class = Cast<UClass>(Struct))
			{
				Class->SetMetaData(TEXT("IsBlueprintBase"), TEXT("true"));
				bModified = true;
			}
		}
#endif
		if (bModified)
		{
			++Stats.TypesApplied;
		}
		return bModified;
	}

	bool PathMatchesStruct(const FString& RulePath, const UStruct* Struct)
	{
		if (!Struct)
		{
			return false;
		}
		const FString StructPath = Struct->GetPathName();
		if (StructPath.Equals(RulePath, ESearchCase::IgnoreCase))
		{
			return true;
		}
		// Match "/Game/UI/Foo" against "/Game/UI/Foo.Foo_C"
		if (!RulePath.Contains(TEXT(".")))
		{
			const FString AssetName = FPaths::GetBaseFilename(RulePath);
			const FString GeneratedPath = FString::Printf(TEXT("%s.%s_C"), *RulePath, *AssetName);
			if (StructPath.Equals(GeneratedPath, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}
}

UClass* Shoehorn::ResolveWidestCommonAncestor(
	UClass* OriginalClass,
	const TArray<FString>& CandidatePaths,
	const TArray<FString>& Sources,
	const FString& ContextLabel,
	FString& OutError)
{
	if (!OriginalClass)
	{
		OutError = FString::Printf(TEXT("%s: original property class is null"), *ContextLabel);
		return nullptr;
	}

	UClass* Widest = nullptr;
	FString WidestSource;

	for (int32 Idx = 0; Idx < CandidatePaths.Num(); ++Idx)
	{
		const FString& CandPath = CandidatePaths[Idx];
		const FString Source = Sources.IsValidIndex(Idx) ? Sources[Idx] : TEXT("<unknown>");
		UClass* CandClass = FindClassByPath(CandPath);
		if (!CandClass)
		{
			OutError = FString::Printf(TEXT("%s: widen target class '%s' not found (from %s)"),
				*ContextLabel, *CandPath, *Source);
			return nullptr;
		}

		// Runtime safety: can only widen to an actual ancestor of OriginalClass
		if (!OriginalClass->IsChildOf(CandClass))
		{
			OutError = FString::Printf(
				TEXT("%s: refusing unsafe widen from '%s' to non-ancestor '%s' (from %s)"),
				*ContextLabel, *OriginalClass->GetPathName(), *CandClass->GetPathName(), *Source);
			return nullptr;
		}

		if (!Widest)
		{
			Widest = CandClass;
			WidestSource = Source;
		}
		else if (Widest->IsChildOf(CandClass))
		{
			// CandClass is a more general ancestor than Widest
			Widest = CandClass;
			WidestSource = Source;
		}
		else if (!CandClass->IsChildOf(Widest))
		{
			OutError = FString::Printf(
				TEXT("%s: conflicting widen targets '%s' (%s) and '%s' (%s)"),
				*ContextLabel, *Widest->GetPathName(), *WidestSource, *CandClass->GetPathName(), *Source);
			return nullptr;
		}
	}

	return Widest;
}

FShoehornApplyStats Shoehorn::ApplyRuleSet(const FShoehornRuleSet& RuleSet)
{
	FShoehornApplyStats Stats;

	for (const auto& TypePair : RuleSet.Properties)
	{
		const bool bIsScript = TypePair.Key.StartsWith(TEXT("/Script/"));
		UStruct* Struct = FindStructOrClassByPath(TypePair.Key, false);
		if (!Struct)
		{
			if (bIsScript)
			{
				UE_LOG(LogShoehorn, Warning, TEXT("Native type '%s' not found"), *TypePair.Key);
				++Stats.Warnings;
			}
			// /Game/ Blueprints not yet loaded will be patched in ApplyRulesToObject via OnAssetLoaded
			continue;
		}
		for (const auto& PropPair : TypePair.Value)
		{
			ApplyPropertyRule(Struct, PropPair.Key, PropPair.Value, Stats);
		}
	}

	for (const auto& TypePair : RuleSet.Functions)
	{
		const bool bIsScript = TypePair.Key.StartsWith(TEXT("/Script/"));
		UClass* Class = Cast<UClass>(FindStructOrClassByPath(TypePair.Key, false));
		if (!Class)
		{
			if (bIsScript)
			{
				UE_LOG(LogShoehorn, Warning, TEXT("Native class '%s' not found"), *TypePair.Key);
				++Stats.Warnings;
			}
			continue;
		}
		for (const auto& FuncPair : TypePair.Value)
		{
			ApplyFunctionRule(Class, FuncPair.Key, FuncPair.Value, Stats);
		}
	}

	for (const auto& TypePair : RuleSet.Types)
	{
		const bool bIsScript = TypePair.Key.StartsWith(TEXT("/Script/"));
		UStruct* Struct = FindStructOrClassByPath(TypePair.Key, false);
		if (!Struct)
		{
			if (bIsScript)
			{
				UE_LOG(LogShoehorn, Warning, TEXT("Native type '%s' not found"), *TypePair.Key);
				++Stats.Warnings;
			}
			continue;
		}
		ApplyTypeRule(Struct, TypePair.Value, Stats);
	}

	return Stats;
}

FShoehornApplyStats Shoehorn::ApplyRulesToObject(const FShoehornRuleSet& RuleSet, UObject* LoadedObject)
{
	FShoehornApplyStats Stats;
	if (!LoadedObject)
	{
		return Stats;
	}

	UStruct* TargetStruct = Cast<UStruct>(LoadedObject);
	if (!TargetStruct)
	{
		if (UBlueprint* BP = Cast<UBlueprint>(LoadedObject))
		{
			TargetStruct = BP->GeneratedClass;
		}
	}
	if (!TargetStruct)
	{
		return Stats;
	}

	for (const auto& TypePair : RuleSet.Properties)
	{
		if (PathMatchesStruct(TypePair.Key, TargetStruct))
		{
			for (const auto& PropPair : TypePair.Value)
			{
				ApplyPropertyRule(TargetStruct, PropPair.Key, PropPair.Value, Stats);
			}
		}
	}

	if (UClass* TargetClass = Cast<UClass>(TargetStruct))
	{
		for (const auto& TypePair : RuleSet.Functions)
		{
			if (PathMatchesStruct(TypePair.Key, TargetClass))
			{
				for (const auto& FuncPair : TypePair.Value)
				{
					ApplyFunctionRule(TargetClass, FuncPair.Key, FuncPair.Value, Stats);
				}
			}
		}
	}

	for (const auto& TypePair : RuleSet.Types)
	{
		if (PathMatchesStruct(TypePair.Key, TargetStruct))
		{
			ApplyTypeRule(TargetStruct, TypePair.Value, Stats);
		}
	}

	return Stats;
}
