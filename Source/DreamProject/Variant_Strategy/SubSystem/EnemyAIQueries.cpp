// EnemyAIQueries.cpp - 敌方 AI 共享查询/原子操作的实现

#include "EnemyAIQueries.h"
#include "HexMapSubsystem.h"   // 按阵营枚举城/兵
#include "HexCity.h"           // AHexCity*（GetTroops / IssueUnit / OrderConscript / GetResource / BuildBuilding）
#include "HexSoldier.h"        // AHexSoldier*（IsDead / GetHexCoord）
#include "HexBuilding.h"       // AHexBuilding* + EBuildingType + EHexContentType
#include "BuildingSubsystem.h" // GetCanBuildTilesInRange
#include "HexMathLibrary.h"    // UHexMathLibrary::HexDistance
#include "HexGridManager.h"     // EHexFaction（多 AI 敌对判定，修复硬编码 Player/Neutral 的 bug）
#include "DiplomacySubsystem.h" // UDiplomacySubsystem::IsHostileFaction

namespace EnemyAI
{

// 收集与我方敌对的全部阵营的军队/城池。
// 关键修复：原代码把"敌人"硬编码为 Player/Neutral，导致多 AI 互斗时根本不把"其它 AI 阵营"当敌人——
// 被其它 AI 攻击时 FindThreatenedOwnCity 返回 null、不派兵防守，也不主动进攻其它 AI 的城。
// 改用 UDiplomacySubsystem::IsHostileFaction 统一判定（群雄混战：所有非中立、非同阵营皆敌对）。
static void CollectHostileSoldiers(const FEnemyAITurn& T, TArray<AHexSoldier*>& Out)
{
	UHexMapSubsystem* Map = T.World.Map;
	if (!Map)
	{
		return;
	}
	// 外交子系统：统一敌对判定（群雄混战：所有非中立、非同阵营皆敌对）。
	UDiplomacySubsystem* Dip = Map->GetWorld()->GetSubsystem<UDiplomacySubsystem>();
	for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction F = static_cast<EHexFaction>(i);
		if (F == EHexFaction::None || F == T.World.SelfFaction)
		{
			continue;
		}
		// 军队判定沿用原意：中立军队也算敌（原代码无条件包含 Neutral）。
		if (F != EHexFaction::Neutral && !(Dip && Dip->IsHostileFaction(T.World.SelfFaction, F)))
		{
			continue;
		}
		Out.Append(Map->GetSoldiersOfFaction(F));
	}
}

// bIncludeNeutral：攻城目标是否把中立城算敌（原逻辑按 bAttackNeutral 决定）；防守/猎军不传此开关（中立军队恒为敌）。
static void CollectHostileCities(const FEnemyAITurn& T, TArray<AHexCity*>& Out, bool bIncludeNeutral)
{
	UHexMapSubsystem* Map = T.World.Map;
	if (!Map)
	{
		return;
	}
	UDiplomacySubsystem* Dip = Map->GetWorld()->GetSubsystem<UDiplomacySubsystem>();
	for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction F = static_cast<EHexFaction>(i);
		if (F == EHexFaction::None || F == T.World.SelfFaction)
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
		if (Dip && Dip->IsHostileFaction(T.World.SelfFaction, F))
		{
			Out.Append(Map->GetCitiesOfFaction(F));
		}
	}
}

int32 GetEffectiveAttackLine(const FEnemyAITurn& T)
{
	int32 Line;
	if (T.Cfg.AttackLine > 0)
	{
		Line = T.Cfg.AttackLine; // 固定阈值
	}
	else
	{
		// 自适应：随敌方巅峰兵力缩放，且有下限保护（防 T1 梭哈全军）。
		// 不按 MaxTroops 比例——MaxTroops 只是容量上限(蓝图填 100000)，远大于实际兵力，
		// 按它算会得出永远达不了的阈值（之前 70000 的蠢 bug 就是这来的）。
		const int32 Scaled = FMath::FloorToInt(static_cast<float>(T.World.PeakGarrison) * T.Cfg.ReserveFraction);
		Line = FMath::Max(T.Cfg.MinReserve, Scaled);
	}

	// 封顶到敌城最大容量：PeakGarrison 单调只增，可能把阈值顶过城池硬上限(如200)，
	// 导致没有任何城能"溢出"→ 永不进攻、敌人卡死。故阈值不超过实际可达的最大守军。
	if (T.World.Map)
	{
		int32 MaxCap = 0;
		for (AHexCity* C : T.World.Map->GetCitiesOfFaction(T.World.SelfFaction))
		{
			if (C && C->MaxTroops > 0)
			{
				MaxCap = FMath::Max(MaxCap, C->MaxTroops);
			}
		}
		if (MaxCap > 0)
		{
			Line = FMath::Min(Line, MaxCap);
		}
	}
	return Line;
}

