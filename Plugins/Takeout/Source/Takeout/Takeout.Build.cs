using System.IO;
using UnrealBuildTool;

public class Takeout : ModuleRules
{
	public Takeout(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		OptimizeCode = CodeOptimization.Never;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "Json", "GameplayTags", "Suzie" });

		// UnversionedSchemaOverride.h only exists in cooked-editor engine forks.
		bool bCookedEditorEngine = File.Exists(Path.Combine(EngineDirectory, "Source", "Runtime", "CoreUObject", "Public", "Serialization", "UnversionedSchemaOverride.h"));
		PrivateDefinitions.Add("WITH_COOKED_EDITOR_ENGINE=" + (bCookedEditorEngine ? "1" : "0"));
	}
}
