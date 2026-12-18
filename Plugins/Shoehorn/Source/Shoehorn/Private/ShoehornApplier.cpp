#include "ShoehornTypes.h"
#include "ShoehornSettings.h"

#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Runtime/Launch/Resources/Version.h"
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 3)
#include "UObject/PropertyOptional.h"
#endif
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace
{
	void ReportNoOp(const FString& ContextLabel, const TArray<FString>& Sources, FShoehornApplyStats& Stats)
	{
		++Stats.NoOps;
		const UShoehornSettings* Settings = GetDefault<UShoehornSettings>();
		const bool bAsError = Settings ? Settings->bErrorOnNoOpOverrides : true;
		const FString JoinedSources = FString::Join(Sources, TEXT(", "));
		if (bAsError)
		{
			UE_LOG(LogShoehorn, Error, TEXT("%s: override has no effect (already satisfied; from %s)"),
				*ContextLabel, *JoinedSources);
			++Stats.Errors;
		}
		else
		{
			UE_LOG(LogShoehorn, Warning, TEXT("%s: override has no effect (already satisfied; from %s)"),
				*ContextLabel, *JoinedSources);
			++Stats.Warnings;
		}
	}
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
		const TArray<FShoehornTypeChange>& Widens,
		const FString& ContextLabel,
		bool bSkipFromCheck,
		FShoehornApplyStats& Stats)
	{
		if (Widens.Num() == 0)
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
			UClass* Target = Shoehorn::ResolveWidestCommonAncestor(ClassProp->MetaClass, Widens, ContextLabel, Error, bSkipFromCheck);
			if (!Target)
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s"), *Error);
				++Stats.Errors;
				return false;
			}
			if (ClassProp->MetaClass == Target)
			{
				return false;
			}
			ClassProp->MetaClass = Target;
			return true;
		}

		if (FSoftClassProperty* SoftClassProp = CastField<FSoftClassProperty>(TargetProp))
		{
			FString Error;
			UClass* Target = Shoehorn::ResolveWidestCommonAncestor(SoftClassProp->MetaClass, Widens, ContextLabel, Error, bSkipFromCheck);
			if (!Target)
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s"), *Error);
				++Stats.Errors;
				return false;
			}
			if (SoftClassProp->MetaClass == Target)
			{
				return false;
			}
			SoftClassProp->MetaClass = Target;
			return true;
		}

		if (FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(TargetProp))
		{
			FString Error;
			UClass* Target = Shoehorn::ResolveWidestCommonAncestor(ObjProp->PropertyClass, Widens, ContextLabel, Error, bSkipFromCheck);
			if (!Target)
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s"), *Error);
				++Stats.Errors;
				return false;
			}
			if (ObjProp->PropertyClass == Target)
			{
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
		const TArray<FShoehornTypeChange>& Retypes,
		const FString& ContextLabel,
		bool bSkipFromCheck,
		FShoehornApplyStats& Stats)
	{
		if (Retypes.Num() == 0 || !Struct || !OldProp)
		{
			return OldProp;
		}

		const FString ActualTypeName = OldProp->GetClass()->GetName();

		// Resolve target monotonically across candidates (Int64 > Int32, Double > Float)
		EShoehornScalarTarget Target = EShoehornScalarTarget::None;
		for (const FShoehornTypeChange& Entry : Retypes)
		{
			EShoehornScalarTarget Cand = EShoehornScalarTarget::None;
			if (!ParseScalarTarget(Entry.To, Cand))
			{
				UE_LOG(LogShoehorn, Error, TEXT("%s: unsupported retype target '%s' (from %s)"),
					*ContextLabel, *Entry.To, *Entry.Source);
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
					*ContextLabel, *Entry.Source);
				++Stats.Errors;
				return OldProp;
			}
		}

		// No-op if the property is already the requested scalar type
		const bool bAlreadyTarget =
			(Target == EShoehornScalarTarget::Int32 && CastField<FIntProperty>(OldProp) != nullptr)
			|| (Target == EShoehornScalarTarget::Int64 && CastField<FInt64Property>(OldProp) != nullptr)
			|| (Target == EShoehornScalarTarget::Float && CastField<FFloatProperty>(OldProp) != nullptr)
			|| (Target == EShoehornScalarTarget::Double && CastField<FDoubleProperty>(OldProp) != nullptr);
		if (bAlreadyTarget)
		{
			if (!bSkipFromCheck)
			{
				for (const FShoehornTypeChange& Entry : Retypes)
				{
					if (!ActualTypeName.Equals(Entry.From, ESearchCase::IgnoreCase))
					{
						UE_LOG(LogShoehorn, Error, TEXT("%s: expected '%s' but found '%s' (from %s); the game may have changed"),
							*ContextLabel, *Entry.From, *ActualTypeName, *Entry.Source);
						++Stats.Errors;
						return OldProp;
					}
				}
			}
			return OldProp;
		}

		if (!bSkipFromCheck)
		{
			for (const FShoehornTypeChange& Entry : Retypes)
			{
				if (!ActualTypeName.Equals(Entry.From, ESearchCase::IgnoreCase))
				{
					UE_LOG(LogShoehorn, Error, TEXT("%s: expected '%s' but found '%s' (from %s); the game may have changed"),
						*ContextLabel, *Entry.From, *ActualTypeName, *Entry.Source);
					++Stats.Errors;
					return OldProp;
				}
			}
		}

		if (!IsWhitelistedScalarSource(OldProp, Target))
		{
			UE_LOG(LogShoehorn, Error, TEXT("%s: refusing unsafe retype from '%s'"),
				*ContextLabel, *ActualTypeName);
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
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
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
#else
		switch (Target)
		{
		case EShoehornScalarTarget::Int32:
			NewProp = new FIntProperty(Struct, OldProp->GetFName(), RF_Public);
			break;
		case EShoehornScalarTarget::Int64:
			NewProp = new FInt64Property(Struct, OldProp->GetFName(), RF_Public);
			break;
		case EShoehornScalarTarget::Float:
			NewProp = new FFloatProperty(Struct, OldProp->GetFName(), RF_Public);
			break;
		case EShoehornScalarTarget::Double:
			NewProp = new FDoubleProperty(Struct, OldProp->GetFName(), RF_Public);
			break;
		default:
			return OldProp;
		}
#endif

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

	bool ApplyPropertyRule(UStruct* Struct, const FString& PropName, const FShoehornPropertyRule& Rule, FShoehornApplyStats& Stats, TSet<FString>* AppliedKeys)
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

		const FString Key = FString::Printf(TEXT("prop:%s:%s"),
			*Struct->GetPathName().ToLower(), *Prop->GetName().ToLower());
		const bool bAlreadyApplied = AppliedKeys && AppliedKeys->Contains(Key);

		const int32 ErrorsBefore = Stats.Errors;
		const EPropertyFlags OrigFlags = Prop->PropertyFlags;
		bool bStructuralChange = false;

		if (Rule.Retypes.Num() > 0)
		{
			FProperty* Replaced = RetypePropertyInStruct(Struct, Prop, Rule.Retypes, ContextLabel, bAlreadyApplied, Stats);
			if (Replaced != Prop)
			{
				Prop = Replaced;
				bStructuralChange = true;
			}
		}

		if (Rule.Access == EShoehornPropertyAccess::Readable)
		{
			if (!Prop->HasAnyPropertyFlags(CPF_BlueprintVisible))
			{
				Prop->SetPropertyFlags(CPF_BlueprintVisible | CPF_BlueprintReadOnly);
			}
		}
		else if (Rule.Access == EShoehornPropertyAccess::Writable)
		{
			Prop->SetPropertyFlags(CPF_BlueprintVisible);
			Prop->ClearPropertyFlags(CPF_BlueprintReadOnly | CPF_Protected);
		}

		if (Rule.bEdit)
		{
			Prop->SetPropertyFlags(CPF_Edit);
			Prop->ClearPropertyFlags(CPF_EditConst | CPF_DisableEditOnInstance | CPF_DisableEditOnTemplate);
		}

		for (const FString& FlagName : Rule.SetFlags)
		{
			EPropertyFlags Flag = CPF_None;
			if (ParsePropertyFlag(FlagName, Flag))
			{
				Prop->SetPropertyFlags(Flag);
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
			}
			else
			{
				UE_LOG(LogShoehorn, Warning, TEXT("%s: unknown property flag '%s'"), *ContextLabel, *FlagName);
				++Stats.Warnings;
			}
		}

		if (Rule.Widens.Num() > 0)
		{
			if (WidenPropertyClass(Prop, Rule.Widens, ContextLabel, bAlreadyApplied, Stats))
			{
				bStructuralChange = true;
			}
		}

		const bool bChanged = bStructuralChange || (Prop->PropertyFlags != OrigFlags);

		if (bChanged)
		{
			++Stats.PropertiesApplied;
			if (AppliedKeys)
			{
				AppliedKeys->Add(Key);
			}
		}
		else if (Stats.Errors == ErrorsBefore && !bAlreadyApplied)
		{
			ReportNoOp(ContextLabel, Rule.Sources, Stats);
		}
		return bChanged;
	}

	bool ApplyFunctionRule(UClass* Class, const FString& FuncName, const FShoehornFunctionRule& Rule, FShoehornApplyStats& Stats, TSet<FString>* AppliedKeys)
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

		const int32 ErrorsBefore = Stats.Errors;
		const EFunctionFlags OrigFlags = Func->FunctionFlags;
		bool bParamChanged = false;

		if (Rule.bCallable)
		{
			Func->FunctionFlags |= (FUNC_BlueprintCallable | FUNC_Public);
			Func->FunctionFlags &= ~(FUNC_Private | FUNC_Protected);
		}
		if (Rule.bPure)
		{
			Func->FunctionFlags |= FUNC_BlueprintPure;
		}
		if (Rule.bOverrideable)
		{
			Func->FunctionFlags |= FUNC_BlueprintEvent;
		}

		for (const FString& FlagName : Rule.SetFlags)
		{
			EFunctionFlags Flag = FUNC_None;
			if (ParseFunctionFlag(FlagName, Flag))
			{
				Func->FunctionFlags |= Flag;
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
			}
			else
			{
				UE_LOG(LogShoehorn, Warning, TEXT("%s: unknown function flag '%s'"), *ContextLabel, *FlagName);
				++Stats.Warnings;
			}
		}

		const FString Key = FString::Printf(TEXT("func:%s:%s"),
			*Class->GetPathName().ToLower(), *Func->GetName().ToLower());
		const bool bAlreadyApplied = AppliedKeys && AppliedKeys->Contains(Key);

		for (const auto& ParamPair : Rule.WidenParams)
		{
			FProperty* ParamProp = FindPropertyCaseInsensitive(Func, ParamPair.Key);
			if (!ParamProp)
			{
				UE_LOG(LogShoehorn, Warning, TEXT("%s(%s): parameter not found"), *ContextLabel, *ParamPair.Key);
				++Stats.Warnings;
				continue;
			}
			if (WidenPropertyClass(ParamProp, ParamPair.Value,
				FString::Printf(TEXT("%s(%s)"), *ContextLabel, *ParamPair.Key), bAlreadyApplied, Stats))
			{
				bParamChanged = true;
			}
		}

		const bool bChanged = bParamChanged || (Func->FunctionFlags != OrigFlags);

		if (bChanged)
		{
			++Stats.FunctionsApplied;
			if (AppliedKeys)
			{
				AppliedKeys->Add(Key);
			}
		}
		else if (Stats.Errors == ErrorsBefore && !bAlreadyApplied)
		{
			ReportNoOp(ContextLabel, Rule.Sources, Stats);
		}
		return bChanged;
	}

	bool ApplyTypeRule(UStruct* Struct, const FShoehornTypeRule& Rule, FShoehornApplyStats& Stats, TSet<FString>* AppliedKeys)
	{
		bool bChanged = false;
#if WITH_METADATA
		if (Rule.bBlueprintType && !Struct->GetBoolMetaData(TEXT("BlueprintType")))
		{
			Struct->SetMetaData(TEXT("BlueprintType"), TEXT("true"));
			bChanged = true;
		}
		if (Rule.bBlueprintable)
		{
			if (UClass* Class = Cast<UClass>(Struct))
			{
				if (!Class->GetBoolMetaData(TEXT("IsBlueprintBase")))
				{
					Class->SetMetaData(TEXT("IsBlueprintBase"), TEXT("true"));
					bChanged = true;
				}
			}
		}
#endif
		const FString Key = FString::Printf(TEXT("type:%s"), *Struct->GetPathName().ToLower());
		if (bChanged)
		{
			++Stats.TypesApplied;
			if (AppliedKeys)
			{
				AppliedKeys->Add(Key);
			}
		}
		else if (!AppliedKeys || !AppliedKeys->Contains(Key))
		{
			ReportNoOp(Struct->GetPathName(), Rule.Sources, Stats);
		}
		return bChanged;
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

	bool IsPropertyTypeBlueprintSupported(const FProperty* Property)
	{
		if (!Property)
		{
			return false;
		}
		if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
		{
			return IsPropertyTypeBlueprintSupported(ArrayProp->Inner);
		}
		if (const FSetProperty* SetProp = CastField<FSetProperty>(Property))
		{
			return IsPropertyTypeBlueprintSupported(SetProp->ElementProp);
		}
		if (const FMapProperty* MapProp = CastField<FMapProperty>(Property))
		{
			if (MapProp->ValueProp && CastField<FWeakObjectProperty>(MapProp->ValueProp))
			{
				return false;
			}
			return IsPropertyTypeBlueprintSupported(MapProp->KeyProp)
				&& IsPropertyTypeBlueprintSupported(MapProp->ValueProp);
		}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 3)
		if (const FOptionalProperty* OptionalProp = CastField<FOptionalProperty>(Property))
		{
			return IsPropertyTypeBlueprintSupported(OptionalProp->GetValueProperty());
		}
#endif

		if (Property->IsA<FBoolProperty>()) return true;
		if (Property->IsA<FIntProperty>()) return true;
		if (Property->IsA<FInt64Property>()) return true;
		if (Property->IsA<FFloatProperty>()) return true;
		if (Property->IsA<FDoubleProperty>()) return true;
		if (Property->IsA<FByteProperty>()) return true;
		if (Property->IsA<FNameProperty>()) return true;
		if (Property->IsA<FStrProperty>()) return true;
		if (Property->IsA<FTextProperty>()) return true;
		if (Property->IsA<FEnumProperty>()) return true;
		if (Property->IsA<FInterfaceProperty>()) return true;
		if (Property->IsA<FClassProperty>()) return true;
		if (Property->IsA<FSoftClassProperty>()) return true;
		if (Property->IsA<FSoftObjectProperty>()) return true;
		if (Property->IsA<FObjectPropertyBase>()) return true;
		if (Property->IsA<FStructProperty>()) return true;
		if (Property->IsA<FDelegateProperty>()) return true;
		if (Property->IsA<FMulticastDelegateProperty>()) return true;
		if (Property->IsA<FFieldPathProperty>()) return true;

		return false;
	}

	struct FCompiledBulkRule
	{
		const FShoehornBulkPropertyRule* Rule = nullptr;
		int32 Index = 0;
		EPropertyFlags WithMask = CPF_None;
		EPropertyFlags WithoutMask = CPF_None;
		EPropertyFlags SetMask = CPF_None;
		EPropertyFlags ClearMask = CPF_None;
		bool bRequireBlueprintSupported = false;
		bool bValid = true;
	};

	FCompiledBulkRule CompileBulkRule(const FShoehornBulkPropertyRule& Rule, int32 Index, FShoehornApplyStats& Stats)
	{
		FCompiledBulkRule Out;
		Out.Rule = &Rule;
		Out.Index = Index;
		Out.bRequireBlueprintSupported = Rule.bBlueprintSupported.IsSet()
			? Rule.bBlueprintSupported.GetValue()
			: (Rule.Access != EShoehornPropertyAccess::None);

		const FString ContextLabel = FString::Printf(TEXT("rules[%d] '%s'"), Index, *Rule.Match);

		auto ParseMask = [&](const TSet<FString>& Names, EPropertyFlags& Mask)
		{
			for (const FString& FlagName : Names)
			{
				EPropertyFlags Flag = CPF_None;
				if (ParsePropertyFlag(FlagName, Flag))
				{
					Mask |= Flag;
				}
				else
				{
					UE_LOG(LogShoehorn, Error, TEXT("%s: unknown property flag '%s' (from %s)"),
						*ContextLabel, *FlagName, *Rule.Source);
					++Stats.Errors;
					Out.bValid = false;
				}
			}
		};

		ParseMask(Rule.WithFlags, Out.WithMask);
		ParseMask(Rule.WithoutFlags, Out.WithoutMask);
		ParseMask(Rule.SetFlags, Out.SetMask);
		ParseMask(Rule.ClearFlags, Out.ClearMask);
		return Out;
	}

	int32 ApplyCompiledBulkRuleToStruct(const FCompiledBulkRule& Compiled, UStruct* Struct, FShoehornApplyStats& Stats)
	{
		if (!Compiled.bValid || !Compiled.Rule || !Struct)
		{
			return 0;
		}
		if (!Struct->GetPathName().MatchesWildcard(Compiled.Rule->Match, ESearchCase::IgnoreCase))
		{
			return 0;
		}

		int32 Patched = 0;
		const FShoehornBulkPropertyRule& Rule = *Compiled.Rule;
		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			FProperty* Prop = *It;
			if (!Prop)
			{
				continue;
			}
			if (Compiled.WithMask != CPF_None && (Prop->PropertyFlags & Compiled.WithMask) != Compiled.WithMask)
			{
				continue;
			}
			if (Compiled.WithoutMask != CPF_None && (Prop->PropertyFlags & Compiled.WithoutMask) != CPF_None)
			{
				continue;
			}
			if (Compiled.bRequireBlueprintSupported && !IsPropertyTypeBlueprintSupported(Prop))
			{
				continue;
			}

			const EPropertyFlags OrigFlags = Prop->PropertyFlags;

			if (Rule.Access == EShoehornPropertyAccess::Readable)
			{
				if (!Prop->HasAnyPropertyFlags(CPF_BlueprintVisible))
				{
					Prop->SetPropertyFlags(CPF_BlueprintVisible | CPF_BlueprintReadOnly);
				}
			}
			else if (Rule.Access == EShoehornPropertyAccess::Writable)
			{
				Prop->SetPropertyFlags(CPF_BlueprintVisible);
				Prop->ClearPropertyFlags(CPF_BlueprintReadOnly | CPF_Protected);
			}

			if (Rule.bEdit)
			{
				Prop->SetPropertyFlags(CPF_Edit);
				Prop->ClearPropertyFlags(CPF_EditConst | CPF_DisableEditOnInstance | CPF_DisableEditOnTemplate);
			}

			if (Compiled.SetMask != CPF_None)
			{
				Prop->SetPropertyFlags(Compiled.SetMask);
			}
			if (Compiled.ClearMask != CPF_None)
			{
				Prop->ClearPropertyFlags(Compiled.ClearMask);
			}

			if (Prop->PropertyFlags != OrigFlags)
			{
				++Patched;
				++Stats.PropertiesApplied;
			}
		}

		return Patched;
	}
}

