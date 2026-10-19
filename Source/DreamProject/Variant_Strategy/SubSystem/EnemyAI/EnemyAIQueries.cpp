// EnemyAIQueries.cpp - 敌方 AI 共享查询/原子操作的实现

#include "EnemyAIQueries.h"
#include "EnemyAISubsystem.h"   // Owner->（AI 自己的状态都问拥有者）
#include "HexMapSubsystem.h"   // 按阵营枚举城/兵
#include "HexCity.h"           // AHexCity*（守军/人口/征兵/出兵）
#include "HexSoldier.h"        // AHexSoldier*（IsDead / GetHexCoord）
#include "HexBuilding.h"       // AHexBuilding* + EBuildingType + EHexContentType
#include "BuildingSubsystem.h" // GetCanBuildTilesInRange
#include "HexMathLibrary.h"    // UHexMathLibrary::HexDistance
#include "HexGridManager.h"     // EHexFaction（多 AI 敌对判定，修复硬编码 Player/Neutral 的 bug）
#include "DiplomacySubsystem.h" // UDiplomacySubsystem::IsHostileFaction

namespace EnemyAI
{

// 收集与我方敌对的全部阵营的军队/城池：走 UDiplomacySubsystem::IsHostileFaction 统一判定
// （原代码把"敌人"硬编码成 Player/Neutral ⇒ 多 AI 互斗时被别的 AI 打也不防守、不还手）。
void CollectHostileSoldiers(const UEnemyAISubsystem* Owner, TArray<AHexSoldier*>& Out)
{
	UHexMapSubsystem* Map = Owner->GetMap();
	if (!Map)
	{
		return;
	}
	// 外交子系统：统一敌对判定（群雄混战：所有非中立、非同阵营皆敌对）。
	UDiplomacySubsystem* Dip = Map->GetWorld()->GetSubsystem<UDiplomacySubsystem>();
	for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction F = static_cast<EHexFaction>(i);
		if (F == EHexFaction::None || F == Owner->GetFaction())
		{
			continue;
		}
		// 军队判定沿用原意：中立军队也算敌（原代码无条件包含 Neutral）。
		if (F != EHexFaction::Neutral && !(Dip && Dip->IsHostileFaction(Owner->GetFaction(), F)))
		{
			continue;
		}
		Out.Append(Map->GetSoldiersOfFaction(F));
	}
}

// bIncludeNeutral：攻城目标是否把中立城算敌（原逻辑按 bAttackNeutral 决定）；防守/猎军不传此开关（中立军队恒为敌）。
void CollectHostileCities(const UEnemyAISubsystem* Owner, TArray<AHexCity*>& Out, bool bIncludeNeutral)
{
	UHexMapSubsystem* Map = Owner->GetMap();
	if (!Map)
	{
		return;
	}
	UDiplomacySubsystem* Dip = Map->GetWorld()->GetSubsystem<UDiplomacySubsystem>();
	for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction F = static_cast<EHexFaction>(i);
		if (F == EHexFaction::None || F == Owner->GetFaction())
		{
			continue;
		}
		if (F == EHexFaction::Neutral)
		{
			if (bIncludeNeutral)
			{
				Out.Append(Map->GetCitiesOfFaction(F));
			}
			continue;
		}
		if (Dip && Dip->IsHostileFaction(Owner->GetFaction(), F))
		{
			Out.Append(Map->GetCitiesOfFaction(F));
		}
	}
}

// —— 人力预算（2026-09-29：人口=兵源后新增，语义见头文件）——

bool IsManpowerLimited(const UEnemyAISubsystem* Owner)
{
	return Owner->BaseParams.MaxConscriptionRatio > 0.f;
}

