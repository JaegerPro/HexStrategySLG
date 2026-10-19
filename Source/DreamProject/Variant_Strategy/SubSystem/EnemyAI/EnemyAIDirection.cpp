// EnemyAIDirection.cpp - 方向压力表的实现（规则说明见 .h 顶部）

#include "EnemyAIDirection.h"
#include "EnemyAISubsystem.h"   // Owner->BaseParams / 性格 / 参数
#include "HexMapSubsystem.h"    // GetCitiesOfFaction
#include "HexCity.h"            // AHexCity（GetTroops / GetHexCoord）
#include "HexMathLibrary.h"     // UHexMathLibrary::HexDistance
#include "DiplomacySubsystem.h" // IsHostileFaction（敌我分明）

namespace
{
	// 我方阵营的敌城清单（含中立，按 bAttackNeutral）。不能用 EnemyAI::CollectHostileCities：
	// 那个按"当前阵营"判定，而这里要对每个阵营各算一遍。
	void CollectHostileCitiesFor(const UEnemyAISubsystem* Owner, EHexFaction Self, TArray<AHexCity*>& Out)
	{
		UHexMapSubsystem* Map = Owner->GetMap();
		if (!Map)
		{
			return;
		}
		const UDiplomacySubsystem* Dip = Owner->GetDip();
		for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
		{
			const EHexFaction G = static_cast<EHexFaction>(i);
			if (G == Self || G == EHexFaction::None)
			{
				continue;
			}
			const bool bNeutral = (G == EHexFaction::Neutral);
			const bool bHostile = Dip ? Dip->IsHostileFaction(Self, G) : !bNeutral;
			if (!bHostile && !(bNeutral && Owner->BaseParams.bAttackNeutral))
			{
				continue;
			}
			for (AHexCity* C : Map->GetCitiesOfFaction(G))
			{
				if (C && !C->IsDead())
				{
					Out.Add(C);
				}
			}
		}
	}

	// 全阵营可抽调的机动兵力：各城超出"出兵线"的部分之和。
	// ⚠ 不能用 MinReserve 逐城扣：早期城守军往往不足 MinReserve，会让"可投"恒为 0 → 永远判定缺兵、一步不动。
	int32 AvailableTroops(const UEnemyAISubsystem* Owner, EHexFaction Self)
	{
		int32 Line;
		if (Owner->BaseParams.AttackLine > 0)
		{
			Line = Owner->BaseParams.AttackLine;
		}
		else
		{
			const int32 Scaled = FMath::FloorToInt(
				static_cast<float>(Owner->GetPeakGarrison(Self)) * Owner->GetReserveFraction(Self));
			Line = FMath::Max(Owner->GetMinReserve(Self), Scaled);
		}

		int32 Sum = 0;
		if (UHexMapSubsystem* Map = Owner->GetMap())
		{
			for (AHexCity* C : Map->GetCitiesOfFaction(Self))
			{
				if (C)
				{
					Sum += FMath::Max(0, C->GetTroops() - Line);
				}
			}
		}
		return Sum;
	}
}

