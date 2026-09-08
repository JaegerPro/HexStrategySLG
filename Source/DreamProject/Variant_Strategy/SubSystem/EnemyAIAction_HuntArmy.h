// EnemyAIAction_HuntArmy.h - 进攻意图：攻军（猎杀逼近我方边境的敌兵，非占城）

#pragma once

#include "CoreMinimal.h"
#include "EnemyAIAction.h"
#include "EnemyAIAction_HuntArmy.generated.h"

UCLASS(Blueprintable)
class UEnemyAIActionHuntArmy : public UEnemyAIAction
{
	GENERATED_BODY()

public:
	// 有书 + 我方城池 HuntRange 内有敌兵 + 有作战单位 → 分(低于攻城，避免抢着去占城时还分兵猎兵)
	virtual float Score(const FEnemyAITurn& T) const override;

	// 取单位 → Attack 那支敌兵（遭遇战清场）。成功占 1 书
	virtual bool Execute(FEnemyAITurn& T) override;
};