AHexCity* FindWeakestReachableCity(const FEnemyAITurn& T)
{
	UHexMapSubsystem* Map = T.World.Map;
	if (!Map)
	{
		return nullptr;
	}

	TArray<AHexCity*> EnemyCities = Map->GetCitiesOfFaction(T.World.SelfFaction);

	// 候选 = 所有与我方敌对的城池（含其它 AI 阵营；中立按 bAttackNeutral）
	TArray<AHexCity*> Candidates;
	CollectHostileCities(T, Candidates, T.Cfg.bAttackNeutral);

	AHexCity* Best = nullptr;
	int32 BestTroops = MAX_int32;
	for (AHexCity* Cand : Candidates)
	{
		if (!Cand)
		{
			continue;
		}
		// 兵站过滤：与任意敌城六边形距离 <= SupplyRange 才可达（远城补给线过长，不打）
		bool bReachable = false;
		for (AHexCity* EC : EnemyCities)
		{
			if (!EC)
			{
				continue;
			}
			if (UHexMathLibrary::HexDistance(EC->GetHexCoord(), Cand->GetHexCoord()) <= T.Cfg.SupplyRange)
			{
				bReachable = true;
				break;
			}
		}
		if (!bReachable)
		{
			continue;
		}
		const int32 Tr = Cand->GetTroops();
		if (Tr < BestTroops)
		{
			BestTroops = Tr;
			Best = Cand;
		}
	}
	return Best;
}

