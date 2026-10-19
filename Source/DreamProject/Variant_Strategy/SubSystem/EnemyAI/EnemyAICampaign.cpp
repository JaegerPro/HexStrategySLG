// EnemyAICampaign.cpp - 战役层的实现（4 步规则见 .h 顶部）

#include "EnemyAICampaign.h"
#include "EnemyAISubsystem.h"   // Owner->CampaignPushRatio / GetTurn / GetMap
#include "HexMapSubsystem.h"    // GetCitiesOfFaction
#include "HexCity.h"            // AHexCity（GetTroops / GetHexCoord）
#include "DiplomacySubsystem.h" // IsHostileFaction（盟友在边上不算"被压"）

namespace
{
	// 轴向坐标距离（cube 距离）：(|dq| + |dr| + |dq+dr|) / 2
	int32 HexDistance(const FHexCoord& A, const FHexCoord& B)
	{
		const int32 DQ = A.Q - B.Q;
		const int32 DR = A.R - B.R;
		return (FMath::Abs(DQ) + FMath::Abs(DR) + FMath::Abs(DQ + DR)) / 2;
	}

	// 阵营 → `F<n>`（None → `无`）
	FString FactionText(EHexFaction F)
	{
		return (F == EHexFaction::None)
			? FString(TEXT("\u65e0"))
			: FString::Printf(TEXT("F%d"), static_cast<int32>(F));
	}

	// 阶段 → 文本（顺序必须与 EEnemyAIStage 一致）
	FString StageText(EEnemyAIStage S)
	{
		switch (S)
		{
		case EEnemyAIStage::Push:        return FString(TEXT("\u63a8\u8fdb"));
		case EEnemyAIStage::Consolidate: return FString(TEXT("\u5de9\u56fa"));
		default:                         return FString(TEXT("\u96c6\u7ed3"));
		}
	}
}

