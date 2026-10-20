// EnemyAIBrain.cpp - 主脑实现：采样世界 → 修订战略（本步只做容器与聚合，算法仍用现有引擎）

#include "EnemyAIBrain.h"
#include "EnemyAISubsystem.h"    // Owner->GetMap / GetDip / DirectionMode
#include "HexMapSubsystem.h"     // GetCitiesOfFaction
#include "HexCity.h"             // AHexCity
#include "HexMathLibrary.h"      // HexDistance
#include "DiplomacySubsystem.h"  // 关系 / 结盟

void FEnemyAIWorldView::Sample(const UEnemyAISubsystem* Owner, const FEnemyAIInfluenceField& Field)
{
	CityCount = 0;
	TotalTroops = 0;
	HostileCount = 0;
	NearestHostile = EHexFaction::None;
	NearestHostileDist = MAX_int32;

	UHexMapSubsystem* Map = Owner ? Owner->GetMap() : nullptr;
	if (!Map)
	{
		return;
	}
	const UDiplomacySubsystem* Dip = Owner->GetDip();

	const TArray<AHexCity*> Own = Map->GetCitiesOfFaction(Faction);
	for (const AHexCity* C : Own)
	{
		if (C)
		{
			++CityCount;
			TotalTroops += C->GetTroops();
		}
	}
	if (Own.Num() == 0)
	{
		return;
	}

	// 敌情：交战几家 + 最近敌城（"下一座城"就在这里，扩张方向不必另算）
	for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction G = static_cast<EHexFaction>(i);
		if (G == Faction || G == EHexFaction::None)
		{
			continue;
		}
		const bool bHostile = Dip ? Dip->IsHostileFaction(Faction, G)
		                          : (G != EHexFaction::Neutral);
		if (!bHostile)
		{
			continue;
		}
		const TArray<AHexCity*> Theirs = Map->GetCitiesOfFaction(G);
		if (Theirs.Num() == 0)
		{
			continue;
		}
		++HostileCount;
		for (const AHexCity* T : Theirs)
		{
			if (!T)
			{
				continue;
			}
			for (const AHexCity* O : Own)
			{
				if (!O)
				{
					continue;
				}
				const int32 D = UHexMathLibrary::HexDistance(O->GetHexCoord(), T->GetHexCoord());
				if (D < NearestHostileDist)
				{
					NearestHostileDist = D;
					NearestHostile = G;
				}
			}
		}
	}

	// 主观项（情绪第 3 步由事件驱动；这里保持初值，不在 Action 里读）
	(void)Field;
}

namespace
{
	// 日志里别出现 255 / 2147483647 这种内部值，读起来才像"想法"。
	FString FactionName(EHexFaction F)
	{
		if (F == EHexFaction::None)   return TEXT("无");
		if (F == EHexFaction::Neutral) return TEXT("中立");
		return FString::Printf(TEXT("阵营%d"), static_cast<int32>(F));
	}
}

FString FEnemyAIWorldView::ToLine() const
{
	const FString Near = (NearestHostileDist >= MAX_int32 / 2)
		? FString(TEXT("无"))
		: FString::Printf(TEXT("%s %d格"), *FactionName(NearestHostile), NearestHostileDist);

	return FString::Printf(
		TEXT("城%d 兵%d 交战%d家 最近敌=%s 情绪[恐%.2f 贪%.2f 勇%.2f 诈%.2f]"),
		CityCount, TotalTroops, HostileCount, *Near,
		Fear, Greed, Courage, Cunning);
}

FString FEnemyAIStrategy::ToLine() const
{
	return FString::Printf(TEXT("姿态=%s 主敌=%s 次要=%s 盟友=%s（锁至T%d）"),
		*Posture, *FactionName(PrimaryEnemy), *FactionName(SecondaryEnemy),
		*FactionName(Ally), LockedUntilTurn);
}

void FEnemyAIBrain::Reset()
{
	States.Reset();
	Campaigns.Reset();
	Directions.Reset();
}

