// Copyright Epic Games, Inc. All Rights Reserved.

#include "TurnSubsystem.h"
#include "HexMapSubsystem.h"    // 自动压测结束时调 VerifyPool() 做池自检
#include "EnemyAISubsystem.h"   // 手动步进守卫：IsAIRunning（别推得比 AI 分帧快）
#include "HAL/PlatformTime.h"   // FPlatformTime::Seconds（分段计时）
#include "HexOperationLog.h" // 操作谱（纯 debug）：过回合的时间锚点
#include "VariantStrategyLog.h" // LogVariantStrategy 统一日志类别（表现门报警用）

TStatId UTurnSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UTurnSubsystem, STATGROUP_Tickables);
}

// 敌方 AI 分帧是否仍在进行（Tick 冻结时钟 / 手动推进会拒绝，两处共用）。
//
// 为什么是"问一句"而不是让 AI 自己登记压钟项：压钟项交差时会把冻结时长补进大小回合两个
// 累计器（见 RemoveSubTurnHold），而那个时长是 wall-clock 相关的 —— 进了累计器，
// "每 TurnInterval/SubTurnInterval 步恰好推一个大回合"这个固定节拍就会被真实帧耗时改写，
// 回放校验的首个不一致会从这里冒出来。冻结时钟不引入任何时间量，代价只是一次子系统查找。
bool UTurnSubsystem::IsEnemyPhasePending() const
{
	UWorld* World = GetWorld();
	const UEnemyAISubsystem* AI = World ? World->GetSubsystem<UEnemyAISubsystem>() : nullptr;
	return AI != nullptr && AI->IsAIRunning();
}

void UTurnSubsystem::OnWorldBeginPlay(UWorld& World)
{
	Super::OnWorldBeginPlay(World);

	TimeAccumulator = 0.0f;
	SubTurnAccumulator = 0.0f;
	SubTurnIndex = 0;

	// 首回合即给玩家满额命令书（玩家在回合 0 就能下令）
	SetPlayerCommandBudget(PlayerCommandMax);

	if (bAutoStart)
	{
		StartClock();
	}

	// 自动开启常驻性能 HUD（诊断期默认开）：卡顿时直接看 Game/Draw/RHI/GPU 哪项飙黄。
	// 注：不用 stat dumphitches——实测 5.7 里它对含 >1ms 事件的正常帧也狂刷日志，无益。
	if (bAutoPerfHUD && GEngine)
	{
		GEngine->Exec(&World, TEXT("stat unit"));
		UE_LOG(LogTemp, Log, TEXT("[TurnDiag] 常驻性能 HUD 已开启（stat unit）：卡顿时看 Game/Draw/RHI/GPU 哪项飙黄"));
	}
}