void EnemyAICampaign::Rebuild(const UEnemyAISubsystem* Owner,
	const FEnemyAIInfluenceField& Field,
	TMap<EHexFaction, FEnemyAICampaign>& Out)
{
	Out.Reset();
	if (!Owner || !Field.IsValid())
	{
		return;
	}

	UHexMapSubsystem* Map = Owner->GetMap();
	if (!Map)
	{
		return;
	}

	// 候选 = 影响力场覆盖到的阵营（场里有它 = 它有城或兵 = 它还在场上）。
	// 用同一个口径，免得"战场上有它、场上没它"两套判据打架。
	TArray<EHexFaction> Factions;
	Field.Total.GetKeys(Factions);
	Factions.Sort([](EHexFaction A, EHexFaction B)
	{
		return static_cast<int32>(A) < static_cast<int32>(B);
	});

	// 每阵营的城先取好（算距离 / 挑目标都反复用）
	TMap<EHexFaction, TArray<AHexCity*>> CitiesByFaction;
	for (EHexFaction F : Factions)
	{
		CitiesByFaction.Add(F, Map->GetCitiesOfFaction(F));
	}

	const int32 Turn = Owner->GetTurn();
	const float PushK = Owner->CampaignPushRatio;
	const int32 CellCount = Field.Dim * Field.Dim;

	for (EHexFaction Self : Factions)
	{
		FEnemyAICampaign C;
		C.StartTurn = Turn;

		// ---- ① 有没有城被压 ----
		AHexCity* WorstCity = nullptr;
		float WorstGap = 0.f;
		EHexFaction WorstBy = EHexFaction::None;
		float WorstDomV = 0.f;
		float WorstMine = 0.f;

		if (const TArray<AHexCity*>* Mine = CitiesByFaction.Find(Self))
		{
			for (const AHexCity* City : *Mine)
			{
				if (!City)
				{
					continue;
				}
				const FHexCoord At = City->GetHexCoord();

				float DomV = 0.f;
				const EHexFaction Dom = Field.DominantAt(At, &DomV);
				if (Dom == EHexFaction::None || Dom == Self)
				{
					continue;
				}
				// 盟友在边上"影响力更大"不是威胁：不分敌我会把友军当成压境方，白回防。
				if (const UDiplomacySubsystem* Dip = Owner->GetDip())
				{
					if (!Dip->IsHostileFaction(Self, Dom))
					{
						continue;
					}
				}
				const float MineV = Field.ThreatAt(At, Self);
				if (DomV > MineV && (DomV - MineV) > WorstGap)
				{
					WorstGap   = DomV - MineV;
					WorstCity  = const_cast<AHexCity*>(City);
					WorstBy    = Dom;
					WorstDomV  = DomV;
					WorstMine  = MineV;
				}
			}
		}

		if (WorstCity)
		{
			// 有城被压 → 回防。选目标也定了（就是那座城）。
			C.Enemy     = WorstBy;
			C.Objective = WorstCity->GetHexCoord();
			C.Stage     = EEnemyAIStage::Consolidate;
			C.Reason    = FString::Printf(
				TEXT("\u57ce(%d,%d)\u88ab%s\u538b\u5236\uff08%.0f vs %.0f\uff09\u2192 \u56de\u9632"),
				C.Objective.Q, C.Objective.R, *FactionText(WorstBy), WorstDomV, WorstMine);
			Out.Add(Self, C);
			continue;
		}

		// ---- ② 挑敌手：对每个对手算"边界带" ----
		const TArray<float>* MineArr = Field.Threat.Find(Self);

		EHexFaction BestEnemy = EHexFaction::None;
		float BestScore = -1.f;
		float BestM = 0.f;
		float BestT = 0.f;
		int32 BestDist = 0;

		if (MineArr && MineArr->Num() == CellCount)
		{
			for (EHexFaction G : Factions)
			{
				if (G == Self)
				{
					continue;
				}
				const TArray<float>* HisArr = Field.Threat.Find(G);
				if (!HisArr || HisArr->Num() != CellCount)
				{
					continue;
				}

				// 边界带 = 两边影响力都 > 0 的格子；M / T 是各自在带内的合计。
				// 这就是"在这个方向上我推不推得动" —— 比"全国总量"准得多（总量会被大后方稀释）。
				float M = 0.f;
				float T = 0.f;
				for (int32 i = 0; i < CellCount; ++i)
				{
					const float A = (*MineArr)[i];
					if (A <= 0.f)
					{
						continue;
					}
					const float B = (*HisArr)[i];
					if (B <= 0.f)
					{
						continue;
					}
					M += A;
					T += B;
				}
				if (M <= 0.f || T <= 0.f)
				{
					continue;   // 没有接触面 = 够不着
				}

				// 两国最近城的距离（够不着远处的弱鸡）
				int32 Dist = MAX_int32;
				if (const TArray<AHexCity*>* MyCs = CitiesByFaction.Find(Self))
				{
					if (const TArray<AHexCity*>* HisCs = CitiesByFaction.Find(G))
					{
						for (const AHexCity* A : *MyCs)
						{
							for (const AHexCity* B : *HisCs)
							{
								if (A && B)
								{
									Dist = FMath::Min(Dist, HexDistance(A->GetHexCoord(), B->GetHexCoord()));
								}
							}
						}
					}
				}
				if (Dist == MAX_int32)
				{
					Dist = 99;
				}

				const float Score = (M / T) * (1.f / (1.f + static_cast<float>(Dist)));
				if (Score > BestScore)
				{
					BestScore = Score;
					BestEnemy = G;
					BestM = M;
					BestT = T;
					BestDist = Dist;
				}
			}
		}

		if (BestEnemy == EHexFaction::None)
		{
			C.Reason = FString(TEXT("\u65e0\u63a5\u89e6\u9762\uff08\u591f\u4e0d\u7740\u4efb\u4f55\u4eba\uff09"));
			Out.Add(Self, C);
			continue;
		}

		// ---- ③ 攒还是打 ----
		C.Enemy = BestEnemy;
		C.Ratio = BestM / BestT;
		C.Stage = (C.Ratio >= PushK) ? EEnemyAIStage::Push : EEnemyAIStage::Gather;

		// ---- ④ 打哪：敌手的城里，**离我方国土最近**的那座 ----
		// ⚠ 距离必须是主判据，不是加权项。第一版这里只按"价值 × 1/(1+守军)"挑，
		//    完全不含距离 → 挑到一座够不着的远城，全军派过去全军白跑。
		//    实测（seed 18627 / T40 / 接线第一版）：寻路失败 11 → 909，占领 12 → 7。
		//    含距离后它挑的是"这一波最靠前的敌城"；打下它，下次评估自然前移一格 —— 这就是"往一个方向推"。
		int32 ObjectiveDist = 0;
		if (const TArray<AHexCity*>* HisCs = CitiesByFaction.Find(BestEnemy))
		{
			int32 BestCityDist = MAX_int32;
			float BestCityVal = -1.f;
			const TArray<AHexCity*>* MyCs = CitiesByFaction.Find(Self);
			for (const AHexCity* City : *HisCs)
			{
				if (!City)
				{
					continue;
				}
				int32 Dist = MAX_int32;
				if (MyCs)
				{
					for (const AHexCity* Mine : *MyCs)
					{
						if (Mine)
						{
							Dist = FMath::Min(Dist, HexDistance(Mine->GetHexCoord(), City->GetHexCoord()));
						}
					}
				}
				if (Dist == MAX_int32)
				{
					continue;   // 我方一座城都没有：够不着任何目标，维持不设目标
				}
				const float Val = Field.ValueAt(City->GetHexCoord());
				// 先比距离（近的优先），同距离再比价值（肥的优先）
				if (Dist < BestCityDist || (Dist == BestCityDist && Val > BestCityVal))
				{
					BestCityDist = Dist;
					BestCityVal = Val;
					C.Objective = City->GetHexCoord();
					ObjectiveDist = Dist;
				}
			}
		}

		C.Reason = FString::Printf(
			TEXT("\u65e0\u57ce\u88ab\u538b\uff1b\u8fb9\u754c\u5e26 \u6211\u65b9%.0f/%s %.0f = %.2f %s K(%.1f)\uff0c\u8fb9\u754c\u6700\u8fd1\u57ce\u8ddd=%d\uff0c\u76ee\u6807\u8ddd=%d"),
			BestM, *FactionText(BestEnemy), BestT, C.Ratio,
			(C.Ratio >= PushK) ? TEXT("\u2265") : TEXT("<"), PushK, BestDist, ObjectiveDist);

		Out.Add(Self, C);
	}
}

FString EnemyAICampaign::FormatOne(int32 Turn, EHexFaction Self, const FEnemyAICampaign& Campaign)
{
	return FString::Printf(
		TEXT("[EnemyAI] \u6218\u5f79 T%d \u9635\u8425%d\uff1a\u654c\u624b=%s \u9636\u6bb5=%s \u76ee\u6807=(%d,%d) \uff5c %s"),
		Turn, static_cast<int32>(Self), *FactionText(Campaign.Enemy), *StageText(Campaign.Stage),
		Campaign.Objective.Q, Campaign.Objective.R, *Campaign.Reason);
}
