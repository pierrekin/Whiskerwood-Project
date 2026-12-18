#pragma once

#include "CoreMinimal.h"
#include "EditorValidatorBase.h"
#include "ModValidation.generated.h"

namespace ModValidation
{
	// Runs every asset validator on a mod's folder. Returns false with OutError when any asset fails.
	// Warnings do not fail the mod. Both are listed in the message log.
	bool ValidateMod(const FString& ModName, FString& OutError);

	// Checks what can only be known after a cook: the pak is small enough for the game to load, and
	// everything the cooked mod imports is in the mod or in the game
	bool CheckCookedMod(const FString& ModName, const FString& PakPath, FString& OutError);

	// "/Game/Mods/MyMod/" for any package inside MyMod, or empty for a package outside every mod
	FString GetModRoot(const FString& PackageName);

	// True when the installed game ships the package
	bool IsInGame(const FString& PackageName);
}

// Base for the validators that only look at mods
UCLASS(Abstract)
class UWWModValidator : public UEditorValidatorBase
{
	GENERATED_BODY()

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) const override;
};

// The mod's label puts its folder, and nothing else, in a pak chunk of its own
UCLASS()
class UWWModLabelValidator : public UWWModValidator
{
	GENERATED_BODY()

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) override;
};

// The parts of placeable objects have materials that can draw as instances. The game draws every plain
// mesh of a placed GridActor that way, except those tagged gridactor_no_instancing and their children.
// Meshes and materials that a mod sets while the game runs are not seen.
UCLASS()
class UWWModPlacedObjectValidator : public UWWModValidator
{
	GENERATED_BODY()

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) override;
};

// Materials compile for the game's shader formats. A cook only warns about one that does not, and the
// engine's own material validator only translates it, which misses errors in the shader code.
UCLASS()
class UWWModMaterialCompileValidator : public UWWModValidator
{
	GENERATED_BODY()

protected:
	virtual bool CanValidateAsset_Implementation(const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) const override;
	virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& AssetData, UObject* Asset, FDataValidationContext& Context) override;
};