void UTurnSubsystem::Tick(float DeltaTime)
{
	if (!bRunning || TurnInterval <= 0.f)
	{
		return;
	}

	// 【等 AI】敌方 AI 阶段还在分帧执行 → 整个时钟冻结（小回合、大回合都不推进），
	// 等它跑完再从当前进度继续。理由：AI 是"每帧 2ms 预算"跑的，一个阶段要跨几十帧，
	// 时钟若照走，下一拍必然落在 AI 半途上 ——
	//   · 小回合落进去：Army 决策与 AI 的 plan 交错执行（同一局面被两套决策同时改）；
	//   · 大回合落进去：下一次敌人阶段撞上 HandleEnemyPhase 的防重入 → **那一回合 AI 被整个跳过**。
	//
	// 这里**刻意不记账**（不像 RemoveSubTurnHold 那样把冻结时长补进累计器）：冻结就是暂停，
	// AI 跑完时间从原处继续走。原因是可复现性 —— 记账会引入 wall-clock 相关的时间量，
	// 而回放校验依赖"每 TurnInterval/SubTurnInterval 步恰好推一个大回合"这个固定节拍。
	if (IsEnemyPhasePending())
	{
		EnemyPhaseWaitSeconds += DeltaTime;
		if (!bEnemyPhaseWaitWarned && EnemyPhaseWaitSeconds >= EnemyPhaseWaitWarnSeconds)
		{
			bEnemyPhaseWaitWarned = true;
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[TurnSubsystem] 敌方 AI 阶段已冻结时钟 %.1f 秒（时钟正在等 AI 跑完）：若是行动多则属正常，"
				     "把 EnemyPhaseWaitWarnSeconds 调大即可；若一直不动，看 [EnemyAI] 日志停在哪个 action"),
				EnemyPhaseWaitSeconds);
		}
		return;
	}
	EnemyPhaseWaitSeconds = 0.f;
	bEnemyPhaseWaitWarned = false;

	// 表现门：演出没播完就整体冻结（小回合、大回合都不推进）。
	// 为什么连大回合一起冻：大回合只按 TimeAccumulator 推进，若只冻小回合，
	// 演出中途照样能翻页，画面就与逻辑脱节了。
	// 冻结时长先记在 SubTurnHoldSeconds 里，交差时按"这一小回合已经用掉的时间"记账
	// （见 RemoveSubTurnHold）——不记账的话小回合相对大回合会越走越超前，回合数就飘了。
	if (SubTurnHoldCount > 0)
	{
		SubTurnHoldSeconds += DeltaTime;
		if (!bSubTurnHoldWarned && SubTurnHoldSeconds >= SubTurnHoldWarnSeconds)
		{
			bSubTurnHoldWarned = true;
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[TurnSubsystem] 表现门压钟已 %.1f 秒仍未交差：%s —— 有演出项登记了却没走完成出口（不变式被破坏）"),
				SubTurnHoldSeconds, *GetSubTurnHoldReport());
		}
		return;
	}
	SubTurnHoldSeconds = 0.f;
	bSubTurnHoldWarned = false;

	TimeAccumulator += DeltaTime;

	// 小回合（执行层）：每 SubTurnInterval 广播 OnSubTurn，供 Army 模块跑自动决策。
	// bRunning 守卫：若某次 OnSubTurn 处理中（或 AdvanceTurn）停了钟，立即退出，避免连跑。
	if (bEnableSubTurns && SubTurnInterval > 0.f)
	{
		SubTurnAccumulator += DeltaTime;
		while (bRunning && SubTurnAccumulator >= SubTurnInterval)
		{
			SubTurnAccumulator -= SubTurnInterval;
			++SubTurnIndex;
			bSubTurnWasManualStep = false;   // 时钟流式：正常演（表现层据此决定播不播）
			OnSubTurn.Broadcast(SubTurnIndex);
		}
	}

	// 大回合：累计到 TurnInterval 才过回合（内部按 bPauseOnNewTurn 停钟、复位小回合）。
	// 注意 bRunning 条件：AdvanceTurn 内可能因 bPauseOnNewTurn 停钟，停钟后立刻退出，
	// 避免一次 tick 内连过多个回合。
	// 还要带 AI 条件：一轮里过完回合可能把新的敌人阶段叫起来（未开 bPauseOnNewTurn 时 bRunning 仍为真），
	// 若不在这里停，下一轮就会"先扣掉一格 TimeAccumulator、却推不动回合" —— 白丢一个大回合。
	while (bRunning && !IsEnemyPhasePending() && TimeAccumulator >= TurnInterval)
	{
		TimeAccumulator -= TurnInterval;
		AdvanceTurn();
	}
}

void UTurnSubsystem::StartClock()
{
	if (!bRunning)
	{
		bRunning = true;
		OnClockStateChanged.Broadcast(bRunning);
	}
}

void UTurnSubsystem::StopClock()
{
	if (bRunning)
	{
		bRunning = false;
		OnClockStateChanged.Broadcast(bRunning);
	}
}

void UTurnSubsystem::ToggleClock()
{
	if (bRunning)
	{
		StopClock();
	}
	else
	{
		StartClock();
	}
}

void UTurnSubsystem::ResetClock(bool bResetCount)
{
	TimeAccumulator = 0.0f;
	SubTurnAccumulator = 0.0f;
	SubTurnIndex = 0;
	if (bResetCount)
	{
		TurnCount = 0;
	}
}

void UTurnSubsystem::SetTurnInterval(float Seconds)
{
	TurnInterval = FMath::Max(0.0f, Seconds);
}

