#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "ShoehornSettings.generated.h"

UCLASS(Config=Shoehorn, DefaultConfig, meta=(DisplayName="Shoehorn"))
class SHOEHORN_API UShoehornSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Always load Config/Shoehorn.jsonc if it exists, in addition to OverridePaths. */
	UPROPERTY(EditAnywhere, Config, Category="Overrides")
	bool bLoadProjectConfig = true;

	/** Additional project-relative file paths or glob patterns (e.g. Content/Mods/&#42;/shoehorn.jsonc). */
	UPROPERTY(EditAnywhere, Config, Category="Overrides")
	TArray<FString> OverridePaths;

	/** Report overrides that have no effect (the target already satisfies them) as errors instead of warnings. */
	UPROPERTY(EditAnywhere, Config, Category="Validation")
	bool bErrorOnNoOpOverrides = true;

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
};
