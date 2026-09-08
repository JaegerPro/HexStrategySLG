// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"
#include "TimerManager.h"   // FTimerHandle（自动压测用）
#include "TurnSubsystem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTurnAdvanced, int32, NewTurn);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTurnClockStateChanged, bool, bIsRunning);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnEnemyPhaseStart, int32, NewTurn);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnSubTurn, int32, SubTurnIndex);

// 玩家命令书变化广播：参数为当前剩余书数（HUD 订阅以刷新计数 / 置灰 / 飘字）。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPlayerCommandBudgetChanged, int32, NewBudget);

// 玩家尝试下令但命令书不足时广播（HUD 订阅以弹“命令书不足”，集中反馈、不必逐入口查返回值）。
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnPlayerCommandDenied);

/**
 * 流式回合管理器（World 级）。随关卡生命周期，关卡切换自动重建。
 * 按时间累计，到间隔自动过回合、回合计数 +1。空格启停由 PC 转发。
 * 蓝图可用：GetWorld -> Get Subsystem (UTurnSubsystem)。
 */
UCLASS(Blueprintable, Abstract)
class UTurnSubsystem : public UWorldSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	// —— 配置 ——
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn")
	float TurnInterval = 5.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn")
	bool bAutoStart = false;

	// 每个新回合是否自动暂停（默认开）：过回合后立即停钟，把命令权交还玩家；
	// 玩家下完命令再手动恢复时钟（如空格 ToggleClock）即进入下一回合。
	// 关掉则回到原来的纯流式自动过回合（不停钟）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn")
	bool bPauseOnNewTurn = true;

	// 小回合（执行层）总开关：一个大回合内按 SubTurnInterval 切分若干小回合，
	// 每个小回合广播 OnSubTurn，由 Army 模块订阅去跑军队自动决策（行进/交战/撤退）。
	// 关掉 bEnableSubTurns 则回到纯大回合（不切小回合）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn")
	bool bEnableSubTurns = true;

	// 小回合间隔（秒）：两次 OnSubTurn 之间的真实时间。应小于 TurnInterval。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn")
	float SubTurnInterval = 1.0f;

	// —— 状态（只读暴露给蓝图/UI）——
	UPROPERTY(BlueprintReadOnly, Category = "Turn")
	int32 TurnCount = 0;

	// —— 玩家命令书（势力级固定指令额度，对标三国志14）——
	// 玩家每次下令（出兵 / 征兵 / 建造 / 移动）扣 1 本；回合开始时重置为满。
	// 敌方不受此约束（敌方用自身命令预算逻辑，见 EnemyAI）。实体函数只在“玩家阵营下令”时扣书。

	// 单回合玩家命令书上限（可在蓝图/编辑器配置）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayerCommand")
	int32 PlayerCommandMax = 4;

	// 当前剩余玩家命令书（HUD 可直接读；变化会广播 OnPlayerCommandBudgetChanged）。
	UPROPERTY(BlueprintReadOnly, Category = "PlayerCommand")
	int32 PlayerCommandBudget = 0;

	// 命令书变化广播（HUD 订阅：刷新计数 / 置灰 / 飘字），参数为当前剩余书数。
	UPROPERTY(BlueprintAssignable, Category = "PlayerCommand")
	FOnPlayerCommandBudgetChanged OnPlayerCommandBudgetChanged;

	// 玩家尝试下令但命令书不足时广播（HUD 订阅弹“命令书不足”，集中反馈、不必逐入口查返回值）。
	UPROPERTY(BlueprintAssignable, Category = "PlayerCommand")
	FOnPlayerCommandDenied OnPlayerCommandDenied;

	UPROPERTY(BlueprintReadOnly, Category = "Turn")
	bool bRunning = false;

	// 本大回合内已发生的小回合序号（从 0 递增；OnSubTurn 广播的是 +1 后的值，故首次为 1）。
	// 过回合（AdvanceTurn）/ 跳回合（SkipTurns）/ 重置（ResetClock）时归零。
	UPROPERTY(BlueprintReadOnly, Category = "Turn")
	int32 SubTurnIndex = 0;

	// —— 控制（空格调 ToggleClock）——
	UFUNCTION(BlueprintCallable, Category = "Turn")
	void StartClock();

	UFUNCTION(BlueprintCallable, Category = "Turn")
	void StopClock();

	UFUNCTION(BlueprintCallable, Category = "Turn")
	void ToggleClock();

	UFUNCTION(BlueprintCallable, Category = "Turn")
	void ResetClock(bool bResetCount);

	UFUNCTION(BlueprintCallable, Category = "Turn")
	void SetTurnInterval(float Seconds);

	// 立即过一回合（不依赖时间）
	UFUNCTION(BlueprintCallable, Category = "Turn")
	void AdvanceTurn();

	// 直接跳过 N 个回合（不依赖时间）。用于"手动跳回合"按键。
	// 跳过后清空时间累计，避免时钟还在跑时立刻又触发一次自动过回合。
	UFUNCTION(BlueprintCallable, Category = "Turn")
	void SkipTurns(int32 Count = 1);

	// 手动推进一个小回合（不依赖时间）：小回合序号 +1 并广播 OnSubTurn，重置小回合计时。
	// 用于"手动步进模拟"——回车逐步观察军队按指令自动决策（行进/交战）。
	// 同时按 SubTurnInterval 推进大回合进度，累计到 TurnInterval 即过回合（停钟时也能过），
	// 所以连续按回车约 TurnInterval/SubTurnInterval 次即推进一个大回合，与自动流式等价。
	// 未启用小回合（bEnableSubTurns=false）时为空操作。
	UFUNCTION(BlueprintCallable, Category = "Turn")
	void SkipSubTurn();

	// —— 玩家命令书接口（实体函数调用，HUD 只读/订阅）——
	// 尝试扣除 1 本玩家命令书。成功返回 true；无书返回 false（调用方应拒绝该命令）。
	UFUNCTION(BlueprintCallable, Category = "PlayerCommand")
	bool TrySpendPlayerCommand();

	// 退回 1 本玩家命令书（如玩家下令后该命令因资源不足等失败，调用方退回，避免浪费指令）。
	UFUNCTION(BlueprintCallable, Category = "PlayerCommand")
	void RefundPlayerCommand();

	// 当前剩余玩家命令书（BlueprintPure，HUD 可直接读 / 绑 OnPlayerCommandBudgetChanged 刷新）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "PlayerCommand")
	int32 GetPlayerCommandBudget() const { return PlayerCommandBudget; }

	// —— 查询 ——
	UFUNCTION(BlueprintPure, Category = "Turn")
	int32 GetTurnCount() const { return TurnCount; }

	UFUNCTION(BlueprintPure, Category = "Turn")
	bool IsRunning() const { return bRunning; }

	// 当前回合进度 0~1，UI 进度条用（"流式"的体现）
	UFUNCTION(BlueprintPure, Category = "Turn")
	float GetTurnProgress() const;

	UFUNCTION(BlueprintPure, Category = "Turn")
	float GetTimeToNextTurn() const;

	// 当前小回合进度 0~1，UI 进度条用（小回合"流式"的体现）。未启用小回合时返回 0。
	UFUNCTION(BlueprintPure, Category = "Turn")
	float GetSubTurnProgress() const;

	// 本大回合内已发生的小回合序号（同 SubTurnIndex，仅供蓝图纯取）。
	UFUNCTION(BlueprintPure, Category = "Turn")
	int32 GetSubTurnIndex() const { return SubTurnIndex; }

	// —— 蓝图可绑定的事件分发器 ——
	UPROPERTY(BlueprintAssignable, Category = "Turn")
	FOnTurnAdvanced OnTurnAdvanced;

	UPROPERTY(BlueprintAssignable, Category = "Turn")
	FOnTurnClockStateChanged OnClockStateChanged;

	// 敌人阶段开始：在 OnTurnAdvanced 之后广播（所有城本回合产出已结算、敌方待征兵已到账）。
	// AI 订阅后在此同步执行全部敌人行动（发展/出兵/攻城），跑完立即返回，玩家感知不到延迟。
	UPROPERTY(BlueprintAssignable, Category = "Turn")
	FOnEnemyPhaseStart OnEnemyPhaseStart;

	// 小回合（执行层）广播：每 SubTurnInterval 触发一次，携带本大回合内的小回合序号。
	// 纯广播、不指挥——本模块绝不在订阅者回调里调用任何别的子系统/逻辑（严守契约禁区）。
	// 军队自动决策由 Army 模块订阅本委托后自行实现。
	UPROPERTY(BlueprintAssignable, Category = "Turn")
	FOnSubTurn OnSubTurn;

	// —— 诊断：大回合耗时分段计时 + 自动压测（定位"大回合卡"用，默认关闭）——
	// 打开后 AdvanceTurn 分别累计 OnTurnAdvanced 广播 与 OnEnemyPhaseStart 广播 的耗时。
	// 注意：AI 已分帧，OnEnemyPhaseStart 广播只含"建计划"，AI 实际执行分散在后续帧，不计入此项。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn|Diag")
	bool bDiagTiming = false;

	// 自动开启常驻性能 HUD（stat unit）：屏幕实时显示 Game/Draw/RHI/GPU 四项耗时，
	// 卡顿发生时看哪项飙黄即可分辨"CPU 逻辑 / 渲染提交 / 显卡"——不用再猜。
	// （之前用的 stat dumphitches 在 5.7 判定太宽，正常帧也狂刷日志，已弃用。）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn|Diag")
	bool bAutoPerfHUD = true;

	// 打印累计耗时（总计 / 单次最大 / 平均，单位毫秒）并清零。
	UFUNCTION(BlueprintCallable, Category = "Turn|Diag")
	void DumpTurnTiming();

	// 自动压测：每 IntervalSec 秒推进一个大回合，共 Count 回合（慢节奏，让 AI 分帧有机会跑完）。
	// 结束后自动 DumpTurnTiming() 并调 HexMapSubsystem::VerifyPool() 做池自检，一次调用拿全部结论。
	UFUNCTION(BlueprintCallable, Category = "Turn|Diag")
	void StartStressTurns(int32 Count = 20, float IntervalSec = 1.0f);

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return bRunning; }
	virtual TStatId GetStatId() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }
	virtual void OnWorldBeginPlay(UWorld& World) override;