void UTurnSubsystem::AdvanceTurn()
{
	// 【守卫】敌方 AI 阶段还没跑完 → 这一回合不推。
	// 放在这里，是为了让不变式"AI 阶段期间**没有任何路径**能翻页"由构造保证：调用方是时钟、
	// 手动步进、跳 N 回合，还是蓝图里直接连一根线过来，都过不去这一关。
	// 代价只是"晚一拍"；不守的代价是那一回合 AI 完全不出兵/不攻城/不外交。
	if (IsEnemyPhasePending())
	{
		if (++ManualStepRejectedStreak == 1)
		{
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[TurnSubsystem] 过回合被拒：敌方 AI 仍在分帧执行（等 AI 行动完再推进）"));
		}
		return;
	}
	ManualStepRejectedStreak = 0;

	// 新回合开始：玩家命令书重置为满（敌方不受约束，跨回合自动刷新）。
	SetPlayerCommandBudget(PlayerCommandMax);

	++TurnCount;

	// —— 诊断分段计时：分别统计"大回合结算广播"与"敌人阶段广播"各自耗时 ——
	double T0 = 0.0, T1 = 0.0, T2 = 0.0;
	if (bDiagTiming) { T0 = FPlatformTime::Seconds(); }

	OnTurnAdvanced.Broadcast(TurnCount);

	if (bDiagTiming) { T1 = FPlatformTime::Seconds(); }

	OnEnemyPhaseStart.Broadcast(TurnCount);   // 在产出结算之后：敌方 AI 此刻看到的是本回合已结算的库存

	// 【操作谱】纯 debug：过回合 —— 读操作谱时的时间锚点（"T5 之后 AI 才动的手"）。
	// 位置必须在 OnTurnAdvanced 广播【之后】：那个广播会 dump 上一回合的操作谱并清空，
	// 写在它前面会被连带清掉、打印不出来。
	// 阵营记 None：过回合没有操作主体（玩家按的，也可能时钟自动过）。
	HexOperationLog::Record(this, EHexFaction::None, TEXT("过回合"),
		FString::Printf(TEXT("进入大回合 %d（命令书重置为 %d）"), TurnCount, PlayerCommandMax));

	if (bDiagTiming)
	{
		T2 = FPlatformTime::Seconds();
		const double AdvancedMs = (T1 - T0) * 1000.0;
		const double EnemyMs = (T2 - T1) * 1000.0;
		DiagTurnAdvancedMs += AdvancedMs;
		DiagEnemyPhaseMs += EnemyMs;
		DiagMaxTurnAdvancedMs = FMath::Max(DiagMaxTurnAdvancedMs, AdvancedMs);
		DiagMaxEnemyPhaseMs = FMath::Max(DiagMaxEnemyPhaseMs, EnemyMs);
		++DiagTurnSamples;
	}

	// 每个新回合自动暂停：把命令权交还玩家（玩家下完命令再手动恢复时钟/结束回合）。
	// 清空时间累计，玩家恢复后拥有完整的一整段 TurnInterval 去下命令；
	// 若 bPauseOnNewTurn 关闭则回到原流式行为（不暂停）。
	// 小回合状态在每个大回合开始时复位（与是否停钟无关）：
	// 否则 bPauseOnNewTurn=false 时 SubTurnIndex 会一直累加，导致大回合被反复触发。
	SubTurnAccumulator = 0.f;
	SubTurnIndex = 0;

	if (bPauseOnNewTurn)
	{
		TimeAccumulator = 0.f;
		StopClock();
	}

	// 【对局结束 · 2026-09-24】本回合的产出/征兵/易主都已发生，此刻判一次"是不是打完了"。
	// 放在最后：若它把钟停了，本函数已经不会再读时钟状态，不会互相干扰。
	CheckGameEnded();
}

// 玩家出局是否立即结束对局（默认 1 = 是，单人局的正确行为）。
// 设 0 = 玩家出局后继续跑（AI 之间打到只剩一方为止）——用于观测"这盘棋到底会不会收敛"、
//  以及做"全自动长局"录像（否则玩家一死，长局就停在半路，看不到谁称霸）。
static TAutoConsoleVariable<int32> CVarEndOnPlayerOut(
	TEXT("Hex.EndOnPlayerOut"), 1,
	TEXT("1 = 玩家出局即结束对局（默认）；0 = 继续打到只剩一方（观测 / 全自动长局录像用）。"),
	ECVF_Default);

