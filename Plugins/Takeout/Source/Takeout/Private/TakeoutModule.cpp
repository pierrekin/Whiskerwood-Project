#include "TakeoutModule.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogTakeout);

#if WITH_COOKED_EDITOR_ENGINE

#include "TakeoutCustomSerializers.h"
#include "TakeoutGameplayTags.h"
#include "TakeoutSchemaOverride.h"
#include "Serialization/AsyncLoadingEvents.h"
#include "SuziePlugin.h"

class FTakeoutModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		JmapProcessedHandle = FSuzieDelegates::OnJmapProcessed.AddLambda(
			[](const TSharedPtr<FJsonObject>& Objects, const FSuzieDelegates::FPropertyBuilder& PropertyBuilder)
			{
				FTakeoutSchemaOverrides::Get().BuildFromJmap(Objects, PropertyBuilder);
				FTakeoutGameplayTags::Get().CollectFromJmap(Objects);
			});

		AllJmapsProcessedHandle = FSuzieDelegates::OnAllJmapsProcessed.AddLambda([]
			{
				NotifyRegistrationComplete();
				FTakeoutGameplayTags::Get().RegisterCollectedTags();
				FTakeoutSchemaOverrides::Get().RegisterProvider();
			});

		FSuzieDelegates::FindStructSerializer.BindStatic(&TakeoutCustomSerializers::FindStructSerializer);
	}

	virtual void ShutdownModule() override
	{
		FTakeoutSchemaOverrides::Get().UnregisterProvider();

		FSuzieDelegates::OnJmapProcessed.Remove(JmapProcessedHandle);
		FSuzieDelegates::OnAllJmapsProcessed.Remove(AllJmapsProcessedHandle);
		FSuzieDelegates::FindStructSerializer.Unbind();
	}

private:
	FDelegateHandle JmapProcessedHandle;
	FDelegateHandle AllJmapsProcessedHandle;
};

IMPLEMENT_MODULE(FTakeoutModule, Takeout)

#else

IMPLEMENT_MODULE(FDefaultModuleImpl, Takeout)

#endif
