// HexCommandOrder.h - 下令：对部队下任务（含路线草稿与军队策略）
//
// 这一族的分工：信封在父类（HexCommand.h），字段与"怎么喂回"都在本文件 —— 本文件就是"下令"的全部知识。

#pragma once

#include "HexCommand.h"
#include "HexSoldier.h"          // EHexMissionType / FHexArmyPolicy / AHexSoldier
#include "HexGridManager.h"      // EBuildingType
#include "HexCommandOrder.generated.h"

UCLASS()
class UHexCommandOrder : public UHexCommand
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EHexMissionType MissionType = EHexMissionType::Idle;

	// ★记录的是**解析后**的目标格：带实体目标的任务（攻击/占领/进城）里 Mission.TargetCoord 是空的（留在 (0,0)），
	//   真正的目标位置在实体身上。直接记原始字段会写出"目标=(0,0)"这种假坐标，回放会去找错地方。
	UPROPERTY()
	FHexCoord TargetCoord;

	UPROPERTY()
	FString TargetName;                       // 目标实体名（诊断；回放不依赖它）

	UPROPERTY()
	EBuildingType BuildType = EBuildingType::None;   // 带建造的任务：建什么

	UPROPERTY()
	TArray<FHexCoord> Waypoints;              // 下单时的整组中转点草稿

	// 军队策略：不随命令落盘的话，重放局会退回默认策略，与原局不是同一局（2026-09-17 的教训）。
	UPROPERTY()
	FHexArmyPolicy Policy;

	virtual bool Execute(UWorld* World) override;
};