void UTurnSubsystem::CheckGameEnded()
{
	if (bGameEnded)
	{
		return; // 只结算一次（结束时也要 StopClock，重复进来会重复广播）
	}

	UWorld* World = GetWorld();
	UHexMapSubsystem* Map = World ? World->GetSubsystem<UHexMapSubsystem>() : nullptr;
	if (!Map)
	{
		return;
	}

	// 【判据】"活着" = 至少拥有一座城 —— 城没了 = 这个势力从地图上没了（兵再多也建不了国）。
	// 只数 Player 与 FactionN：None/Neutral 不是势力（中立城不算谁的）。
	int32 AliveFactions = 0;
	EHexFaction LastAlive = EHexFaction::None;
	for (int32 i = static_cast<int32>(EHexFaction::Player); i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction F = static_cast<EHexFaction>(i);
		if (Map->GetCitiesOfFaction(F).Num() > 0)
		{
			++AliveFactions;
			LastAlive = F;
		}
	}

	// 【称霸感 · 2026-09-24】"压倒性优势即天下已定"：某一方握有 ≥ VictoryCityFraction 的城就收场。
	// 三国志式的称霸不是杀光所有人 —— 大半个天下归你，就已经没有对手了（也是给录像一个"结论"）。
	int32 TotalCities = 0;
	int32 TopCities = 0;
	EHexFaction TopFaction = EHexFaction::None;
	for (int32 i = static_cast<int32>(EHexFaction::Player); i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction F = static_cast<EHexFaction>(i);
		const int32 N = Map->GetCitiesOfFaction(F).Num();
		TotalCities += N;
		if (N > TopCities)
		{
			TopCities = N;
			TopFaction = F;
		}
	}
	if (VictoryCityFraction > 0.f && TotalCities > 0 && TopFaction != EHexFaction::None
		&& static_cast<float>(TopCities) / static_cast<float>(TotalCities) >= VictoryCityFraction)
	{
		bGameEnded = true;
		WinnerFaction = TopFaction;
		const UEnum* FactionEnum2 = StaticEnum<EHexFaction>();
		const FString WinnerName2 = FactionEnum2
			? FactionEnum2->GetDisplayValueAsText(TopFaction).ToString()
			: FString::FromInt(static_cast<int32>(TopFaction));
		GameEndReason = FString::Printf(TEXT("T%d 天下已定：%s 握有 %d/%d 城（≥%.0f%%）"),
			TurnCount, *WinnerName2, TopCities, TotalCities, VictoryCityFraction * 100.f);
		StopClock();
		UE_LOG(LogVariantStrategy, Log, TEXT("[对局] %s"), *GameEndReason);
		OnGameEnded.Broadcast(WinnerFaction);
		return;
	}

	const bool bPlayerAlive = Map->GetCitiesOfFaction(EHexFaction::Player).Num() > 0;
	const bool bEndOnPlayerOut = CVarEndOnPlayerOut.GetValueOnGameThread() != 0;
	if (AliveFactions > 1 && (bPlayerAlive || !bEndOnPlayerOut))
	{
		return; // 还在打：场上不止一方，且（玩家还活着 或 这次不因玩家出局而收场）
	}

	// 到这里只剩两种情况：玩家出局（没城了），或场上只剩一方（那一方就是胜者）。
	bGameEnded = true;
	WinnerFaction = bPlayerAlive ? LastAlive : EHexFaction::None;

	const UEnum* FactionEnum = StaticEnum<EHexFaction>();
	const FString WinnerName = (WinnerFaction == EHexFaction::None)
		? TEXT("无（玩家出局，场上仍有多方）")
		: (FactionEnum ? FactionEnum->GetDisplayValueAsText(WinnerFaction).ToString() : FString::FromInt(static_cast<int32>(WinnerFaction)));
	GameEndReason = FString::Printf(TEXT("T%d 对局结束：%s（场上势力 %d 个，玩家城 %d 座）"),
		TurnCount, *WinnerName, AliveFactions, Map->GetCitiesOfFaction(EHexFaction::Player).Num());

	// 停钟：让"结束"在画面上是**真的停住**（不然时钟会继续空转，看起来像还在打）。
	StopClock();

	UE_LOG(LogVariantStrategy, Log, TEXT("[对局] %s"), *GameEndReason);
	OnGameEnded.Broadcast(WinnerFaction);
}

