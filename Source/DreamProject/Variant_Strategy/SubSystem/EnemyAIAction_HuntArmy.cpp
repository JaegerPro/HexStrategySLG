// EnemyAIAction_HuntArmy.cpp - 攻军行动实现

#include "EnemyAIAction_HuntArmy.h"
#include "EnemyAIQueries.h"
#include "HexSoldier.h"  // AHexSoldier*（SetMission / CombatStance / IsDead）

float UEnemyAIActionHuntArmy::Score(const FEnemyAITurn& T) const
{
	if (T.Ledger.Books <= 0)
	{
		return 0.f;
	}
	if (!EnemyAI::FindHostileArmyNearOurCities(T, T.Cfg.HuntRange))
	{
		return 0.f; // 边境无猎物
	}
	const int32 Idle = EnemyAI::CountIdleSoldiers(T);
	const int32 Overflow = EnemyAI::CountOverflowCities(T);
	if (Idle == 0 && Overflow == 0)
	{
		return 0.f;
	}
	// 低于攻城常态分(100+)，使"有弱城可占"时优先占城；仅在边境有兵且无明显占城机会时猎兵
	return (60.f + Idle + Overflow) * T.World.Personality.W_Attack;
}

bool UEnemyAIActionHuntArmy::Execute(FEnemyAITurn& T)
{
	AHexSoldier* H = EnemyAI::FindHostileArmyNearOurCities(T, T.Cfg.HuntRange);
	if (!H)
	{
		return false;
	}
	AHexSoldier* S = EnemyAI::AcquireCombatUnit(T);
	if (!S)
	{
		return false;
	}
	FHexMission Mission;
	Mission.Type = EHexMissionType::Attack; // 直接打这支敌兵（遭遇战）
	Mission.TargetEntity = H;
	S->SetMission(Mission);
	S->CombatStance = EHexCombatStance::Retreat;
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   攻军：%s → 猎杀 %s（剩余书=%d）"),
		*S->GetName(), *H->GetName(), T.Ledger.Books);
	return true;
}