AHexSoldier* FindHostileArmyNear(const FEnemyAITurn& T, const AHexCity* Target, int32 Range)
{
	if (!Target || Range < 0 || !T.World.Map)
	{
		return nullptr;
	}

	// 只认与我方敌对阵营（含其它 AI、中立）且存活的军队
	TArray<AHexSoldier*> Candidates;
	CollectHostileSoldiers(T, Candidates);

	AHexSoldier* Best = nullptr;
	int32 BestDist = MAX_int32;
	const FHexCoord Center = Target->GetHexCoord();
	for (AHexSoldier* S : Candidates)
	{
		if (!S || S->IsDead())
		{
			continue;
		}
		// 不追逃兵：正在撤退(或已下撤城指令)的敌军让其撤下，避免"一边跑一边追"死循环。
		if (S->ShouldRetreat() || S->CurrentMission.Type == EHexMissionType::EnterCity)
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

int32 CountIdleSoldiers(const FEnemyAITurn& T)
{
	if (!T.World.Map)
	{
		return 0;
	}
	int32 N = 0;
	for (AHexSoldier* S : T.World.Map->GetSoldiersOfFaction(T.World.SelfFaction))
	{
		if (S && S->CurrentMission.Type == EHexMissionType::Idle && !T.Ledger.CommandedSoldiers.Contains(S))
		{
			N++;
		}
	}
	return N;
}

int32 CountOverflowCities(const FEnemyAITurn& T)
{
	if (!T.World.Map)
	{
		return 0;
	}
	const int32 Line = GetEffectiveAttackLine(T);
	int32 N = 0;
	for (AHexCity* C : T.World.Map->GetCitiesOfFaction(T.World.SelfFaction))
	{
		if (C && C->GetTroops() >= Line)
		{
			N++;
		}
	}
	return N;
}

int32 CountBelowThresholdCities(const FEnemyAITurn& T)
{
	if (!T.World.Map)
	{
		return 0;
	}
	const int32 Line = GetEffectiveAttackLine(T);
	int32 N = 0;
	for (AHexCity* C : T.World.Map->GetCitiesOfFaction(T.World.SelfFaction))
	{
		// 满员城（已达自身 MaxTroops 上限）即使低于阈值也"无法再发展"，不计入可行数。
		// 否则会让 Develop::Score 误判为可行 → 执行失败被拉黑 → 整回合卡死。
		if (!C)
		{
			continue;
		}
		const int32 Cap = C->MaxTroops > 0 ? C->MaxTroops : MAX_int32; // MaxTroops<=0 表示无上限
		if (C->GetTroops() < Line && C->GetTroops() < Cap)
		{
			N++;
		}
	}
	return N;
}

bool TryBuild(FEnemyAITurn& T)
{
	UHexMapSubsystem* Map = T.World.Map;
	UBuildingSubsystem* BuildSys = T.World.Build;
	if (!Map || !BuildSys)
	{
		return false;
	}

	auto EnumName = [](EBuildingType Ty) -> FString
	{
		if (const UEnum* E = StaticEnum<EBuildingType>())
		{
			return E->GetNameStringByValue(static_cast<int64>(Ty));
		}
		return TEXT("?");
	};

	TArray<AHexCity*> EnemyCities = Map->GetCitiesOfFaction(T.World.SelfFaction);
	for (AHexCity* C : EnemyCities)
	{
		if (!C)
		{
			continue;
		}
		if (T.Ledger.BuiltCities.Contains(C))
		{
			continue; // 本回合该城已造过 1 座，跳过（一回合最多 1 座，避免连造并排）
		}
		const int32 Line = GetEffectiveAttackLine(T);
		if (C->GetTroops() >= Line)
		{
			continue; // 只给未达阈值城发展（已就绪的城不造）
		}

		// 选发展建筑类型（带阵营个性，避免每个阵营千篇一律先造同一种）：
		//  1) 粮储备偏低（GetFoodPercent<0.34 ≈ 不足10天粮）→ Farm 续粮（生存优先，不随个性）；
		//  2) 失衡：农场数 < 主建筑数 → 补 Farm 平衡；主建筑数 < 农场数 → 补主建筑；
		//  3) 平衡（两者相等）→ 按阵营 EconomyBias：偏经济造主建筑(产金→加速征兵)，偏囤粮造 Farm。
		// 注：MaxDevelopBuildings 是「每类」上限（默认各2），故一城最多 2主建 + 2农场。
		int32 OwnedPrimary = 0; // DevelopBuildingType 数量
		int32 OwnedFarm = 0;
		for (AHexBuilding* B : C->OwnedBuildings)
		{
			if (!B) continue;
			if (B->BuildingType == EBuildingType::Farm) OwnedFarm++;
			else if (B->BuildingType == T.Cfg.DevelopBuildingType) OwnedPrimary++;
		}
		const bool bFoodLow = C->GetFoodPercent() < 0.34f;
		EBuildingType BuildType;
		if (bFoodLow)
		{
			BuildType = EBuildingType::Farm;
		}
		else if (OwnedFarm < OwnedPrimary)
		{
			BuildType = EBuildingType::Farm; // 偏市场→补农场主动平衡
		}
		else if (OwnedPrimary < OwnedFarm)
		{
			BuildType = T.Cfg.DevelopBuildingType; // 偏农场→补主建筑
		}
		else // 平衡：阵营个性决定取向
		{
			BuildType = (T.World.Personality.EconomyBias >= 0.5f)
				? T.Cfg.DevelopBuildingType : EBuildingType::Farm;
		}
		const FString BuildName = EnumName(BuildType);

		// 选中类型已达本类上限：改选另一类（只要未满），避免城市直接跳过、彻底不动；两类都满才跳过。
		const int32 ChosenCount = (BuildType == EBuildingType::Farm) ? OwnedFarm : OwnedPrimary;
		if (ChosenCount >= T.Cfg.MaxDevelopBuildings)
		{
			const EBuildingType Other = (BuildType == EBuildingType::Farm)
				? T.Cfg.DevelopBuildingType : EBuildingType::Farm;
			const int32 OtherCount = (Other == EBuildingType::Farm) ? OwnedFarm : OwnedPrimary;
			if (OtherCount < T.Cfg.MaxDevelopBuildings)
			{
				BuildType = Other;
			}
			else
			{
				continue; // 两类都已封顶，本城本回合不再发展
			}
		}

		// 找城市范围内的可建空格（GetCanBuildTilesInRange 已按 City 内容类型过滤）
		TArray<FHexCoord> Tiles = BuildSys->GetCanBuildTilesInRange(EHexContentType::City, C->GetHexCoord());
		if (Tiles.Num() == 0)
		{
			continue; // 无空地可造
		}

		// 分散选点：先算每格「离已有建筑/城心」的分散分（分越大越外/越散），保留"从城边向外铺开"的意图；
		// 但最外圈往往有多个并列格，不再恒取同一相对角，而是按本阵营本回合随机流从中随机挑一格，
		// 让不同阵营/不同建筑落在城市不同方位，打破"每城都往同一个角堆"的机械复制感。
		TArray<int32> TileScores;
		TileScores.SetNum(Tiles.Num());
		int32 MaxSc = -1;
		for (int32 i = 0; i < Tiles.Num(); ++i)
		{
			int32 MinToBuilt = MAX_int32;
			for (AHexBuilding* B : C->OwnedBuildings)
			{
				if (B)
				{
					MinToBuilt = FMath::Min(MinToBuilt, UHexMathLibrary::HexDistance(Tiles[i], B->GetHexCoord()));
				}
			}
			const int32 Sc = (MinToBuilt == MAX_int32)
				? UHexMathLibrary::HexDistance(Tiles[i], C->GetHexCoord())
				: MinToBuilt;
			TileScores[i] = Sc;
			MaxSc = FMath::Max(MaxSc, Sc);
		}
		TArray<FHexCoord> Outer;
		for (int32 i = 0; i < Tiles.Num(); ++i)
		{
			if (TileScores[i] >= MaxSc)
			{
				Outer.Add(Tiles[i]);
			}
		}
		// 落点去重但确定性：以 阵营 + 本局随机种 + 回合 + 已发展次数 派生稳定散列，
		// 让不同阵营/不同建筑/不同对局落在城市不同方位（是"性格化的铺开"，不是随机抖动）。
		int32 Slot = 0;
		if (Outer.Num() > 0)
		{
			uint32 h = static_cast<uint32>(T.World.SelfFaction) * 2654435761u
			         ^ T.World.WorldSeed
			         ^ (static_cast<uint32>(T.World.Turn) * 40503u)
			         ^ (static_cast<uint32>(T.Ledger.DevelopCount) * 2246822519u);
			h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
			Slot = static_cast<int32>(h % static_cast<uint32>(Outer.Num()));
		}
		const FHexCoord Chosen = (Outer.Num() > 0) ? Outer[Slot] : Tiles[0];

		// 落点取分散后的 Chosen；BuildBuilding 内部会再校验成本/合法性，失败返回 false（不动账本）
		if (C->BuildBuilding(BuildType, Chosen))
		{
			T.Ledger.BuiltCities.Add(C); // 标记本回合已造，后续不再对该城造
			T.Ledger.Books--;
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   建造：%s 造 %s（%s，剩余书=%d）"),
				*C->GetName(), *BuildName,
				(BuildType == EBuildingType::Farm)
					? TEXT("补Farm(续粮/平衡/取向)")
					: TEXT("产出加成→加速征兵"),
				T.Ledger.Books);
			return true;
		}
		// 落到这：造价付不起或校验失败（BuildBuilding 已吞错），换下一座城
		UE_LOG(LogEnemyAI, Warning, TEXT("[EnemyAI]   建造失败：%s 造 %s 未通过（造价不足或未在 BuildRegistry 为 City 配置）。"), *C->GetName(), *BuildName);
	}
	return false;
}

bool TryConscript(FEnemyAITurn& T)
{
	UHexMapSubsystem* Map = T.World.Map;
	if (!Map)
	{
		return false;
	}

	// 前线目标（用于算"离前线最近"）：所有与我方敌对的城（含其它 AI；中立按 bAttackNeutral）
	TArray<AHexCity*> FrontCities;
	CollectHostileCities(T, FrontCities, T.Cfg.bAttackNeutral);

	const int32 Line = GetEffectiveAttackLine(T);

	// 收集所有"可发展"敌城：未达阈值 且 未达自身容量上限。
	// 满员城即使低于阈值（阈值可能因峰值只增而超过城池硬上限）也跳过，
	// 否则 OrderConscript 撞上限返回 0，会被误判成整次失败 → 卡死。
	TArray<AHexCity*> Eligible;
	for (AHexCity* C : Map->GetCitiesOfFaction(T.World.SelfFaction))
	{
		if (!C)
		{
			continue;
		}
		const int32 Cap = C->MaxTroops > 0 ? C->MaxTroops : MAX_int32; // MaxTroops<=0 表示无上限
		if (C->GetTroops() >= Line)
		{
			continue; // 已就绪，不发展它
		}
		if (C->GetTroops() >= Cap)
		{
			continue; // 满员，无法再征（撞上限会被拒）
		}
		Eligible.Add(C);
	}

	// 按"离前线最近"排序，前线城优先攒兵
	Eligible.Sort([&](const AHexCity& A, const AHexCity& B)
	{
		auto FrontDist = [&](const AHexCity* C) -> int32
		{
			int32 D = MAX_int32;
			for (const AHexCity* FT : FrontCities)
			{
				if (FT)
				{
					D = FMath::Min(D, UHexMathLibrary::HexDistance(C->GetHexCoord(), FT->GetHexCoord()));
				}
			}
			return D;
		};
		return FrontDist(&A) < FrontDist(&B);
	});

	// 依次尝试：任一城能征到兵即成功；撞粮不足/被拒则试下一座，不再整次失败。
	for (AHexCity* C : Eligible)
	{
		const int32 Cap = C->MaxTroops > 0 ? C->MaxTroops : MAX_int32;
		const int32 Need = FMath::Min(Line, Cap) - C->GetTroops(); // 目标封顶到城池容量，避免要超出上限的兵
		if (Need <= 0)
		{
			continue;
		}
		const int32 Accepted = C->OrderConscript(Need);
		if (Accepted > 0)
		{
			T.Ledger.Books--;
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   发展：%s 征兵 +%d（需求=%d，阈值=%d，容量=%d，当前=%d，剩余书=%d）"),
				*C->GetName(), Accepted, Need, Line, Cap, C->GetTroops(), T.Ledger.Books);
			return true;
		}
		UE_LOG(LogEnemyAI, Warning, TEXT("[EnemyAI]   发展失败：%s 征兵被拒（需求=%d，可能粮不足或本城额度已满）。"), *C->GetName(), Need);
	}
	return false;
}

