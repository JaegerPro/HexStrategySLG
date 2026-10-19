// EnemyAIAction_CaptureCity.cpp - 攻城行动实现

#include "EnemyAIAction_CaptureCity.h"
#include "EnemyAISubsystem.h"   // Owner->GetPersonality（AI 自己的状态问拥有者）
#include "EnemyAIQueries.h"
#include "HexCity.h"     // AHexCity*（GetHexCoord）
#include "HexSoldier.h"  // AHexSoldier*（SetMission / CombatStance）

float UEnemyAIActionCaptureCity::Score() const
{
	if (Owner->Books() <= 0)
	{
		return 0.f; // 没书了
	}
	if (!EnemyAI::FindWeakestReachableCity(Owner))
	{
		return 0.f; // 没有任何可达目标，不可行
	}
	// 有作战单位才值得（否则取到单位时必失败）；空闲兵+溢出城都算
	const int32 Idle = EnemyAI::CountIdleSoldiers(Owner);
	const int32 Overflow = EnemyAI::CountOverflowCities(Owner);
	if (Idle == 0 && Overflow == 0)
	{
		return 0.f;
	}
	return (100.f + Idle + Overflow) * Owner->GetPersonality(Owner->GetFaction()).W_Attack; // 兵力越多越该先打；再乘本阵营进攻权重
}

bool UEnemyAIActionCaptureCity::Execute()
{
	AHexCity* Target = EnemyAI::FindWeakestReachableCity(Owner);
	if (!Target)
	{
		return false;
	}
	AHexSoldier* S = EnemyAI::AcquireCombatUnit(Owner);
	if (!S)
	{
		return false; // 无兵可派
	}
	// 遭遇战：目标城周围 EngageRange 内有敌兵则先 Attack 清场，否则直接 Capture
	AHexSoldier* Defender = EnemyAI::FindHostileArmyNear(Owner, Target, Owner->GetEngageRange(Owner->GetFaction()));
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
	S->SetCombatStance(EHexCombatStance::Retreat); // 弱了自动撤
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   攻城：%s → %s %s（剩余书=%d）"),
		*S->GetShortName(), Defender ? TEXT("先清守军") : TEXT("占领"), *Target->GetShortName(), Owner->Books());
	return true;
}
