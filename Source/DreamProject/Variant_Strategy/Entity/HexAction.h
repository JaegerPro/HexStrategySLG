// HexAction.h - 行为谱（棋谱）的数据定义
//
// 为什么单独一个头文件：棋谱是"逻辑写、表现读"的公共数据，除了士兵，日志子系统也要用。
// 放在 HexSoldier.h 里会让子系统被迫去 include 士兵头（进而牵出 HexMapSubsystem 的循环依赖），
// 所以把纯数据抽到这里，两边都只依赖这一个头。
//
// 语义约定（重要）：棋谱记录的是【表现指令】，不是【世界状态】。
//   - 世界状态（占格 / 扣兵 / 易主 / 死亡）在推演阶段就立即改掉了，棋子落在哪由逻辑决定
//   - 棋谱只负责告诉表现层"该演什么、按什么顺序演"，表现层永远不回写逻辑

#pragma once

#include "CoreMinimal.h"
#include "HexMathLibrary.h"   // FHexCoord（棋谱记的是游戏坐标，世界位置由表现层按需解析）
#include "HexAction.generated.h"

class AHexEntity;

// 棋谱上"一步"的种类。
// 约定（重要）：**凡是会改变局面的事实都要进谱**——不只是移动，还包括造兵、下令、受击、阵亡、退场。
// 排查问题时，"某个兵哪来的""谁在什么时候被派去哪"必须能在谱里查到；
// 靠散落在各处的 UE_LOG 是查不出因果链的（它们没有统一时间线、也没有统一的执行者字段）。
UENUM(BlueprintType)
enum class EHexActionType : uint8
{
	Move      UMETA(DisplayName = "移动"),
	Attack    UMETA(DisplayName = "攻击"),
	Mission   UMETA(DisplayName = "任务执行"),
	EnterTile UMETA(DisplayName = "踩格"),
	Damaged   UMETA(DisplayName = "受击"),
	Died      UMETA(DisplayName = "阵亡"),
	Spawn     UMETA(DisplayName = "造兵"),   // 单位出场：IssueUnit 出兵 / 建筑产出
	Despawn   UMETA(DisplayName = "退场"),   // 单位消失：阵亡回收 / 并入城池
	Build     UMETA(DisplayName = "建造"),   // 建筑开工/落成：谁在哪一格造了什么
	Starved   UMETA(DisplayName = "断粮"),   // 非战斗减员：补给线被切断，兵员饿散（与 Damaged 区分——那个是被打的）
	Supplied  UMETA(DisplayName = "补给恢复"), // 粮道重新打通：断粮状态的结束（有始有终，谱上才读得出因果）
};

// 棋谱的一条。用一个类型标签 + 各类型用得到的字段拼成，够用且不引继承。
USTRUCT(BlueprintType)
struct FHexAction
{
	GENERATED_BODY()

	// —— 时间戳：表现层据此决定"这条该在第几个小回合演" ——

	UPROPERTY(BlueprintReadOnly, Category = "Action")
	int32 Turn = 0;                                  // 发生的大回合

	UPROPERTY(BlueprintReadOnly, Category = "Action")
	int32 SubTurn = 0;                               // 发生的小回合

	// —— 内容 ——

	UPROPERTY(BlueprintReadOnly, Category = "Action")
	EHexActionType Type = EHexActionType::Move;      // 这一步是什么

	// 谁做的。全局棋谱里所有单位的动作混在一条时间线上，表现层靠它筛出"属于我"的条目。
	UPROPERTY(BlueprintReadOnly, Category = "Action")
	TObjectPtr<AHexEntity> Actor = nullptr;

	// 起点：发起这个动作时所在格。
	// ★ 排查用：只看"止于哪"不够，必须能看出"从哪到哪"，否则无法还原"谁在哪一步抢了谁的格"。
	UPROPERTY(BlueprintReadOnly, Category = "Action")
	FHexCoord FromCoord;

	// Move 用：依次经过的格子坐标。
	// 记【游戏坐标】而非世界坐标——世界位置由表现层按需解析（棋谱是逻辑语言，不该夹带世界单位）。
	UPROPERTY(BlueprintReadOnly, Category = "Action")
	TArray<FHexCoord> WayCoords;

	UPROPERTY(BlueprintReadOnly, Category = "Action")
	TObjectPtr<AHexEntity> TargetEntity = nullptr;   // Attack / Mission 用：作用对象

	UPROPERTY(BlueprintReadOnly, Category = "Action")
	FVector FocusLocation = FVector::ZeroVector;     // EnterTile / Damaged 用：事件发生的位置

	// 人类可读的补充说明（纯展示/排查用，表现层不解析它）。
	// 数字与语义放这里，不塞进上面的坐标字段——谱的字段只放"结构化的位置/主体"，人读的信息走 Note。
	// 例：Spawn 记 "由 BP_City_C_0 出兵, 兵力=103"；Mission 记 "任务=移动 目标=(3,-2)"；
	//     Despawn 记 "兵力=0 任务=待命"。
	UPROPERTY(BlueprintReadOnly, Category = "Action")
	FString Note;

	// —— 溯源字段（回答"这一步是哪来的"，复现 bug 的关键）——
	// Actor 只说明"谁做的"，说明不了"被谁驱动的"。本项目大量决策在蓝图（OnTacticalStepEvent）里，
	// 而敌方行为在 EnemyAI 分帧任务里、交战结算在 ArmySubsystem 里——没有这一栏，
	// 看到异常行为只能靠猜该去哪复现。

	// 驱动源：记录写谱时所在的驱动上下文（多层用 " > " 连接，未标注则 "-"）。
	// 由 UHexActionLogSubsystem::PushDriver / SetDriver 标注；C++ 关键边界已自动标注，
	// 蓝图也可自行 PushDriver 说明"这一步是哪个决策分支驱动的"。
	UPROPERTY(BlueprintReadOnly, Category = "Action")
	FString Driver;

	// 调用栈快照（符号化后的帧，栈顶在前）。仅在子系统开关 bCaptureCallstack 打开时才会填充。
	// 它不依赖任何人标注，直接指向产生这条谱的代码路径——蓝图驱动的动作也会落到对应的 C++ 入口。
	// 成本约 0.1~1ms/条，故默认关闭，排查时再开。
	UPROPERTY(BlueprintReadOnly, Category = "Action")
	TArray<FString> Callstack;
};