void UTurnSubsystem::DumpTurnTiming()
{
	if (DiagTurnSamples <= 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("[TurnDiag] 无样本（bDiagTiming 未开，或还没过回合）"));
		return;
	}

	UE_LOG(LogTemp, Log, TEXT("[TurnDiag] 样本=%d 回合 | OnTurnAdvanced 总=%.1fms 单次最大=%.1fms 平均=%.2fms || OnEnemyPhaseStart 总=%.1fms 单次最大=%.1fms 平均=%.2fms"),
		DiagTurnSamples,
		DiagTurnAdvancedMs, DiagMaxTurnAdvancedMs, DiagTurnAdvancedMs / DiagTurnSamples,
		DiagEnemyPhaseMs, DiagMaxEnemyPhaseMs, DiagEnemyPhaseMs / DiagTurnSamples);
	UE_LOG(LogTemp, Log, TEXT("[TurnDiag] 判读：OnTurnAdvanced 单次最大偏大 -> 卡在全场 OnNewTurn（产出/补给 BFS）；它很小而仍卡 -> 卡在 AI 分帧执行（看 PoolHits 判断池是否生效）"));

	DiagTurnAdvancedMs = 0.0;
	DiagEnemyPhaseMs = 0.0;
	DiagMaxTurnAdvancedMs = 0.0;
	DiagMaxEnemyPhaseMs = 0.0;
	DiagTurnSamples = 0;
}

void UTurnSubsystem::StartStressTurns(int32 Count, float IntervalSec)
{
	UWorld* World = GetWorld();
	if (!World || Count <= 0)
	{
		return;
	}

	StressRemaining = Count;
	StressInterval = FMath::Max(0.05f, IntervalSec);
	bDiagTiming = true;   // 压测自动开计时，省得手动勾

	UE_LOG(LogTemp, Log, TEXT("[StressTurns] 开始：共 %d 回合，每 %.2f 秒推进一回合（时钟被 bPauseOnNewTurn 停掉，故只推进大回合+AI阶段，小回合移动不同步）"),
		StressRemaining, StressInterval);
	World->GetTimerManager().SetTimer(StressTimerHandle, this, &UTurnSubsystem::StressStep, StressInterval, true);
}

void UTurnSubsystem::StressStep()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (StressRemaining <= 0)
	{
		World->GetTimerManager().ClearTimer(StressTimerHandle);

		// 不自动 DumpTurnTiming：耗时累计保留在 Diag* 属性里，交给外部（Python 脚本 / 手动
		// 调 DumpTurnTiming）读取并出报告。此处自动清零会让外部读到 0。
		UE_LOG(LogTemp, Log, TEXT("[StressTurns] 跑完。分段计时已累计（未清零），需看日志请手动调 DumpTurnTiming()。"));

		if (UHexMapSubsystem* MapSys = World->GetSubsystem<UHexMapSubsystem>())
		{
			const int32 Problems = MapSys->VerifyPool();
			UE_LOG(LogTemp, Log, TEXT("[StressTurns] 池自检问题数=%d %s"),
				Problems, Problems == 0 ? TEXT("(全部通过)") : TEXT("(有异常，看上方 [PoolVerify] Error 日志)"));
		}
		return;
	}

	--StressRemaining;
	AdvanceTurn();
}

void UTurnSubsystem::SkipTurns(int32 Count)
{
	Count = FMath::Max(0, Count);

	// 【守卫】敌方 AI 阶段还在跑：一个都不跳（理由同 SkipSubTurn —— 硬跳会把那一回合 AI 整段跳过）。
	if (IsEnemyPhasePending())
	{
		if (++ManualStepRejectedStreak == 1)
		{
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[TurnSubsystem] 跳回合被拒：敌方 AI 仍在分帧执行（等 AI 行动完再跳）"));
		}
		return;
	}
	ManualStepRejectedStreak = 0;

	for (int32 i = 0; i < Count; ++i)
	{
		AdvanceTurn();

		// 这一跳把新的敌人阶段叫起来了（AI 开始分帧）→ 立刻停下，剩下的回合不跳。
		// 不停的话第 2 次 AdvanceTurn 就会撞上 HandleEnemyPhase 的防重入，把这一回合 AI 整个跳过。
		if (IsEnemyPhasePending())
		{
			UE_LOG(LogVariantStrategy, Log,
				TEXT("[TurnSubsystem] 跳回合在 AI 阶段处停下：已跳 %d / 共请求 %d（等 AI 行动完可再跳）"), i + 1, Count);
			break;
		}
	}
	// 跳过后清空时间累计，让"流式"从 0 重新计时（避免立即又触发一次自动过回合）
	TimeAccumulator = 0.0f;
	SubTurnAccumulator = 0.0f;
	SubTurnIndex = 0;
}

