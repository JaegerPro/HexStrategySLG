// HexCommandOrder.cpp - 下令的"喂回"：把参数交还给 AHexSoldier::SetMission

#include "HexCommandOrder.h"

#include "MissionRule.h"         // GetMissionRule(类型).HasEntityTarget()
#include "HexCity.h"             // 目标实体可能是城（诊断用）

bool UHexCommandOrder::Execute(UWorld* World)
{
	AHexSoldier* Soldier = Cast<AHexSoldier>(EntityAt(World, ActorCoord));
	if (!Soldier)
	{
		return FailFeed(TEXT("该格没有部队（录制时的身份靠 坐标+阵营 找回）"));
	}

	// 路线：录制时是"逐个加中转点 → 下令"，这里照做（AddPathPoint 内部走 A*，确定性同源）
	for (const FHexCoord& WP : Waypoints)
	{
		Soldier->AddPathPoint(WP);
	}

	FHexMission Mission;
	Mission.Type = MissionType;
	Mission.TargetCoord = TargetCoord;
	Mission.BuildType = BuildType;
	Mission.Policy = Policy;

	// 带实体目标的任务：录制时把"目标实体的坐标"写进了 target，这里反查回实体。
	// 哪些类型算"实体型"由规则回答（MoveTo/Construct 的目标是格子，反查会误绑到恰好在那一格的单位）。
	if (GetMissionRule(MissionType).HasEntityTarget())
	{
		Mission.TargetEntity = EntityAt(World, TargetCoord);
		if (!Mission.TargetEntity)
		{
			return FailFeed(TEXT("目标实体不在目标格上（地图状态已不同）"));
		}
	}

	Soldier->SetMission(Mission);
	return true;
}