int32 ExtraConscriptableByManpower(const UEnemyAISubsystem* Owner, const AHexCity* City)
{
	if (!IsManpowerLimited(Owner) || !City)
	{
		return MAX_int32;
	}
	// 统一折算成"人"：总人力 = 在民人口 + 在役兵×每兵人口；用 总人力×上限 当在役上限（别抽空城）
	const int32 TroopsPerCitizen = FMath::Max(1, City->TroopsPerCitizen);
	const int32 InServicePeople = City->GetTroops() * TroopsPerCitizen;
	const int32 TotalPeople = City->GetPopulation() + InServicePeople;
	const int32 AllowedPeople = FMath::FloorToInt(static_cast<float>(TotalPeople) * Owner->BaseParams.MaxConscriptionRatio);
	const int32 AllowedTroops = AllowedPeople / TroopsPerCitizen;
	return FMath::Max(0, AllowedTroops - City->GetTroops());
}

int32 GetManpowerTroopCap(const UEnemyAISubsystem* Owner)
{
	if (!IsManpowerLimited(Owner) || !Owner->GetMap())
	{
		return MAX_int32;
	}
	int32 Cap = 0;
	for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
	{
		if (C)
		{
			// 同 ExtraConscriptableByManpower 的量纲：先折算成"人"，再折回"兵"。
			const int32 TroopsPerCitizen = FMath::Max(1, C->TroopsPerCitizen);
			const int32 TotalPeople = C->GetPopulation() + C->GetTroops() * TroopsPerCitizen;
			const int32 AllowedPeople = FMath::FloorToInt(static_cast<float>(TotalPeople) * Owner->BaseParams.MaxConscriptionRatio);
			Cap += AllowedPeople / TroopsPerCitizen;
		}
	}
	return Cap;
}

	// 我方城池的容量上限（MaxTroops<=0 = 无上限，不计入）。阈值封顶用。
	static int32 MaxCityTroopCapacity(const UEnemyAISubsystem* Owner)
	{
		if (!Owner->GetMap())
		{
			return 0;
		}
		int32 MaxCap = 0;
		for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
		{
			if (C && C->MaxTroops > 0)
			{
				MaxCap = FMath::Max(MaxCap, C->MaxTroops);
			}
		}
		return MaxCap;
	}

int32 GetEffectiveAttackLine(const UEnemyAISubsystem* Owner)
{
	int32 Line;
	if (Owner->BaseParams.AttackLine > 0)
	{
		Line = Owner->BaseParams.AttackLine; // 固定阈值
	}
	else
	{
		// 自适应：随巅峰兵力缩放 + 下限保护（防 T1 梭哈）；⚠ 不能按 MaxTroops 比例算（那是虚高容量）
		const int32 Scaled = FMath::FloorToInt(static_cast<float>(Owner->GetPeakGarrison(Owner->GetFaction())) * Owner->GetReserveFraction(Owner->GetFaction()));
		Line = FMath::Max(Owner->GetMinReserve(Owner->GetFaction()), Scaled);
	}

	// 封顶到敌城最大容量：PeakGarrison 单调只增，可能把阈值顶过城池硬上限(如200)，
	// 导致没有任何城能"溢出"→ 永不进攻、敌人卡死。故阈值不超过实际可达的最大守军。
	if (const int32 MaxCap = MaxCityTroopCapacity(Owner); MaxCap > 0)
	{
		Line = FMath::Min(Line, MaxCap);
	}

	// 阈值不能超过人力能支撑的兵力，否则永远够不着 ⇒ 反复征兵被拒；未启用从军率时本步不生效
	if (const int32 ManpowerCap = GetManpowerTroopCap(Owner); ManpowerCap != MAX_int32)
	{
		Line = FMath::Min(Line, ManpowerCap);
	}
	return Line;
}

	// 目标城距"我方国土"的最近距离（到任一己方城；我方已无城 → 0，退化成只看守军）。
	static int32 DistanceToOwnTerritory(const TArray<AHexCity*>& OwnCities, const AHexCity* Target)
	{
		int32 Dist = MAX_int32;
		for (AHexCity* EC : OwnCities)
		{
			if (EC)
			{
				Dist = FMath::Min(Dist, UHexMathLibrary::HexDistance(EC->GetHexCoord(), Target->GetHexCoord()));
			}
		}
		return (Dist == MAX_int32) ? 0 : Dist;
	}

