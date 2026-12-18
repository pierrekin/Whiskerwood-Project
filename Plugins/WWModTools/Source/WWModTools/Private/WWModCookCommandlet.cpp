#include "WWModCookCommandlet.h"
#include "ModActions.h"

#include "Misc/Parse.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogWWModCook, Log, All);

UWWModCookCommandlet::UWWModCookCommandlet()
{
	IsClient = false;
	IsServer = false;
	IsEditor = true;
	LogToConsole = true;
}

int32 UWWModCookCommandlet::Main(const FString& Params)
{
	FString ModName;
	FParse::Value(*Params, TEXT("Mod="), ModName);
	FString OutputDir;
	FParse::Value(*Params, TEXT("Out="), OutputDir);
	const bool bInstall = FParse::Param(*Params, TEXT("Install"));

	// Exactly one of the two says where the mod goes
	if (ModName.IsEmpty() || bInstall != OutputDir.IsEmpty())
	{
		UE_LOG(LogWWModCook, Error, TEXT("Usage: -run=WWModCook -Mod=<ModName> (-Out=<folder> | -Install)"));
		return 1;
	}
	if (!OutputDir.IsEmpty())
	{
		OutputDir = FPaths::ConvertRelativePathToFull(FPaths::LaunchDir(), OutputDir);
	}

	FString Error;
	if (!ModActions::CookModSync(ModName, OutputDir, Error))
	{
		UE_LOG(LogWWModCook, Error, TEXT("%s"), *Error);
		return 1;
	}

	return 0;
}
