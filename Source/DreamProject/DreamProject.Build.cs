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
			"Slate",
			"Landscape",
			"Water"          // 判定"这格有没有水"：问 Water 系统，而不是拿高度猜
		});

		// 直接编写 Slate 层代码（SLeafWidget / FSlateDrawElement，见 UI/HexBillboardWidget）
		// 必须显式链接 SlateCore；仅用 UMG 蓝图层时不需要
		// JsonUtilities / Json：指令谱的通用序列化（USTRUCT ↔ JSON，见 SubSystem/Record/HexCommandIO.cpp）。
		// 只被 .cpp 用到，所以放 Private。
		PrivateDependencyModuleNames.AddRange(new string[] { "SlateCore", "Json", "JsonUtilities" });

		PublicIncludePaths.AddRange(new string[] {
			"DreamProject",
			"DreamProject/Variant_Strategy",
			"DreamProject/Variant_Strategy/Core",
			"DreamProject/Variant_Strategy/SubSystem",
			"DreamProject/Variant_Strategy/SubSystem/EnemyAI",
			"DreamProject/Variant_Strategy/SubSystem/World",    // 世界设施：地图 + 时钟（公共设施）
			"DreamProject/Variant_Strategy/SubSystem/Domain",   // 领域规则：军队 / 建造 / 外交
			"DreamProject/Variant_Strategy/SubSystem/Player",   // 玩家侧：选中 / 高光 / 交互 / UI 管理
			"DreamProject/Variant_Strategy/SubSystem/Record",   // 记录与回放：行动谱 / 指令录制与回放 / 消息
			"DreamProject/Variant_Strategy/Data",              // 数据层：通用配置注入
			"DreamProject/Variant_Strategy/Entity",
			"DreamProject/Variant_Strategy/Entity/Building",   // 建筑域：实体 + 配置入口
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