AHexSoldier* AcquireCombatUnit(FEnemyAITurn& T, bool bEmergency, const AHexCity* EmergencyNear)
{
	UHexMapSubsystem* Map = T.World.Map;
	if (!Map)
	{
		return nullptr;
	}

	// 1) 指挥已有空闲敌兵（无任务者）：占 1 书
	for (AHexSoldier* S : Map->GetSoldiersOfFaction(T.World.SelfFaction))
	{
		if (!S || T.Ledger.CommandedSoldiers.Contains(S))
		{
			continue;
		}
		if (S->CurrentMission.Type != EHexMissionType::Idle)
		{
			continue; // 已有任务的兵不抢
		}
		T.Ledger.CommandedSoldiers.Add(S);
		T.Ledger.Books--;
		return S;
	}

	// 2) 从敌城出兵成军：占 1 书
	//    平时(bEmergency=false)：只从攒够阈值(溢出/满编压线)的城出击，保留 DefenseReserveFraction 底线。
	//    紧急回防(bEmergency=true)：允许从低于阈值的城抽兵增援被围城，只保留 EmergencyReserveFraction
	//    底线(且不低于 EmergencyMinKeep)，并优先从离被围城最近的敌城出兵（就近防守）；被围城自身不抽。
	const int32 Line = GetEffectiveAttackLine(T);
	const int32 Keep = FMath::Max(T.Cfg.EmergencyMinKeep,
		FMath::FloorToInt(static_cast<float>(Line) * (bEmergency ? T.Cfg.EmergencyReserveFraction : T.Cfg.DefenseReserveFraction)));

	// 紧急时按"离被围城最近"排序，让最近的有兵城先出（就近防守）
	TArray<AHexCity*> Sources = Map->GetCitiesOfFaction(T.World.SelfFaction);
	if (bEmergency && EmergencyNear)
	{
		Sources.Sort([&](const AHexCity& A, const AHexCity& B)
		{
			return UHexMathLibrary::HexDistance(A.GetHexCoord(), EmergencyNear->GetHexCoord())
			     < UHexMathLibrary::HexDistance(B.GetHexCoord(), EmergencyNear->GetHexCoord());
		});
	}

	for (AHexCity* C : Sources)
	{
		if (!C || T.Ledger.LaunchedCities.Contains(C))
		{
			continue;
		}
		if (bEmergency && C == EmergencyNear)
		{
			continue; // 被围城是接收方，不从它自己抽兵
		}
		const int32 Troops = C->GetTroops();
		if (!bEmergency && Troops < Line)
		{
			continue; // 平时：没攒够阈值，留家待发展，不抽
		}
		const int32 MaxSpare = Troops - Keep; // 可抽上限（留守底线）
		if (MaxSpare < T.Cfg.MinLaunchForce)
		{
			continue; // 抽了守军就见底，宁可守家
		}
		if (!bEmergency && !FindWeakestReachableCity(T))
		{
			continue; // 平时：该城找不到可达目标，试别的城
		}
		// 平时：天然溢出优先，满编压线城(溢出=0)改抽打击部队(=MaxSpare)；紧急：直接抽打击部队
		const int32 Overflow = Troops - Line;
		const int32 Launch = bEmergency ? MaxSpare : ((Overflow > 0) ? Overflow : MaxSpare);
		// 出兵自带粮（按出击兵力给一点补给，避免行军即饿死；不抽空城池）
		const int32 Food = FMath::Min(C->GetResource(EResourceType::Food), Launch);
		AHexSoldier* Soldier = C->IssueUnit(Launch, Food, 0);
		if (!Soldier)
		{
			continue; // 出兵失败（无相邻空格/兵力不足），试别的城
		}
		T.Ledger.LaunchedCities.Add(C);
		T.Ledger.Books--;
		return Soldier;
	}
	return nullptr;
}

