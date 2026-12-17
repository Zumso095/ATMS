// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LomCharacterSystem : ModuleRules
{
	public LomCharacterSystem(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicIncludePaths.AddRange(new string[]
		{
			"LomCharacterSystem"
		});
	
		PublicDependencyModuleNames.AddRange(new string[] 
		{ 
			"Core", 
			"CoreUObject", 
			"Engine", 
			"InputCore", 
			"EnhancedInput",
            "GameplayTags",
            "GameplayTasks",
            "GameplayAbilities",
			"GameFeatures",
			"ModularGameplay",
			"UMG",
            "CommonUI",
            "ModularGameplay",
			"MoviePlayer",
			"FMODStudio",
            "AdvancedSessions"

        });

		PrivateDependencyModuleNames.AddRange(new string[]
		{
            "CoreOnline",
            "OnlineSubsystem",
            "OnlineSubsystemUtils",
            "AudioMixer",
            "ApplicationCore",
            "SignalProcessing",
            "Slate",
            "SlateCore",
            "Niagara",
            "GameplayMessageRuntime",
            "DeveloperSettings",
            "RenderCore"
        }
		);

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });

		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
