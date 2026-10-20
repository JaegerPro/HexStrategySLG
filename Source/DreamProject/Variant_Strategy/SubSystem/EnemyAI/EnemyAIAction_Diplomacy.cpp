// EnemyAIAction_Diplomacy.cpp - 外交行动实现（结盟请求 / 考虑结盟 / 宣战）

#include "EnemyAIAction_Diplomacy.h"
#include "EnemyAISubsystem.h"   // Owner->GetPersonality（AI 自己的状态问拥有者）
#include "DiplomacySubsystem.h"  // UDiplomacySubsystem（结盟提议 / 接受 / 拒绝 / 敌对判定）
#include "HexMapSubsystem.h"     // UHexMapSubsystem（按阵营枚举城 / 兵）
#include "HexCity.h"             // AHexCity*（GetTroops）
#include "HexMathLibrary.h"      // HexDistance（挑"够得着的"邻居当对手）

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

	// 两阵营城池的最近距离（够不够得着）。无城 → 很大的数。
	// 为什么先看距离：只按"弱"选对手会挑到够不着的远邻，宣了战也打不起来（战线白占）。
	int32 MinDistanceBetween(const UEnemyAISubsystem* Owner, EHexFaction A, EHexFaction B)
	{
		UHexMapSubsystem* Map = Owner->GetMap();
		if (!Map)
		{
			return MAX_int32 / 2;
		}
		int32 Best = MAX_int32;
		for (AHexCity* X : Map->GetCitiesOfFaction(A))
		{
			for (AHexCity* Y : Map->GetCitiesOfFaction(B))
			{
				if (X && Y)
				{
					Best = FMath::Min(Best, UHexMathLibrary::HexDistance(X->GetHexCoord(), Y->GetHexCoord()));
				}
			}
		}
		return (Best == MAX_int32) ? MAX_int32 / 2 : Best;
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
namespace
{
	// 能不能打这家：未交战、非冷却、还活着、我态度够差、不在休战期。
	bool CanDeclareWar(const UEnemyAISubsystem* Owner, const UDiplomacySubsystem* Dip,
		EHexFaction Self, EHexFaction F, int32 MaxAttitude, int32 MaxWars)
	{
		if (F == Self || !Dip->IsFactionAlive(F)) return false;
		if (Dip->AreAtWar(Self, F)) return false;
		if (Dip->IsInAllyCooldown(Self, F) || Dip->IsInRelationCooldown(Self, F)) return false;
		if (Dip->IsInCeasefire(Self, F)) return false;      // 休战期：关系系统说了不能打
		if (Dip->GetAttitude(Self, F) > MaxAttitude) return false;  // 不恨就别点火
		// 也别往"已经在挨打的那家"身上再加一条战线：围殴会把一家瞬间打穿（雪崩），
		// 而且这正是密集区"多方各打各的"的来源之一。
		if (CountHostile(Owner, F) >= MaxWars) return false;
		return true;
	}
}

float UEnemyAIActionDeclareWar::Score() const
{
	if (Owner->Books() <= 0) return 0.f;
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return 0.f;

	// 同时战线已满 → 不再宣战（把一个区域的 N 方混战压成有限战线）
	const EHexFaction Self = Owner->GetFaction();
	if (CountHostile(Owner, Self) >= MaxSimultaneousWars) return 0.f;

	const int32 SelfPower = GetFactionPower(Owner, Self);
	for (EHexFaction F : GetOtherFactions(Self))
	{
		if (!CanDeclareWar(Owner, Dip, Self, F, MaxAttitudeToDeclare, MaxSimultaneousWars)) continue;
		const int32 FP = GetFactionPower(Owner, F);
		if (SelfPower >= FMath::Max(1, FP) * BetrayAdvantage)
		{
			return WarScore * Owner->GetPersonality(Self).W_Attack;
		}
	}
	return 0.f;
}

bool UEnemyAIActionDeclareWar::Execute()
{
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return false;
	const EHexFaction Self = Owner->GetFaction();
	if (CountHostile(Owner, Self) >= MaxSimultaneousWars) return false;

	const int32 SelfPower = GetFactionPower(Owner, Self);
	EHexFaction Target = EHexFaction::None;
	int32 BestDist = MAX_int32;
	int32 BestAttitude = MAX_int32;
	int32 BestAdv = 0;
	for (EHexFaction F : GetOtherFactions(Self))
	{
		if (!CanDeclareWar(Owner, Dip, Self, F, MaxAttitudeToDeclare, MaxSimultaneousWars)) continue;
		const int32 FP = GetFactionPower(Owner, F);
		const int32 Adv = SelfPower - FP;
		if (SelfPower < FMath::Max(1, FP) * BetrayAdvantage) continue;
		// 先打"够得着的"（最近），同距离再挑最恨的，再比优势
		const int32 D = MinDistanceBetween(Owner, Self, F);
		const int32 Att = Dip->GetAttitude(Self, F);
		if (Target == EHexFaction::None || D < BestDist
			|| (D == BestDist && (Att < BestAttitude || (Att == BestAttitude && Adv > BestAdv))))
		{
			BestDist = D;
			BestAttitude = Att;
			BestAdv = Adv;
			Target = F;
		}
	}
	if (Target == EHexFaction::None) return false;
	Dip->SetWar(Self, Target);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   外交：阵营%d 向阵营%d 宣战（距离=%d 态度=%d，战线=%d/%d，剩余书=%d）"),
		static_cast<int32>(Self), static_cast<int32>(Target), BestDist, BestAttitude,
		CountHostile(Owner, Self), MaxSimultaneousWars, Owner->Books());
	// 每回合至多一次宣战：返回 false 标 exhausted（不占命令书），扩张是渐进的而非瞬间全开打。
	return false;
}

