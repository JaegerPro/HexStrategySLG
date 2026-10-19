// EnemyAIInfluence.cpp - 影响力场的计算与文本输出（设计说明见 .h 顶部）

#include "EnemyAIInfluence.h"
#include "EnemyAISubsystem.h"   // Owner->Influence* 旋钮 / GetMap
#include "HexMapSubsystem.h"    // GetAIFactions / GetCitiesOfFaction / GetSoldiersOfFaction / GetGridManager
#include "HexEntity.h"          // AHexEntity（GetAllEntities 遍历）
#include "HexCity.h"            // AHexCity（GetTroops / OwnedBuildings）
#include "HexSoldier.h"         // AHexSoldier（GetTroops / IsDead）
#include "HexBuilding.h"        // AHexBuilding（bCompleted / BuildingType）
#include "DiplomacySubsystem.h" // IsHostileFaction（分清敌我：盟友/中立不计入敌对威胁）

namespace
{
	// 一条衰减偏移：源在 (0,0) 时，它往 (DQ,DR) 这一格贡献的系数。
	struct FDecayOffset
	{
		int32 DQ = 0;
		int32 DR = 0;
		float Weight = 0.f;   // 1 / (1 + d²)，d = 六边形距离
	};

	// 半径 R 内所有偏移 + 衰减系数（含 (0,0)）。
	// 关键：**只撒半径内的格子**，不扫全图 —— 1/(1+d²) 在 d=R 处已只剩 1%，
	// 更远的贡献不改变"谁强"的结论，白算。
	void BuildDecayOffsets(int32 R, TArray<FDecayOffset>& Out)
	{
		Out.Reset();
		Out.Reserve(1 + 3 * R * (R + 1));
		for (int32 DQ = -R; DQ <= R; ++DQ)
		{
			for (int32 DR = -R; DR <= R; ++DR)
			{
				// 轴向坐标距离（cube 距离）：(|q| + |r| + |q+r|) / 2
				const int32 D = (FMath::Abs(DQ) + FMath::Abs(DR) + FMath::Abs(DQ + DR)) / 2;
				if (D > R)
				{
					continue;
				}
				Out.Add(FDecayOffset{ DQ, DR, 1.f / (1.f + static_cast<float>(D) * static_cast<float>(D)) });
			}
		}
	}

	// 阵营 → 单字符（阵营号 1-9 → '1'-'9'，10-17 → 'A'-'H'，其余 '.'）
	TCHAR FactionGlyph(EHexFaction F)
	{
		const int32 I = static_cast<int32>(F);
		if (I >= 1 && I <= 9)
		{
			return static_cast<TCHAR>(TEXT('0') + I);
		}
		if (I >= 10 && I <= 17)
		{
			return static_cast<TCHAR>(TEXT('A') + (I - 10));
		}
		return TEXT('.');
	}

	// 字符缓冲 → 文本：逐行砍掉行尾空格（保留行首缩进，六边形才摆得正）
	FString BufferToText(const TArray<TCHAR>& Buf, int32 W, int32 H)
	{
		FString Out;
		Out.Reserve((W + 1) * H + 8);
		for (int32 Row = 0; Row < H; ++Row)
		{
			int32 Last = W - 1;
			while (Last >= 0 && Buf[Row * W + Last] == TEXT(' '))
			{
				--Last;
			}
			for (int32 Col = 0; Col <= Last; ++Col)
			{
				Out.AppendChar(Buf[Row * W + Col]);
			}
			Out.AppendChar(TEXT('\n'));
		}
		return Out;
	}
}

// ———————————————————— 读数 ————————————————————

float FEnemyAIInfluenceField::ValueAt(const FHexCoord& C) const
{
	if (!IsValid() || !InField(C.Q, C.R))
	{
		return 0.f;
	}
	const int32 I = Index(C);
	return Value.IsValidIndex(I) ? Value[I] : 0.f;
}

float FEnemyAIInfluenceField::ThreatAt(const FHexCoord& C, EHexFaction F) const
{
	if (!IsValid() || !InField(C.Q, C.R))
	{
		return 0.f;
	}
	const TArray<float>* Arr = Threat.Find(F);
	if (!Arr)
	{
		return 0.f;
	}
	const int32 I = Index(C);
	return Arr->IsValidIndex(I) ? (*Arr)[I] : 0.f;
}

