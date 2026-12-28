using UnrealBuildTool;

public class TaggedSpawn : ModuleRules
{
	public TaggedSpawn(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "DeveloperSettings", "GameplayTags", "GameplayMessageRuntime" });
	}
}
