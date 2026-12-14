// HexCommandPlayerSubsystem.cpp - 指令注入器实现（详见头文件顶部的设计说明）

#include "HexCommandPlayerSubsystem.h"

#include "HexCommandIO.h"               // 行格式的唯一实现（本文件只读，不定义格式）
#include "TurnSubsystem.h"              // 节拍：小回合推进 + 停钟
#include "EnemyAI/EnemyAISubsystem.h"   // 注入种子 + 等 AI 分帧跑完
#include "VariantStrategyLog.h"

#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"   // FGenericPlatformMisc::RequestExit（无头跑完自动退进程）

namespace
{
	// -ExecCmds 常在世界就绪之前到达 → 先存着，OnWorldBeginPlay 再消费（与回放驱动器同一套路）
	bool GPendingPlay = false;
	FString GPendingPlayFile;
	int32 GPendingPlayStopTurn = -1;   // 命令行里的"停在哪个大回合"（-1 = 不停）
	int32 GPendingPlayStopSub = -1;    // 命令行里的"停在哪个小回合"
	float GPendingPlayStepWaitSeconds = 0.f;                  // 命令行里的"两步之间至少等几秒"（对照实验用）
	bool GPendingPlayForceNormalPresentation = false;          // 命令行里的"强制正常演出"（对照实验用）
	int32 GPendingPlayFastUntilTurn = -1;                      // 命令行里的"先全速跑到哪一回合"（跳着看用）

	// 安全阀：卡住时主动报错退出，绝不无限空转（无人值守时"静默卡住"最费时间）
	constexpr int32 MaxSteps = 200000;

	// 命令行没给路径时：取 Saved/Replay 里最近的一份指令谱
	bool FindLatestCommandFile(FString& OutPath)
	{
		const FString Dir = FPaths::ProjectSavedDir() / TEXT("Replay");
		TArray<FString> Found;
		IFileManager::Get().FindFiles(Found, *(Dir / TEXT("commands_*.replay")), /*Files=*/true, /*Dirs=*/false);

		FDateTime Best;
		for (const FString& Name : Found)
		{
			const FString Full = Dir / Name;
			const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*Full);
			if (OutPath.IsEmpty() || Stamp > Best)
			{
				Best = Stamp;
				OutPath = Full;
			}
		}
		return !OutPath.IsEmpty();
	}
}

// ===========================================================================
// 生命周期
// ===========================================================================

void UHexCommandPlayerSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// 【指令谱自检】每种命令写出去、读回来、逐字段对一遍。骑在现有跑法上，不额外多跑一局；
	// 失败打 Error，门里的结构检查（[S]）会读到它。详见 HexCommandIO::SelfCheckRoundTrip 的说明。
	if (bSelfCheckCommands)
	{
		const FString Failures = HexCommandIO::SelfCheckRoundTrip();
		if (Failures.IsEmpty())
		{
			// 机器抓的行（纯 ASCII）：门的结构检查按它判定
			UE_LOG(LogVariantStrategy, Log, TEXT("[CmdSelfCheck] result=ok 每种命令都能写出去、读回来、字段一字不差"));
		}
		else
		{
			UE_LOG(LogVariantStrategy, Error, TEXT("[CmdSelfCheck] result=fail %s"), *Failures);
		}
	}

	// 命令行提前下达的重演请求，到这里才消费
	if (GPendingPlay)
	{
		GPendingPlay = false;
		FString File = GPendingPlayFile;
		const int32 StopT = GPendingPlayStopTurn;
		const int32 StopS = GPendingPlayStopSub;
		const float WaitS = GPendingPlayStepWaitSeconds;
		const bool bForceNormal = GPendingPlayForceNormalPresentation;
		const int32 FastUntil = GPendingPlayFastUntilTurn;
		GPendingPlayFile.Reset();
		GPendingPlayStopTurn = -1;
		GPendingPlayStopSub = -1;
		GPendingPlayStepWaitSeconds = 0.f;
		GPendingPlayForceNormalPresentation = false;
		GPendingPlayFastUntilTurn = -1;
		if (File.IsEmpty())
		{
			FindLatestCommandFile(File);
		}
		BeginPlayback(File, StopT, StopS, WaitS, bForceNormal, FastUntil);
	}
}

