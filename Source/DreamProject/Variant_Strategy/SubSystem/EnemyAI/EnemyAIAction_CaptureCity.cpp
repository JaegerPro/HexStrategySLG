// EnemyAIAction_CaptureCity.cpp - 攻城行动实现

#include "EnemyAIAction_CaptureCity.h"
#include "EnemyAIQueries.h"
#include "HexCity.h"     // AHexCity*（GetHexCoord）
#include "HexSoldier.h"  // AHexSoldier*（SetMission / CombatStance）

float UEnemyAIActionCaptureCity::Score(const FEnemyAITurn& T) const
{
	if (T.Ledger.Books <= 0)
	{
		return 0.f; // 没书了
	}
	if (!EnemyAI::FindWeakestReachableCity(T))
	{
		return 0.f; // 没有任何可达目标，不可行
	}
	// 有作战单位才值得（否则取到单位时必失败）；空闲兵+溢出城都算
	const int32 Idle = EnemyAI::CountIdleSoldiers(T);
	const int32 Overflow = EnemyAI::CountOverflowCities(T);
	if (Idle == 0 && Overflow == 0)
	{
		return 0.f;
	}
	return (100.f + Idle + Overflow) * T.World.Personality.W_Attack; // 兵力越多越该先打；再乘本阵营进攻权重
}

bool UEnemyAIActionCaptureCity::Execute(FEnemyAITurn& T)
{
	AHexCity* Target = EnemyAI::FindWeakestReachableCity(T);
	if (!Target)
	{
		return false;
	}
	AHexSoldier* S = EnemyAI::AcquireCombatUnit(T);
	if (!S)
	{
		return false; // 无兵可派
	}
	// 遭遇战：目标城周围 EngageRange 内有敌兵则先 Attack 清场，否则直接 Capture
	AHexSoldier* Defender = EnemyAI::FindHostileArmyNear(T, Target, T.Cfg.EngageRange);
	FHexMission Mission;
	if (Defender)
	{
		Mission.Type = EHexMissionType::Attack;
		Mission.TargetEntity = Defender;
	}
	else
	{
		Mission.Type = EHexMissionType::Capture;
		Mission.TargetEntity = Target;
	}
	S->SetMission(Mission);
	S->CombatStance = EHexCombatStance::Retreat; // 弱了自动撤
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   攻城：%s → %s %s（剩余书=%d）"),
		*S->GetName(), Defender ? TEXT("先清守军") : TEXT("占领"), *Target->GetName(), T.Ledger.Books);
	return true;
}