namespace EnemyAIDirection
{
int32 RequiredTroops(const UEnemyAISubsystem* Owner, const AHexCity* Target)
{
	if (!Owner || !Target)
	{
		return 0;
	}
	// 粗估：守军 × 优势系数（真实结算见 ArmySubsystem::ResolveSiege；这里只要"够不够"的量级）。
	return FMath::CeilToInt(static_cast<float>(Target->GetTroops()) * Owner->BaseParams.SiegeAdvantageRatio);
}

void Rebuild(const UEnemyAISubsystem* Owner, const FEnemyAIInfluenceField& Field,
	TMap<EHexFaction, FEnemyAIDirection>& InOut, int32 Turn)
{
	if (!Owner || !Field.IsValid() || !Owner->GetMap())
	{
		return;
	}
	UHexMapSubsystem* Map = Owner->GetMap();
	const UDiplomacySubsystem* Dip = Owner->GetDip();

	TArray<EHexFaction> Factions;
	Field.Total.GetKeys(Factions);
	Factions.Sort([](EHexFaction A, EHexFaction B) { return static_cast<int32>(A) < static_cast<int32>(B); });

	for (EHexFaction Self : Factions)
	{
		// —— 锁定期：目标还活着、还是敌人、还没到期 → 方向不变（这是"可读"的来源）——
		if (const FEnemyAIDirection* Prev = InOut.Find(Self))
		{
			const bool bTargetOk = Prev->Target.IsValid() && !Prev->Target->IsDead()
				&& Dip && Dip->IsHostileFaction(Self, Prev->Target->Info.OwnerFaction);
			if (Prev->Hub.IsValid() && bTargetOk && Turn < Prev->LockedUntilTurn)
			{
				continue;
			}
		}

		const TArray<AHexCity*> Own = Map->GetCitiesOfFaction(Self);
		if (Own.Num() == 0)
		{
			continue;
		}
		TArray<AHexCity*> Hostile;
		CollectHostileCitiesFor(Owner, Self, Hostile);
		if (Hostile.Num() == 0)
		{
			InOut.Remove(Self);
			continue;
		}

		const FEnemyAIPersonality Per = Owner->GetPersonality(Self);
		const int32 Available = AvailableTroops(Owner, Self);

		FEnemyAIDirection Best;
		Best.Pressure = -MAX_FLT;

		for (AHexCity* Hub : Own)
		{
			if (!Hub)
			{
				continue;
			}
			const FHexCoord At = Hub->GetHexCoord();

			// ① 受压票：敌人在这座城压过我 → 战斗就在这里（敌/我 比，同盟不计）
			const float Enemy = Field.HostileThreatAt(At, Self);
			const float Mine  = Field.ThreatAt(At, Self);
			const float ThreatRatio = Enemy / FMath::Max(1.f, Mine);

			// ② 机会票：这个方向上"值钱 + 守军少 + 近"的敌城（只算离 Hub 最近的那座，避免两城抢同一目标）
			AHexCity* DirTarget = nullptr;
			float BestOpp = 0.f;
			for (AHexCity* T : Hostile)
			{
				int32 NearestOwn = MAX_int32;
				for (const AHexCity* O : Own)
				{
					if (O)
					{
						NearestOwn = FMath::Min(NearestOwn, UHexMathLibrary::HexDistance(O->GetHexCoord(), T->GetHexCoord()));
					}
				}
				const int32 D = UHexMathLibrary::HexDistance(At, T->GetHexCoord());
				if (D > NearestOwn)
				{
					continue;   // 不是这座 Hub 的正面
				}
				const float Val = Field.ValueAt(T->GetHexCoord());
				const float Opp = (Val / (1.f + static_cast<float>(T->GetTroops()))) / (1.f + static_cast<float>(D));
				if (Opp > BestOpp)
				{
					BestOpp = Opp;
					DirTarget = T;
				}
			}

			// ③ 求援票：盟友的城在附近被压（最多 2 票）——顺手帮一把，权重低
			float AllyCall = 0.f;
			if (Dip)
			{
				for (EHexFaction G : Factions)
				{
					if (G == Self || Dip->IsHostileFaction(Self, G) || !Dip->AreAllied(Self, G))
					{
						continue;
					}
					for (AHexCity* AC : Map->GetCitiesOfFaction(G))
					{
						if (!AC || UHexMathLibrary::HexDistance(At, AC->GetHexCoord()) > 6)
						{
							continue;
						}
						const FHexCoord A2 = AC->GetHexCoord();
						if (Field.HostileThreatAt(A2, G) > Field.ThreatAt(A2, G) * 1.2f)
						{
							AllyCall = FMath::Min(2.f, AllyCall + 1.f);
						}
					}
				}
			}

			// ④ 缺兵票：打不下就别去（负票），先把兵攒够
			float Shortage = 0.f;
			if (DirTarget)
			{
				const int32 Need = RequiredTroops(Owner, DirTarget);
				if (Need > 0 && Available < Need)
				{
					Shortage = -static_cast<float>(Need - Available) / static_cast<float>(Need);
				}
			}

			// ⑤ 性格：激进放大攻/战，保守更看受压，扩张更看机会
			const float AtkScale = 0.5f + Per.Aggression;
			const float ThreatPart = ThreatRatio * AtkScale * (0.5f + Per.Defensiveness) * Owner->W_DirThreat;
			const float OppPart = BestOpp * 100.f * AtkScale * (0.5f + Per.Expansionism) * Owner->W_DirWeak;
			const float AllyPart = AllyCall * Owner->W_DirAlly;
			const float ShortPart = Shortage * Owner->W_DirShortage;

			const float Pressure = ThreatPart + OppPart + AllyPart + ShortPart;
			if (Pressure > Best.Pressure && DirTarget)
			{
				Best.Pressure = Pressure;
				Best.Threat = ThreatPart;
				Best.Opportunity = OppPart;
				Best.AllyCall = AllyPart;
				Best.Shortage = ShortPart;
				Best.Hub = Hub;
				Best.Target = DirTarget;
				{
					Best.Reason = FString::Printf(
						TEXT("%s方向：目标 %s（守军%d，需%d，可投%d）｜受压迫%.2f 机会%.2f 求援%.2f 缺兵%.2f"),
						*Hub->GetShortName(), *DirTarget->GetShortName(), DirTarget->GetTroops(),
						RequiredTroops(Owner, DirTarget), Available,
						ThreatRatio, BestOpp, AllyCall, Shortage);
				}
			}
		}

		if (Best.Target.IsValid())
		{
			Best.LockedUntilTurn = Turn + FMath::Max(1, Owner->DirectionHoldTurns);
			if (Best.Shortage < 0.f && Best.Pressure <= 0.f)
			{
				Best.LockedUntilTurn = Turn + 1;   // 只是"时机不对"，下回合再看，别锁死
			}
			InOut.Add(Self, Best);
		}
		else
		{
			InOut.Remove(Self);
		}
	}
}

FString FormatOne(int32 Turn, EHexFaction Self, const FEnemyAIDirection& D)
{
	return FString::Printf(
		TEXT("[EnemyAI] 方向 T%d 阵营%d：枢纽=%s 目标=%s 票=%.2f（压%.2f 机%.2f 援%.2f 缺%.2f）锁至T%d ｜ %s"),
		Turn, static_cast<int32>(Self),
		D.Hub.IsValid() ? *D.Hub->GetShortName() : TEXT("无"),
		D.Target.IsValid() ? *D.Target->GetShortName() : TEXT("无"),
		D.Pressure, D.Threat, D.Opportunity, D.AllyCall, D.Shortage, D.LockedUntilTurn,
		*D.Reason);
}
} // namespace EnemyAIDirection
