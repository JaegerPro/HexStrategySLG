// HexCommandSetPolicy.cpp - 策略的"喂回"：交还给唯一写口 AHexSoldier::ApplyPolicy。

#include "HexCommandSetPolicy.h"

bool UHexCommandSetPolicy::Execute(UWorld* World)
{
	// 身份仍是"坐标"：录制时是坐标，回放时按坐标找回同一个人（池化会让 Actor 名字不稳定）。
	// Cast<AHexSoldier>：策略是军队的概念，格子上的城/建筑没有这个字段。
	AHexSoldier* Soldier = Cast<AHexSoldier>(EntityAt(World, ActorCoord));
	if (!Soldier)
	{
		return FailFeed(TEXT("策略：该格上没有士兵（地图状态已不同）"));
	}

	Soldier->ApplyPolicy(Policy);
	return true;
}