UClass* Shoehorn::ResolveWidestCommonAncestor(
	UClass* OriginalClass,
	const TArray<FShoehornTypeChange>& Widens,
	const FString& ContextLabel,
	FString& OutError,
	bool bSkipFromCheck)
{
	if (!OriginalClass)
	{
		OutError = FString::Printf(TEXT("%s: original property class is null"), *ContextLabel);
		return nullptr;
	}

	const FString ActualPath = OriginalClass->GetPathName();
	if (!bSkipFromCheck)
	{
		for (const FShoehornTypeChange& Entry : Widens)
		{
			if (!ActualPath.Equals(Entry.From, ESearchCase::IgnoreCase))
			{
				OutError = FString::Printf(
					TEXT("%s: expected '%s' but found '%s' (from %s); the game may have changed"),
					*ContextLabel, *Entry.From, *ActualPath, *Entry.Source);
				return nullptr;
			}
		}
	}

	UClass* Widest = nullptr;
	FString WidestSource;

	for (const FShoehornTypeChange& Entry : Widens)
	{
		UClass* CandClass = FindClassByPath(Entry.To);
		if (!CandClass)
		{
			OutError = FString::Printf(TEXT("%s: widen target class '%s' not found (from %s)"),
				*ContextLabel, *Entry.To, *Entry.Source);
			return nullptr;
		}

		// Runtime safety: can only widen to an actual ancestor of OriginalClass
		if (!OriginalClass->IsChildOf(CandClass))
		{
			OutError = FString::Printf(
				TEXT("%s: refusing unsafe widen from '%s' to non-ancestor '%s' (from %s)"),
				*ContextLabel, *ActualPath, *CandClass->GetPathName(), *Entry.Source);
			return nullptr;
		}

		if (!Widest)
		{
			Widest = CandClass;
			WidestSource = Entry.Source;
		}
		else if (Widest->IsChildOf(CandClass))
		{
			// CandClass is a more general ancestor than Widest
			Widest = CandClass;
			WidestSource = Entry.Source;
		}
		else if (!CandClass->IsChildOf(Widest))
		{
			OutError = FString::Printf(
				TEXT("%s: conflicting widen targets '%s' (%s) and '%s' (%s)"),
				*ContextLabel, *Widest->GetPathName(), *WidestSource, *CandClass->GetPathName(), *Entry.Source);
			return nullptr;
		}
	}

	return Widest;
}

