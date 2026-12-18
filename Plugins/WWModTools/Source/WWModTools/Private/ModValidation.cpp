#include "ModValidation.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/PackageReader.h"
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
#include "HAL/PlatformFileManager.h"
#include "IPlatformFilePak.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "MaterialShared.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/ObjectResource.h"

static const FString ModsContentRoot = TEXT("/Game/Mods/");

bool ModValidation::ValidateMod(const FString& ModName, FString& OutError)
{
	UEditorValidatorSubsystem* Validators =
		GEditor ? GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>() : nullptr;
	if (!Validators)
	{
		OutError = TEXT("The Data Validation plugin is not available");
		return false;
	}

	// In a commandlet the mods may not be indexed yet
	IAssetRegistry& AR = IAssetRegistry::GetChecked();
	AR.ScanPathsSynchronous({ ModsContentRoot.LeftChop(1) });

	TArray<FAssetData> Assets;
	AR.GetAssetsByPath(FName(*(ModsContentRoot + ModName)), Assets, true);

	FValidateAssetsSettings Settings;
	Settings.bSkipExcludedDirectories = false;
	Settings.bShowIfNoFailures = false;
	Settings.bCollectPerAssetDetails = true;
	Settings.ValidationUsecase = IsRunningCommandlet()
		? EDataValidationUsecase::Commandlet
		: EDataValidationUsecase::Manual;

	FValidateAssetsResults Results;
	Validators->ValidateAssetsWithSettings(Assets, Settings, Results);
	if (Results.NumInvalid == 0)
	{
		return true;
	}

	OutError = FString::Printf(TEXT("'%s' has %d asset(s) with errors. See the message log"), *ModName, Results.NumInvalid);
	for (const TPair<FString, FValidateAssetsDetails>& Details : Results.AssetsDetails)
	{
		for (const FText& Error : Details.Value.ValidationErrors)
		{
			OutError += FString::Printf(TEXT("\n%s: %s"), *FPackageName::ObjectPathToObjectName(Details.Key), *Error.ToString());
		}
	}
	return false;
}

// The packages whose assets a cooked package needs, other than native ones
static bool ReadCookedImports(const FString& Filename, TArray<FString>& OutPackages)
{
	FPackageReader Reader;
	TArray<FObjectImport> Imports;
	if (!Reader.OpenPackageFile(Filename) || !Reader.GetImports(Imports))
	{
		return false;
	}

	for (const FObjectImport& Import : Imports)
	{
		// Material functions are compiled into the material, though it may still name them
		if (!Import.OuterIndex.IsImport() || Import.ClassName.ToString().StartsWith(TEXT("MaterialFunction")))
		{
			continue;
		}

		// An asset's outer is its package, which has no outer
		const FObjectImport& Outer = Imports[Import.OuterIndex.ToImport()];
		const FString Name = Outer.ObjectName.ToString();
		if (Outer.OuterIndex.IsNull() && !FPackageName::IsScriptPackage(Name))
		{
			OutPackages.AddUnique(Name);
		}
	}
	return true;
}

bool ModValidation::CheckCookedMod(const FString& ModName, const FString& PakPath, FString& OutError)
{
	constexpr int64 MaxPakBytes = 124'000'000;
	const int64 PakBytes = IFileManager::Get().FileSize(*PakPath);
	if (PakBytes >= MaxPakBytes)
	{
		OutError = FString::Printf(
			TEXT("The pak is %.1f MB. The game ignores paks of 124 MB or more"), PakBytes / 1'000'000.0);
		return false;
	}

	const FString CookedDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir())
		/ TEXT("Cooked/Windows/Whiskerwood/Content/Mods") / ModName;
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *CookedDir, TEXT("*.uasset"), true, false, false);
	IFileManager::Get().FindFilesRecursive(Files, *CookedDir, TEXT("*.umap"), true, false, false);

	const FString ModRoot = ModsContentRoot + ModName + TEXT("/");
	TArray<FString> Problems;
	for (const FString& File : Files)
	{
		const FString Asset = FPaths::GetBaseFilename(File);
		TArray<FString> Packages;
		if (!ReadCookedImports(File, Packages))
		{
			Problems.Add(FString::Printf(TEXT("%s could not be read after cooking"), *Asset));
			continue;
		}

		for (const FString& Package : Packages)
		{
			if (!Package.StartsWith(ModRoot) && !IsInGame(Package))
			{
				Problems.Add(FString::Printf(
					TEXT("%s uses %s, which is neither in the mod nor in the game"), *Asset, *Package));
			}
		}
	}

	OutError = FString::Join(Problems, TEXT("\n"));
	return Problems.IsEmpty();
}