// ——— 停战（发起方）：打不动/多线 → 向最不恨的那家求和 ———
float UEnemyAIActionCeasefire::Score() const
{
	if (Owner->Books() <= 0) return 0.f;
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return 0.f;

	const EHexFaction Self = Owner->GetFaction();
	const int32 SelfPower = GetFactionPower(Owner, Self);
	const int32 Hostile = CountHostile(Owner, Self);
	const FEnemyAIBrainState* Brain = Owner->GetBrain(Self);
	const bool bScared = Brain && Brain->World.Fear >= Owner->BrainParams.FearPeaceThreshold;

	for (EHexFaction F : GetOtherFactions(Self))
	{
		if (!Dip->IsHostileFaction(Self, F)) continue;
		if (Dip->GetWarDuration(Self, F) < WarWearyTurns) continue;
		if (Dip->HasPendingCeasefireProposal(Self, F)) continue;
		const bool bMultiFront = Hostile >= 2;
		const bool bLosing = SelfPower < GetFactionPower(Owner, F) * LoseRatio;
		// 恐惧：被打怕了就不等了，哪怕只一条战线也主动求和
		if (bMultiFront || bLosing || bScared) return CeasefireScore * Owner->GetPersonality(Self).W_Diplomacy;
	}
	return 0.f;
}

bool UEnemyAIActionCeasefire::Execute()
{
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return false;
	const EHexFaction Self = Owner->GetFaction();
	const int32 SelfPower = GetFactionPower(Owner, Self);
	const int32 Hostile = CountHostile(Owner, Self);

	// 保留主敌：跟"态度最高"（最不恨）的那家停，把兵腾出来打最恨的。
	EHexFaction Target = EHexFaction::None;
	int32 BestAttitude = MIN_int32;
	for (EHexFaction F : GetOtherFactions(Self))
	{
		if (!Dip->IsHostileFaction(Self, F)) continue;
		if (Dip->GetWarDuration(Self, F) < WarWearyTurns) continue;
		if (Dip->HasPendingCeasefireProposal(Self, F)) continue;
		const bool bLosing = SelfPower < GetFactionPower(Owner, F) * LoseRatio;
		if (!(Hostile >= 2 || bLosing)) continue;
		const int32 Att = Dip->GetAttitude(Self, F);
		if (Target == EHexFaction::None || Att > BestAttitude)
		{
			BestAttitude = Att;
			Target = F;
		}
	}
	if (Target == EHexFaction::None) return false;

	Dip->ProposeCeasefire(Self, Target);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   外交：阵营%d 向阵营%d 提议停战（打了%d回合，态度=%d，战线=%d）"),
		static_cast<int32>(Self), static_cast<int32>(Target),
		Dip->GetWarDuration(Self, Target), BestAttitude, Hostile);
	// 每回合至多一次，不占书
	return false;
}

// ——— 考虑停战（接收方）———
float UEnemyAIActionConsiderCeasefire::Score() const
{
	if (Owner->Books() <= 0) return 0.f;
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return 0.f;
	for (const FDiplomacyProposal& P : Dip->GetProposalsTo(Owner->GetFaction()))
	{
		if (P.Type == EDiplomacyProposalType::Ceasefire)
		{
			return ConsiderScore * Owner->GetPersonality(Owner->GetFaction()).W_Diplomacy;
		}
	}
	return 0.f;
}

bool UEnemyAIActionConsiderCeasefire::Execute()
{
	UDiplomacySubsystem* Dip = Owner->GetDip();
	if (!Dip) return false;
	const EHexFaction Self = Owner->GetFaction();
	const int32 SelfPower = GetFactionPower(Owner, Self);
	const FEnemyAIBrainState* Brain = Owner->GetBrain(Self);
	const bool bScared = Brain && Brain->World.Fear >= Owner->BrainParams.FearPeaceThreshold;

	TArray<FDiplomacyProposal> Mine = Dip->GetProposalsTo(Self);
	for (const FDiplomacyProposal& P : Mine)
	{
		if (P.Type != EDiplomacyProposalType::Ceasefire) continue;
		if (!Dip->IsFactionAlive(P.From)) continue;

		// 打不动（实力差太多）或仗打久了 → 接受；只有"对方是死敌"才再撑一下。
		// ⚠ 不能拿绝对态度当主判据：交战本身把态度压到 -90 左右，-20 的门槛永远过不了（实测每次都拒）。
		const bool bForce = SelfPower < GetFactionPower(Owner, P.From) * ForceAcceptBelow;
		const int32 WarTurns = Dip->GetWarDuration(P.From, Self);
		const int32 TheirAttitude = Dip->GetAttitude(P.From, Self);
		const bool bTired = WarTurns >= AcceptAfterWarTurns && TheirAttitude >= RefuseAttitudeBelow;
		if (bForce || bTired || bScared)
		{
			Dip->AcceptCeasefire(P.From, Self);
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   外交：阵营%d 接受阵营%d 停战（打了%d回合，对方态度=%d%s）"),
				static_cast<int32>(Self), static_cast<int32>(P.From), WarTurns, TheirAttitude,
				bForce ? TEXT("，打不动") : TEXT("，消耗战"));
		}
		else
		{
			Dip->RejectCeasefire(P.From, Self);
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   外交：阵营%d 拒绝阵营%d 停战（打了%d回合，对方态度=%d）"),
				static_cast<int32>(Self), static_cast<int32>(P.From), WarTurns, TheirAttitude);
		}
	}
	return false;
}
