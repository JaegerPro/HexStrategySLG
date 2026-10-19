// EnemyAIAction_Diplomacy.cpp - 外交行动实现（结盟请求 / 考虑结盟 / 宣战）

#include "EnemyAIAction_Diplomacy.h"
#include "EnemyAISubsystem.h"   // Owner->GetPersonality（AI 自己的状态问拥有者）
#include "DiplomacySubsystem.h"  // UDiplomacySubsystem（结盟提议 / 接受 / 拒绝 / 敌对判定）
#include "HexMapSubsystem.h"     // UHexMapSubsystem（按阵营枚举城 / 兵）
#include "HexCity.h"             // AHexCity*（GetTroops）

namespace
{
	// 某阵营总战力（城守军 + 散兵数），外交权衡的粗略代理。
	int32 GetFactionPower(const UEnemyAISubsystem* Owner, EHexFaction F)
	{
		int32 Power = 0;
		if (UHexMapSubsystem* Map = Owner->GetMap())
		{
			for (AHexCity* C : Map->GetCitiesOfFaction(F))
			{
				if (C) Power += C->GetTroops();
			}
			Power += Map->GetSoldiersOfFaction(F).Num();
		}
		return Power;
	}

	// 某阵营是否还在场上（有城或散兵），团灭则不再作为外交目标。
	bool IsFactionAlive(const UEnemyAISubsystem* Owner, EHexFaction F)
	{
		if (F == EHexFaction::None || F == EHexFaction::Neutral) return false;
		if (UHexMapSubsystem* Map = Owner->GetMap())
		{
			if (Map->GetCitiesOfFaction(F).Num() > 0) return true;
			if (Map->GetSoldiersOfFaction(F).Num() > 0) return true;
		}
		return false;
	}

	// 枚举所有"非自身 / 非中立 / 非无效"的其它阵营（含玩家）。
	TArray<EHexFaction> GetOtherFactions(EHexFaction Self)
	{
		TArray<EHexFaction> Result;
		for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
		{
			const EHexFaction F = static_cast<EHexFaction>(i);
			if (F == EHexFaction::None || F == EHexFaction::Neutral || F == Self)
			{
				continue;
			}
			Result.Add(F);
		}
		return Result;
	}

	// 统计某阵营当前敌对阵营数（Dip 调用方已保证非空）。
	int32 CountHostile(const UEnemyAISubsystem* Owner, EHexFaction Self)
	{
		int32 N = 0;
		for (EHexFaction F : GetOtherFactions(Self))
		{
			if (Owner->GetDip()->IsHostileFaction(Self, F)) ++N;
		}
		return N;
	}

	// 在敌对且未结盟、无待决提议的阵营中挑最弱的一个（无则 None）。
	EHexFaction FindWeakestHostileToPropose(const UEnemyAISubsystem* Owner)
	{
		UDiplomacySubsystem* Dip = Owner->GetDip();
		EHexFaction Weakest = EHexFaction::None;
		int32 WeakestPower = TNumericLimits<int32>::Max();
		for (EHexFaction F : GetOtherFactions(Owner->GetFaction()))
		{
			if (!IsFactionAlive(Owner, F)) continue;          // 团灭阵营不列入结盟目标
			if (!Dip->IsHostileFaction(Owner->GetFaction(), F)) continue;
			if (Dip->AreAllied(Owner->GetFaction(), F)) continue;
			if (Dip->HasPendingAllyProposal(Owner->GetFaction(), F)) continue;
			const int32 P = GetFactionPower(Owner, F);
			if (P < WeakestPower) { WeakestPower = P; Weakest = F; }
		}
		return Weakest;
	}
}

// ——— 结盟（发起方：发出请求）———
float UEnemyAIActionAlly::Score() const
{
	if (Owner->Books() <= 0) return 0.f;
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return 0.f;

	// 已有待决结盟请求则不再发起（每阵营同一时刻至多 1 个在途请求）
	for (EHexFaction F : GetOtherFactions(Owner->GetFaction()))
	{
		if (Dip->HasPendingAllyProposal(Owner->GetFaction(), F)) return 0.f;
	}
	// 已有盟友也不再求盟（维持"一友"行为，避免全员和平）
	for (EHexFaction F : GetOtherFactions(Owner->GetFaction()))
	{
		if (Dip->AreAllied(Owner->GetFaction(), F)) return 0.f;
	}

	if (CountHostile(Owner, Owner->GetFaction()) < MinHostileFronts) return 0.f;
	if (FindWeakestHostileToPropose(Owner) == EHexFaction::None) return 0.f;
	return AllianceScore * Owner->GetPersonality(Owner->GetFaction()).W_Diplomacy;
}

bool UEnemyAIActionAlly::Execute()
{
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return false;
	const EHexFaction Target = FindWeakestHostileToPropose(Owner);
	if (Target == EHexFaction::None) return false;
	// 收件箱去重 / 冷却中 → 本次无动作，返回 false 让总指挥把它标 exhausted，避免每帧重发刷屏。
	if (Dip->HasPendingAllyProposal(Owner->GetFaction(), Target)) return false;
	if (Dip->IsInAllyCooldown(Owner->GetFaction(), Target)) return false;
	Dip->ProposeAlly(Owner->GetFaction(), Target);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   外交：阵营%d 向阵营%d 发出结盟请求（剩余书=%d）"),
		static_cast<int32>(Owner->GetFaction()), static_cast<int32>(Target), Owner->Books());
	// 每阵营每回合至多一次提议：返回 false 标 exhausted，不占命令书、也不每帧重发。
	return false;
}

