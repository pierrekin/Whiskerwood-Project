#if WITH_DEV_AUTOMATION_TESTS

#include "ModValidation.h"

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EditorValidatorSubsystem.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/PrimaryAssetLabel.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

namespace
{
	// Makes an asset that is never saved, in a mod that does not exist
	template <typename T>
	T* MakeAsset(const TCHAR* Name)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/Mods/__ValidationTest/%s"), Name));
		return NewObject<T>(Package, Name, RF_Public | RF_Standalone | RF_Transient);
	}

	EDataValidationResult Validate(UObject* Asset, TArray<FText>& OutErrors, TArray<FText>& OutWarnings)
	{
		return GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>()->IsObjectValid(
			Asset, OutErrors, OutWarnings, EDataValidationUsecase::Manual);
	}

	bool Mentions(const TArray<FText>& Messages, const TCHAR* Text)
	{
		return Messages.ContainsByPredicate([Text](const FText& Message) { return Message.ToString().Contains(Text); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWWModValidationPackagesTest,
	"WWModTools.ModValidation.Packages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWWModValidationPackagesTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("asset in a mod"), ModValidation::GetModRoot(TEXT("/Game/Mods/MyMod/BP_MapLoad")), FString(TEXT("/Game/Mods/MyMod/")));
	TestEqual(TEXT("asset in a mod's subfolder"), ModValidation::GetModRoot(TEXT("/Game/Mods/MyMod/UI/WBP_Panel")), FString(TEXT("/Game/Mods/MyMod/")));
	TestEqual(TEXT("asset outside every mod"), ModValidation::GetModRoot(TEXT("/Game/Data/AgentModifiers_New")), FString());

	TestTrue(TEXT("game asset"), ModValidation::IsInGame(TEXT("/Game/Data/AgentModifiers_New")));
	TestTrue(TEXT("engine asset the game ships"), ModValidation::IsInGame(TEXT("/Engine/EngineMaterials/WorldGridMaterial")));
	TestFalse(TEXT("engine asset only the editor has"), ModValidation::IsInGame(TEXT("/Engine/EditorMaterials/WidgetMaterial")));
	TestFalse(TEXT("mod asset"), ModValidation::IsInGame(TEXT("/Game/Mods/PrettierPath/PAL_PrettierPath")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWWModValidationPakSizeTest,
	"WWModTools.ModValidation.PakSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWWModValidationPakSizeTest::RunTest(const FString& Parameters)
{
	const FString Pak = FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("PakSize"), TEXT(".pak"));
	auto CheckPakOf = [&Pak](int64 Bytes)
	{
		TUniquePtr<FArchive> File(IFileManager::Get().CreateFileWriter(*Pak));
		uint8 Last = 0;
		File->Seek(Bytes - 1);
		*File << Last;
		File.Reset();

		FString Error;
		return ModValidation::CheckCookedMod(TEXT("__ValidationTest"), Pak, Error);
	};

	TestTrue(TEXT("largest pak the game loads"), CheckPakOf(123'999'999));
	TestFalse(TEXT("smallest pak the game ignores"), CheckPakOf(124'000'000));
	IFileManager::Get().Delete(*Pak);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWWModValidationLabelTest,
	"WWModTools.ModValidation.Label",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWWModValidationLabelTest::RunTest(const FString& Parameters)
{
	UPrimaryAssetLabel* Label = MakeAsset<UPrimaryAssetLabel>(TEXT("PAL_Test"));
	Label->Rules.ChunkId = 299;

	TArray<FText> Errors, Warnings;
	TestEqual(TEXT("label for its own folder"), Validate(Label, Errors, Warnings), EDataValidationResult::Valid);
	TestTrue(TEXT("warns that nothing starts"), Mentions(Warnings, TEXT("BP_Startup")));

	Label->ExplicitAssets.Emplace(FSoftObjectPath(TEXT("/Game/Data/AgentModifiers_New.AgentModifiers_New")));
	TestEqual(TEXT("label with a file from outside"), Validate(Label, Errors, Warnings), EDataValidationResult::Invalid);
	TestTrue(TEXT("names the file"), Mentions(Errors, TEXT("/Game/Data/AgentModifiers_New")));

	Errors.Reset();
	Label->ExplicitAssets.Reset();
	Label->Rules.ChunkId = -1;
	TestEqual(TEXT("label with no chunk"), Validate(Label, Errors, Warnings), EDataValidationResult::Invalid);

	Label->ClearFlags(RF_Standalone);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWWModValidationMaterialTest,
	"WWModTools.ModValidation.Material",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWWModValidationMaterialTest::RunTest(const FString& Parameters)
{
	AddExpectedError(TEXT("Failed to compile Material"), EAutomationExpectedErrorFlags::Contains, 0);

	UMaterial* Material = MakeAsset<UMaterial>(TEXT("M_Test"));
	TArray<FText> Errors, Warnings;
	TestEqual(TEXT("empty material"), Validate(Material, Errors, Warnings), EDataValidationResult::Valid);
	UMaterialExpressionCustom* Custom = NewObject<UMaterialExpressionCustom>(Material);
	Custom->Code = TEXT("return NotAFunction(1);");
	Material->GetExpressionCollection().AddExpression(Custom);
	Material->GetEditorOnlyData()->EmissiveColor.Connect(0, Custom);
	TestEqual(TEXT("material with broken shader code"), Validate(Material, Errors, Warnings), EDataValidationResult::Invalid);
	TestTrue(TEXT("shows the compiler's error"), Mentions(Errors, TEXT("NotAFunction")));

	Material->ClearFlags(RF_Standalone);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWWModValidationPlacedObjectTest,
	"WWModTools.ModValidation.PlacedObject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWWModValidationPlacedObjectTest::RunTest(const FString& Parameters)
{
	UClass* GridActor = FindObject<UClass>(nullptr, TEXT("/Script/ProjectArco.GridActor"));
	if (!TestNotNull(TEXT("the game's GridActor"), GridActor))
	{
		return false;
	}

	UMaterial* Material = MakeAsset<UMaterial>(TEXT("M_Placed"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

	struct FResult { USCS_Node* Parent; USCS_Node* Child; UBlueprint* Blueprint; };
	auto MakeBlueprint = [&](UClass* ParentClass, const TCHAR* Name)
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Game/Mods/__ValidationTest/%s"), Name));
		UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(
			ParentClass, Package, Name, BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
		USimpleConstructionScript* Script = Blueprint->SimpleConstructionScript;
		USCS_Node* Parent = Script->CreateNode(USceneComponent::StaticClass(), TEXT("Pivot"));
		USCS_Node* Child = Script->CreateNode(UStaticMeshComponent::StaticClass(), TEXT("Part"));
		UStaticMeshComponent* Mesh = CastChecked<UStaticMeshComponent>(Child->ComponentTemplate);
		Mesh->SetStaticMesh(Cube);
		Mesh->SetMaterial(0, Material);
		Script->AddNode(Parent);
		Parent->AddChildNode(Child);
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
		return FResult{ Parent, Child, Blueprint };
	};
	auto Warns = [](UBlueprint* Blueprint)
	{
		TArray<FText> Errors, Warnings;
		Validate(Blueprint, Errors, Warnings);
		return Mentions(Warnings, TEXT("once placed"));
	};

	const FResult Placed = MakeBlueprint(GridActor, TEXT("BP_Placed"));
	TestTrue(TEXT("part of a placed object"), Warns(Placed.Blueprint));

	Placed.Child->ComponentTemplate->ComponentTags = { TEXT("gridactor_no_instancing") };
	TestFalse(TEXT("tagged part"), Warns(Placed.Blueprint));

	Placed.Child->ComponentTemplate->ComponentTags.Reset();
	Placed.Parent->ComponentTemplate->ComponentTags = { TEXT("gridactor_no_instancing") };
	TestFalse(TEXT("part attached to a tagged one"), Warns(Placed.Blueprint));

	Placed.Parent->ComponentTemplate->ComponentTags.Reset();
	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
	TestFalse(TEXT("material with the usage on"), Warns(Placed.Blueprint));

	Material->SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, false);
	TestFalse(TEXT("actor that is not placed"), Warns(MakeBlueprint(AActor::StaticClass(), TEXT("BP_Spawned")).Blueprint));
	return true;
}

#endif
