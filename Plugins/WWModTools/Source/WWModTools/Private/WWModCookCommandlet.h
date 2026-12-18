#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "WWModCookCommandlet.generated.h"

// Cooks a mod, and either writes its pak and .uplugin to <folder>/<ModName> or installs it into the game:
//   UnrealEditor-Cmd <project> -run=WWModCook -Mod=<ModName> -Out=<folder>
//   UnrealEditor-Cmd <project> -run=WWModCook -Mod=<ModName> -Install
UCLASS()
class UWWModCookCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UWWModCookCommandlet();

	virtual int32 Main(const FString& Params) override;
};
