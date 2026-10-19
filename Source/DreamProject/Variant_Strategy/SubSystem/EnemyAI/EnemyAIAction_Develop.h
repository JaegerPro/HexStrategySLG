// EnemyAIAction_Develop.h - 发展行动（原 TryDevelop/TryBuild 的行为逻辑）

#pragma once

#include "CoreMinimal.h"
#include "EnemyAIAction.h"
#include "EnemyAIAction_Develop.generated.h"

// 发展行动：造经济建筑（优先）或征兵（兜底）。
// 未达发展封顶(DevelopCap)且有未达标敌城才参与评分；攻击 exhausted 后由它接手。
UCLASS()
class UEnemyAIActionDevelop : public UEnemyAIAction
{
	GENERATED_BODY()

public:
	// 发展优先造的建筑（ini 段名 = 类名 [EnemyAIActionDevelop]）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	EBuildingType DevelopBuildingType = EBuildingType::Market;

	// 每类经济建筑每城上限
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 MaxDevelopBuildings = 2;

	// 每回合发展(建造+征兵)封顶次数
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 DevelopCap = 4;

	virtual float Score() const override;
	virtual bool Execute() override;

	// 换阵营/换回合时清空下面的盒子（子系统在每阵营开跑前调）
	virtual void ResetTurnState() override;

private:
	// 本回合自己的盒子（只有本 action 用）
	TSet<AHexCity*> BuiltCitiesThisTurn;   // 本回合已造过建筑的城（一城一回合最多 1 座）
	int32 DevelopCountThisTurn = 0;        // 本回合已发展次数（建造 + 征兵各算 1）

	// 实际发展封顶 = DevelopCap 按本阵营扩张欲调制。公式原在 BuildTurn；搬到参数身边，行为不变。
	int32 GetEffectiveDevelopCap() const;

	// 造经济建筑（断粮改 Farm，否则 DevelopBuildingType）；成功记账 + 扣书。
	// 原来住在 EnemyAIQueries —— 只有本行动调用，故搬回自己身上。
	bool TryBuild();
	// 对单座城做一次发展：选类型 → 选落点 → 建造。成功记账/扣书并返回 true（调用方换下一座城）
	bool TryBuildInCity(AHexCity* City, UBuildingSubsystem* BuildSys);

	// 给离前线最近且未达阈值的我方城征兵至阈值；成功扣书。
	// 同上：只有本行动调用，从 EnemyAIQueries 搬回。
	bool TryConscript();
	// 对单座城尝试一次征兵（先问可接单量，再受人力预算约束）。成功记账/扣书并返回 true
	bool TryConscriptInCity(AHexCity* City, int32 Line);
	// 下限征兵令并把结果打进日志；返回是否征到兵（成功扣 1 书）
	bool ConscriptCity(AHexCity* City, int32 Need, int32 Line, int32 Cap, bool bEmergency);
};
