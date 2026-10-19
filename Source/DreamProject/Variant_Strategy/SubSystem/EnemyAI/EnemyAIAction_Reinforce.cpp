// EnemyAIAction_Reinforce.cpp - 支援/防守行动实现

#include "EnemyAIAction_Reinforce.h"
#include "EnemyAISubsystem.h"   // Owner->GetPersonality（AI 自己的状态问拥有者）
#include "EnemyAIQueries.h"
#include "HexCity.h"          // AHexCity*（GetHexCoord）
#include "HexSoldier.h"       // AHexSoldier*（SetMission / CombatStance）
#include "HexMapSubsystem.h"  // UHexMapSubsystem（IsCellFree / GetEntityAt）
#include "HexMathLibrary.h"   // GetHexNeighbors

namespace
{
	// 紧急增援可用：自身有兵可抽(超出紧急底线且 >= MinLaunchForce)的我方城池数。
	// 只被支援行动用 → 从 EnemyAIQueries 搬进来（原 EnemyAI::CountDraftableCities）。
	int32 CountDraftableCities(const UEnemyAISubsystem* Owner, const AHexCity* Exclude = nullptr)
	{
		if (!Owner->GetMap())
		{
			return 0;
		}
		const int32 Line = EnemyAI::GetEffectiveAttackLine(Owner);
		const int32 Keep = FMath::Max(Owner->BaseParams.EmergencyMinKeep,
			FMath::FloorToInt(static_cast<float>(Line) * Owner->GetEmergencyReserveFraction(Owner->GetFaction())));
		int32 N = 0;
		for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
		{
			if (!C || C == Exclude)
			{
				continue;
			}
			// 自身守军超出紧急底线、且够一支最小出击兵力 → 可作为紧急增援来源
			if (C->GetTroops() - Keep >= Owner->BaseParams.MinLaunchForce)
			{
				N++;
			}
		}
		return N;
	}
} // namespace

float UEnemyAIActionReinforce::Score() const
{
	if (Owner->Books() <= 0)
	{
		return 0.f;
	}
	AHexCity* Threat = EnemyAI::FindThreatenedOwnCity(Owner, Owner->GetDefendRange(Owner->GetFaction()));
	if (!Threat)
	{
		return 0.f; // 老家无忧
	}
	// 有空闲敌兵直接回防；否则看能否从附近敌城紧急抽兵增援（允许低于阈值）。
	// 两者皆无则无兵可派，不参与评分（避免误判可行→执行失败被拉黑）。
	if (EnemyAI::CountIdleSoldiers(Owner) > 0 || CountDraftableCities(Owner, Threat) > 0)
	{
		return 200.f * Owner->GetPersonality(Owner->GetFaction()).W_Defend; // 权重化：保守阵营更看重回防（老家被围优先）
	}
	return 0.f;
}

bool UEnemyAIActionReinforce::Execute()
{
	AHexCity* City = EnemyAI::FindThreatenedOwnCity(Owner, Owner->GetDefendRange(Owner->GetFaction()));
	if (!City)
	{
		return false;
	}
	// 紧急回防：允许从附近低于阈值的敌城抽兵，优先最近城（就近防守），被围城自身不抽
	AHexSoldier* S = EnemyAI::AcquireCombatUnit(Owner, /*bEmergency=*/true, City);
	if (!S)
	{
		return false;
	}

	// 先解围：城边有敌军（攻城部队）就直接打 —— 支援第一优先级是打掉围城的兵，不是进城坐着。
	// 顺序要紧：以前"城未满 → 直接 JoinCity"先返回，援军从不看附近的攻城部队（2026-10-19 修正）。
	const int32 Engage = Owner->GetEngageRange(Owner->GetFaction());
	if (AHexSoldier* EnemyArmy = EnemyAI::FindHostileArmyNear(Owner, City, Engage))
	{
		return AttackArmy(S, EnemyArmy);
	}

	// 附近无敌军：城未满 → 并入守军（兵不溢出）；城满 → 城外列阵待命
	if (City->MaxTroops <= 0 || City->GetTroops() < City->MaxTroops)
	{
		return JoinCity(S, City);
	}
	return StandoffNearCity(S, City);
}

bool UEnemyAIActionReinforce::JoinCity(AHexSoldier* S, AHexCity* City)
{
	FHexMission Mission;
	Mission.Type = EHexMissionType::EnterCity;
	Mission.TargetEntity = City;
	S->SetMission(Mission);
	S->SetCombatStance(EHexCombatStance::Retreat);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   支援：%s → 回防并入 %s（剩余书=%d）"),
		*S->GetShortName(), *City->GetShortName(), Owner->Books());
	return true;
}

bool UEnemyAIActionReinforce::AttackArmy(AHexSoldier* S, AHexSoldier* EnemyArmy)
{
	FHexMission Mission;
	Mission.Type = EHexMissionType::Attack;
	Mission.TargetEntity = EnemyArmy;
	S->SetMission(Mission);
	S->SetCombatStance(EHexCombatStance::FightToDeath);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   支援：%s → 满员, 转城外列阵攻击 %s（剩余书=%d）"),
		*S->GetShortName(), *EnemyArmy->GetShortName(), Owner->Books());
	return true;
}

bool UEnemyAIActionReinforce::StandoffNearCity(AHexSoldier* S, AHexCity* City)
{
	// 附近无明确敌军部队（威胁来自敌方城池等）：移到城外邻格列阵待命，进入射程即自动互殴；
	// 找不到空格就只站着不动（仍切成死战）。
	FHexCoord Standoff = City->GetHexCoord();
	bool bFoundStandoff = false;
	if (UHexMapSubsystem* Map = Owner->GetMap())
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
	S->SetCombatStance(EHexCombatStance::FightToDeath);
	// 列阵待命时也要接敌：SetCombatStance 只管"撤不撤"(OnWeak)，遇敌决策默认 MarchAvoid ——
	// 不改这一项，援军到站后只会站着看敌人攻城。
	S->SetOrderMode(EHexOrderMode::Engage);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   支援：%s → 满员, 城外列阵待命 %s（剩余书=%d）"),
		*S->GetShortName(), *City->GetShortName(), Owner->Books());
	return true;
}