FString ModValidation::GetModRoot(const FString& PackageName)
{
	int32 End = INDEX_NONE;
	if (PackageName.StartsWith(ModsContentRoot))
	{
		End = PackageName.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, ModsContentRoot.Len());
	}
	return End == INDEX_NONE ? FString() : PackageName.Left(End + 1);
}

// The installed game's paks, which the engine mounts in the editor
static const TArray<TRefCountPtr<FPakFile>>& GetGamePaks()
{
	static const TArray<TRefCountPtr<FPakFile>> Paks = []()
	{
		TArray<TRefCountPtr<FPakFile>> Opened;
		FPakPlatformFile* PakFiles = static_cast<FPakPlatformFile*>(
			FPlatformFileManager::Get().FindPlatformFile(FPakPlatformFile::GetTypeName()));
		if (PakFiles)
		{
			TArray<FString> Filenames;
			PakFiles->GetMountedPakFilenames(Filenames);
			for (const FString& Filename : Filenames)
			{
				TRefCountPtr<FPakFile> Pak = new FPakFile(PakFiles->GetLowerLevel(), *Filename, false);
				if (Pak->IsValid())
				{
					Opened.Add(MoveTemp(Pak));
				}
			}
		}
		return Opened;
	}();
	return Paks;
}

bool ModValidation::IsInGame(const FString& PackageName)
{
	FString Filename;
	if (!FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename))
	{
		return false;
	}

	// The game's project folder sits beside its Engine folder
	Filename = FPaths::ConvertRelativePathToFull(Filename);
	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	const FString EngineDir = FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
	if (Filename.RemoveFromStart(ProjectDir))
	{
		Filename = FString(TEXT("../../../")) / FApp::GetProjectName() / Filename;
	}
	else if (Filename.RemoveFromStart(EngineDir))
	{
		Filename = TEXT("../../../Engine/") + Filename;
	}
	else
	{
		return false;
	}

	for (const TRefCountPtr<FPakFile>& Pak : GetGamePaks())
	{
		for (const FString& Extension : { FPackageName::GetAssetPackageExtension(), FPackageName::GetMapPackageExtension() })
		{
			if (Pak->Find(Filename + Extension, nullptr) == FPakFile::EFindResult::Found)
			{
				return true;
			}
		}
	}
	return false;
}

bool UWWModValidator::CanValidateAsset_Implementation(
	const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) const
{
	return Asset && !ModValidation::GetModRoot(AssetData.PackageName.ToString()).IsEmpty();
}

bool UWWModLabelValidator::CanValidateAsset_Implementation(
	const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) const
{
	return Super::CanValidateAsset_Implementation(AssetData, Asset, Context) && Asset->IsA<UPrimaryAssetLabel>();
}

