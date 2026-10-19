// EnemyAIAction_Reinforce.h - 支援/防守：我方城池受威胁时调兵回防（进军入城增援）

#pragma once

#include "CoreMinimal.h"
#include "EnemyAIAction.h"
#include "EnemyAIAction_Reinforce.generated.h"

UCLASS(Blueprintable)
class UEnemyAIActionReinforce : public UEnemyAIAction
{
	GENERATED_BODY()

public:
	// 有书 + 存在 DefendRange 内受威胁的己城 + 有作战单位 → 高分（高于攻城，老家告急优先保命）
	virtual float Score() const override;

	// 取单位 → 进军入城增援最薄弱的受威胁己城。成功占 1 书
	virtual bool Execute() override;

private:
	// 按"城满没满 / 附近有没有敌军部队"选一种落点安排；返回 true = 任务已下达（占 1 书）
	bool JoinCity(AHexSoldier* S, AHexCity* City);            // 城未满：并入守军（兵不溢出）
	bool AttackArmy(AHexSoldier* S, AHexSoldier* EnemyArmy);  // 城已满 + 附近有敌军团：城外列阵攻击
	bool StandoffNearCity(AHexSoldier* S, AHexCity* City);    // 城已满 + 无敌军：城外邻格列阵待命
};
