// HexActionLogSubsystem.h - 全局行为谱（棋谱）
//
// 职责：持有【本大回合的一副完整棋谱】——所有单位的动作混在一条有序时间线上。
// 为什么要全局一副、而不是每个单位各一本私谱：
//   ① 表现层需要一个全局视角（统一顺序、统一暂停/倍速）
//   ② 战报 / 回放 / 排查问题都要单一时间线
//
// 数据流（单向，表现永不回写逻辑）：
//   逻辑推演 → Append() 写谱 → 表现层按 (SubTurn, 顺序) 取属于自己的条目播放
//
// 生命周期：大回合开始时清空（棋谱是"每回合一副"），回合内只追加不修改。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"          // FTickableGameObject：回放驱动器按帧推进（不能 while 死等 AI）
#include "HexAction.h"
#include "HexActionLogSubsystem.generated.h"

UCLASS()
class UHexActionLogSubsystem : public UWorldSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

	// 写谱（逻辑侧唯一入口）。由 AHexSoldier::AppendAction 调用，外部不要直接写。
	void Append(const FHexAction& InAction);

	// 通用写谱入口：任何实体（城/兵/建筑）做了值得记录的事都从这儿写。
	// 与 Append 的分工：Append 只落一条现成记录；AppendEvent 负责补时间戳，调用方只说"谁做了什么"。
	// 为什么需要它：AHexSoldier::AppendAction 是士兵私有的（它额外要写本地表现队列），
	// 而"造兵"的执行者是【城】——城不是士兵，没有这个入口就只能去别处打 log，谱就断了。
	void AppendEvent(EHexActionType Type, AHexEntity* Actor, const FHexCoord& From,
	                 AHexEntity* Target = nullptr, const FString& Note = FString());

	// —— 驱动上下文（回答"这一步是谁驱动的"）——
	// 为什么要显式标注：Actor 只说"谁做的"，说不了"被谁驱动"。本项目决策多在蓝图
	// （OnTacticalStepEvent）里，敌方行为在 EnemyAI 的分帧任务里，交战结算在 ArmySubsystem 里——
	// 不标驱动源，看到异常行为只能靠猜该去哪复现。
	// 机制：写谱时自动取栈顶拼成 Driver（多层用 " > " 连接）。语义是"当前正在执行谁"。
	// 用法：驱动方在发起动作前 Push，结束后 Pop；整个阶段只有一个驱动时用 SetDriver 更省事。
	void PushDriver(const FString& Driver);
	void PopDriver();
	void SetDriver(const FString& Driver);
	void ClearDriver();

	// 当前驱动链；未标注时返回 "-"。写谱自动用它填 FHexAction::Driver。
	FString GetDriverChain() const;

	// 只读访问（表现层 / 调试用）。返回引用，调用方不得改写。
	const TArray<FHexAction>& GetActions() const { return Actions; }

	// 本大回合已记录的条数
	UFUNCTION(BlueprintPure, Category = "ActionLog")
	int32 GetActionCount() const { return Actions.Num(); }

	// 当前棋谱快照（蓝图/UI 取用；内部那份是引用，不直接暴露给蓝图）
	UFUNCTION(BlueprintPure, Category = "ActionLog")
	TArray<FHexAction> GetActionsCopy() const { return Actions; }

	// 手动清空（正常情况下由大回合推进自动清空）
	UFUNCTION(BlueprintCallable, Category = "ActionLog")
	void ClearActions();

	// 把当前棋谱按顺序打到日志——验证"有没有正常写谱"用
	UFUNCTION(BlueprintCallable, Category = "ActionLog")
	void DumpToLog() const;

private:
	// 大回合开始：清空上一回合的棋谱，开始记录新的一副
	UFUNCTION()
	void OnTurnAdvanced(int32 NewTurn);

	// 本大回合的棋谱（只追加；大回合开始时清空）
	UPROPERTY()
	TArray<FHexAction> Actions;

	// 驱动上下文栈（空 = 未标注）。只在写谱瞬间读栈顶，不跨帧保存。
	TArray<FString> DriverStack;