EDataValidationResult UWWModLabelValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context)
{
	const UPrimaryAssetLabel* Label = CastChecked<UPrimaryAssetLabel>(Asset);
	const FString ModRoot = ModValidation::GetModRoot(AssetData.PackageName.ToString());
	const int32 ChunkId = Label->Rules.ChunkId;

	if (ChunkId <= 0)
	{
		AssetFails(Asset, FText::FromString(TEXT("The label has no chunk ID, so the mod gets no pak of its own")));
	}

	// One file from elsewhere moves the pak's mount point out of the mod's folder, and the game then never starts the mod
	auto CheckInside = [&](const FSoftObjectPath& Path)
	{
		if (!Path.IsNull() && !Path.GetLongPackageName().StartsWith(ModRoot))
		{
			AssetFails(Asset, FText::FromString(FString::Printf(
				TEXT("The label adds %s, which is outside the mod's folder. The game would not start the mod"),
				*Path.GetLongPackageName())));
		}
	};
	for (const TSoftObjectPtr<UObject>& Explicit : Label->ExplicitAssets)
	{
		CheckInside(Explicit.ToSoftObjectPath());
	}
	for (const TSoftClassPtr<UObject>& Explicit : Label->ExplicitBlueprints)
	{
		CheckInside(Explicit.ToSoftObjectPath());
	}

	IAssetRegistry& AR = IAssetRegistry::GetChecked();
	if (ChunkId > 0)
	{
		TArray<FAssetData> Labels;
		AR.GetAssetsByClass(UPrimaryAssetLabel::StaticClass()->GetClassPathName(), Labels);
		for (const FAssetData& Other : Labels)
		{
			const UPrimaryAssetLabel* OtherLabel = Other.PackageName == AssetData.PackageName
				? nullptr
				: Cast<UPrimaryAssetLabel>(Other.GetAsset());
			if (OtherLabel && OtherLabel->Rules.ChunkId == ChunkId)
			{
				AssetFails(Asset, FText::FromString(FString::Printf(
					TEXT("%s uses chunk ID %d too, so both would end up in one pak"),
					*Other.PackageName.ToString(), ChunkId)));
			}
		}
	}

	bool bStarts = false;
	for (const TCHAR* Name : { TEXT("BP_Startup"), TEXT("BP_MainMenuLoad"), TEXT("BP_MapLoad") })
	{
		TArray<FAssetData> Found;
		AR.GetAssetsByPackageName(FName(*(ModRoot + Name)), Found);
		bStarts |= Found.Num() > 0;
	}
	if (!bStarts)
	{
		AssetWarning(Asset, FText::FromString(
			TEXT("The mod has no BP_Startup, BP_MainMenuLoad or BP_MapLoad in its folder, so the game runs nothing in it")));
	}

	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(Asset);
	}
	return GetValidationResult();
}

static const FName NoInstancingTag = TEXT("gridactor_no_instancing");

// Whether a component of a Blueprint, or one it is attached to, opts out of instancing
static bool IsTaggedNoInstancing(USCS_Node* Node, UBlueprintGeneratedClass* Class)
{
	while (Node)
	{
		const UActorComponent* Component = Node->GetActualComponentTemplate(Class);
		if (Component && Component->ComponentHasTag(NoInstancingTag))
		{
			return true;
		}

		USCS_Node* Parent = Node->GetSCS()->FindParentNode(Node);
		if (!Parent)
		{
			// The parent may be a component that a parent Blueprint adds
			for (UClass* Super = Class; Super && !Parent; Super = Super->GetSuperClass())
			{
				const UBlueprintGeneratedClass* SuperBlueprint = Cast<UBlueprintGeneratedClass>(Super);
				if (SuperBlueprint && SuperBlueprint->SimpleConstructionScript && !Node->ParentComponentOrVariableName.IsNone())
				{
					Parent = SuperBlueprint->SimpleConstructionScript->FindSCSNode(Node->ParentComponentOrVariableName);
				}
			}
		}
		Node = Parent;
	}
	return false;
}

bool UWWModPlacedObjectValidator::CanValidateAsset_Implementation(
	const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) const
{
	const UClass* GridActor = FindObject<UClass>(nullptr, TEXT("/Script/ProjectArco.GridActor"));
	const UBlueprint* Blueprint = Cast<UBlueprint>(Asset);
	return Super::CanValidateAsset_Implementation(AssetData, Asset, Context)
		&& GridActor && Blueprint && Blueprint->GeneratedClass && Blueprint->GeneratedClass->IsChildOf(GridActor);
}

