// HexCommandOccupyRegion.cpp - 喂回：交还给唯一收口 AHexSoldier::OccupyRegion（与其它指令同规矩）。

#include "HexCommandOccupyRegion.h"

bool UHexCommandOccupyRegion::Execute(UWorld* World)
{
	// 身份仍是"坐标"：录制时是坐标，回放时按坐标找回同一个人（池化会让 Actor 名字不稳定）。
	AHexSoldier* Soldier = Cast<AHexSoldier>(EntityAt(World, ActorCoord));
	if (!Soldier)
	{
		return FailFeed(TEXT("占领区域：该格上没有士兵（地图状态已不同）"));
	}

	// 交给收口：它自己会再校验一次（是否站在该区域内 / 是否真有变化）。
	// 领域原因被拒（比如区域已经全是我方）不算"喂不进去" —— 与 SetPolicy 同一个口径：
	// 这一层只保证"这道令确实交到了它的处理者手里"。
	Soldier->OccupyRegion(RegionId);
	return true;
}