// 候选中按"近 + 弱"取最小：打分 = 守军 + 距本方国土格数 × TargetDistanceWeight。
// ★契约：不许加"距离 > 半径就不看"的硬筛子（角落残敌会成免疫区、AI 永久停攻）；远只折算成代价。
static AHexCity* PickCheapestTarget(const UEnemyAISubsystem* Owner, const TArray<AHexCity*>& Candidates,
	const TArray<AHexCity*>& OwnCities)
{
	// 兼容旋钮：SupplyRange > 0 时恢复旧的硬筛子（对照实验 / 老手难度用）
	const int32 SupplyRange = Owner->GetSupplyRange(Owner->GetFaction());
	AHexCity* Best = nullptr;
	int32 BestScore = MAX_int32;
	for (AHexCity* Cand : Candidates)
	{
		if (!Cand)
		{
			continue;
		}
		const int32 Dist = DistanceToOwnTerritory(OwnCities, Cand);
		if (SupplyRange > 0 && Dist > SupplyRange)
		{
			continue;
		}
		const int32 Score = Cand->GetTroops() + Dist * Owner->BaseParams.TargetDistanceWeight;
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Cand;
		}
	}
	return Best;
}

AHexCity* FindWeakestReachableCity(const UEnemyAISubsystem* Owner)
{
	UHexMapSubsystem* Map = Owner->GetMap();
	if (!Map)
	{
		return nullptr;
	}

	// 方向表模式：所有出征都服务"本回合定下的那个方向"，不再各自找最弱的城。
	// 缺兵只作为方向表里的负票（影响选哪条方向），**不在这里硬拦**——
	// 硬拦过一次：早期各城都不到出兵线时"可投兵力"恒为 0，AI 一步不动、0 占领。
	if (Owner->DirectionMode > 0)
	{
		if (const FEnemyAIDirection* Dir = Owner->GetDirection(Owner->GetFaction()))
		{
			AHexCity* T = Dir->Target.Get();
			if (T && !T->IsDead())
			{
				return T;
			}
		}
		return nullptr;
	}

	const TArray<AHexCity*> OwnCities = Map->GetCitiesOfFaction(Owner->GetFaction());

	// 候选 = 所有与我方敌对的城池（含其它 AI 阵营；中立按 bAttackNeutral）
	TArray<AHexCity*> Candidates;
	CollectHostileCities(Owner, Candidates, Owner->BaseParams.bAttackNeutral);

	return PickCheapestTarget(Owner, Candidates, OwnCities);
}

bool IsHuntableEnemy(const AHexSoldier* S)
{
	// 判据：活着 + 不在撤退 + 不是正在进城（排除后两类是防无限追击 / 追已脱离战场的兵）
	return S && !S->IsDead()
		&& !S->ShouldRetreat()
		&& S->CurrentMission.Type != EHexMissionType::EnterCity;
}

AHexSoldier* FindHostileArmyNear(const UEnemyAISubsystem* Owner, const AHexCity* Target, int32 Range)
{
	if (!Target || Range < 0 || !Owner->GetMap())
	{
		return nullptr;
	}

	// 只认与我方敌对阵营（含其它 AI、中立）且存活的军队
	TArray<AHexSoldier*> Candidates;
	CollectHostileSoldiers(Owner, Candidates);

	AHexSoldier* Best = nullptr;
	int32 BestDist = MAX_int32;
	const FHexCoord Center = Target->GetHexCoord();
	for (AHexSoldier* S : Candidates)
	{
		if (!IsHuntableEnemy(S))
		{
			continue;
		}
		const int32 D = UHexMathLibrary::HexDistance(Center, S->GetHexCoord());
		if (D <= Range && D < BestDist)
		{
			BestDist = D;
			Best = S;
		}
	}
	return Best;
}

int32 CountIdleSoldiers(const UEnemyAISubsystem* Owner)
{
	if (!Owner->GetMap())
	{
		return 0;
	}
	int32 N = 0;
	for (AHexSoldier* S : Owner->GetMap()->GetSoldiersOfFaction(Owner->GetFaction()))
	{
		if (S && S->CurrentMission.Type == EHexMissionType::Idle && !Owner->WasSoldierCommandedThisTurn(S))
		{
			N++;
		}
	}
	return N;
}