void UHexCommandPlayerSubsystem::Deinitialize()
{
	if (bPlaying)
	{
		Finish(false, TEXT("世界销毁，重演中断"));
	}
	Super::Deinitialize();
}

// ===========================================================================
// 启动 / 收尾
// ===========================================================================

bool UHexCommandPlayerSubsystem::BeginPlayback(const FString& InFilePath, int32 InStopTurn, int32 InStopSub,
	float InStepWaitSeconds, bool bInForceNormalPresentation, int32 InFastUntilTurn)
{
	UWorld* World = GetWorld();
	UTurnSubsystem* TurnSys = World ? World->GetSubsystem<UTurnSubsystem>() : nullptr;
	if (!TurnSys)
	{
		StatusText = TEXT("失败：拿不到 TurnSubsystem");
		UE_LOG(LogVariantStrategy, Error, TEXT("[指令回放] %s"), *StatusText);
		return false;
	}

	// 前置检查：小回合关着的话 SkipSubTurn 是空操作 → 驱动器会无限空转（无人值守时最难查）
	if (!TurnSys->bEnableSubTurns || TurnSys->SubTurnInterval <= 0.f)
	{
		StatusText = TEXT("失败：小回合未启用（bEnableSubTurns=false 或 SubTurnInterval<=0）");
		UE_LOG(LogVariantStrategy, Error, TEXT("[指令回放] %s"), *StatusText);
		return false;
	}

	TArray<FString> FileLines;
	if (InFilePath.IsEmpty() || !FFileHelper::LoadFileToStringArray(FileLines, *InFilePath))
	{
		StatusText = FString::Printf(TEXT("失败：读不到指令谱 %s"), *InFilePath);
		UE_LOG(LogVariantStrategy, Error, TEXT("[指令回放] %s"), *StatusText);
		return false;
	}

	// —— 读：头（种子）+ 数据行。解析细节全在 HexCommandIO，这里不认识任何字段。 ——
	int32 Seed = 0;
	FString StartStamp;
	Commands.Reset();
	for (const FString& Line : FileLines)
	{
		int32 HeadSeed = 0;
		FString HeadStart;
		if (HexCommandIO::ParseHeader(Line, HeadSeed, HeadStart))
		{
			Seed = HeadSeed;
			StartStamp = HeadStart;
			continue;
		}
		// 一行一条指令：认不出的行返回 nullptr，跳过即可（解析器自己会记 Warning）
		if (UHexCommandCall* Command = HexCommandIO::ParseLine(Line))
		{
			Commands.Add(Command);
		}
	}

	if (Commands.Num() == 0)
	{
		StatusText = FString::Printf(TEXT("失败：%s 里没有可识别的指令"), *InFilePath);
		UE_LOG(LogVariantStrategy, Error, TEXT("[指令回放] %s"), *StatusText);
		return false;
	}

	// 【起步时间把关】重演必须从"录制那一刻的世界"开始。
	// 本局已经跑过回合的话：文件里早期的指令会"一到点就全部挤在同一帧喂进去"，
	// 而那时的兵早走了、城里的钱粮/征兵额度早花光了 —— 结果就是一堆"喂不进去"，
	// 而且**看起来像回放坏了，其实只是起点不对**（这个坑真踩过：8 条注入全废）。
	// 所以直接拒绝，并告诉怎么正确起步，而不是让它跑出一堆假失败。
	if (TurnSys->GetTurnCount() > 0)
	{
		StatusText = FString::Printf(
			TEXT("拒绝：本局已过 %d 个回合，重演必须从第 0 回合开始（先 RestartLevel 或新开 PIE，再 HexReplay.Play）"),
			TurnSys->GetTurnCount());
		UE_LOG(LogVariantStrategy, Error, TEXT("[指令回放] %s"), *StatusText);
		return false;
	}

	// 种子必须在第一个敌人阶段之前注入（AI 的个性与选址都从它派生）—— 与录制时同种子才可能同结果
	if (UEnemyAISubsystem* AI = World->GetSubsystem<UEnemyAISubsystem>())
	{
		AI->SetWorldSeed(Seed);
	}

	// 关钟：小回合全由本驱动器手动推进。不关的话自动路径也会推进 → 每帧双倍步进，节拍必错。
	TurnSys->StopClock();

	FilePath = InFilePath;
	StopTurn = InStopTurn;
	StopSub = InStopSub;
	StepWaitSeconds = FMath::Max(0.f, InStepWaitSeconds);
	StepWaitAccum = 0.f;
	bForceNormalPresentation = bInForceNormalPresentation;
	FastUntilTurn = InFastUntilTurn;
	bSwitchedToNormal = false;

	// 演出切换点：FastUntilTurn >= 0 时先按快进跑（前几回合跳过动画，跑得快），
	// 跑到那一回合再切"正常演出"并慢放 —— 这才叫"跳到某一回合前后看一眼"。
	TurnSys->bForceNormalPresentation = (FastUntilTurn < 0) ? bForceNormalPresentation : false;
	TargetTurn = Commands.Last()->Turn;
	PlayIndex = 0;
	InjectedCount = 0;
	SkippedCount = 0;
	FailedCount = 0;
	StepCount = 0;
	bPlaying = true;
	StatusText = TEXT("重演中");

	UE_LOG(LogVariantStrategy, Log,
		TEXT("[指令回放] 开始：%s（录制开始=%s 种子=%d 指令=%d 目标回合=%d；本局当前已过 %d 回合）"),
		*FilePath, *StartStamp, Seed, Commands.Num(), TargetTurn, TurnSys->GetTurnCount());

	if (StopTurn >= 0)
	{
		UE_LOG(LogVariantStrategy, Log,
			TEXT("[指令回放] 将停在 T%d/S%d（到点自动停手，世界保持在那一刻；不带参数 = 跑完全局）"), StopTurn, StopSub);
	}
	UE_LOG(LogVariantStrategy, Log,
		TEXT("[指令回放] 节拍：两步之间至少等 %.2f 秒；演出=%s（0 秒 + 快进 = 原回放行为；改任一项即是对照实验）"),
		StepWaitSeconds, bForceNormalPresentation ? TEXT("正常演出(滑行/压钟)") : TEXT("快进(瞬移)"));

	return true;
}

