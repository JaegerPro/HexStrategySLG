#include "HexOperationLog.h"

#include "TurnSubsystem.h"          // T/S 时间戳
#include "HexActionLogSubsystem.h"  // 取驱动链（GetDriverChain）
#include "HexEntity.h"              // AHexEntity::Info.OwnerFaction
#include "VariantStrategyLog.h"     // LogVariantStrategy

namespace HexOperationLog
{
	void Record(const UObject* WorldContext, EHexFaction Faction, const FString& Operation, const FString& Detail)
	{
		UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;

		// 时间戳：T 大回合 / S 小回合。拿不到 World 时记 -1（不该发生，但别让 debug 日志本身出岔子）。
		int32 Turn = -1;
		int32 SubTurn = -1;
		FString Driver = TEXT("-");

		if (World)
		{
			if (const UTurnSubsystem* TurnSys = World->GetSubsystem<UTurnSubsystem>())
			{
				Turn = TurnSys->GetTurnCount();
				SubTurn = TurnSys->GetSubTurnIndex();
			}

			// 驱动链：取「军队行动谱」当前生效的驱动上下文。
			// 注意埋点必须写在驱动作用域【内】（例如 AI 那边的 FScopedActionDriver），
			// 出了作用域这里就只剩 "-"，谱里就分不清是谁驱动的了。
			if (const UHexActionLogSubsystem* ActionLog = World->GetSubsystem<UHexActionLogSubsystem>())
			{
				Driver = ActionLog->GetDriverChain();
			}
		}

		UE_LOG(LogVariantStrategy, Log,
			TEXT("[操作谱] T%d/S%d 阵营%s %s | %s | 驱动=%s"),
			Turn,
			SubTurn,
			*UEnum::GetValueAsString(Faction),
			*Operation,
			Detail.IsEmpty() ? TEXT("-") : *Detail,
			*Driver);
	}

	void RecordFrom(const UObject* WorldContext, const AHexEntity* Actor, const FString& Operation, const FString& Detail)
	{
		Record(WorldContext, Actor ? Actor->Info.OwnerFaction : EHexFaction::None, Operation, Detail);
	}
}
