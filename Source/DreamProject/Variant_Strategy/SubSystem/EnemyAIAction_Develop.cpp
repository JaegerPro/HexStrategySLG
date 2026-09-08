// EnemyAIAction_Develop.cpp - 发展行动实现

#include "EnemyAIAction_Develop.h"
#include "EnemyAIQueries.h"

float UEnemyAIActionDevelop::Score(const FEnemyAITurn& T) const
{
// 只读评估：有书 + 未超发展封顶 + 存在未达阈值敌城 → 参与评分；否则 0
if (T.Ledger.Books <= 0)
{
	return 0.f;
}
if (T.Ledger.DevelopCount >= T.Cfg.DevelopCap)
{
	return 0.f;
}
if (EnemyAI::CountBelowThresholdCities(T) == 0)
{
	return 0.f;
}
// 评估标准因阵营而异：发展权重高(扩张型)的阵营更爱建造，权重低的阵营更倾向去进攻/防守。
return 50.f * T.World.Personality.W_Develop;
}

bool UEnemyAIActionDevelop::Execute(FEnemyAITurn& T)
{
	// 先造经济建筑加速征兵；造不了（已够/无空地/没钱/未配置）再走征兵兜底
	if (EnemyAI::TryBuild(T) || EnemyAI::TryConscript(T))
	{
		T.Ledger.DevelopCount++;
		return true;
	}
	return false;
}