void UTurnSubsystem::SkipSubTurn()
{
	if (!bEnableSubTurns || SubTurnInterval <= 0.f)
	{
		return;
	}

	// 【守卫】敌方 AI 阶段还在跑就拒绝这次手动步进。
	// 手动步进绕开 Tick 的冻结，会按 SubTurnInterval 累加大回合进度，攒满就 AdvanceTurn()，
	// 而 AdvanceTurn 没有守卫 —— 只在 HandleEnemyPhase 有防重入（bRunningAI 时整段跳过 + Warning）。
	// 于是"推得比 AI 快"的代价是那一回合 AI 完全不出兵 / 不攻城 / 不外交（回放必对不上）。
	// 回放驱动器本来就等 AI（HexActionLogSubsystem::Tick 里 IsAIRunning 才推进），补上同一条判据。
	// 选"拒绝"不选"排队"：多一个"待步进"状态就多一类 bug。
	if (IsEnemyPhasePending())
	{
		// 连按会连续命中这里 → 只报本次连按的第一次，避免刷屏。
		if (++ManualStepRejectedStreak == 1)
		{
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[TurnSubsystem] 手动步进被拒：敌方 AI 仍在分帧执行（这一下不生效，等 AI 行动完再按）"));
		}
		return;
	}
	ManualStepRejectedStreak = 0;

	// 手动推进一个执行层小回合：序号 +1 并广播，军队模块订阅 OnSubTurn 后在此跑自动决策。
	// 不要求时钟在跑（停钟/命令阶段也能手动逐格推演）。
	++SubTurnIndex;
	// 手动步进（回车 / 回放驱动器）：表现层据此跳过演出，快速看结果。
	// bForceNormalPresentation = 对照实验开关：强制走"正常演出"，用来验证表现路径会不会改逻辑结果。
	bSubTurnWasManualStep = !bForceNormalPresentation;
	OnSubTurn.Broadcast(SubTurnIndex);
	SubTurnAccumulator = 0.0f;   // 重置小回合计时，下次自动小回合需再等满一个 SubTurnInterval

	// 手动小回合同样推进大回合进度：按 SubTurnInterval 累加，到 TurnInterval 即过回合。
	// 停钟时 Tick 因 !bRunning 直接 return，若不在此推进，手动步进就永远等不到大回合。
	// AI 条件：正常情况下本函数开头已经挡掉了 AI 阶段，但 OnSubTurn 的蓝图绑定里可能干了任何事
	// （包括把 AI 阶段叫起来），所以这里也确认一次 —— 不然会先扣掉一格时间、却推不动回合。
	TimeAccumulator += SubTurnInterval;
	if (TimeAccumulator >= TurnInterval && !IsEnemyPhasePending())
	{
		TimeAccumulator -= TurnInterval;
		AdvanceTurn();
	}
}

void UTurnSubsystem::AddSubTurnHold(FName Reason)
{
	if (SubTurnHoldCount == 0)
	{
		// 新一轮压钟：报警计时从 0 起
		SubTurnHoldSeconds = 0.f;
		bSubTurnHoldWarned = false;
	}

	++SubTurnHoldCount;
	SubTurnHoldReasons.FindOrAdd(Reason)++;
}

