// EnemyAIAction_Reinforce.cpp - 支援/防守行动实现

#include "EnemyAIAction_Reinforce.h"
#include "EnemyAIQueries.h"
#include "HexCity.h"          // AHexCity*（GetHexCoord）
#include "HexSoldier.h"       // AHexSoldier*（SetMission / CombatStance）
#include "HexMapSubsystem.h"  // UHexMapSubsystem（IsCellFree / GetEntityAt）
#include "HexMathLibrary.h"   // GetHexNeighbors

float UEnemyAIActionReinforce::Score(const FEnemyAITurn& T) const
{
	if (T.Ledger.Books <= 0)
	{
		return 0.f;
	}
	AHexCity* Threat = EnemyAI::FindThreatenedOwnCity(T, T.Cfg.DefendRange);
	if (!Threat)
	{
		return 0.f; // 老家无忧
	}
	// 有空闲敌兵直接回防；否则看能否从附近敌城紧急抽兵增援（允许低于阈值）。
	// 两者皆无则无兵可派，不参与评分（避免误判可行→执行失败被拉黑）。
	if (EnemyAI::CountIdleSoldiers(T) > 0 || EnemyAI::CountDraftableCities(T, Threat) > 0)
	{
		return 200.f * T.World.Personality.W_Defend; // 权重化：保守阵营更看重回防（老家被围优先）
	}
	return 0.f;
}

bool UEnemyAIActionReinforce::Execute(FEnemyAITurn& T)
{
	AHexCity* City = EnemyAI::FindThreatenedOwnCity(T, T.Cfg.DefendRange);
	if (!City)
	{
		return false;
	}
	// 紧急回防：允许从附近低于阈值的敌城抽兵，优先最近城（就近防守），被围城自身不抽
	AHexSoldier* S = EnemyAI::AcquireCombatUnit(T, /*bEmergency=*/true, City);
	if (!S)
	{
		return false;
	}

	const bool bCityFull = (City->MaxTroops > 0 && City->GetTroops() >= City->MaxTroops);

	if (!bCityFull)
	{
		// 城未满：并进城守军（兵不溢出）。
		FHexMission Mission;
		Mission.Type = EHexMissionType::EnterCity;
		Mission.TargetEntity = City;
		S->SetMission(Mission);
		S->CombatStance = EHexCombatStance::Retreat;
		UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   支援：%s → 回防并入 %s（剩余书=%d）"),
			*S->GetName(), *City->GetName(), T.Ledger.Books);
		return true;
	}

	// 城已满：不并入（并入会溢出销毁），改为城外列阵、主动接敌（军队互殴）。
	AHexSoldier* EnemyArmy = EnemyAI::FindHostileArmyNear(T, City, T.Cfg.EngageRange);
	if (EnemyArmy)
	{
		FHexMission Mission;
		Mission.Type = EHexMissionType::Attack;
		Mission.TargetEntity = EnemyArmy;
		S->SetMission(Mission);
		S->CombatStance = EHexCombatStance::FightToDeath;
		UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   支援：%s → 满员, 转城外列阵攻击 %s（剩余书=%d）"),
			*S->GetName(), *EnemyArmy->GetName(), T.Ledger.Books);
		return true;
	}

	// 附近无明确敌军部队（威胁来自敌方城池等）：移动到城外邻格列阵待命，进入射程即自动互殴。
	FHexCoord Standoff = City->GetHexCoord();
	bool bFoundStandoff = false;
	if (UHexMapSubsystem* Map = T.World.Map)
	{
		for (const FHexCoord& N : UHexMathLibrary::GetHexNeighbors(City->GetHexCoord()))
		{
			if (Map->IsCellFree(N) && !Map->GetEntityAt(N))
			{
				Standoff = N;
				bFoundStandoff = true;
				break;
			}
		}
	}
	if (bFoundStandoff)
	{
		FHexMission Mission;
		Mission.Type = EHexMissionType::MoveTo;
		Mission.TargetCoord = Standoff;
		S->SetMission(Mission);
	}
	S->CombatStance = EHexCombatStance::FightToDeath;
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   支援：%s → 满员, 城外列阵待命 %s（剩余书=%d）"),
		*S->GetName(), *City->GetName(), T.Ledger.Books);
	return true;
}