FShoehornApplyStats Shoehorn::ApplyRuleSet(const FShoehornRuleSet& RuleSet, TSet<FString>* AppliedKeys)
{
	FShoehornApplyStats Stats;

	if (RuleSet.Rules.Num() > 0)
	{
		TArray<FCompiledBulkRule> CompiledRules;
		CompiledRules.Reserve(RuleSet.Rules.Num());
		for (int32 i = 0; i < RuleSet.Rules.Num(); ++i)
		{
			CompiledRules.Add(CompileBulkRule(RuleSet.Rules[i], i, Stats));
		}

		TArray<int32> PatchedCounts;
		PatchedCounts.SetNumZeroed(CompiledRules.Num());

		for (TObjectIterator<UStruct> It; It; ++It)
		{
			UStruct* Struct = *It;
			if (!Struct || (!Struct->IsA<UClass>() && !Struct->IsA<UScriptStruct>()))
			{
				continue;
			}
			for (int32 i = 0; i < CompiledRules.Num(); ++i)
			{
				PatchedCounts[i] += ApplyCompiledBulkRuleToStruct(CompiledRules[i], Struct, Stats);
			}
		}

		for (int32 i = 0; i < CompiledRules.Num(); ++i)
		{
			if (!CompiledRules[i].bValid)
			{
				continue;
			}
			const FShoehornBulkPropertyRule& Rule = *CompiledRules[i].Rule;
			const FString Key = FString::Printf(TEXT("bulk:%d:%s"), i, *Rule.Match.ToLower());
			if (PatchedCounts[i] > 0)
			{
				if (AppliedKeys)
				{
					AppliedKeys->Add(Key);
				}
			}
			else if (!Rule.Match.StartsWith(TEXT("/Game/"), ESearchCase::IgnoreCase)
				&& !(AppliedKeys && AppliedKeys->Contains(Key)))
			{
				const FString ContextLabel = FString::Printf(TEXT("rules[%d] '%s'"), i, *Rule.Match);
				ReportNoOp(ContextLabel, { Rule.Source }, Stats);
			}
		}
	}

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
			ApplyPropertyRule(Struct, PropPair.Key, PropPair.Value, Stats, AppliedKeys);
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
			ApplyFunctionRule(Class, FuncPair.Key, FuncPair.Value, Stats, AppliedKeys);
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
		ApplyTypeRule(Struct, TypePair.Value, Stats, AppliedKeys);
	}

	return Stats;
}

FShoehornApplyStats Shoehorn::ApplyRulesToObject(const FShoehornRuleSet& RuleSet, UObject* LoadedObject, TSet<FString>* AppliedKeys)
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

	for (int32 i = 0; i < RuleSet.Rules.Num(); ++i)
	{
		const FCompiledBulkRule Compiled = CompileBulkRule(RuleSet.Rules[i], i, Stats);
		ApplyCompiledBulkRuleToStruct(Compiled, TargetStruct, Stats);
	}

	for (const auto& TypePair : RuleSet.Properties)
	{
		if (PathMatchesStruct(TypePair.Key, TargetStruct))
		{
			for (const auto& PropPair : TypePair.Value)
			{
				ApplyPropertyRule(TargetStruct, PropPair.Key, PropPair.Value, Stats, AppliedKeys);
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
					ApplyFunctionRule(TargetClass, FuncPair.Key, FuncPair.Value, Stats, AppliedKeys);
				}
			}
		}
	}

	for (const auto& TypePair : RuleSet.Types)
	{
		if (PathMatchesStruct(TypePair.Key, TargetStruct))
		{
			ApplyTypeRule(TargetStruct, TypePair.Value, Stats, AppliedKeys);
		}
	}

	return Stats;
}