private:
	float TimeAccumulator = 0.0f;
	float SubTurnAccumulator = 0.0f;   // 小回合累计（独立于大回合，互不干扰）

	// —— 诊断计时累计（毫秒）——
	// 暴露为只读：供外部（蓝图 / Python 测试脚本）直接读数值出报告，不必解析日志。
protected:
	UPROPERTY(BlueprintReadOnly, Category = "Turn|Diag")
	double DiagTurnAdvancedMs = 0.0;    // OnTurnAdvanced 广播累计（含各实体 OnNewTurn）
	UPROPERTY(BlueprintReadOnly, Category = "Turn|Diag")
	double DiagEnemyPhaseMs = 0.0;      // OnEnemyPhaseStart 广播累计（仅建计划，不含 AI 分帧执行）
	UPROPERTY(BlueprintReadOnly, Category = "Turn|Diag")
	double DiagMaxTurnAdvancedMs = 0.0;
	UPROPERTY(BlueprintReadOnly, Category = "Turn|Diag")
	double DiagMaxEnemyPhaseMs = 0.0;
	UPROPERTY(BlueprintReadOnly, Category = "Turn|Diag")
	int32 DiagTurnSamples = 0;          // 采样回合数

private:
	// —— 自动压测状态 ——
	FTimerHandle StressTimerHandle;
	int32 StressRemaining = 0;
	float StressInterval = 1.0f;
	void StressStep();

	// 设置命令书并广播变化（仅在数值变化时才广播，避免无谓刷新）。
	void SetPlayerCommandBudget(int32 NewBudget);
};
