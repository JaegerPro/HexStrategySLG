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
	// 攻军搜索半径基准（只本行动用；编辑器在"行动集(Actions)"里调）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 HuntRange = 8;

	// 有书 + 我方城池 HuntRange 内有敌兵 + 有作战单位 → 分(低于攻城，避免抢着去占城时还分兵猎兵)
	virtual float Score() const override;

	// 取单位 → Attack 那支敌兵（遭遇战清场）。成功占 1 书
	virtual bool Execute() override;

private:
	// 实际搜索半径 = HuntRange 按本阵营激进程度调制
	int32 GetEffectiveRange() const;
};