EDataValidationResult UWWModPlacedObjectValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context)
{
	UBlueprintGeneratedClass* Class = Cast<UBlueprintGeneratedClass>(CastChecked<UBlueprint>(Asset)->GeneratedClass);

	for (UClass* Super = Class; Super; Super = Super->GetSuperClass())
	{
		const UBlueprintGeneratedClass* SuperBlueprint = Cast<UBlueprintGeneratedClass>(Super);
		if (!SuperBlueprint || !SuperBlueprint->SimpleConstructionScript)
		{
			continue;
		}

		for (USCS_Node* Node : SuperBlueprint->SimpleConstructionScript->GetAllNodes())
		{
			// Kinds of mesh component other than the plain one are drawn as they are
			const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Node->GetActualComponentTemplate(Class));
			if (!Mesh || Mesh->GetClass() != UStaticMeshComponent::StaticClass() || !Mesh->GetStaticMesh()
				|| !Mesh->GetVisibleFlag() || Mesh->bHiddenInGame || IsTaggedNoInstancing(Node, Class))
			{
				continue;
			}

			for (int32 Index = 0; Index < Mesh->GetNumMaterials(); ++Index)
			{
				const UMaterialInterface* Used = Mesh->GetMaterial(Index);
				const UMaterial* Material = Used ? Used->GetMaterial() : nullptr;
				if (Material && !ModValidation::GetModRoot(Material->GetPackage()->GetName()).IsEmpty()
					&& !Material->GetUsageByFlag(MATUSAGE_InstancedStaticMeshes))
				{
					AssetWarning(Asset, FText::FromString(FString::Printf(
						TEXT("%s would draw with the default material once placed. Turn on 'Used with Instanced Static Meshes' in %s, or tag the component '%s'"),
						*Node->GetVariableName().ToString(), *Material->GetName(), *NoInstancingTag.ToString())));
				}
			}
		}
	}

	AssetPasses(Asset);
	return GetValidationResult();
}

bool UWWModMaterialCompileValidator::CanValidateAsset_Implementation(
	const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) const
{
	// Compiling for the game takes too long to do on every save
	if (Context.GetValidationUsecase() == EDataValidationUsecase::Save
		|| !Super::CanValidateAsset_Implementation(AssetData, Asset, Context))
	{
		return false;
	}

	// Other instances draw with their parent's shaders
	const UMaterialInstance* Instance = Cast<UMaterialInstance>(Asset);
	return Asset->IsA<UMaterial>() || (Instance && Instance->HasStaticParameters());
}

// The compiler's output also names the shaders and quotes the code, so show only the line with the error
static FString FirstErrorLine(const TArray<FString>& Errors)
{
	for (const FString& Error : Errors)
	{
		TArray<FString> Lines;
		Error.ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			if (Line.Contains(TEXT("error")))
			{
				return Line.TrimStartAndEnd();
			}
		}
	}
	return Errors[0];
}

EDataValidationResult UWWModMaterialCompileValidator::ValidateLoadedAsset_Implementation(
	const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context)
{
	const ITargetPlatform* Windows = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
	if (!Windows)
	{
		AssetFails(Asset, FText::FromString(TEXT("The Windows target platform is not available to compile the material for")));
		return GetValidationResult();
	}

	UMaterialInstance* Instance = Cast<UMaterialInstance>(Asset);
	UMaterial* Material = Instance ? Instance->GetMaterial() : CastChecked<UMaterial>(Asset);

	TArray<FName> Formats;
	Windows->GetAllTargetedShaderFormats(Formats);

	TArray<FMaterialResource*> Resources;
	for (const FName Format : Formats)
	{
		FMaterialResource* Resource = FindOrCreateMaterialResource(
			Resources, Material, Instance, ShaderFormatToLegacyShaderPlatform(Format), EMaterialQualityLevel::Num);
		Resource->CacheShaders(EMaterialShaderPrecompileMode::Default, Windows);
		Resource->FinishCompilation();

		if (!Resource->GetCompileErrors().IsEmpty())
		{
			AssetFails(Asset, FText::FromString(FString::Printf(
				TEXT("Does not compile for %s: %s"),
				*Format.ToString(), *FirstErrorLine(Resource->GetCompileErrors()))));
		}
	}
	FMaterial::DeferredDeleteArray(Resources);

	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(Asset);
	}
	return GetValidationResult();
}
