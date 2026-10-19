// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"
#include "TimerManager.h"   // FTimerHandle（自动压测用）
#include "HexGridManager.h" // EHexFaction（对局结束广播 / 胜者阵营）
#include "TurnSubsystem.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTurnAdvanced, int32, NewTurn);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTurnClockStateChanged, bool, bIsRunning);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnEnemyPhaseStart, int32, NewTurn);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnSubTurn, int32, SubTurnIndex);

// 对局结束广播：参数 = 胜者阵营（Player=玩家统一；FactionN=该 AI 统一；None=玩家出局但场上仍有多方）。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnGameEnded, EHexFaction, Winner);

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

	// —— 表现门（Hold）：演出没播完，就不准进下一小回合 ——
	// 契约（不变式）：**演出项一旦登记，必须有且仅有一次交差**。谁 Add 谁 Remove、成对且各一次。
	// 计数 >0 时 Tick 整体冻结：小回合不推进、大回合也不推进（否则回合会在演出中途翻页）。
	// 交差时把演出时长（上限一个 SubTurnInterval）**同时**记进小回合与大回合两个累计器 ——
	// 于是每个小回合的节拍 = max(演出时长, SubTurnInterval)：演出长就等演出、演出短就按间隔等，
	// 既没有空等也不会连跳；更关键的是"大回合 = 固定 TurnInterval/SubTurnInterval 个小回合"
	// 这个比例不会被演出改写（只记一边的话，小回合会越走越超前，回合数就飘了）。
	// 中断 / 销毁 / 回收 / 换兵重建都算"演完"，必须走同一个 Remove 出口（见 AHexSoldier）。
	// 只有 C++ 调用（AHexSoldier::SetMovePresentationHold 成对调用），蓝图 0 命中 → 不暴露给蓝图。
	UFUNCTION()
	void AddSubTurnHold(FName Reason);

	UFUNCTION()
	void RemoveSubTurnHold(FName Reason);

	// 压钟项数（>0 = 正在等演出）
	UPROPERTY(BlueprintReadOnly, Category = "Turn|SubTurn")
	int32 SubTurnHoldCount = 0;

	// 连续压钟超过这个秒数就打一条 Warning（不变式被破坏时的报警器，不参与计时逻辑）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn|SubTurn")
	float SubTurnHoldWarnSeconds = 10.f;

	// 【对照实验用】强制走"正常演出"路径（默认 false = 快进；只影响表现层选择，不改计时规则）。
	//
	// 背景：原局是【时钟流式】跑的（bSubTurnWasManualStep=false → 兵正常滑行、表现压钟）；
	// 回放/手动步进是【快进】跑的（true → 兵跳过滑行、瞬时吸附）。两者的小回合节拍一样，
	// 唯一差别就是"滑行有没有真的发生"。这个开关让回放也能走"正常演出"，从而把
	// "表现路径是否影响逻辑结果"变成可对照、可复现的实验（而不是靠推理）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn|Diag")
	bool bForceNormalPresentation = false;

	// 敌方 AI 阶段连续冻结时钟超过这个秒数就打一条 Warning（只报警，不参与计时逻辑）。
	// 为什么需要它：AI 卡住 = 时钟被冻 = 看起来"游戏不动了"，而这时压钟项是 0（不是演出问题）。
	// 这条日志是唯一能一眼把"AI 卡死"和"演出没交差"区分开的线索。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn|Diag")
	float EnemyPhaseWaitWarnSeconds = 10.f;

	// —— 状态（只读暴露给蓝图/UI）——
	UPROPERTY(BlueprintReadOnly, Category = "Turn")
	int32 TurnCount = 0;

	// 【对局结束 · 2026-09-24】一局到底跑完了吗（判据见 CheckGameEnded：玩家没城 = 出局；只剩一方 = 那一方统一）。
	// 为什么要有它：原来**没有**任何结束条件 —— 一局可以无限打下去，"跑到结束"这件事在录制/回放里也无从表达。
	UPROPERTY(BlueprintReadOnly, Category = "Turn|GameEnd")
	bool bGameEnded = false;

	// 胜者（bGameEnded 时才有效）：Player = 玩家统一；FactionN = 该 AI 统一；None = 玩家出局而场上有多方混战。
	UPROPERTY(BlueprintReadOnly, Category = "Turn|GameEnd")
	EHexFaction WinnerFaction = EHexFaction::None;

	// 给人和脚本看的一句话（进日志也进回放结论）。
	UPROPERTY(BlueprintReadOnly, Category = "Turn|GameEnd")
	FString GameEndReason;

	// 对局结束时广播一次（蓝图接它做结算画面 / 停 UI / 播报）。
	UPROPERTY(BlueprintAssignable, Category = "Turn|GameEnd")
	FOnGameEnded OnGameEnded;

	/**
	 * 中途判胜线：某一方握有 ≥ 这个比例的城（0~1）即判胜收场。**默认 0 = 关闭**（原作口径）。
	 *
	 * 原作（三国志14）的获胜是**统一**：占领全部州治所 + 消灭/吞并所有其他势力 —— 不是"过半即胜"。
	 * 所以默认关着，本对局的正常终点是"**只剩一方**"（以及玩家出局，见 CVar `Hex.EndOnPlayerOut`）。
	 * 想拍"势大即定"的短文/娱乐局再打开（例如 0.5），它不是 AI 能力，只是节奏旋钮。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Turn|GameEnd", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float VictoryCityFraction = 0.f;

	// —— 玩家命令书（势力级固定指令额度，对标三国志14）——
	// 玩家每次下令（出兵 / 征兵 / 建造 / 移动）扣 1 本；回合开始时重置为满。
	// 敌方不受此约束（敌方用自身命令预算逻辑，见 EnemyAI）。实体函数只在“玩家阵营下令”时扣书。

	// 单回合玩家命令书上限（可在蓝图/编辑器配置）。
	// 【2026-09-24 定板 4 → 10】与 AI 同额（`UEnemyAISubsystem::CommandBudget` 也是 10）：玩家 4 本、AI 10 本
	//   那种不对称会让"AI 推得动、玩家推不动"。书多的意义是"一局能在可接受的回合数内分出胜负"。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayerCommand")
	int32 PlayerCommandMax = 10;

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

	// 本次小回合是不是"手动步进"触发的（SkipSubTurn：回车 / 回放驱动器都算）。
	// 表现层读它决定要不要跳过演出：手动步进 = 人家要快速看结果，不是看动画；时钟流式 = 正常演。
	// 于是"跳不跳演出"完全跟随推进方式，**不需要任何开关或配置项**（少一个状态就少一类表现 bug）。
	// 每次广播前刷新，所以永远是"本次"的值。
	UPROPERTY(BlueprintReadOnly, Category = "Turn")
	bool bSubTurnWasManualStep = false;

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

	// 立即过一回合（不依赖时间）。仅时钟自身/C++ 使用（蓝图 0 命中，且它绕过 AI 分帧守卫）→ 不对蓝图暴露。
	UFUNCTION()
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
	// 【唯一计费收口】一次玩家"下令"的扣费 + 拒绝反馈都在这里。Reason 只进日志（"谁花的书"可追溯），不参与判定。
	// 为什么收口：以前三个入口（SetMission 扣书 / 建造先扣后可能退 / 征兵扣书）各自手写
	// "够不够→扣→失败回滚→拒绝反馈"这套协议，规则散在三处、也没有统一的可审计记录。
	UFUNCTION()
	bool TryChargePlayerCommand(FName Reason);

	// 退回 1 本（与 TryChargePlayerCommand 配对；仅用于"扣了但动作失败"的回滚）。Reason 同上，仅日志。
	// 只有 C++ 调用（HexCity 建造失败回滚等），蓝图 0 命中 → 不暴露给蓝图。
	UFUNCTION()
	void RefundPlayerCommand(FName Reason);

	// 兼容旧蓝图调用点（资产扫描显示 BP_BuildingSubsystem 在调）：等价于 TryChargePlayerCommand(NAME_None)。
	// 新代码请用带 Reason 的版本，理由见上。
	UFUNCTION(BlueprintCallable, Category = "PlayerCommand")
	bool TrySpendPlayerCommand();

	// 当前剩余玩家命令书（BlueprintPure，HUD 可直接读 / 绑 OnPlayerCommandBudgetChanged 刷新）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "PlayerCommand")
	int32 GetPlayerCommandBudget() const { return PlayerCommandBudget; }

	// —— 查询 ——
	UFUNCTION(BlueprintPure, Category = "Turn")
	int32 GetTurnCount() const { return TurnCount; }

	UFUNCTION(BlueprintPure, Category = "Turn")
	bool IsRunning() const { return bRunning; }

	// —— 对局结束（查询）——
	UFUNCTION(BlueprintPure, Category = "Turn|GameEnd")
	bool IsGameEnded() const { return bGameEnded; }

	UFUNCTION(BlueprintPure, Category = "Turn|GameEnd")
	EHexFaction GetWinnerFaction() const { return WinnerFaction; }

	UFUNCTION(BlueprintPure, Category = "Turn|GameEnd")
	FString GetGameEndReason() const { return GameEndReason; }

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

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return bRunning; }
	virtual TStatId GetStatId() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }
	virtual void OnWorldBeginPlay(UWorld& World) override;

private:
	// —— 阶段 1-B 打扫：从 public 收进来的内部/诊断接口（全资产扫描 0 蓝图命中，且只有本类内部调用）——
	// 打印当前还压着钟的演出项（"(无)" = 没人在演）。排查"回合不动了"先看这个。
	FString GetSubTurnHoldReport() const;

	// 打印累计耗时（总计 / 单次最大 / 平均，单位毫秒）并清零。
	void DumpTurnTiming();

	// 自动压测：每 IntervalSec 秒推进一个大回合，共 Count 回合（慢节奏，让 AI 分帧有机会跑完）。
	// 结束后自动 DumpTurnTiming() 并调 HexMapSubsystem::VerifyPool() 做池自检，一次调用拿全部结论。
	void StartStressTurns(int32 Count = 20, float IntervalSec = 1.0f);

	// 敌方 AI 分帧是否仍在进行。两处守卫共用：Tick 冻结时钟、手动推进会拒绝（见 .cpp 注释）。
	bool IsEnemyPhasePending() const;

	float TimeAccumulator = 0.0f;
	float SubTurnAccumulator = 0.0f;   // 小回合累计（独立于大回合，互不干扰）

	// 表现门：仍压着钟的演出项 → 计数（同名可叠加）。仅诊断用，判定只认 SubTurnHoldCount。
	TMap<FName, int32> SubTurnHoldReasons;
	float SubTurnHoldSeconds = 0.f;    // 本次连续压钟时长（报警用）
	bool bSubTurnHoldWarned = false;   // 同一次压钟只报一次，避免刷屏

	// 手动推进会（SkipSubTurn / SkipTurns）被拒的连续次数（AI 分帧中）。连按会连续命中守卫，
	// 这里只用来"本次连按只报一次警告"，不参与任何逻辑判定。
	int32 ManualStepRejectedStreak = 0;

	// 敌方 AI 阶段冻结时钟的累计时长与"本次等待是否已报警"（见 Tick 的「等 AI」段，纯报警用）
	float EnemyPhaseWaitSeconds = 0.f;
	bool bEnemyPhaseWaitWarned = false;

	// —— 诊断计时累计（毫秒）——
	// 暴露为只读：供外部（蓝图 / Python 测试脚本）直接读数值出报告，不必解析日志。
protected:
	// 每过一个大回合查一次"对局是否结束"（判据与日志都在实现里；由 AdvanceTurn 末尾调）。
	void CheckGameEnded();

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
