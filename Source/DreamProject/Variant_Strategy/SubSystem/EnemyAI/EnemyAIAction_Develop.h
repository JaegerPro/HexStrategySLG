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
	virtual float Score(const FEnemyAITurn& T) const override;
	virtual bool Execute(FEnemyAITurn& T) override;
};