void UHexCommandPlayerSubsystem::StopPlayback()
{
	if (bPlaying)
	{
		Finish(false, TEXT("被手动停止"));
	}
}

void UHexCommandPlayerSubsystem::Finish(bool bSucceeded, const FString& Why)
{
	bPlaying = false;
	StatusText = FString::Printf(TEXT("%s：%s（喂入 %d / 跳过 AI %d / 失败 %d，指令共 %d）"),
		bSucceeded ? TEXT("完成") : TEXT("中止"), *Why,
		InjectedCount, SkippedCount, FailedCount, Commands.Num());
	UE_LOG(LogVariantStrategy, Log, TEXT("[指令回放] === 结束：%s ==="), *StatusText);
	// 机器抓的行（纯 ASCII）：脚本要断言"玩家命令是否都进了自己的处理函数"，不去解析上面那句中文。
	UE_LOG(LogVariantStrategy, Log, TEXT("[CmdFeed] result=%s fed=%d skipped=%d failed=%d total=%d"),
		bSucceeded ? TEXT("ok") : TEXT("aborted"),
		InjectedCount, SkippedCount, FailedCount, Commands.Num());

	// 无头（-game）跑完自动退进程：与回放驱动器同一规矩 —— 无人值守时"跑完不退"等于白等，
	// 而且不退就轮不到收尾刷盘，指令谱会缺最后一回合（踩过一次）。
	// 只在成功跑完时退；世界销毁/手动停不退，免得误关别人的编辑器。
	if (bSucceeded)
	{
		if (const UWorld* World = GetWorld())
		{
			if (World->WorldType == EWorldType::Game)
			{
				FGenericPlatformMisc::RequestExit(false);
			}
		}
	}
}

// ===========================================================================
// 每帧推进
// ===========================================================================

TStatId UHexCommandPlayerSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UHexCommandPlayerSubsystem, STATGROUP_Tickables);
}

void UHexCommandPlayerSubsystem::Tick(float DeltaTime)
{
	if (bPlaying)
	{
		StepTick(DeltaTime);
	}
}

