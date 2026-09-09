// EnemyAISubsystem.h - 敌方 AI 总指挥（发展 → 出兵 → 攻城）
//
// 角色：只管"定预算(书) + 按回合计 + 循环挑最高分 action 执行"。不写任何行为逻辑。
// 行为逻辑全在 UEnemyAIAction 子类里（CaptureCity / HuntArmy / Reinforce / Develop）。
// 共享查询/原子操作在 EnemyAI 命名空间（见 EnemyAIQueries.h）。
//
// 订阅 TurnSubsystem::OnEnemyPhaseStart（已在 OnTurnAdvanced 之后广播）同步决策。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexGridManager.h"   // EHexFaction
#include "HexMapSubsystem.h"  // 按阵营枚举城/兵
#include "HexCity.h"          // AHexCity*（GetTroops）
#include "TurnSubsystem.h"    // 订阅 OnEnemyPhaseStart
#include "EnemyAIAction.h"    // FEnemyAITurn + UEnemyAIAction
#include "EnemyAIQueries.h"   // EnemyAI 命名空间（BuildTurn 用 GetEffectiveAttackLine）
#include "Tickable.h"            // FTickableGameObject：让子系统随 World 每帧 Tick（替代手开定时器）
#include "EnemyAISubsystem.generated.h"

UCLASS()
class UEnemyAISubsystem : public UWorldSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& World) override;
	virtual void Deinitialize() override;

	// FTickableGameObject：随 World 每帧调用。仅在 AI 分帧进行中(bRunningAI)时推进一步，
	// 空闲时不做事——比手开一个定时器干净，也无“间隔必须 >0”的坑。
	// 注意两处必写（与 UTurnSubsystem 同）：
	//  · GetTickableGameObjectWorld 必须返回本 World，否则默认 nullptr 会走“通用引擎 tick”，PIE 下不跑。
	//  · IsTickable 返回 bRunningAI（Conditional 类型每帧询问），避免空闲时白跑。
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return bRunningAI; }
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }

	// —— 可调参数（可在蓝图 / 子类 Defaults 覆盖）——
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 CommandBudget = 4;            // 每回合命令书上限：出兵/征兵/指挥各占 1 书

	// AI 每帧时间预算（毫秒）：TickAI 一帧内最多花这么多时间推进 action，用完即让出剩余帧给游戏/渲染。
	// action 便宜时一帧能跑十几个（AI 快点跑完），action 贵时自动少跑（单帧不爆）。
	// 默认 2ms（60fps 帧预算 16.6ms，AI 只占零头）；想让 AI 阶段更短就调大（4~8）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float AIFrameBudgetMs = 2.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 AttackLine = 0;               // 出兵阈值；>0 固定值，=0 自适应

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float ReserveFraction = 0.6f;       // 自适应阈值：留家比例

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 MinReserve = 1500;            // 自适应阈值下限

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 DevelopCap = 4;               // 每回合发展(建造+征兵)封顶次数

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 SupplyRange = 8;              // 兵站半径：超此距离的目标城不打

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	bool bAttackNeutral = true;         // 是否打中立城

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 EngageRange = 3;              // 攻城前清场半径（0=只攻城不主动打军队）

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 HuntRange = 5;                // 攻军：我方城池周围多远内搜敌兵猎杀

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 DefendRange = 4;              // 支援：我方城池周围多远内现敌兵即视为受威胁

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float DefenseReserveFraction = 0.5f; // 满编压线城出击时留守的底线比例(占阈值)，避免空城

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 MinLaunchForce = 30;          // 单次出击最少兵力，过小不出击(无意义且削弱防御)

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float EmergencyReserveFraction = 0.25f; // 紧急回防时留守底线比例(占阈值)

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 EmergencyMinKeep = 10;            // 紧急回防也至少留这么多兵，不抽空城

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	EBuildingType DevelopBuildingType = EBuildingType::Market; // 发展优先造的建筑

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 MaxDevelopBuildings = 2;      // 每类经济建筑每城上限

	// 逐阵营个性覆盖：键=阵营，值=该阵营的评估权重 + 底层倾向（见 FEnemyAIPersonality）。
	// 留空则该阵营按 枚举值 + 本局随机种 自动派生一份差异化默认（DeriveDefaultPersonality），
	// 各阵营的"评估标准"与"执行上下文"天然不同，开箱即不机械。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	TMap<EHexFaction, FEnemyAIPersonality> FactionPersonalities;

	// 行动集：按数组顺序即优先级。蓝图可增删/重排行动，无需改 C++。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	TArray<UEnemyAIAction*> Actions;

private:
	UFUNCTION()
	void HandleEnemyPhase(int32 NewTurn);

	// —— 分帧执行（治本）：把整回合 AI 拆成"每帧推进一个 action"，spawn 分散到多帧，
	//    消除 OnEnemyPhaseStart 同帧集中 spawn 大量带骨骼网格的士兵 Actor 导致的卡死/崩溃。
	//    逻辑结果与原同步 while(Books>0) 完全一致，玩家在 AI 阶段已暂停、无感。
	struct FEnemyAIFactionPlan
	{
		EHexFaction Faction = EHexFaction::Faction2;
		int32 Turn = 0;
		FEnemyAITurn TurnCtx;   // 含 Ledger(Books/已建城等)，跨帧保留作为本阵营决策进度
		int32 AttackActions = 0;
		int32 DevelopActions = 0;
		int32 DefendActions = 0;
	};

	// 每帧回调：时间预算驱动（AIFrameBudgetMs）——预算内连跑多个 action，用完即让出剩余帧；
	// 单 action 超 1ms 打 Warning 点名（定位"阻塞帧"的元凶 action）。
	void TickAI();
	// 单个阵营决策完成：打印结束日志并推进到下一阵营
	void FinishPlan(FEnemyAIFactionPlan& Plan);
	// 全部阵营完成：清定时器并复位分帧状态
	void FinishAI();

	// 建某阵营本回合决策情境：收 world 引用 + 拷配置（从上面 UPROPERTY）+ 带该阵营自适应峰值
	FEnemyAITurn BuildTurn(EHexFaction SelfFaction, int32 PeakGarrison) const;

	TArray<FEnemyAIFactionPlan> PendingPlans;  // 本回合待执行的各阵营计划（顺序执行）
	int32 PlanIndex = 0;                       // 当前执行到第几个阵营
	int32 LastPlanResetIndex = -1;             // 上一帧已重置 exhausted 的阵营下标（跨阵营防泄漏）
	bool bRunningAI = false;                   // AI 分帧进行中（防重入）

	TMap<EHexFaction, int32> PeakGarrisonByFaction;  // 每阵营跨回合持久：本局见过的最高守军，驱动自适应阈值
	bool bBound = false;

	uint32 WorldSeed = 0;   // 本局随机种：让各阵营的"随机"每局各异，避免每局 AI 行为完全复制
};