EHexFaction FEnemyAIInfluenceField::DominantAt(const FHexCoord& C, float* OutValue) const
{
	EHexFaction Best = EHexFaction::None;
	float BestV = 0.f;

	if (IsValid() && InField(C.Q, C.R))
	{
		const int32 I = Index(C);
		for (const TPair<EHexFaction, TArray<float>>& Pair : Threat)
		{
			if (!Pair.Value.IsValidIndex(I))
			{
				continue;
			}
			const float V = Pair.Value[I];
			if (V > BestV)
			{
				BestV = V;
				Best = Pair.Key;
			}
		}
	}

	if (OutValue)
	{
		*OutValue = BestV;
	}
	return Best;
}

float FEnemyAIInfluenceField::ThreatOfOthers(const FHexCoord& C, EHexFaction Self) const
{
	if (!IsValid() || !InField(C.Q, C.R))
	{
		return 0.f;
	}
	const int32 I = Index(C);
	float Sum = 0.f;
	for (const TPair<EHexFaction, TArray<float>>& Pair : Threat)
	{
		if (Pair.Key == Self || !Pair.Value.IsValidIndex(I))
		{
			continue;
		}
		Sum += Pair.Value[I];
	}
	return Sum;
}

float FEnemyAIInfluenceField::HostileThreatAt(const FHexCoord& C, EHexFaction Self) const
{
	if (!IsValid() || !InField(C.Q, C.R))
	{
		return 0.f;
	}
	const TArray<float>* Arr = HostileThreat.Find(Self);
	if (!Arr)
	{
		return 0.f;
	}
	const int32 I = Index(C);
	return Arr->IsValidIndex(I) ? (*Arr)[I] : 0.f;
}

// ———————————————————— 重算 ————————————————————