public:
	// 调用栈捕获开关（默认关）：打开后每条谱附带一份符号化调用栈，直接指出"哪段代码产生的这条谱"。
	// 它不依赖任何人工标注——蓝图驱动的动作也会落到对应的 C++ 入口——但每条约 0.1~1ms，
	// 所以日常关掉、排查时再开。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ActionLog")
	bool bCaptureCallstack = false;

	// 调用栈最大深度（帧数）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ActionLog")
	int32 CallstackDepth = 24;

	// 大回合推进时自动把【刚结束那一回合】的棋谱打进日志，并做一次占位自检（默认开）。
	// 目的：不用记得手动调 —— 出问题时翻 Saved/Logs 里的日志就能还原整局。
	// 日志以 [谱] 开头；占位自检仅在该回合**真出冲突**时才打 [占位]，无冲突静默（不再刷全表）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ActionLog")
	bool bAutoDumpAtTurnEnd = true;

	// ================= 状态指纹（回放 debug 用）=================
	// 用途：把"当前整个局面"揉成一个短数字打一行日志。同一个种子跑两遍，
	// diff 两串 [Replay] 行 —— **第一处不一样的那一小回合就是 bug 的现场**，
	// 不用人眼看回放找不同。指纹**只读出、绝不改状态**，关着时零开销。
	//
	// 参与项（全部**排序后**再揉，不依赖容器迭代顺序）：
	//   每个实体一行：格坐标 | 类名 | 阵营 | 兵力（城/兵取兵力，其余记 0）+ 大回合/小回合号
	// 尚未纳入：**格子归属**。原因是 AHexGridManager::TileMap 是 private 且没有公开读接口，
	//   要加它得动 Core/（只读禁区）。等确实需要（实体全一致但归属不同）再补一个只读访问器。
	// 默认**开**：它的唯一用途就是"同种子跑两遍 diff"，开着才有意义；
	// 一次不到 0.1ms（几十个实体 + 一次排序），不用了随时关。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ActionLog|Replay")
	bool bLogStateHashPerSubTurn = true;

	// 手动打一次当前指纹（只写日志，不做任何比对）。回放中想按需打点用。
	// Tag 是打点来源标注（可为空）；不给默认值是刻意的 —— UHT 解析不了 `FString()` 这种默认参数。
	UFUNCTION(BlueprintCallable, Category = "ActionLog|Replay")
	void LogStateHash(const FString& Tag);

	// ================= 回放驱动器（自动跑局 + 自动比指纹）=================
	// 存在的理由：跑一趟 30 回合要按 150 次回车 —— 那件事不该由人来做。
	// 用法（控制台里敲，或命令行 -ExecCmds）：
	//   Replay.Auto <种子> <回合数>                 → 录制：跑完把指纹写成文件
	//   Replay.Auto <种子> <回合数> <期望指纹文件>  → 校验：逐条比，不一致当场点名
	// 命令行示例（headless + 日志分流 + 跑完自动退出）：
	//   UnrealEditor-Cmd.exe <uproject> -game -nullrhi -unattended -nosplash
	//     -Map=/Game/Variant_Strategy/LVL_Strategy -abslog="Saved/Replay/auto.log"
	//     -ExecCmds="Replay.Auto 18627 30"
	//
	// 为什么必须做成按帧状态机（Tick）而不是 while 死循环：AI 是分帧执行的，
	// 跳完一步必须等它跑完才能比指纹；死等会把主线程卡住。
	UFUNCTION(BlueprintCallable, Category = "ActionLog|Replay")
	void BeginReplay(int32 Seed, int32 TargetTurns, const FString& ExpectedHashFile);

	// 是否正在自动回放
	UPROPERTY(BlueprintReadOnly, Category = "ActionLog|Replay")
	bool bReplayRunning = false;

	// 已比对到的条数（校验模式）
	UPROPERTY(BlueprintReadOnly, Category = "ActionLog|Replay")
	int32 ReplayStepIndex = 0;

	// 第一处不一致（空 = 到目前全一致）
	UPROPERTY(BlueprintReadOnly, Category = "ActionLog|Replay")
	FString ReplayFirstMismatch;

	// 结束结论（一句话：跑完 / 第几条不一致 / 中途失败）
	UPROPERTY(BlueprintReadOnly, Category = "ActionLog|Replay")
	FString ReplaySummary;

	// FTickableGameObject：只在回放进行中才被询问
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return bReplayRunning; }
	virtual TStatId GetStatId() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }

private:
	// 每个小回合结束打一次指纹（受 bLogStateHashPerSubTurn 控制）
	UFUNCTION()
	void OnSubTurn(int32 SubTurnIndex);

	// 把当前局面拼成一行指纹文本。**打日志与比对共用同一份拼接** ——
	// 两边各写一套的话，格式稍差一点就会天天假报警（这种坑最费时间）。
	FString BuildStateHashLine(const FString& Tag) const;

	// 收尾：写结论、必要时退出进程。
	// 只在真正的 -game（headless/打包）下退；编辑器里跑不退，免得误关掉编辑器。
	void FinishReplay(bool bSucceeded);

	bool bReplayRecording = false;      // true = 录制模式（没给期望文件）
	int32 ReplayTargetTurns = 0;        // 跑到第几个大回合为止
	int32 ReplayTotalSteps = 0;         // 已推进的小回合数（防无限空转的硬上限）
	TArray<FString> ReplayExpected;     // 校验模式：期望的指纹行
	TArray<FString> ReplayRecorded;     // 录制模式：跑出来的指纹行
};

// C++ 侧 RAII 驱动标注：作用域内自动 Push/Pop。
// 为什么要 RAII：手写 Pop 容易在提前 return / 分支里漏掉，一漏就会让后续无关动作被误标成上一段的驱动，
// 谱里的"驱动"栏从此不可信——比没有还糟。
// 用法：{ FScopedActionDriver Scope(LogSys, TEXT("ArmySubsystem:交战结算")); ...写谱... }
struct FScopedActionDriver
{
	FScopedActionDriver(UHexActionLogSubsystem* InSys, const FString& InDriver) : Sys(InSys)
	{
		if (Sys)
		{
			Sys->PushDriver(InDriver);
		}
	}

	~FScopedActionDriver()
	{
		if (Sys)
		{
			Sys->PopDriver();
		}
	}

	FScopedActionDriver(const FScopedActionDriver&) = delete;
	FScopedActionDriver& operator=(const FScopedActionDriver&) = delete;

private:
	UHexActionLogSubsystem* Sys = nullptr;
};