void UHexCommandPlayerSubsystem::StepTick(float DeltaTime)
{
	UWorld* World = GetWorld();
	UTurnSubsystem* TurnSys = World ? World->GetSubsystem<UTurnSubsystem>() : nullptr;
	if (!TurnSys)
	{
		Finish(false, TEXT("回合系统消失"));
		return;
	}

	// AI 分帧还在跑 → 等它（与录制时的节拍一致；SkipSubTurn 自己也会拒绝被推快）
	if (const UEnemyAISubsystem* AI = World->GetSubsystem<UEnemyAISubsystem>())
	{
		if (AI->IsAIRunning())
		{
			return;
		}
	}

	// 到 FastUntilTurn：切演出 + 开始慢放。必须在"慢放"和"喂指令"之前做，否则那一回合仍是全速。
	if (FastUntilTurn >= 0 && !bSwitchedToNormal && TurnSys->GetTurnCount() >= FastUntilTurn)
	{
		bSwitchedToNormal = true;
		TurnSys->bForceNormalPresentation = bForceNormalPresentation;
		UE_LOG(LogVariantStrategy, Log,
			TEXT("[指令回放] 已到 T%d：演出切为%s，之后按 %.2f 秒/拍放（盯着看这一段）"),
			TurnSys->GetTurnCount(), bForceNormalPresentation ? TEXT("正常(有动画)") : TEXT("快进"), StepWaitSeconds);
	}

	// 把"已经到点"的指令执行完（同一节拍内按文件顺序 = 录制时的顺序）
	while (PlayIndex < Commands.Num() && IsDue(*Commands[PlayIndex], *TurnSys) && bPlaying)
	{
		UHexCommandCall* Command = Commands[PlayIndex];
		if (Command && (Command->Faction == EHexFaction::Player || bInjectAIFactions))
		{
			// 一句话喂回：挑哪个实现由虚函数表办（本文件不认识任何指令种类）。
			// 失败不中断：Execute 内部已记一条 Warning（含回合与原因）。
			if (Command->Execute(World))
			{
				++InjectedCount;
			}
			else
			{
				++FailedCount;
			}
		}
		else
		{
			++SkippedCount;      // AI 阵营：让它自己推演，不重复喂（理由见头文件）
		}
		++PlayIndex;
	}

	// 指令喂完 + 回合到位 = 收工
	if (PlayIndex >= Commands.Num() && TurnSys->GetTurnCount() >= TargetTurn)
	{
		Finish(true, TEXT("指令喂完且回合到位"));
		return;
	}

	// 【停在指定时刻】分叉点常在第 10 回合附近：跑完整局会把现场冲掉（后面全是连锁反应），
	// 所以要能停在那一拍看。用 Finish(true)：PIE 里只置状态不停进程，无头跑才自动退。
	//
	// ⚠ 判据必须按 (回合, 小回合) **字典序**：`Turn > StopTurn` 或 `同回合且 Sub >= StopSub`。
	// 不能写成 `Turn >= StopTurn && Sub >= StopSub` —— 小回合号会在"该回合最后一个小回合的尾巴"那次
	// AdvanceTurn 里被立刻归零（复位就在同一次 SkipSubTurn 内），从驱动器这层**永远看不到 sub=5**，
	// 条件恒不成立 → 参数形同虚设（第一次就踩了：传 10 5，结果一路跑到 T12 才收工）。
	if (StopTurn >= 0
		&& (TurnSys->GetTurnCount() > StopTurn
			|| (TurnSys->GetTurnCount() == StopTurn && TurnSys->GetSubTurnIndex() >= StopSub)))
	{
		Finish(true, FString::Printf(TEXT("按要求停在 T%d/S%d"),
			TurnSys->GetTurnCount(), TurnSys->GetSubTurnIndex()));
		return;
	}

	// 【对照实验旋钮 ①】两步之间至少等这么多**真实秒**（0 = 原回放行为，能多快多快）。
	// 原局是"时钟流式"：1 秒一拍、滑行演完才继续；回放是"零秒一拍"。
	// 这个旋钮就是把回放也变回 1 秒一拍，用来回答："节拍补回来，结果会不会和原局一致？"
	if (StepWaitSeconds > 0.f)
	{
		StepWaitAccum += DeltaTime;
		if (StepWaitAccum < StepWaitSeconds)
		{
			return;
		}
		StepWaitAccum = 0.f;
	}

	// 安全阀：数"实际推了几拍"，**不能数帧**。有等待旋钮时每帧都会进这个函数，
	// 帧数会暴涨 —— 之前正是这么误触发过一次（30 回合的谱跑到第 26 回合就被判"卡住"，白跑 2 分钟）。
	if (++StepCount > MaxSteps)
	{
		Finish(false, FString::Printf(TEXT("步数超过 %d，判定卡住"), MaxSteps));
		return;
	}

	// 推一个执行层小回合（手动步进 = 快进：表现层据此跳过演出，与录制时同一条路径）
	TurnSys->SkipSubTurn();
}