int32 CountOverflowCities(const UEnemyAISubsystem* Owner)
{
	if (!Owner->GetMap())
	{
		return 0;
	}
	const int32 Line = GetEffectiveAttackLine(Owner);
	int32 N = 0;
	for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
	{
		if (C && C->GetTroops() >= Line)
		{
			N++;
		}
	}
	return N;
}

// 按"离 Target 的格数"升序排：紧急回防时让最近的城先出兵。
static void SortByNearestTo(TArray<AHexCity*>& Cities, const AHexCity* Target)
{
	Cities.Sort([Target](const AHexCity& A, const AHexCity& B)
	{
		return UHexMathLibrary::HexDistance(A.GetHexCoord(), Target->GetHexCoord())
		     < UHexMathLibrary::HexDistance(B.GetHexCoord(), Target->GetHexCoord());
	});
}

// 出兵留守底线 = max(EmergencyMinKeep, 阈值 × 保留比例)；紧急时保留比例更低（老家被围宁可少留）。
static int32 ComputeKeepFloor(const UEnemyAISubsystem* Owner, int32 Line, bool bEmergency)
{
	const float Reserve = bEmergency
		? Owner->GetEmergencyReserveFraction(Owner->GetFaction())
		: Owner->GetDefenseReserveFraction(Owner->GetFaction());
	return FMath::Max(Owner->BaseParams.EmergencyMinKeep,
		FMath::FloorToInt(static_cast<float>(Line) * Reserve));
}

// 指挥一个已有的空闲兵（无任务且本回合没指挥过）：占 1 书。没有则 nullptr。
static AHexSoldier* TakeIdleSoldier(UEnemyAISubsystem* Owner, UHexMapSubsystem* Map)
{
	for (AHexSoldier* S : Map->GetSoldiersOfFaction(Owner->GetFaction()))
	{
		if (!S || Owner->WasSoldierCommandedThisTurn(S) || S->CurrentMission.Type != EHexMissionType::Idle)
		{
			continue; // 本回合已指挥过 / 已有任务的兵不抢
		}
		Owner->MarkSoldierCommandedThisTurn(S);
		Owner->ConsumeBook();
		return S;
	}
	return nullptr;
}

// 本次出击出哪种兵：按 RangedRatio 补缺口 —— 现有部队里远程占比低于目标就出远程，否则近战。
// 为什么用"补缺口"而不是掷骰子：确定性（回放/两跑指纹一致），且天然形成"近战在前、远程在后"的混编阵型。
static EHexSoldierType PickLaunchType(const UEnemyAISubsystem* Owner)
{
	const float Ratio = FMath::Clamp(Owner->BaseParams.RangedRatio, 0.f, 1.f);
	if (Ratio <= 0.f)
	{
		return EHexSoldierType::Melee;
	}
	if (Ratio >= 1.f)
	{
		return EHexSoldierType::Ranged;
	}

	// 表里没配远程兵 → 指定也没用，直接近战
	const TSubclassOf<AHexSoldier> RangedClass = AHexSoldier::ClassOfType(EHexSoldierType::Ranged);
	if (!RangedClass)
	{
		return EHexSoldierType::Melee;
	}

	UHexMapSubsystem* Map = Owner->GetMap();
	if (!Map)
	{
		return EHexSoldierType::Melee;
	}
	int32 Ranged = 0, Total = 0;
	for (const AHexSoldier* S : Map->GetSoldiersOfFaction(Owner->GetFaction()))
	{
		if (!S)
		{
			continue;
		}
		++Total;
		if (S->GetClass() == RangedClass)
		{
			++Ranged;
		}
	}
	const float Current = (Total > 0) ? static_cast<float>(Ranged) / static_cast<float>(Total) : 0.f;
	return (Current < Ratio) ? EHexSoldierType::Ranged : EHexSoldierType::Melee;
}