void EnemyAIInfluence::Rebuild(const UEnemyAISubsystem* Owner, FEnemyAIInfluenceField& Out)
{
	Out = FEnemyAIInfluenceField{};
	if (!Owner)
	{
		return;
	}

	UHexMapSubsystem* Map = Owner->GetMap();
	AHexGridManager* Grid = Map ? Map->GetGridManager() : nullptr;
	if (!Map || !Grid)
	{
		return;
	}

	// 1) 场覆盖半径 = 地图半径（从真实坐标推出来，不假设"地图一定是正六边形"）
	const TArray<FHexCoord> Coords = Grid->GetAllCoords();
	int32 MapR = 0;
	for (const FHexCoord& C : Coords)
	{
		MapR = FMath::Max(MapR, FMath::Max(FMath::Abs(C.Q), FMath::Abs(C.R)));
	}
	if (Coords.Num() == 0 || MapR <= 0)
	{
		return;
	}

	Out.Radius = MapR;
	Out.Dim    = 2 * MapR + 1;
	const int32 N     = Out.Dim;
	const int32 Cells = N * N;

	Out.InMap.Init(0, Cells);
	Out.Value.Init(0.f, Cells);
	for (const FHexCoord& C : Coords)
	{
		Out.InMap[Out.Index(C)] = 1;
	}

	// 2) 辐射半径（与场半径分开：场要盖满全图，源的辐射到此为止）
	const int32 DecayR = FMath::Clamp(Owner->InfluenceDecayRadius, 1, MapR);
	TArray<FDecayOffset> Decay;
	BuildDecayOffsets(DecayR, Decay);

	// 3) 要算的阵营：AI 阵营 [+ 演示开关下的玩家阵营]
	TArray<EHexFaction> Factions = Map->GetAIFactions();
	if (Owner->bAlsoDrivePlayerFaction
		&& !Factions.Contains(EHexFaction::Player)
		&& Map->GetCitiesOfFaction(EHexFaction::Player).Num() > 0)
	{
		Factions.Add(EHexFaction::Player);
	}
	for (EHexFaction F : Factions)
	{
		Out.Threat.FindOrAdd(F).Init(0.f, Cells);
	}

	// 4) 累计：源数 × 邻域格数。内层只碰裸指针 + 数组下标，不碰 TMap。
	auto Accumulate = [&Out, &Decay, N, MapR](EHexFaction F, const FHexCoord& At, float Strength)
	{
		if (Strength <= 0.f)
		{
			return;
		}
		TArray<float>* Field = Out.Threat.Find(F);
		if (!Field || Field->Num() != N * N)
		{
			return;
		}
		++Out.SourceCount;
		float* Data = Field->GetData();
		for (const FDecayOffset& D : Decay)
		{
			const int32 Q = At.Q + D.DQ;
			const int32 Rr = At.R + D.DR;
			if (Q < -MapR || Q > MapR || Rr < -MapR || Rr > MapR)
			{
				continue;
			}
			Data[(Q + MapR) * N + (Rr + MapR)] += Strength * D.Weight;
		}
	};

	// 5) 威胁场 —— 城（体量 + 守军）与兵（兵力）
	// 对齐"危险信号 = 敌人的城池位置 / 守军 / 军队"这条直觉：城的辐射半径与兵相同，
	// 但底数更高（InfluenceCityBase），所以一座空城也仍然是"这儿有人的"信号。
	for (EHexFaction F : Factions)
	{
		for (AHexCity* C : Map->GetCitiesOfFaction(F))
		{
			if (C)
			{
				Accumulate(F, C->GetHexCoord(), Owner->InfluenceCityBase + static_cast<float>(C->GetTroops()));
			}
		}
		for (AHexSoldier* S : Map->GetSoldiersOfFaction(F))
		{
			if (S && !S->IsDead())
			{
				Accumulate(F, S->GetHexCoord(), static_cast<float>(S->GetTroops()));
			}
		}
	}

	// 6) 各阵营总量（一句话汇总；也是"阵营强弱"最直观的那个数）
	for (EHexFaction F : Factions)
	{
		float Sum = 0.f;
		if (const TArray<float>* Arr = Out.Threat.Find(F))
		{
			for (float V : *Arr)
			{
				Sum += V;
			}
		}
		Out.Total.Add(F, Sum);
	}

	// 6.5) 敌对威胁场 —— 按外交关系筛：只留"敌人"的贡献。
	// 这一步必须在全阵营 Threat 之后：先有原始场，再按关系做一次"减法"。
	if (const UDiplomacySubsystem* Dip = Owner->GetDip())
	{
		for (EHexFaction F : Factions)
		{
			TArray<float>& Sum = Out.HostileThreat.FindOrAdd(F);
			Sum.Init(0.f, Cells);
			for (EHexFaction G : Factions)
			{
				if (G == F || !Dip->IsHostileFaction(F, G))
				{
					continue;   // 自己 / 盟友 / 中立：都不是威胁
				}
				const TArray<float>* Arr = Out.Threat.Find(G);
				if (!Arr || Arr->Num() != Cells)
				{
					continue;
				}
				for (int32 i = 0; i < Cells; ++i)
				{
					Sum[i] += (*Arr)[i];
				}
			}
		}
	}

	// 7) 价值场 —— 资源点 + 完工经济建筑 + 城体量（对地不对人）
	for (const FHexCoord& C : Coords)
	{
		FHexTile T;
		if (Grid->FindTile(C, T) && T.ContentType == EHexContentType::Resource)
		{
			Out.Value[Out.Index(C)] += Owner->InfluenceResourceValue;
		}
	}
	for (AHexEntity* E : Map->GetAllEntities())
	{
		AHexCity* City = Cast<AHexCity>(E);
		if (!City)
		{
			continue;
		}
		Out.Value[Out.Index(City->GetHexCoord())] += Owner->InfluenceCityValue;

		// 只数经济建筑：箭塔/塔楼不产粮不产金，把它们算成"价值"会把军设施误判成肥肉。
		for (AHexBuilding* B : City->OwnedBuildings)
		{
			if (!B || !B->bCompleted)
			{
				continue;
			}
			const bool bEcon = (B->BuildingType == EBuildingType::Farm || B->BuildingType == EBuildingType::Market);
			if (bEcon)
			{
				Out.Value[Out.Index(B->GetHexCoord())] += Owner->InfluenceBuildingValue;
			}
		}
	}
}