AHexSoldier* FindHostileArmyNearOurCities(const FEnemyAITurn& T, int32 Range)
{
	if (!T.World.Map || Range < 0)
	{
		return nullptr;
	}
	TArray<AHexSoldier*> Candidates;
	CollectHostileSoldiers(T, Candidates);

	AHexSoldier* Best = nullptr;
	int32 BestDist = MAX_int32;
	for (AHexSoldier* H : Candidates)
	{
		if (!H || H->IsDead())
		{
			continue;
		}
		// 不追逃兵：正在撤退的敌军不是威胁也不必猎杀，避免无限追击死循环。
		if (H->ShouldRetreat() || H->CurrentMission.Type == EHexMissionType::EnterCity)
		{
			continue;
		}
		// 离任意我方城池的距离（取最近的那座我城）
		int32 DistToUs = MAX_int32;
		for (AHexCity* C : T.World.Map->GetCitiesOfFaction(T.World.SelfFaction))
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

AHexCity* FindThreatenedOwnCity(const FEnemyAITurn& T, int32 Range)
{
	if (!T.World.Map || Range < 0)
	{
		return nullptr;
	}
	TArray<AHexSoldier*> Hostiles;
	CollectHostileSoldiers(T, Hostiles);
	if (Hostiles.Num() == 0)
	{
		return nullptr;
	}

	AHexCity* Best = nullptr;
	int32 BestThreat = MAX_int32; // 取"受威胁且守军最薄弱"的城（最需救援）
	for (AHexCity* C : T.World.Map->GetCitiesOfFaction(T.World.SelfFaction))
	{
		if (!C)
		{
			continue;
		}
		bool bThreatened = false;
		int32 Nearest = MAX_int32;
		for (AHexSoldier* H : Hostiles)
		{
			if (H && !H->IsDead())
			{
				// 正在撤退的敌军是在逃离，不算威胁，不计入（避免为逃兵浪费回防）。
				if (H->ShouldRetreat() || H->CurrentMission.Type == EHexMissionType::EnterCity)
				{
					continue;
				}
				const int32 D = UHexMathLibrary::HexDistance(C->GetHexCoord(), H->GetHexCoord());
				Nearest = FMath::Min(Nearest, D);
				if (D <= Range)
				{
					bThreatened = true;
				}
			}
		}
		if (!bThreatened)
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

int32 CountDraftableCities(const FEnemyAITurn& T, const AHexCity* Exclude)
{
	if (!T.World.Map)
	{
		return 0;
	}
	const int32 Line = GetEffectiveAttackLine(T);
	const int32 Keep = FMath::Max(T.Cfg.EmergencyMinKeep,
		FMath::FloorToInt(static_cast<float>(Line) * T.Cfg.EmergencyReserveFraction));
	int32 N = 0;
	for (AHexCity* C : T.World.Map->GetCitiesOfFaction(T.World.SelfFaction))
	{
		if (!C || C == Exclude)
		{
			continue;
		}
		// 自身守军超出紧急底线、且够一支最小出击兵力 → 可作为紧急增援来源
		if (C->GetTroops() - Keep >= T.Cfg.MinLaunchForce)
		{
			N++;
		}
	}
	return N;
}

} // namespace EnemyAI