void UTurnSubsystem::RemoveSubTurnHold(FName Reason)
{
	// 交差多于登记 = 不变式被破坏。不在这里夹紧，计数会变成负数、把时钟永久卡死。
	if (SubTurnHoldCount <= 0)
	{
		UE_LOG(LogVariantStrategy, Warning,
			TEXT("[TurnSubsystem] 多余的演出交差（%s）：登记数已为 0，已忽略"), *Reason.ToString());
		return;
	}

	--SubTurnHoldCount;
	if (int32* Found = SubTurnHoldReasons.Find(Reason))
	{
		if (--(*Found) <= 0)
		{
			SubTurnHoldReasons.Remove(Reason);
		}
	}

	if (SubTurnHoldCount == 0)
	{
		// 演出播完 = 这一小回合演完了。把演出占掉的时间当成"这一小回合已经用掉的时间"，
		// **小回合与大回合两个累计器同时记上** —— 这样"大回合 = TurnInterval/SubTurnInterval
		// 个小回合"的比例不会被演出改写（不记的话小回合会越走越超前，回合数就飘了）。
		// 上限取一个 SubTurnInterval：演出比间隔长时不再多记，避免一次补出好几个小回合连跳。
		const float Credited = FMath::Min(SubTurnHoldSeconds, SubTurnInterval);
		SubTurnAccumulator += Credited;
		TimeAccumulator += Credited;

		SubTurnHoldSeconds = 0.f;
		bSubTurnHoldWarned = false;
		// 效果：每个小回合的节拍 = max(演出时长, SubTurnInterval) ——
		// 演出比间隔长就等演出，比它短就按间隔等；两者都不会有空等，也不会连跳。
	}
}

FString UTurnSubsystem::GetSubTurnHoldReport() const
{
	if (SubTurnHoldCount <= 0)
	{
		return TEXT("(无)");
	}

	TArray<FString> Parts;
	Parts.Reserve(SubTurnHoldReasons.Num());
	for (const TPair<FName, int32>& Pair : SubTurnHoldReasons)
	{
		Parts.Add(Pair.Value > 1
			? FString::Printf(TEXT("%s x%d"), *Pair.Key.ToString(), Pair.Value)
			: Pair.Key.ToString());
	}
	return FString::Printf(TEXT("压钟 %d 项：%s"), SubTurnHoldCount, *FString::Join(Parts, TEXT("、")));
}

void UTurnSubsystem::SetPlayerCommandBudget(int32 NewBudget)
{
	const int32 Clamped = FMath::Max(0, NewBudget);
	if (Clamped == PlayerCommandBudget)
	{
		return;
	}
	PlayerCommandBudget = Clamped;
	OnPlayerCommandBudgetChanged.Broadcast(PlayerCommandBudget);
}

bool UTurnSubsystem::TryChargePlayerCommand(FName Reason)
{
	// 唯一计费收口（见头文件）：够则扣并留一条可审计的账，不够则广播"命令书不足"并拒绝。
	if (PlayerCommandBudget <= 0)
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[命令书] T%d 拒绝（原因=%s，剩余=0）"), TurnCount, *Reason.ToString());
		OnPlayerCommandDenied.Broadcast(); // 集中反馈：HUD 一处订阅即可，无需各下令入口查返回值
		return false;
	}
	SetPlayerCommandBudget(PlayerCommandBudget - 1);
	UE_LOG(LogVariantStrategy, Log, TEXT("[命令书] T%d 扣 1（原因=%s，剩余=%d）"), TurnCount, *Reason.ToString(), PlayerCommandBudget);
	return true;
}

void UTurnSubsystem::RefundPlayerCommand(FName Reason)
{
	// 退回 1 本，封顶到 PlayerCommandMax，避免越退越多。
	const int32 NewValue = FMath::Min(PlayerCommandMax, PlayerCommandBudget + 1);
	SetPlayerCommandBudget(NewValue);
	UE_LOG(LogVariantStrategy, Log, TEXT("[命令书] T%d 退 1（原因=%s，剩余=%d）"), TurnCount, *Reason.ToString(), NewValue);
}

bool UTurnSubsystem::TrySpendPlayerCommand()
{
	// 兼容旧蓝图调用点：等价于无原因版收口（Reason 为空 → 日志里原因列显示 None）。
	return TryChargePlayerCommand(NAME_None);
}

float UTurnSubsystem::GetTurnProgress() const
{
	if (TurnInterval <= 0.f)
	{
		return 0.0f;
	}
	return FMath::Clamp(TimeAccumulator / TurnInterval, 0.0f, 1.0f);
}

float UTurnSubsystem::GetTimeToNextTurn() const
{
	if (TurnInterval <= 0.f)
	{
		return 0.0f;
	}
	return FMath::Max(0.0f, TurnInterval - TimeAccumulator);
}

float UTurnSubsystem::GetSubTurnProgress() const
{
	if (!bEnableSubTurns || SubTurnInterval <= 0.f)
	{
		return 0.0f;
	}
	return FMath::Clamp(SubTurnAccumulator / SubTurnInterval, 0.0f, 1.0f);
}