// ——— 考虑结盟（接收方：应答）———
float UEnemyAIActionConsiderAlliance::Score() const
{
	if (Owner->Books() <= 0) return 0.f;
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return 0.f;
	if (Dip->GetProposalsTo(Owner->GetFaction()).Num() == 0) return 0.f;
	return ConsiderScore * Owner->GetPersonality(Owner->GetFaction()).W_Diplomacy;
}

bool UEnemyAIActionConsiderAlliance::Execute()
{
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return false;
	TArray<FDiplomacyProposal> Mine = Dip->GetProposalsTo(Owner->GetFaction());
	if (Mine.Num() == 0) return false;

	const int32 SelfPower = GetFactionPower(Owner, Owner->GetFaction());
	const int32 Hostile = CountHostile(Owner, Owner->GetFaction());

	for (const FDiplomacyProposal& P : Mine)
	{
		if (!IsFactionAlive(Owner, P.From)) continue;   // 提议方已团灭，忽略该提议
		const int32 FP = GetFactionPower(Owner, P.From);
		// 接受条件：提议方不比我方强太多（防被吞），且我方确有至少 MinHostileFrontsToAccept 条敌对前线（结盟能减压）。
		const bool bAccept = (FP <= SelfPower * AcceptStrengthFactor) && (Hostile >= MinHostileFrontsToAccept);
		if (bAccept)
		{
			Dip->AcceptAlly(P.From, Owner->GetFaction());
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   外交：阵营%d 接受阵营%d 的结盟请求（剩余书=%d）"),
				static_cast<int32>(Owner->GetFaction()), static_cast<int32>(P.From), Owner->Books());
		}
		else
		{
			Dip->RejectAlly(P.From, Owner->GetFaction());
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   外交：阵营%d 拒绝阵营%d 的结盟请求（剩余书=%d）"),
				static_cast<int32>(Owner->GetFaction()), static_cast<int32>(P.From), Owner->Books());
		}
	}
	// 本回合已把收件箱里的提议处理完，返回 false 标 exhausted（不占命令书），避免下帧又来一遍。
	return false;
}

// ——— 宣战（背刺 / 扩张）———
float UEnemyAIActionDeclareWar::Score() const
{
	if (Owner->Books() <= 0) return 0.f;
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return 0.f;

	const int32 SelfPower = GetFactionPower(Owner, Owner->GetFaction());
	for (EHexFaction F : GetOtherFactions(Owner->GetFaction()))
	{
		// 只对"尚未交战"的阵营宣战：含中立弱邻（扩张）与盟友（背刺）。
		// 已结盟且处于冷却期的暂不打；关系变更冷却期也暂不打（与 SetWar 源头拦截同步，避免 action bypass CD）。
		if (Dip->AreAtWar(Owner->GetFaction(), F)) continue;
		if (Dip->IsInAllyCooldown(Owner->GetFaction(), F)) continue;
		if (Dip->IsInRelationCooldown(Owner->GetFaction(), F)) continue;
		if (!IsFactionAlive(Owner, F)) continue;          // 团灭阵营不宣战
		const int32 FP = GetFactionPower(Owner, F);
		// 需有兵力优势才动手（压制弱邻或背刺盟友都适用）。
		if (SelfPower >= FMath::Max(1, FP) * BetrayAdvantage) return WarScore * Owner->GetPersonality(Owner->GetFaction()).W_Attack;
	}
	return 0.f;
}

bool UEnemyAIActionDeclareWar::Execute()
{
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return false;
	const int32 SelfPower = GetFactionPower(Owner, Owner->GetFaction());
	EHexFaction Target = EHexFaction::None;
	int32 BestAdv = 0;
	for (EHexFaction F : GetOtherFactions(Owner->GetFaction()))
	{
		// 同 Score：只对尚未交战、非冷却的阵营宣战（中立扩张 + 盟友背刺）。
		if (Dip->AreAtWar(Owner->GetFaction(), F)) continue;
		if (Dip->IsInAllyCooldown(Owner->GetFaction(), F)) continue;
		if (Dip->IsInRelationCooldown(Owner->GetFaction(), F)) continue;
		if (!IsFactionAlive(Owner, F)) continue;          // 团灭阵营不宣战
		const int32 FP = GetFactionPower(Owner, F);
		const int32 Adv = SelfPower - FP;
		if (SelfPower >= FMath::Max(1, FP) * BetrayAdvantage && Adv > BestAdv)
		{
			BestAdv = Adv; Target = F;
		}
	}
	if (Target == EHexFaction::None) return false;
	Dip->SetWar(Owner->GetFaction(), Target);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   外交：阵营%d 向阵营%d 宣战（扩张/背刺，剩余书=%d）"),
		static_cast<int32>(Owner->GetFaction()), static_cast<int32>(Target), Owner->Books());
	// 每回合至多一次宣战：返回 false 标 exhausted（不占命令书），扩张是渐进的而非瞬间全开打。
	return false;
}
