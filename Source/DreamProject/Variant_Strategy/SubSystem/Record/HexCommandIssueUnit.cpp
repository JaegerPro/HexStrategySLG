// HexCommandIssueUnit.cpp - 出兵的"喂回"：交还给 AHexCity::IssueUnit

#include "HexCommandIssueUnit.h"

#include "HexCity.h"
#include "VariantStrategyLog.h"

bool UHexCommandIssueUnit::Execute(UWorld* World)
{
	AHexCity* City = Cast<AHexCity>(EntityAt(World, ActorCoord));
	if (!City)
	{
		return FailFeed(TEXT("该格没有城池"));
	}
	// 兵种也从文件喂回：空（旧谱 / 录的时候没记）→ 用默认兵种（近战）。
	// 认不出的名字同样退默认（EnumFromName 的既定语义），只记一条 Warning 留痕。
	EHexSoldierType Type = EHexSoldierType::Melee;
	if (!SoldierType.IsEmpty())
	{
		Type = HexCommandLog::EnumFromName<EHexSoldierType>(SoldierType, EHexSoldierType::Melee);
		if (HexCommandLog::EnumName(Type) != SoldierType)
		{
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[指令谱] 出兵兵种 '%s' 认不出（按近战喂回，本次重演可能与录制不一致）"), *SoldierType);
		}
	}

	// 四个参数都来自文件（粮、金、兵种是调用方传的，不是城自己决定的）
	AHexSoldier* Spawned = City->IssueUnit(Amount, CostFood, CostGold, Type);
	return Spawned != nullptr ? true : FailFeed(TEXT("出兵失败（守军/钱粮/相邻空格不足）"));
}