bool UHexCommandPlayerSubsystem::IsDue(const UHexCommandCall& Command, const UTurnSubsystem& TurnSys)
{
	// (turn, sub) 字典序：录的时候是"第几回合的第几个小回合"，重演时按同一坐标对齐
	if (Command.Turn != TurnSys.GetTurnCount())
	{
		return Command.Turn < TurnSys.GetTurnCount();
	}
	return Command.SubTurn <= TurnSys.GetSubTurnIndex();
}

// ===========================================================================
// 控制台命令
// ===========================================================================

static void HexReplayPlayCommand(const TArray<FString>& Args, UWorld* World)
{
	// 省略参数 = 用 Saved/Replay 里最近的那份
	FString File = Args.IsValidIndex(0) ? Args[0] : FString();

	// 可选：停在哪一拍（大回合号 / 小回合号）。给了就到点自动停手，世界保持在那一刻。
	int32 StopTurn = -1;
	int32 StopSub = -1;
	float StepWaitSeconds = 0.f;
	bool bForceNormalPresentation = false;
	int32 FastUntilTurn = -1;
	if (Args.IsValidIndex(1)) { StopTurn = FCString::Atoi(*Args[1]); }
	if (Args.IsValidIndex(2)) { StopSub = FCString::Atoi(*Args[2]); }
	if (Args.IsValidIndex(3)) { StepWaitSeconds = FCString::Atof(*Args[3]); }
	if (Args.IsValidIndex(4)) { bForceNormalPresentation = (FCString::Atoi(*Args[4]) != 0); }
	if (Args.IsValidIndex(5)) { FastUntilTurn = FCString::Atoi(*Args[5]); }

	UHexCommandPlayerSubsystem* Player = World ? World->GetSubsystem<UHexCommandPlayerSubsystem>() : nullptr;
	if (!Player)
	{
		// 世界还没就绪（-ExecCmds 常见）：先存着，OnWorldBeginPlay 再消费
		GPendingPlay = true;
		GPendingPlayFile = File;
		GPendingPlayStopTurn = StopTurn;
		GPendingPlayStopSub = StopSub;
		GPendingPlayStepWaitSeconds = StepWaitSeconds;
		GPendingPlayForceNormalPresentation = bForceNormalPresentation;
		GPendingPlayFastUntilTurn = FastUntilTurn;
		return;
	}
	if (File.IsEmpty() && !FindLatestCommandFile(File))
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[指令回放] Saved/Replay 下找不到 commands_*.replay"));
		return;
	}
	Player->BeginPlayback(File, StopTurn, StopSub, StepWaitSeconds, bForceNormalPresentation, FastUntilTurn);
}

static void HexReplayPlayStopCommand(UWorld* World)
{
	if (UHexCommandPlayerSubsystem* Player = World ? World->GetSubsystem<UHexCommandPlayerSubsystem>() : nullptr)
	{
		Player->StopPlayback();
	}
}

static FAutoConsoleCommandWithWorldAndArgs GHexReplayPlayCmd(
	TEXT("HexReplay.Play"),
	TEXT("按指令谱重演一局：HexReplay.Play [文件路径] [停在哪回合] [停在哪小回合] [两步之间等几秒] [1=正常演出(有动画)] [先全速到哪回合]（例：Play <谱> 11 0 1.0 1 9 = 全速跑到第9回合，之后1秒一拍带动画，到T11开局停）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&HexReplayPlayCommand));

static FAutoConsoleCommandWithWorld GHexReplayPlayStopCmd(
	TEXT("HexReplay.PlayStop"),
	TEXT("停止重演"),
	FConsoleCommandWithWorldDelegate::CreateStatic(&HexReplayPlayStopCommand));
