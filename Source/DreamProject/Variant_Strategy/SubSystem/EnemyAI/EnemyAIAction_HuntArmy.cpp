// EnemyAIAction_HuntArmy.cpp - 攻军行动实现

#include "EnemyAIAction_HuntArmy.h"
#include "EnemyAISubsystem.h"   // Owner->GetPersonality（AI 自己的状态问拥有者）
#include "EnemyAIQueries.h"
#include "HexSoldier.h"  // AHexSoldier*（SetMission / CombatStance / IsDead）
#include "HexCity.h"          // AHexCity*（取坐标算距离）
#include "HexMapSubsystem.h"  // UHexMapSubsystem::GetCitiesOfFaction
#include "HexMathLibrary.h"   // UHexMathLibrary::HexDistance

namespace
{
	// 我方城池 Range 内最近的"值得追"的敌兵（到最近一座我城的距离 ≤ Range）。
	// 只被攻军行动用 → 从 EnemyAIQueries 搬进来（原 EnemyAI::FindHostileArmyNearOurCities）。
	AHexSoldier* FindHostileArmyNearOurCities(const UEnemyAISubsystem* Owner, int32 Range)
	{
		if (!Owner->GetMap() || Range < 0)
		{
			return nullptr;
		}
		TArray<AHexSoldier*> Candidates;
		EnemyAI::CollectHostileSoldiers(Owner, Candidates);

		AHexSoldier* Best = nullptr;
		int32 BestDist = MAX_int32;
		for (AHexSoldier* H : Candidates)
		{
			if (!EnemyAI::IsHuntableEnemy(H))
			{
				continue;
			}
			// 离任意我方城池的距离（取最近的那座我城）
			int32 DistToUs = MAX_int32;
			for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
			{
				if (C)
				{
					DistToUs = FMath::Min(DistToUs, UHexMathLibrary::HexDistance(C->GetHexCoord(), H->GetHexCoord()));
				}
			}
			if (DistToUs <= Range && DistToUs < BestDist)
			{
				BestDist = DistToUs;
				Best = H;
			}
		}
		return Best;
	}
} // namespace

int32 UEnemyAIActionHuntArmy::GetEffectiveRange() const
{
	// 与原 BuildTurn 里那行完全一致：RoundToInt(HuntRange × (0.5 + 1.0×Aggression))
	return FMath::RoundToInt(HuntRange * (0.5f + 1.0f * Owner->GetPersonality(Owner->GetFaction()).Aggression));
}

float UEnemyAIActionHuntArmy::Score() const
{
	if (Owner->Books() <= 0)
	{
		return 0.f;
	}
	if (!FindHostileArmyNearOurCities(Owner, GetEffectiveRange()))
	{
		return 0.f; // 边境无猎物
	}
	const int32 Idle = EnemyAI::CountIdleSoldiers(Owner);
	const int32 Overflow = EnemyAI::CountOverflowCities(Owner);
	if (Idle == 0 && Overflow == 0)
	{
		return 0.f;
	}
	// 低于攻城常态分(100+)，使"有弱城可占"时优先占城；仅在边境有兵且无明显占城机会时猎兵
	return (60.f + Idle + Overflow) * Owner->GetPersonality(Owner->GetFaction()).W_Attack;
}

bool UEnemyAIActionHuntArmy::Execute()
{
	AHexSoldier* H = FindHostileArmyNearOurCities(Owner, GetEffectiveRange());
	if (!H)
	{
		return false;
	}
	AHexSoldier* S = EnemyAI::AcquireCombatUnit(Owner);
	if (!S)
	{
		return false;
	}
	FHexMission Mission;
	Mission.Type = EHexMissionType::Attack; // 直接打这支敌兵（遭遇战）
	Mission.TargetEntity = H;
	S->SetMission(Mission);
	S->SetCombatStance(EHexCombatStance::Retreat);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   攻军：%s → 猎杀 %s（剩余书=%d）"),
		*S->GetShortName(), *H->GetShortName(), Owner->Books());
	return true;
}
