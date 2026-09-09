// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DreamProject : ModuleRules
{
	public DreamProject(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"InputCore",
			"EnhancedInput",
			"AIModule",
			"NavigationSystem",
			"StateTreeModule",
			"GameplayStateTreeModule",
			"Niagara",
			"UMG",
			"Slate"
		});

		// 直接编写 Slate 层代码（SLeafWidget / FSlateDrawElement，见 UI/HexBillboardWidget）
		// 必须显式链接 SlateCore；仅用 UMG 蓝图层时不需要
		PrivateDependencyModuleNames.AddRange(new string[] { "SlateCore" });

		PublicIncludePaths.AddRange(new string[] {
			"DreamProject",
			"DreamProject/Variant_Strategy",
			"DreamProject/Variant_Strategy/Core",
			"DreamProject/Variant_Strategy/SubSystem",
			"DreamProject/Variant_Strategy/SubSystem/EnemyAI",
			"DreamProject/Variant_Strategy/Entity",
			"DreamProject/Variant_Strategy/FunctionLibrary",
			"DreamProject/Variant_Strategy/UI",
		});

		// Uncomment if you are using Slate UI
		// PrivateDependencyModuleNames.AddRange(new string[] { "Slate", "SlateCore" });

		// Uncomment if you are using online features
		// PrivateDependencyModuleNames.Add("OnlineSubsystem");

		// To include OnlineSubsystemSteam, add it to the plugins section in your uproject file with the Enabled attribute set to true
	}
}
