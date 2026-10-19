// HexCommandIssueUnit.h - 出兵：哪座城、出多少、花多少、落在哪一格

#pragma once

#include "HexCommand.h"
#include "HexCommandIssueUnit.generated.h"

UCLASS()
class UHexCommandIssueUnit : public UHexCommand
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FHexCoord SpawnAt;                        // 新兵落点

	UPROPERTY()
	FString SoldierName;                      // 新兵名（诊断）

	// 兵种（EHexSoldierType 的**短名**，如 "Ranged"）。空 = 未记录（旧谱）→ 喂回时用默认兵种。
	// 【2026-10-15 加】IssueUnit 新增了"按次指定兵种"的能力，回放必须把这档原样喂回去，
	// 否则 AI 出的远程兵在重演时变成近战兵 —— 同一份指令重演出另一局。
	// 存**类型名**而不是类路径：蓝图类改名 / 挪目录不作废旧谱（路径会）。
	UPROPERTY()
	FString SoldierType;

	UPROPERTY()
	int32 Amount = 0;

	// 消耗按资源拆开记：出兵会同时扣粮与金（都是**调用方传入**的），只记一样，回放就喂不出原参数。
	UPROPERTY()
	int32 CostFood = 0;

	UPROPERTY()
	int32 CostGold = 0;

	virtual bool Execute(UWorld* World) override;
};
