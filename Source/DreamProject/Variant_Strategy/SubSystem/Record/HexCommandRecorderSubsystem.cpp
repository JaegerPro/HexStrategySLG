// HexCommandRecorderSubsystem.cpp - 指令谱落盘实现（行的写/读格式统统在 HexCommandIO）

#include "HexCommandRecorderSubsystem.h"

#include "HexCommandIO.h"               // 行格式的唯一实现（对齐 = 改那一个文件）
#include "TurnSubsystem.h"              // 时间锚：大回合 / 小回合号
#include "EnemyAI/EnemyAISubsystem.h"   // 文件头记一次种子（回放第一步就是同种子起局）
#include "VariantStrategyLog.h"

#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/IConsoleManager.h"

void UHexCommandRecorderSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	if (UTurnSubsystem* TurnSys = InWorld.GetSubsystem<UTurnSubsystem>())
	{
		TurnSys->OnTurnAdvanced.AddDynamic(this, &UHexCommandRecorderSubsystem::HandleTurnAdvanced);
	}

	if (bAutoRecord)
	{
		StartStamp = FDateTime::Now().ToString(TEXT("%Y-%m-%d %H:%M:%S"));
		CurrentFilePath = FPaths::ProjectSavedDir() / TEXT("Replay") / FString::Printf(TEXT("commands_%s.replay"),
			*FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
		bRecording = true;
		FlushToDisk();

		UE_LOG(LogVariantStrategy, Log, TEXT("[指令谱] 开始记录 → %s"), *CurrentFilePath);
	}
}

void UHexCommandRecorderSubsystem::Deinitialize()
{
	if (bRecording)
	{
		FlushToDisk();
		bRecording = false;
		UE_LOG(LogVariantStrategy, Log, TEXT("[指令谱] 结束：%d 条指令 → %s"), Commands.Num(), *CurrentFilePath);
	}

	Super::Deinitialize();
}

void UHexCommandRecorderSubsystem::Record(UHexCommandCall* Command)
{
	if (!bRecording || !Command)
	{
		return;
	}

	// 先渲染成一行（时间锚与驱动者已由 HexCommandLog::Record 补好），再持有对象本身
	Lines.Add(HexCommandIO::FormatLine(*Command, Commands.Num()));
	Commands.Add(Command);
}

void UHexCommandRecorderSubsystem::HandleTurnAdvanced(int32 NewTurn)
{
	// 刷盘（不是"清空"：指令谱是一局一条完整时间线，只有关卡切换才重开一份）
	FlushToDisk();
}

void UHexCommandRecorderSubsystem::FlushToDisk()
{
	if (CurrentFilePath.IsEmpty())
	{
		return;
	}

	TArray<FString> Out;
	Out.Reserve(Lines.Num() + 2);
	Out.Add(BuildHeaderLine());
	Out.Add(TEXT("# 行格式：一行一个 JSON 对象（字段名 = 类里的 UPROPERTY 名，另加 type=类路径）。写/读的唯一实现在 HexCommandIO。"));
	Out.Append(Lines);

	if (!FFileHelper::SaveStringArrayToFile(Out, *CurrentFilePath))
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 写盘失败：%s"), *CurrentFilePath);
	}
}

FString UHexCommandRecorderSubsystem::BuildHeaderLine() const
{
	int32 Seed = 0;
	if (const UWorld* World = GetWorld())
	{
		if (const UEnemyAISubsystem* AI = World->GetSubsystem<UEnemyAISubsystem>())
		{
			Seed = AI->GetWorldSeed();
		}
	}

	// start 用**开局时记下的那个时间**（StartStamp）：每次刷盘都重算的话，
	// "开始时间"会变成"最后一次刷盘时间"，跟文件名/日志时间线对不上。
	return HexCommandIO::FormatHeader(StartStamp, Seed, Commands.Num());
}

// ===========================================================================
// 控制台命令
// ===========================================================================

static void HexCommandInfoCommand(UWorld* World)
{
	const UHexCommandRecorderSubsystem* Rec = World ? World->GetSubsystem<UHexCommandRecorderSubsystem>() : nullptr;
	if (!Rec)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 拿不到子系统（World 缺失）"));
		return;
	}
	UE_LOG(LogVariantStrategy, Log, TEXT("[指令谱] 状态=%s 指令=%d 文件=%s"),
		Rec->IsRecording() ? TEXT("记录中") : TEXT("已停"),
		Rec->GetCommandCount(),
		Rec->GetCurrentFilePath().IsEmpty() ? TEXT("(还没开始)") : *Rec->GetCurrentFilePath());
}

static FAutoConsoleCommandWithWorld GHexCommandInfoCmd(
	TEXT("HexReplay.CommandInfo"),
	TEXT("打印指令谱状态（是否记录 / 条数 / 文件路径）"),
	FConsoleCommandWithWorldDelegate::CreateStatic(&HexCommandInfoCommand));
