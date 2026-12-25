// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LomCharacterSystem : ModuleRules
{
	public LomCharacterSystem(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		SetupGameplayDebuggerSupport(Target);
		// Stamp the module in UTC so every installation of this binary reports the same version.
		string BuildStamp = System.DateTime.UtcNow.ToString("yyMMdd.HHmm", System.Globalization.CultureInfo.InvariantCulture);
		PrivateDefinitions.Add("LOM_BUILD_STAMP=\"" + BuildStamp + "\"");
		PublicIncludePaths.AddRange(new string[]
		{
			"LomCharacterSystem"
		});
	
		PublicDependencyModuleNames.AddRange(new string[] 
		{ 
			"Core", 
			"CoreUObject", 
			"Engine", 
			"AIModule",
			"StateTreeModule",
			"GameplayStateTreeModule",
			"SmartObjectsModule",
			"GameplayInteractionsModule",
			"MotionWarping",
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
            "NetCore",
            "NavigationSystem",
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
