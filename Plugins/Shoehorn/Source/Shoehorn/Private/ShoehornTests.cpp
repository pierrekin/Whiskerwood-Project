#include "ShoehornTypes.h"

#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FShoehornMonotonicMergeTest,
	"Shoehorn.MonotonicMerge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FShoehornMonotonicMergeTest::RunTest(const FString& Parameters)
{
	FShoehornRuleSet Rules;

	const FString ModA = TEXT(R"({
		// Line comment before properties
		"properties": {
			/* Block comment */
			"/Script/Engine.Actor": {
				"CustomTimeDilation": "readable", // trailing comment
				"Owner": { "widen": "/Script/Engine.Actor" }
			}
		}
	})");

	const FString ModB = TEXT(R"({
		"properties": {
			"/Script/Engine.Actor": {
				"CustomTimeDilation": ["writable", "edit"],
				"Owner": { "widen": "/Script/CoreUObject.Object" }
			}
		}
	})");

	TestTrue(TEXT("ModA parses"), Shoehorn::ParseAndMergeJson(ModA, TEXT("ModA"), Rules));
	TestTrue(TEXT("ModB parses"), Shoehorn::ParseAndMergeJson(ModB, TEXT("ModB"), Rules));
	TestEqual(TEXT("No parse errors"), Rules.ParseErrors.Num(), 0);

	const auto* ActorProps = Rules.Properties.Find(TEXT("/Script/Engine.Actor"));
	TestNotNull(TEXT("Actor properties present"), ActorProps);
	if (!ActorProps) return false;

	const FShoehornPropertyRule* TimeRule = ActorProps->Find(TEXT("CustomTimeDilation"));
	TestNotNull(TEXT("CustomTimeDilation rule present"), TimeRule);
	if (TimeRule)
	{
		TestEqual(TEXT("writable dominates readable"), TimeRule->Access, EShoehornPropertyAccess::Writable);
		TestTrue(TEXT("edit flag merged"), TimeRule->bEdit);
		TestEqual(TEXT("both sources tracked"), TimeRule->Sources.Num(), 2);
	}

	const FShoehornPropertyRule* OwnerRule = ActorProps->Find(TEXT("Owner"));
	TestNotNull(TEXT("Owner rule present"), OwnerRule);
	if (OwnerRule)
	{
		FString Error;
		UClass* Resolved = Shoehorn::ResolveWidestCommonAncestor(
			APawn::StaticClass(),
			OwnerRule->WidenCandidatePaths,
			OwnerRule->WidenSources,
			TEXT("Test:Owner"),
			Error);
		TestEqual(TEXT("Most general ancestor wins (UObject over AActor)"), Resolved, UObject::StaticClass());
		TestTrue(TEXT("No error"), Error.IsEmpty());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FShoehornUnsafeWidenRejectedTest,
	"Shoehorn.UnsafeWidenRejected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FShoehornUnsafeWidenRejectedTest::RunTest(const FString& Parameters)
{
	FString Error;
	// Attempting to widen AActor to APawn (a child, NOT an ancestor) must be rejected
	UClass* Result = Shoehorn::ResolveWidestCommonAncestor(
		AActor::StaticClass(),
		{ TEXT("/Script/Engine.Pawn") },
		{ TEXT("BadMod") },
		TEXT("Test:BadWiden"),
		Error);

	TestNull(TEXT("Unsafe widen returns null"), Result);
	TestTrue(TEXT("Error mentions non-ancestor"), Error.Contains(TEXT("non-ancestor")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FShoehornNativeEngineAndSuzieTest,
	"Shoehorn.NativeEngineAndSuzie",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FShoehornNativeEngineAndSuzieTest::RunTest(const FString& Parameters)
{
	// 1. Test native Engine class property flag relaxation (and restore afterwards)
	FProperty* OwnerProp = AActor::StaticClass()->FindPropertyByName(TEXT("Owner"));
	TestNotNull(TEXT("AActor::Owner exists"), OwnerProp);
	if (!OwnerProp) return false;

	const EPropertyFlags OrigFlags = OwnerProp->PropertyFlags;
	{
		FShoehornRuleSet Rules;
		Shoehorn::ParseAndMergeJson(
			TEXT(R"({ "properties": { "/Script/Engine.Actor": { "Owner": "writable" } } })"),
			TEXT("EngineTest"),
			Rules);
		const FShoehornApplyStats Stats = Shoehorn::ApplyRuleSet(Rules);
		TestEqual(TEXT("1 native engine prop applied"), Stats.PropertiesApplied, 1);
		TestTrue(TEXT("Owner now BlueprintVisible"), OwnerProp->HasAnyPropertyFlags(CPF_BlueprintVisible));
		TestFalse(TEXT("Owner no longer BlueprintReadOnly"), OwnerProp->HasAnyPropertyFlags(CPF_BlueprintReadOnly));
	}
	OwnerProp->PropertyFlags = OrigFlags;

	// 2. Test Suzie-synthesized Whiskerwood game class if present
	if (UClass* HouseClass = FindObject<UClass>(nullptr, TEXT("/Script/ProjectArco.House")))
	{
		FProperty* MaxRes = HouseClass->FindPropertyByName(TEXT("m_maxResidents"));
		TestNotNull(TEXT("House::m_maxResidents exists"), MaxRes);
		if (MaxRes)
		{
			const EPropertyFlags OrigHouseFlags = MaxRes->PropertyFlags;
			FShoehornRuleSet Rules;
			Shoehorn::ParseAndMergeJson(
				TEXT(R"({ "properties": { "/Script/ProjectArco.House": { "m_maxResidents": ["writable", "edit"] } } })"),
				TEXT("SuzieTest"),
				Rules);
			const FShoehornApplyStats Stats = Shoehorn::ApplyRuleSet(Rules);
			TestEqual(TEXT("1 Suzie prop applied"), Stats.PropertiesApplied, 1);
			TestTrue(TEXT("m_maxResidents BlueprintVisible"), MaxRes->HasAnyPropertyFlags(CPF_BlueprintVisible));
			TestFalse(TEXT("m_maxResidents not BlueprintReadOnly"), MaxRes->HasAnyPropertyFlags(CPF_BlueprintReadOnly));
			TestFalse(TEXT("m_maxResidents not EditConst"), MaxRes->HasAnyPropertyFlags(CPF_EditConst));
			MaxRes->PropertyFlags = OrigHouseFlags;
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FShoehornCookedBlueprintTest,
	"Shoehorn.CookedBlueprint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FShoehornCookedBlueprintTest::RunTest(const FString& Parameters)
{
	// Load a real cooked Whiskerwood Blueprint and verify ApplyRulesToObject widens/relaxes its property
	UClass* CanonballClass = LoadObject<UClass>(nullptr, TEXT("/Game/Code/BP_Canonball.BP_Canonball_C"));
	if (!CanonballClass)
	{
		AddInfo(TEXT("BP_Canonball not available in this project; skipping cooked BP check"));
		return true;
	}

	// Pick the first FProperty directly on BP_Canonball_C
	FProperty* TargetProp = nullptr;
	if (TFieldIterator<FProperty> It(CanonballClass, EFieldIteratorFlags::ExcludeSuper); It)
	{
		TargetProp = *It;
	}
	TestNotNull(TEXT("Found a property on cooked BP_Canonball_C"), TargetProp);
	if (!TargetProp) return false;

	const EPropertyFlags OrigFlags = TargetProp->PropertyFlags;
	TargetProp->SetPropertyFlags(CPF_BlueprintReadOnly | CPF_EditConst);

	FShoehornRuleSet Rules;
	const FString Json = FString::Printf(
		TEXT(R"({ "properties": { "/Game/Code/BP_Canonball": { "%s": ["writable", "edit"] } } })"),
		*TargetProp->GetName());
	Shoehorn::ParseAndMergeJson(Json, TEXT("CookedBPTest"), Rules);

	const FShoehornApplyStats Stats = Shoehorn::ApplyRulesToObject(Rules, CanonballClass);
	TestEqual(TEXT("1 cooked BP prop applied"), Stats.PropertiesApplied, 1);
	TestTrue(TEXT("Cooked BP prop BlueprintVisible"), TargetProp->HasAnyPropertyFlags(CPF_BlueprintVisible));
	TestFalse(TEXT("Cooked BP prop not BlueprintReadOnly"), TargetProp->HasAnyPropertyFlags(CPF_BlueprintReadOnly));
	TestFalse(TEXT("Cooked BP prop not EditConst"), TargetProp->HasAnyPropertyFlags(CPF_EditConst));

	TargetProp->PropertyFlags = OrigFlags;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FShoehornRetypeTest,
	"Shoehorn.Retype",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FShoehornRetypeTest::RunTest(const FString& Parameters)
{
	// 1. Unsafe retype (object property -> IntProperty) must be rejected
	{
		AddExpectedError(TEXT("refusing unsafe retype"), EAutomationExpectedErrorFlags::Contains, 1);
		FShoehornRuleSet Rules;
		Shoehorn::ParseAndMergeJson(
			TEXT(R"({ "properties": { "/Script/Engine.Actor": { "Owner": { "retype": "IntProperty" } } } })"),
			TEXT("UnsafeRetypeTest"),
			Rules);
		const FShoehornApplyStats Stats = Shoehorn::ApplyRuleSet(Rules);
		TestEqual(TEXT("Unsafe retype produces 1 error"), Stats.Errors, 1);
		TestNotNull(TEXT("AActor::Owner remains an FObjectProperty"),
			CastField<FObjectPropertyBase>(AActor::StaticClass()->FindPropertyByName(TEXT("Owner"))));
	}

	// 2. Real Suzie struct retype: SystemCore.TerrainCell::OreTracesOrPollution (uint16 -> int32)
	if (UScriptStruct* CellStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/SystemCore.TerrainCell")))
	{
		FProperty* OrigProp = CellStruct->FindPropertyByName(TEXT("OreTracesOrPollution"));
		if (OrigProp && CastField<FUInt16Property>(OrigProp))
		{
			const int32 OrigOffset = OrigProp->GetOffset_ForInternal();
			FShoehornRuleSet Rules;
			Shoehorn::ParseAndMergeJson(
				TEXT(R"({ "properties": { "/Script/SystemCore.TerrainCell": { "OreTracesOrPollution": { "access": "readable", "retype": "IntProperty" } } } })"),
				TEXT("RetypeTest"),
				Rules);
			const FShoehornApplyStats Stats = Shoehorn::ApplyRuleSet(Rules);
			TestEqual(TEXT("Retype succeeded with 0 errors"), Stats.Errors, 0);
			TestEqual(TEXT("1 prop applied"), Stats.PropertiesApplied, 1);

			FProperty* NewProp = CellStruct->FindPropertyByName(TEXT("OreTracesOrPollution"));
			TestNotNull(TEXT("Replaced property is FIntProperty"), CastField<FIntProperty>(NewProp));
			if (NewProp)
			{
				TestEqual(TEXT("Offset preserved"), NewProp->GetOffset_ForInternal(), OrigOffset);
				TestTrue(TEXT("BlueprintVisible set"), NewProp->HasAnyPropertyFlags(CPF_BlueprintVisible));
			}
		}
	}

	return true;
}

#endif