// ———————————————————— 文本输出 ————————————————————

FString EnemyAIInfluence::FormatThreatMap(const FEnemyAIInfluenceField& Field)
{
	if (!Field.IsValid())
	{
		return FString(TEXT("(影响力场未计算)\n"));
	}

	const int32 N = Field.Dim;
	const int32 R = Field.Radius;

	TArray<TCHAR> Buf;
	Buf.Init(TEXT(' '), N * N);

	for (int32 Q = -R; Q <= R; ++Q)
	{
		for (int32 Rr = -R; Rr <= R; ++Rr)
		{
			const FHexCoord C(Q, Rr);
			if (!Field.InMap.IsValidIndex(Field.Index(C)) || Field.InMap[Field.Index(C)] == 0)
			{
				continue;   // 地图外：留空格，别画成一整块方阵
			}

			// 轴向 → odd-q 偏移行（flat-top 约定）：不这么换，61×61 的字符块会歪成平行四边形
			const int32 Col = Q + R;
			const int32 Row = Rr + (Q - (Q & 1)) / 2 + R;
			if (Col < 0 || Col >= N || Row < 0 || Row >= N)
			{
				continue;
			}

			const EHexFaction Dom = Field.DominantAt(C, nullptr);
			Buf[Row * N + Col] = (Dom == EHexFaction::None) ? TEXT('.') : FactionGlyph(Dom);
		}
	}

	return BufferToText(Buf, N, N);
}

FString EnemyAIInfluence::FormatValueMap(const FEnemyAIInfluenceField& Field)
{
	if (!Field.IsValid())
	{
		return FString(TEXT("(影响力场未计算)\n"));
	}

	const int32 N = Field.Dim;
	const int32 R = Field.Radius;

	// 对数刻度：先取峰值，再把 V 映射到 1-9（看相对高低即可，绝对值没意义）
	float MaxV = 0.f;
	for (float V : Field.Value)
	{
		MaxV = FMath::Max(MaxV, V);
	}
	const float Denom = FMath::Loge(1.f + FMath::Max(MaxV, 1.f));

	TArray<TCHAR> Buf;
	Buf.Init(TEXT(' '), N * N);

	for (int32 Q = -R; Q <= R; ++Q)
	{
		for (int32 Rr = -R; Rr <= R; ++Rr)
		{
			const FHexCoord C(Q, Rr);
			if (!Field.InMap.IsValidIndex(Field.Index(C)) || Field.InMap[Field.Index(C)] == 0)
			{
				continue;
			}

			const int32 Col = Q + R;
			const int32 Row = Rr + (Q - (Q & 1)) / 2 + R;
			if (Col < 0 || Col >= N || Row < 0 || Row >= N)
			{
				continue;
			}

			const float V = Field.ValueAt(C);
			if (V <= 0.f)
			{
				Buf[Row * N + Col] = TEXT('.');
			}
			else
			{
				const int32 Digit = FMath::Clamp(FMath::RoundToInt(9.f * FMath::Loge(1.f + V) / Denom), 1, 9);
				Buf[Row * N + Col] = static_cast<TCHAR>(TEXT('0') + Digit);
			}
		}
	}

	return BufferToText(Buf, N, N);
}

FString EnemyAIInfluence::FormatTotals(const FEnemyAIInfluenceField& Field)
{
	const TMap<EHexFaction, float>& Tot = Field.Total;
	if (Tot.Num() == 0)
	{
		return FString(TEXT("(无)"));
	}

	TArray<EHexFaction> Keys;
	Tot.GetKeys(Keys);
	Keys.Sort([&Tot](EHexFaction A, EHexFaction B)
	{
		const float* VA = Tot.Find(A);
		const float* VB = Tot.Find(B);
		return (VA ? *VA : 0.f) > (VB ? *VB : 0.f);
	});

	FString Out;
	for (EHexFaction F : Keys)
	{
		const float* V = Tot.Find(F);
		Out += FString::Printf(TEXT("  F%d=%.0f"), static_cast<int32>(F), V ? *V : 0.f);
	}
	return Out;
}
