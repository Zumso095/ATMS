using UnrealBuildTool;

public class RedCoreRecorder : ModuleRules
{
    public RedCoreRecorder(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        bUseUnity = false;
        PrivateDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "Projects", "SlateCore", "Slate", "InputCore",
            "GameplayTags", "GameplayAbilities", "EnhancedInput", "NetCore", "UMG", "AIModule"
        });
        if (Target.Configuration != UnrealTargetConfiguration.Shipping)
            RuntimeDependencies.Add("$(PluginDir)/Config/DefaultRedCoreRecorder.ini", StagedFileType.NonUFS);
    }
}
