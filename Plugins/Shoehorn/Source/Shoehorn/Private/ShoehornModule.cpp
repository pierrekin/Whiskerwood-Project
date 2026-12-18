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
		PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(
			this, &FShoehornModule::OnPostEngineInit);

		ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddRaw(
			this, &FShoehornModule::OnModulesChanged);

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

		// Apply immediately for commandlets (where OnPostEngineInit may not fire before Main)
		// and for projects where Suzie has already loaded.
		LoadAndApply();
	}

	virtual void ShutdownModule() override
	{
		if (PostEngineInitHandle.IsValid())
		{
			FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
			PostEngineInitHandle.Reset();
		}
		if (ModulesChangedHandle.IsValid())
		{
			FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
			ModulesChangedHandle.Reset();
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
	void OnPostEngineInit()
	{
		if (!bAppliedAfterSuzie)
		{
			LoadAndApply();
		}
	}

	void OnModulesChanged(FName ModuleName, EModuleChangeReason Reason)
	{
		if (Reason == EModuleChangeReason::ModuleLoaded && ModuleName == TEXT("Suzie"))
		{
			LoadAndApply();
			bAppliedAfterSuzie = true;
		}
	}

	void OnAssetLoaded(UObject* LoadedObject)
	{
		if (RuleSet.IsEmpty() || !LoadedObject)
		{
			return;
		}
		const FShoehornApplyStats Delta = Shoehorn::ApplyRulesToObject(RuleSet, LoadedObject);
		if (Delta.PropertiesApplied > 0 || Delta.FunctionsApplied > 0 || Delta.TypesApplied > 0)
		{
			TotalStats.PropertiesApplied += Delta.PropertiesApplied;
			TotalStats.FunctionsApplied += Delta.FunctionsApplied;
			TotalStats.TypesApplied += Delta.TypesApplied;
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

		TotalStats = Shoehorn::ApplyRuleSet(RuleSet);

		UE_LOG(LogShoehorn, Display,
			TEXT("Shoehorn: loaded %d file(s), applied %d prop / %d func / %d type override(s) (%d warning(s), %d error(s))"),
			RuleSet.LoadedFiles.Num(),
			TotalStats.PropertiesApplied,
			TotalStats.FunctionsApplied,
			TotalStats.TypesApplied,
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
	bool bAppliedAfterSuzie = false;
	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle ModulesChangedHandle;
	FDelegateHandle AssetLoadedHandle;
	IConsoleObject* StatusCmd = nullptr;
	IConsoleObject* ReloadCmd = nullptr;
};

IMPLEMENT_MODULE(FShoehornModule, Shoehorn)
