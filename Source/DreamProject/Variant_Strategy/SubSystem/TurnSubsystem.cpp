// Copyright Epic Games, Inc. All Rights Reserved.

#include "TurnSubsystem.h"
#include "HexMapSubsystem.h"    // 自动压测结束时调 VerifyPool() 做池自检
#include "HAL/PlatformTime.h"   // FPlatformTime::Seconds（分段计时）

TStatId UTurnSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UTurnSubsystem, STATGROUP_Tickables);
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
			OnSubTurn.Broadcast(SubTurnIndex);
		}
	}

	// 大回合：累计到 TurnInterval 才过回合（内部按 bPauseOnNewTurn 停钟、复位小回合）。
	// 注意 bRunning 条件：AdvanceTurn 内可能因 bPauseOnNewTurn 停钟，停钟后立刻退出，
	// 避免一次 tick 内连过多个回合。
	while (bRunning && TimeAccumulator >= TurnInterval)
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
	// 新回合开始：玩家命令书重置为满（敌方不受约束，跨回合自动刷新）。
	SetPlayerCommandBudget(PlayerCommandMax);

	++TurnCount;

	// —— 诊断分段计时：分别统计"大回合结算广播"与"敌人阶段广播"各自耗时 ——
	double T0 = 0.0, T1 = 0.0, T2 = 0.0;
	if (bDiagTiming) { T0 = FPlatformTime::Seconds(); }

	OnTurnAdvanced.Broadcast(TurnCount);

	if (bDiagTiming) { T1 = FPlatformTime::Seconds(); }

	OnEnemyPhaseStart.Broadcast(TurnCount);   // 在产出结算之后：敌方 AI 此刻看到的是本回合已结算的库存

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
	for (int32 i = 0; i < Count; ++i)
	{
		AdvanceTurn();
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
	// 手动推进一个执行层小回合：序号 +1 并广播，军队模块订阅 OnSubTurn 后在此跑自动决策。
	// 不要求时钟在跑（停钟/命令阶段也能手动逐格推演）。
	++SubTurnIndex;
	OnSubTurn.Broadcast(SubTurnIndex);
	SubTurnAccumulator = 0.0f;   // 重置小回合计时，下次自动小回合需再等满一个 SubTurnInterval

	// 手动小回合同样推进大回合进度：按 SubTurnInterval 累加，到 TurnInterval 即过回合。
	// 停钟时 Tick 因 !bRunning 直接 return，若不在此推进，手动步进就永远等不到大回合。
	TimeAccumulator += SubTurnInterval;
	if (TimeAccumulator >= TurnInterval)
	{
		TimeAccumulator -= TurnInterval;
		AdvanceTurn();
	}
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

bool UTurnSubsystem::TrySpendPlayerCommand()
{
	if (PlayerCommandBudget <= 0)
	{
		OnPlayerCommandDenied.Broadcast(); // 集中反馈：HUD 一处订阅即可，无需各下令入口查返回值
		return false;
	}
	SetPlayerCommandBudget(PlayerCommandBudget - 1);
	return true;
}

void UTurnSubsystem::RefundPlayerCommand()
{
	// 退回 1 本，封顶到 PlayerCommandMax，避免越退越多。
	SetPlayerCommandBudget(FMath::Min(PlayerCommandMax, PlayerCommandBudget + 1));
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
