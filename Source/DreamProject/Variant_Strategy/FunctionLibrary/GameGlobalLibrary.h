#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Kismet/GameplayStatics.h"   // 模板版需要，放头文件里 C++ 才能直接用
#include "UIManagerSubsystem.h"
#include "HexMathLibrary.h"            // FHexCoord
#include "SelectionSubsystem.h"       // USelectionSubsystem / ESelectionSlot / FSelectionSlotData
#include "GameGlobalLibrary.generated.h"

class AStrategyGameMode;
class AStrategyPlayerController;
class AHexGridManager;
class UHexMapSubsystem;
class UArmySubsystem;
class UDiplomacySubsystem;

/**
 * 全局访问库：一行拿到 GameMode / PlayerController，省去到处 GetGameMode + Cast。
 * 蓝图用下面的 UFUNCTION 版；C++ 想取任意子类用底部模板版。
 */
UCLASS()
class UGameGlobalLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// 全局取策略 GameMode（只在服务器/单机有效，客户端返回 null）
	UFUNCTION(BlueprintPure, Category = "Global", meta = (WorldContext = "WorldContextObject"))
	static AStrategyGameMode* GetStrategyGameMode(const UObject* WorldContextObject);

	// 全局取本地玩家的策略 PlayerController（默认 0 号玩家）
	UFUNCTION(BlueprintPure, Category = "Global", meta = (WorldContext = "WorldContextObject"))
	static AStrategyPlayerController* GetStrategyPC(const UObject* WorldContextObject);

	// —— 世界子系统便捷 getter（蓝图/Python 脚本一行取；UE 5.7 Python 无取世界子系统的原生入口，
	//    脚本测试经这两个函数拿子系统实例，见 Content/Python/test_match_sim.py）——

	// 全局取地图门面子系统（实体登记表 / 寻路 / 网格查询）
	UFUNCTION(BlueprintPure, Category = "Global", meta = (WorldContext = "WorldContextObject"))
	static UHexMapSubsystem* GetHexMapSubsystem(const UObject* WorldContextObject);

	// 【往地上放东西的唯一入口】格子号 → 该格"贴地"的世界坐标（XY = 格心，Z = 地形高度）。
	// 以后一律调这个，不要自己 GetActorLocation() + HexToWorld 再补 Z —— 那种手写在项目里
	// 一度有三份，三份的 fallback 还不一样，正是"有的贴地有的不贴"的来源。
	// 内部自己去拿 HexMapSubsystem / GridManager，调用方不用关心它们。
	// 蓝图：节点自动隐藏 WorldContext 引脚；C++：用下面那个不带上下文的版本。
	UFUNCTION(BlueprintPure, Category = "Global|Hex", meta = (WorldContext = "WorldContextObject"))
	static bool GetTileGroundLocation(const UObject* WorldContextObject, const FHexCoord& Coord, FVector& OutLocation);

	// C++ 便利版：不传 WorldContext（自动取当前游戏世界）。一句话：
	//     UGameGlobalLibrary::GetTileGroundLocation(Coord, OutLocation)
	static bool GetTileGroundLocation(const FHexCoord& Coord, FVector& OutLocation);

	// 全局取军队子系统（交战 / 攻城 / 进城结算）
	UFUNCTION(BlueprintPure, Category = "Global", meta = (WorldContext = "WorldContextObject"))
	static UArmySubsystem* GetArmySubsystem(const UObject* WorldContextObject);

	// 全局取外交子系统（阵营关系 / 敌对判定；AI 索敌、自动接敌、UI 外交面板用，Python 测试经此取实例）
	UFUNCTION(BlueprintPure, Category = "Global", meta = (WorldContext = "WorldContextObject"))
	static UDiplomacySubsystem* GetDiplomacySubsystem(const UObject* WorldContextObject);

	// —— C++ 专用模板版：一行拿到任意子类，免手动 Cast ——
	template <typename T>
	static T* GetGameModeAs(const UObject* WorldContextObject)
	{
		return Cast<T>(UGameplayStatics::GetGameMode(WorldContextObject));
	}

	template <typename T>
	static T* GetPCAs(const UObject* WorldContextObject, int32 PlayerIndex = 0)
	{
		return Cast<T>(UGameplayStatics::GetPlayerController(WorldContextObject, PlayerIndex));
	}

	// 取光标下的射线命中：所有光标 trace 的唯一出口，不再散调 PC->GetHitResultUnderCursorByChannel。
	// PC 取不到时返回 false 并把 OutHit 置空。
	UFUNCTION(BlueprintPure, Category = "Global|Cursor", meta = (WorldContext = "WorldContextObject"))
	static bool GetHitUnderCursor(const UObject* WorldContextObject, ETraceTypeQuery TraceChannel, FHitResult& OutHit);

	// 全局「取消/完成 → 全清回 Normal」：建造完成 / ESC 取消 / 行军结束 都调它，避免各流程散调遗漏。
	// 顺序：① 交互模式栈一步回 Normal（内部 LIFO 逐层广播，向后兼容按模式退出的监听）；
	//       ② 清空所有 UI（栈内全部 Widget 一并摘除，含栈底主菜单层）；
	//       ③ 清空所有高光（含 Selection / Build / March 等全部规则源）。
	// 即"彻底退出这一轮交互"，不是保留持久态的细粒度收尾——需要细粒度请直接调各子系统 API。
	UFUNCTION(BlueprintCallable, Category = "Global|Interaction", meta = (WorldContext = "WorldContextObject"))
	static void ResetToNormal(const UObject* WorldContextObject);

	// 全局取某角色的选中槽数据（坐标 + 实体）；无该槽返回默认 (0,0)/null。Slot 默认 Primary（主选中）。
	// 带 WorldContext 元标签：蓝图里从 Actor/Widget 等调用时该引脚自动隐藏、由调用方自动填入，无需手连。
	UFUNCTION(BlueprintPure, Category = "Global|Selection", meta = (WorldContext = "WorldContextObject"))
	static FSelectionSlotData GetSelectionSlot(const UObject* WorldContextObject, ESelectionSlot Slot = ESelectionSlot::Primary);
};
