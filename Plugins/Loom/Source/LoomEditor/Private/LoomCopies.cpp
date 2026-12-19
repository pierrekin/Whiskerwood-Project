#include "LoomCopies.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/PrimaryAssetLabel.h"
#include "Engine/UserDefinedEnum.h"
#include "LoomApplier.h"
#include "Misc/PackageName.h"
#include "ObjectTools.h"
#include "StructUtils/UserDefinedStruct.h"

DEFINE_LOG_CATEGORY_STATIC(LogLoomCopies, Log, All);

namespace
{
	const TCHAR* CopyMark = TEXT(" copy");

	/** Whether a package holds a label, which refers to everything in its folder. */
	bool IsLabel(const IAssetRegistry& Registry, FName Package)
	{
		TArray<FAssetData> Assets;
		Registry.GetAssetsByPackageName(Package, Assets);
		return Assets.ContainsByPredicate([](const FAssetData& Asset) { return Asset.IsInstanceOf(UPrimaryAssetLabel::StaticClass()); });
	}

	TArray<FName> ReferencersOf(const IAssetRegistry& Registry, const FString& Package)
	{
		TArray<FName> Referencers;
		Registry.GetReferencers(FName(Package), Referencers);
		return Referencers;
	}

	/** Has the registry read again whatever it thinks refers to the packages, since a build has just saved some of it. */
	void RefreshReferencers(IAssetRegistry& Registry, const TArray<FString>& Packages)
	{
		TArray<FString> Files;
		for (const FString& Package : Packages)
		{
			for (FName Referencer : ReferencersOf(Registry, Package))
			{
				FString File;
				if (FPackageName::DoesPackageExist(Referencer.ToString(), &File))
				{
					Files.AddUnique(File);
				}
			}
		}
		Registry.ScanModifiedAssetFiles(Files);
	}
}

FString FLoomCopies::MarkRecord(const FString& Record)
{
	return Record + CopyMark;
}

TArray<FString> FLoomCopies::Find(const TSet<FString>& Folders, const TSet<FName>& Skip)
{
	TArray<FString> Copies;
	if (Folders.IsEmpty())
	{
		return Copies;
	}
	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
	Registry.SearchAllAssets(true);
	FARFilter Filter;
	Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
	Filter.ClassPaths.Add(UUserDefinedEnum::StaticClass()->GetClassPathName());
	Filter.ClassPaths.Add(UUserDefinedStruct::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	Filter.bRecursivePaths = true;
	for (const FString& Folder : Folders)
	{
		Filter.PackagePaths.Add(FName(Folder));
	}
	TArray<FAssetData> Found;
	Registry.GetAssets(Filter, Found);
	for (const FAssetData& Asset : Found)
	{
		if (Skip.Contains(Asset.PackageName))
		{
			continue;
		}
		const UObject* Object = Asset.GetAsset();
		if (Object && FLoomApplier::ReadBuildRecord(Object).EndsWith(CopyMark))
		{
			Copies.Add(Asset.PackageName.ToString());
		}
	}
	return Copies;
}

void FLoomCopies::Delete(TArray<FString> Unused)
{
	if (Unused.IsEmpty())
	{
		return;
	}
	IAssetRegistry& Registry = FAssetRegistryModule::GetRegistry();
	RefreshReferencers(Registry, Unused);
	for (int32 Index = 0; Index < Unused.Num();)
	{
		const TArray<FName> Referencers = ReferencersOf(Registry, Unused[Index]);
		const FName* Referencer = Referencers.FindByPredicate([&](FName Name) { return !Unused.Contains(Name.ToString()) && !IsLabel(Registry, Name); });
		if (!Referencer)
		{
			++Index;
			continue;
		}
		UE_LOG(LogLoomCopies, Warning, TEXT("LoomBuild: no source makes %s any more, but it is kept since %s refers to it"),
			*Unused[Index], *Referencer->ToString());
		// What it refers to is kept too, so look at them all again.
		Unused.RemoveAt(Index);
		Index = 0;
	}

	TArray<UObject*> Assets;
	for (const FString& Package : Unused)
	{
		if (UObject* Asset = FLoomApplier::FindAsset(Package))
		{
			Assets.Add(Asset);
		}
	}
	if (Assets.IsEmpty())
	{
		return;
	}
	// Unreal keeps a package that's still referenced, and loading can leave references behind.
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	ObjectTools::ForceDeleteObjects(Assets, false);
	for (const FString& Package : Unused)
	{
		if (FPackageName::DoesPackageExist(Package))
		{
			UE_LOG(LogLoomCopies, Warning, TEXT("LoomBuild: no source makes %s any more, but it could not be deleted"), *Package);
		}
		else
		{
			UE_LOG(LogLoomCopies, Display, TEXT("LoomBuild: deleted %s, which no source makes any more"), *Package);
		}
	}
}
