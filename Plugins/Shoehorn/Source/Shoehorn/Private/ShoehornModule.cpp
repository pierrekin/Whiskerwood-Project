#include "ShoehornTypes.h"

#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogShoehorn);

class FShoehornModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		AllModulesLoadedHandle = FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddRaw(
			this, &FShoehornModule::LoadAndApply);

		AssetLoadedHandle = FCoreUObjectDelegates::OnAssetLoaded.AddRaw(
			this, &FShoehornModule::OnAssetLoaded);

		StatusCmd = IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("Shoehorn.Status"),
			TEXT("Log discovered Shoehorn config files and applied overrides."),
			FConsoleCommandDelegate::CreateRaw(this, &FShoehornModule::LogStatus));

		ReloadCmd = IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("Shoehorn.Reload"),
			TEXT("Re-scan Shoehorn config files and re-apply overrides."),
			FConsoleCommandDelegate::CreateRaw(this, &FShoehornModule::LoadAndApply));
	}

	virtual void ShutdownModule() override
	{
		if (AllModulesLoadedHandle.IsValid())
		{
			FCoreDelegates::OnAllModuleLoadingPhasesComplete.Remove(AllModulesLoadedHandle);
			AllModulesLoadedHandle.Reset();
		}
		if (AssetLoadedHandle.IsValid())
		{
			FCoreUObjectDelegates::OnAssetLoaded.Remove(AssetLoadedHandle);
			AssetLoadedHandle.Reset();
		}
		if (StatusCmd)
		{
			IConsoleManager::Get().UnregisterConsoleObject(StatusCmd);
			StatusCmd = nullptr;
		}
		if (ReloadCmd)
		{
			IConsoleManager::Get().UnregisterConsoleObject(ReloadCmd);
			ReloadCmd = nullptr;
		}
	}

private:

	void OnAssetLoaded(UObject* LoadedObject)
	{
		if (RuleSet.IsEmpty() || !LoadedObject)
		{
			return;
		}
		const FShoehornApplyStats Delta = Shoehorn::ApplyRulesToObject(RuleSet, LoadedObject, &AppliedKeys);
		if (Delta.PropertiesApplied > 0 || Delta.FunctionsApplied > 0 || Delta.TypesApplied > 0)
		{
			TotalStats.PropertiesApplied += Delta.PropertiesApplied;
			TotalStats.FunctionsApplied += Delta.FunctionsApplied;
			TotalStats.TypesApplied += Delta.TypesApplied;
			TotalStats.NoOps += Delta.NoOps;
			TotalStats.Warnings += Delta.Warnings;
			TotalStats.Errors += Delta.Errors;

			UE_LOG(LogShoehorn, Display, TEXT("Applied on load to %s (%d prop, %d func, %d type)"),
				*LoadedObject->GetPathName(),
				Delta.PropertiesApplied, Delta.FunctionsApplied, Delta.TypesApplied);
		}
	}

	void LoadAndApply()
	{
		const TArray<FString> Files = Shoehorn::DiscoverConfigFiles();
		RuleSet = Shoehorn::LoadRuleSet(Files);

		for (const FString& Err : RuleSet.ParseErrors)
		{
			UE_LOG(LogShoehorn, Error, TEXT("%s"), *Err);
		}

		TotalStats = Shoehorn::ApplyRuleSet(RuleSet, &AppliedKeys);

		UE_LOG(LogShoehorn, Display,
			TEXT("Shoehorn: loaded %d file(s), applied %d prop / %d func / %d type override(s) (%d no-op(s), %d warning(s), %d error(s))"),
			RuleSet.LoadedFiles.Num(),
			TotalStats.PropertiesApplied,
			TotalStats.FunctionsApplied,
			TotalStats.TypesApplied,
			TotalStats.NoOps,
			TotalStats.Warnings,
			TotalStats.Errors + RuleSet.ParseErrors.Num());
	}

	void LogStatus()
	{
		UE_LOG(LogShoehorn, Display, TEXT("Shoehorn status: %d file(s), %d prop / %d func / %d type applied"),
			RuleSet.LoadedFiles.Num(),
			TotalStats.PropertiesApplied,
			TotalStats.FunctionsApplied,
			TotalStats.TypesApplied);
		for (const FString& File : RuleSet.LoadedFiles)
		{
			UE_LOG(LogShoehorn, Display, TEXT("  - %s"), *File);
		}
	}

	FShoehornRuleSet RuleSet;
	FShoehornApplyStats TotalStats;
	TSet<FString> AppliedKeys;
	FDelegateHandle AllModulesLoadedHandle;
	FDelegateHandle AssetLoadedHandle;
	IConsoleObject* StatusCmd = nullptr;
	IConsoleObject* ReloadCmd = nullptr;
};

IMPLEMENT_MODULE(FShoehornModule, Shoehorn)