void FEnemyAIBrain::Observe(const UEnemyAISubsystem* Owner, const FEnemyAIInfluenceField& Field, int32 Turn,
	const FEnemyAIBrainParams& Params)
{
	if (!Owner || !Field.IsValid())
	{
		return;
	}

	// 1) 现有引擎先跑（本步不改算法，只把结果收进主脑）
	EnemyAICampaign::Rebuild(Owner, Field, Campaigns);
	if (Owner->DirectionMode > 0)
	{
		EnemyAIDirection::Rebuild(Owner, Field, Directions, Turn);
	}
	else
	{
		Directions.Reset();
	}

	// 2) 逐阵营采样 + 汇总成战略
	TArray<EHexFaction> Factions;
	Field.Total.GetKeys(Factions);
	Factions.Sort([](EHexFaction A, EHexFaction B) { return static_cast<int32>(A) < static_cast<int32>(B); });

	const UDiplomacySubsystem* Dip = Owner->GetDip();
	UHexMapSubsystem* Map = Owner->GetMap();

	for (EHexFaction F : Factions)
	{
		FEnemyAIBrainState& S = States.FindOrAdd(F);
		S.World.Faction = F;
		S.World.Turn = Turn;
		S.World.Sample(Owner, Field);

		// —— 情绪：恐惧 ——
		// 来源只有两个（丢城 / 兵力骤降），影响只有两处（留家比例、求和意愿）。
		// 每回合先按事件加、再自然衰减：打疼它 → 它怂；停手 → 它慢慢缓过来。这条曲线就是"人味"。
		if (S.PrevCityCount >= 0 && S.World.CityCount < S.PrevCityCount)
		{
			S.World.Fear += Params.FearPerCityLost * static_cast<float>(S.PrevCityCount - S.World.CityCount);
		}
		if (S.PrevTroops > 0 && S.World.TotalTroops < S.PrevTroops * 0.8f)
		{
			S.World.Fear += Params.FearPerTroopLoss;   // 一回合掉两成兵 = 主力被歼
		}
		S.World.Fear = FMath::Clamp(S.World.Fear - Params.FearDecayPerTurn, 0.f, 1.f);
		S.PrevCityCount = S.World.CityCount;
		S.PrevTroops = S.World.TotalTroops;

		FEnemyAIStrategy& St = S.Strategy;
		St = FEnemyAIStrategy();

		// 主敌：方向表点了名的城归谁；没有方向就退回战役层判定的敌手
		if (const FEnemyAIDirection* D = Directions.Find(F))
		{
			if (const AHexCity* T = D->Target.Get())
			{
				St.PrimaryEnemy = T->Info.OwnerFaction;
				St.LockedUntilTurn = D->LockedUntilTurn;
			}
		}
		if (St.PrimaryEnemy == EHexFaction::None)
		{
			if (const FEnemyAICampaign* C = Campaigns.Find(F))
			{
				St.PrimaryEnemy = C->Enemy;
			}
		}

		// 次要战线 / 盟友：都是"关系"的直接产物
		if (Dip && Map)
		{
			// 盟友：先取第一家；后续按"共同敌人 / 实力"再挑
			for (EHexFaction G : Factions)
			{
				if (G != F && Dip->AreAllied(F, G))
				{
					St.Ally = G;
					break;
				}
			}

			// 次要 = 除主敌外"最近"的交战方（最近的先停，兵集中打主敌）
			int32 BestDist = MAX_int32;
			for (EHexFaction G : Factions)
			{
				if (G == F || G == St.PrimaryEnemy || !Dip->IsHostileFaction(F, G))
				{
					continue;
				}
				int32 D = MAX_int32;
				for (const AHexCity* A : Map->GetCitiesOfFaction(F))
				{
					for (const AHexCity* B : Map->GetCitiesOfFaction(G))
					{
						if (A && B)
						{
							D = FMath::Min(D, UHexMathLibrary::HexDistance(A->GetHexCoord(), B->GetHexCoord()));
						}
					}
				}
				if (D < BestDist)
				{
					BestDist = D;
					St.SecondaryEnemy = G;
				}
			}
		}

		// 姿态：有主敌且有方向 → 看兵力够不够（缺兵票）决定"集结"还是"扩张"
		if (St.PrimaryEnemy == EHexFaction::None)
		{
			St.Posture = TEXT("固守");
		}
		else if (const FEnemyAIDirection* D = Directions.Find(F))
		{
			St.Posture = (D->Shortage < 0.f) ? TEXT("集结") : TEXT("扩张");
		}
		else
		{
			St.Posture = TEXT("扩张");
		}
	}
}

const FEnemyAIBrainState* FEnemyAIBrain::Find(EHexFaction F) const
{
	return States.Find(F);
}

const FEnemyAIDirection* FEnemyAIBrain::FindDirection(EHexFaction F) const
{
	return Directions.Find(F);
}

const FEnemyAICampaign* FEnemyAIBrain::FindCampaign(EHexFaction F) const
{
	return Campaigns.Find(F);
}
