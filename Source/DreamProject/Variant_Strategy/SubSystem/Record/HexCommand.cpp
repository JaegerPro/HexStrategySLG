// HexCommand.cpp - 父类的公共实现 + 指令谱入口（子类在各自文件里）

#include "HexCommand.h"

#include "HexCommandRecorderSubsystem.h"   // 唯一写入口
#include "HexMapSubsystem.h"               // EntityAt 用
#include "TurnSubsystem.h"                 // 时间锚
#include "HexActionLogSubsystem.h"         // 驱动栈（"这条指令是谁驱动的"）
#include "VariantStrategyLog.h"

FString UHexCommand::TypeName() const
{
	return GetClass() ? GetClass()->GetName() : TEXT("?");   // 这里的名字是**运行时类名**（与文件里的类型名同源）
}

bool UHexCommand::FailFeed(const TCHAR* Why)
{
	UE_LOG(LogVariantStrategy, Warning, TEXT("[指令回放] t=%d sub=%d %s 喂不进去：%s"),
		Turn, SubTurn, *TypeName(), Why);
	return false;
}

AHexEntity* UHexCommand::EntityAt(UWorld* World, const FHexCoord& Coord)
{
	UHexMapSubsystem* MapSys = World ? World->GetSubsystem<UHexMapSubsystem>() : nullptr;
	return MapSys ? MapSys->GetEntityAt(Coord) : nullptr;
}

void HexCommandLog::Record(const UObject* WorldContext, UHexCommand* Command)
{
	if (!Command)
	{
		return;
	}

	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	UHexCommandRecorderSubsystem* Recorder = World ? World->GetSubsystem<UHexCommandRecorderSubsystem>() : nullptr;
	if (!Recorder)
	{
		return;   // 没有子系统（测试关卡 / 世界还没起）：静默跳过，玩法零影响
	}

	// 时间锚与驱动者由这里统一补：调用方只说"谁对谁做了什么"，少一个地方要传参，就少一个地方会传错。
	if (const UTurnSubsystem* TurnSys = World->GetSubsystem<UTurnSubsystem>())
	{
		Command->Turn = TurnSys->GetTurnCount();
		Command->SubTurn = TurnSys->GetSubTurnIndex();
	}
	if (const UHexActionLogSubsystem* LogSys = World->GetSubsystem<UHexActionLogSubsystem>())
	{
		Command->Driver = LogSys->GetDriverChain();
	}

	Recorder->Record(Command);
}