// 从一座城出兵成军：平时只从攒够阈值的城出击（天然溢出优先，满编压线城改抽打击部队），
// 紧急时允许低于阈值抽兵。该城不满足条件 / 出兵失败 → nullptr（调用方换下一座城）。
static AHexSoldier* TryLaunchFromCity(UEnemyAISubsystem* Owner, AHexCity* City, int32 Line, int32 Keep,
	bool bEmergency, const AHexCity* EmergencyNear)
{
	if (Owner->WasCityLaunchedThisTurn(City))
	{
		return nullptr;
	}
	if (bEmergency && City == EmergencyNear)
	{
		return nullptr; // 被围城是接收方，不从它自己抽兵
	}
	const int32 Troops = City->GetTroops();
	if (!bEmergency && Troops < Line)
	{
		return nullptr; // 平时：没攒够阈值，留家待发展，不抽
	}
	const int32 MaxSpare = Troops - Keep; // 可抽上限（留守底线）
	if (MaxSpare < Owner->BaseParams.MinLaunchForce)
	{
		return nullptr; // 抽了守军就见底，宁可守家
	}
	if (!bEmergency && !FindWeakestReachableCity(Owner))
	{
		return nullptr; // 平时：该城找不到可达目标，试别的城
	}

	const int32 Overflow = Troops - Line;
	const int32 Launch = bEmergency ? MaxSpare : ((Overflow > 0) ? Overflow : MaxSpare);
	// 出兵自带粮（按出击兵力给一点补给，避免行军即饿死；不抽空城池）
	const int32 Food = FMath::Min(City->GetResource(EResourceType::Food), Launch);
	// 兵种：按 RangedRatio 补缺口（近战/远程混编）；表里没配该兵种时 IssueUnit 内部退回城的默认兵种
	const EHexSoldierType Type = PickLaunchType(Owner);
	AHexSoldier* Soldier = City->IssueUnit(Launch, Food, 0, Type);
	if (!Soldier)
	{
		return nullptr; // 出兵失败（无相邻空格/兵力不足），试别的城
	}
	// 读得出来"到底出了什么兵"：旋钮没生效 / 表没配 Ranged 时，这里会显示实际类名
	UE_LOG(LogEnemyAI, Log, TEXT("[出兵] %s 出击 %d（兵种=%s 实际类=%s）"), *City->GetShortName(), Launch,
		*StaticEnum<EHexSoldierType>()->GetNameStringByValue(static_cast<int64>(Type)), *Soldier->GetClass()->GetName());
	Owner->MarkCityLaunchedThisTurn(City);
	Owner->ConsumeBook();
	return Soldier;
}

AHexSoldier* AcquireCombatUnit(UEnemyAISubsystem* Owner, bool bEmergency, const AHexCity* EmergencyNear)
{
	UHexMapSubsystem* Map = Owner->GetMap();
	if (!Map)
	{
		return nullptr;
	}

	// 1) 指挥已有空闲敌兵（无任务者）：占 1 书
	if (AHexSoldier* Idle = TakeIdleSoldier(Owner, Map))
	{
		return Idle;
	}

	// 2) 从敌城出兵成军：占 1 书。平时只从攒够阈值的城出击（保留 DefenseReserveFraction 底线）；
	//    紧急回防允许从低于阈值的城抽兵增援被围城，只保留 EmergencyReserveFraction（且不低于 EmergencyMinKeep）。
	const int32 Line = GetEffectiveAttackLine(Owner);
	const int32 Keep = ComputeKeepFloor(Owner, Line, bEmergency);

	TArray<AHexCity*> Sources = Map->GetCitiesOfFaction(Owner->GetFaction());

	// 方向表模式：只有离目标近的城往前线送兵。远处城把兵留在家里发展/防守——
	// 全帝国每座城一起往一个方向推，兵会在路上饿死（实测饥荒 34 → 1583）。
	if (Owner->DirectionMode > 0)
	{
		if (const FEnemyAIDirection* Dir = Owner->GetDirection(Owner->GetFaction()))
		{
			if (const AHexCity* Goal = Dir->Target.Get())
			{
				TArray<AHexCity*> Near;
				for (AHexCity* C : Sources)
				{
					if (C && UHexMathLibrary::HexDistance(C->GetHexCoord(), Goal->GetHexCoord()) <= Owner->DirectionLaunchRadius)
					{
						Near.Add(C);
					}
				}
				if (Near.Num() > 0)
				{
					Sources = Near;
				}
			}
		}
	}

	if (bEmergency && EmergencyNear)
	{
		SortByNearestTo(Sources, EmergencyNear); // 就近防守：离被围城最近的城先出兵
	}

	for (AHexCity* C : Sources)
	{
		if (!C)
		{
			continue;
		}
		if (AHexSoldier* S = TryLaunchFromCity(Owner, C, Line, Keep, bEmergency, EmergencyNear))
		{
			return S;
		}
	}
	return nullptr;
}

