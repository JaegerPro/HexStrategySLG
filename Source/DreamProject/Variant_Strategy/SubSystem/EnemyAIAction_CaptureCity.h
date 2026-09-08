// EnemyAIAction_CaptureCity.h - 进攻意图：攻城（占领最弱可达敌/中立城）

#pragma once

#include "CoreMinimal.h"
#include "EnemyAIAction.h"
#include "EnemyAIAction_CaptureCity.generated.h"

UCLASS(Blueprintable)
class UEnemyAIActionCaptureCity : public UEnemyAIAction
{
	GENERATED_BODY()

public:
	// 有书 + 有可达弱城 + 有作战单位(空闲兵或溢出城) → 高分；否则 0
	virtual float Score(const FEnemyAITurn& T) const override;

	// 取一支作战单位 → 去占最弱可达城（路上遇敌先清场）。成功占 1 书
	virtual bool Execute(FEnemyAITurn& T) override;
};