// 某城是否受威胁（Range 内有可追敌兵），OutNearest = 最近敌兵距离（无威胁城也照样算出来）。
static bool EvaluateThreat(const AHexCity* City, const TArray<AHexSoldier*>& Hostiles, int32 Range, int32& OutNearest)
{
	bool bThreatened = false;
	OutNearest = MAX_int32;
	for (AHexSoldier* H : Hostiles)
	{
		if (!IsHuntableEnemy(H))
		{
			continue;
		}
		const int32 D = UHexMathLibrary::HexDistance(City->GetHexCoord(), H->GetHexCoord());
		OutNearest = FMath::Min(OutNearest, D);
		if (D <= Range)
		{
			bThreatened = true;
		}
	}
	return bThreatened;
}

AHexCity* FindThreatenedOwnCity(const UEnemyAISubsystem* Owner, int32 Range)
{
	if (!Owner->GetMap() || Range < 0)
	{
		return nullptr;
	}

	// 势场模式：用"敌对影响力是否压过我"判受压，而不是"半径内有没有敌兵"。
	// 区别是时间尺度——半径判定只能看见已经贴脸的兵（反应必然迟到），
	// 势场能看见"正在往这边集结"的那一波（还差几步就到）。
	if (Owner->FieldMode > 0)
	{
		const FEnemyAIInfluenceField& Field = Owner->GetInfluenceField();
		if (Field.IsValid())
		{
			AHexCity* Best = nullptr;
			float BestRatio = Owner->FieldThreatRatio;
			for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
			{
				if (!C)
				{
					continue;
				}
				const FHexCoord At = C->GetHexCoord();
				const float Enemy = Field.HostileThreatAt(At, Owner->GetFaction());
				const float Mine  = Field.ThreatAt(At, Owner->GetFaction());
				const float Ratio = Enemy / FMath::Max(1.f, Mine);
				if (Ratio > BestRatio)
				{
					BestRatio = Ratio;
					Best = C;
				}
			}
			if (Best)
			{
				const FHexCoord At = Best->GetHexCoord();
				UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   势场受压：%s 敌=%.0f 我=%.0f 比=%.2f（门槛%.2f）"),
					*Best->GetShortName(),
					Field.HostileThreatAt(At, Owner->GetFaction()),
					Field.ThreatAt(At, Owner->GetFaction()), BestRatio, Owner->FieldThreatRatio);
			}
			return Best;
		}
	}

	TArray<AHexSoldier*> Hostiles;
	CollectHostileSoldiers(Owner, Hostiles);
	if (Hostiles.Num() == 0)
	{
		return nullptr;
	}

	AHexCity* Best = nullptr;
	int32 BestThreat = MAX_int32; // 取"受威胁且守军最薄弱"的城（最需救援）
	for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
	{
		if (!C)
		{
			continue;
		}
		int32 Nearest = MAX_int32;
		if (!EvaluateThreat(C, Hostiles, Range, Nearest))
		{
			continue;
		}
		const int32 Weakness = Nearest * 100000 + C->GetTroops(); // 越近、守军越少越优先
		if (Weakness < BestThreat)
		{
			BestThreat = Weakness;
			Best = C;
		}
	}
	return Best;
}

} // namespace EnemyAI
