// EnemyAIAction_Develop.cpp - 发展行动实现

#include "EnemyAIAction_Develop.h"
#include "EnemyAISubsystem.h"  // Owner->（AI 自己的状态问拥有者）
#include "EnemyAIQueries.h"
#include "HexMapSubsystem.h"   // GetCitiesOfFaction（算缺口/人力余量）
#include "HexBuilding.h"       // AHexBuilding*（数主建/农场、取坐标算分散分）
#include "BuildingSubsystem.h" // UBuildingSubsystem::GetCanBuildTilesInRange
#include "HexMathLibrary.h"    // UHexMathLibrary::HexDistance

namespace
{
	// 未达出兵阈值的我方城池数（有缺口 = 需要发展）。
	// 只被发展行动用 → 从 EnemyAIQueries 搬进来（原 EnemyAI::CountBelowThresholdCities）。
	int32 CountBelowThresholdCities(const UEnemyAISubsystem* Owner)
	{
		if (!Owner->GetMap())
		{
			return 0;
		}
		const int32 Line = EnemyAI::GetEffectiveAttackLine(Owner);
		int32 N = 0;
		for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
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

	// 建筑类型名（纯日志用）。
	FString BuildingTypeName(EBuildingType Ty)
	{
		if (const UEnum* E = StaticEnum<EBuildingType>())
		{
			return E->GetNameStringByValue(static_cast<int64>(Ty));
		}
		return TEXT("?");
	}

	// 数本城已建的发展类建筑：主建筑(PrimaryType) / 农场各几座。
	void CountDevelopBuildings(const AHexCity* City, EBuildingType PrimaryType, int32& OutPrimary, int32& OutFarm)
	{
		OutPrimary = 0;
		OutFarm = 0;
		for (AHexBuilding* B : City->OwnedBuildings)
		{
			if (!B)
			{
				continue;
			}
			if (B->BuildingType == EBuildingType::Farm)
			{
				OutFarm++;
			}
			else if (B->BuildingType == PrimaryType)
			{
				OutPrimary++;
			}
		}
	}

	// 本城这次该造哪一类：断粮→Farm；失衡→补少的那类；平衡→按阵营经济取向(>=0.5 偏主建筑)。
	// 选中那类已达上限（MaxPerType 是「每类」上限）则改选另一类；两类都满 → false（本城本回合不发展）。
	bool PickDevelopBuildingType(const AHexCity* City, EBuildingType PrimaryType, int32 MaxPerType,
		float EconomyBias, EBuildingType& OutType)
	{
		int32 Primary = 0;
		int32 Farm = 0;
		CountDevelopBuildings(City, PrimaryType, Primary, Farm);

		EBuildingType Type;
		if (City->GetFoodPercent() < 0.34f)
		{
			Type = EBuildingType::Farm;      // 储粮偏低（约不足 10 天）：先续粮，不随个性
		}
		else if (Farm < Primary)
		{
			Type = EBuildingType::Farm;      // 偏市场 → 补农场主动平衡
		}
		else if (Primary < Farm)
		{
			Type = PrimaryType;              // 偏农场 → 补主建筑
		}
		else
		{
			Type = (EconomyBias >= 0.5f) ? PrimaryType : EBuildingType::Farm;
		}

		if ((Type == EBuildingType::Farm ? Farm : Primary) >= MaxPerType)
		{
			const EBuildingType Other = (Type == EBuildingType::Farm) ? PrimaryType : EBuildingType::Farm;
			if ((Other == EBuildingType::Farm ? Farm : Primary) >= MaxPerType)
			{
				return false;
			}
			Type = Other;
		}
		OutType = Type;
		return true;
	}

	// 落点：先取"离已有建筑（无则离城心）最远"的那一圈，再用 SlotSeed 派生的稳定散列从中选一格
	// —— 不同阵营/不同建筑落在不同方位（是性格化的铺开，不是随机抖动；同种子可复现）。
	FHexCoord PickSpreadTile(const AHexCity* City, const TArray<FHexCoord>& Tiles, uint32 SlotSeed)
	{
		TArray<int32> TileScores;
		TileScores.SetNum(Tiles.Num());
		int32 MaxSc = -1;
		for (int32 i = 0; i < Tiles.Num(); ++i)
		{
			int32 MinToBuilt = MAX_int32;
			for (AHexBuilding* B : City->OwnedBuildings)
			{
				if (B)
				{
					MinToBuilt = FMath::Min(MinToBuilt, UHexMathLibrary::HexDistance(Tiles[i], B->GetHexCoord()));
				}
			}
			const int32 Sc = (MinToBuilt == MAX_int32)
				? UHexMathLibrary::HexDistance(Tiles[i], City->GetHexCoord())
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
		if (Outer.Num() == 0)
		{
			return Tiles[0];
		}
		uint32 h = SlotSeed;
		h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
		return Outer[static_cast<int32>(h % static_cast<uint32>(Outer.Num()))];
	}

	// 全阵营的发展缺口 = "最缺的那座城离阈值还差多少兵"；OutHeadroom = 还能再征多少兵（未启用从军率时不算）。
	int32 ComputeDevelopGap(const UEnemyAISubsystem* Owner, int32 Line, bool bManpowerLimited, int32& OutHeadroom)
	{
		OutHeadroom = 0;
		if (!Owner->GetMap())
		{
			return 0;
		}
		int32 Gap = 0;
		for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
		{
			if (!C)
			{
				continue;
			}
			Gap = FMath::Max(Gap, Line - C->GetTroops());
			if (bManpowerLimited)   // 未启用时返回 MAX_int32，不能直接相加（会溢出）
			{
				OutHeadroom += EnemyAI::ExtraConscriptableByManpower(Owner, C);
			}
		}
		return Gap;
	}

	// 建造落点的散列种子：阵营 + 本局随机种 + 回合 + 已发展次数（决定同圈里挑哪一格，同种子可复现）。
	uint32 BuildSlotSeed(const UEnemyAISubsystem* Owner, int32 DevelopCount)
	{
		return static_cast<uint32>(Owner->GetFaction()) * 2654435761u
			^ static_cast<uint32>(Owner->GetWorldSeed())
			^ (static_cast<uint32>(Owner->GetTurn()) * 40503u)
			^ (static_cast<uint32>(DevelopCount) * 2246822519u);
	}

	// 建造成功的日志（成功路径只此一条）。
	void LogBuilt(const UEnemyAISubsystem* Owner, const AHexCity* City, EBuildingType Type, const FString& BuildName)
	{
		UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   建造：%s 造 %s（%s，剩余书=%d）"),
			*City->GetShortName(), *BuildName,
			(Type == EBuildingType::Farm) ? TEXT("补Farm(续粮/平衡/取向)") : TEXT("产出加成→加速征兵"),
			Owner->Books());
	}

	// 可发展（未达阈值且未达自身容量）的我方城。满员城即使低于阈值也跳过：
	// 否则 OrderConscript 撞上限返回 0，会被误判成整次失败 → 卡死。
	TArray<AHexCity*> CollectConscriptableCities(const UEnemyAISubsystem* Owner, int32 Line)
	{
		TArray<AHexCity*> Eligible;
		if (!Owner->GetMap())
		{
			return Eligible;
		}
		for (AHexCity* C : Owner->GetMap()->GetCitiesOfFaction(Owner->GetFaction()))
		{
			if (!C)
			{
				continue;
			}
			const int32 Cap = C->MaxTroops > 0 ? C->MaxTroops : MAX_int32; // MaxTroops<=0 表示无上限
			if (C->GetTroops() < Line && C->GetTroops() < Cap)
			{
				Eligible.Add(C);
			}
		}
		return Eligible;
	}

	// 到最近一座给定城的距离（无城则 MAX_int32）。
	int32 DistanceToNearestCity(const AHexCity* City, const TArray<AHexCity*>& Cities)
	{
		int32 D = MAX_int32;
		for (const AHexCity* C : Cities)
		{
			if (C)
			{
				D = FMath::Min(D, UHexMathLibrary::HexDistance(City->GetHexCoord(), C->GetHexCoord()));
			}
		}
		return D;
	}
} // namespace

void UEnemyAIActionDevelop::ResetTurnState()
{
	// 换阵营/换回合：清掉上一个阵营留下的痕迹（本 action 的盒子由自己管）
	BuiltCitiesThisTurn.Reset();
	DevelopCountThisTurn = 0;
}

int32 UEnemyAIActionDevelop::GetEffectiveDevelopCap() const
{
	// 与原 BuildTurn 里那行完全一致：RoundToInt(DevelopCap × (0.5 + 1.0×Expansionism))
	return FMath::RoundToInt(DevelopCap * (0.5f + 1.0f * Owner->GetPersonality(Owner->GetFaction()).Expansionism));
}

float UEnemyAIActionDevelop::Score() const
{
	// 只读评估：有书 + 未超发展封顶 + 存在未达阈值敌城 → 参与评分；否则 0
	if (Owner->Books() <= 0 || DevelopCountThisTurn >= GetEffectiveDevelopCap()
		|| CountBelowThresholdCities(Owner) == 0)
	{
		return 0.f;
	}

	const int32 Line = EnemyAI::GetEffectiveAttackLine(Owner);

	// 按 缺口占比 × 人力余量 × 迫切度 给分（缺口 = 最缺的城离阈值还差多少兵；不再用常数分）
	const bool bManpowerLimited = EnemyAI::IsManpowerLimited(Owner);
	int32 Headroom = 0;
	const int32 Gap = ComputeDevelopGap(Owner, Line, bManpowerLimited, Headroom);
	if (Gap <= 0)
	{
		return 0.f; // 已全部达标，没有可发展的缺口
	}

	// 人力余量因子：还够补上缺口 → 1；不够 → 按比例衰减；已抽到上限 → 0。
	// （抽到上限就别再征了；"破釜沉舟"由 TryConscript 的被围分组自行放开，不经这里。）
	float HeadroomFactor = 1.f;
	if (bManpowerLimited)
	{
		HeadroomFactor = FMath::Clamp(static_cast<float>(Headroom) / static_cast<float>(Gap), 0.f, 1.f);
	}

	// 缺口占比：缺得越接近阈值越值得补，避免"差一点点"和"差一整条线"付同样的行动力。
	const float GapRatio = (Line > 0) ? FMath::Clamp(static_cast<float>(Gap) / static_cast<float>(Line), 0.f, 1.f) : 1.f;

	// 迫切度：有城被敌兵压境 → 加倍看重发展（补兵 / 造田都算）。
	const float Urgency = EnemyAI::FindThreatenedOwnCity(Owner, Owner->GetDefendRange(Owner->GetFaction())) ? 2.f : 1.f;

	// 评估标准因阵营而异：发展权重高(扩张型)的阵营更爱建造，权重低的阵营更倾向去进攻/防守。
	return 50.f * Owner->GetPersonality(Owner->GetFaction()).W_Develop * GapRatio * HeadroomFactor * Urgency;
}

bool UEnemyAIActionDevelop::TryBuild()
{
	UHexMapSubsystem* Map = Owner->GetMap();
	UBuildingSubsystem* BuildSys = Owner->GetBuild();
	if (!Map || !BuildSys)
	{
		return false;
	}

	// 逐城试；任一城造成功即收工（一城一回合最多 1 座，避免连造并排）
	for (AHexCity* C : Map->GetCitiesOfFaction(Owner->GetFaction()))
	{
		if (!C || BuiltCitiesThisTurn.Contains(C))
		{
			continue;
		}
		if (TryBuildInCity(C, BuildSys))
		{
			return true;
		}
	}
	return false;
}

bool UEnemyAIActionDevelop::TryBuildInCity(AHexCity* City, UBuildingSubsystem* BuildSys)
{
	if (City->GetTroops() >= EnemyAI::GetEffectiveAttackLine(Owner))
	{
		return false; // 只给未达阈值城发展（已就绪的城不造）
	}

	EBuildingType BuildType;
	if (!PickDevelopBuildingType(City, DevelopBuildingType, MaxDevelopBuildings,
		Owner->GetPersonality(Owner->GetFaction()).EconomyBias, BuildType))
	{
		return false; // 两类经济建筑都已封顶，本城本回合不再发展
	}
	const FString BuildName = BuildingTypeName(BuildType);

	// 只挑城市范围内、己方地上的空格；否则会被 ExecuteBuild 闸门拒掉、白费一次发展。
	TArray<FHexCoord> Tiles = BuildSys->GetCanBuildTilesInRange(EHexContentType::City, City->GetHexCoord(),
		BuildType, City->Info.OwnerFaction);
	if (Tiles.Num() == 0)
	{
		return false; // 无空地可造
	}

	// 落点：最外一圈里按稳定散列挑一格（阵营/回合/已发展次数决定方位，同种子可复现）
	const FHexCoord Chosen = PickSpreadTile(City, Tiles, BuildSlotSeed(Owner, DevelopCountThisTurn));

	// BuildBuilding 内部会再校验成本/合法性；失败返回 false（不动账本），换下一座城
	if (!City->BuildBuilding(BuildType, Chosen))
	{
		UE_LOG(LogEnemyAI, Warning, TEXT("[EnemyAI]   建造失败：%s 造 %s 未通过（造价不足或未在 BuildRegistry 为 City 配置）。"),
			*City->GetShortName(), *BuildName);
		return false;
	}

	BuiltCitiesThisTurn.Add(City); // 标记本回合已造，后续不再对该城造
	Owner->ConsumeBook();
	LogBuilt(Owner, City, BuildType, BuildName);
	return true;
}

bool UEnemyAIActionDevelop::TryConscript()
{
	UHexMapSubsystem* Map = Owner->GetMap();
	if (!Map)
	{
		return false;
	}

	// 前线目标（用于算"离前线最近"）：所有与我方敌对的城（含其它 AI；中立按 bAttackNeutral）
	TArray<AHexCity*> FrontCities;
	EnemyAI::CollectHostileCities(Owner, FrontCities, Owner->BaseParams.bAttackNeutral);

	const int32 Line = EnemyAI::GetEffectiveAttackLine(Owner);
	TArray<AHexCity*> Eligible = CollectConscriptableCities(Owner, Line);

	// 按"离前线最近"排序，前线城优先攒兵
	Eligible.Sort([&FrontCities](const AHexCity& A, const AHexCity& B)
	{
		return DistanceToNearestCity(&A, FrontCities) < DistanceToNearestCity(&B, FrontCities);
	});

	// 依次尝试：任一城能征到兵即成功；撞粮不足/被拒则试下一座，不再整次失败。
	for (AHexCity* C : Eligible)
	{
		if (TryConscriptInCity(C, Line))
		{
			return true;
		}
	}
	return false;
}

bool UEnemyAIActionDevelop::TryConscriptInCity(AHexCity* City, int32 Line)
{
	const int32 Cap = City->MaxTroops > 0 ? City->MaxTroops : MAX_int32;
	int32 Need = FMath::Min(Line, Cap) - City->GetTroops(); // 目标封顶到城池容量，避免要超出上限的兵
	if (Need <= 0)
	{
		return false;
	}

	// 先问"这城现在最多接多少单"，别先下单再吃拒绝（GetMaxConscript 与 OrderConscript 同口径，
	// 先取它能直接消掉"征了才发现被拒"的噪声）。
	const int32 Avail = City->GetMaxConscript();
	if (Avail <= 0)
	{
		return false; // 本城这回合接不了单（满员/粮尽/额度用尽）
	}
	Need = FMath::Min(Need, Avail);

	// 被围 = 破釜沉舟（放开人力上限抽到底）；⚠ 判据不能用 IsBesieged()（被玩法开关挡着恒 false），半径用 BesiegeRadius
	const bool bEmergency = Owner->GetMap()->FindHostileSoldiersInRange(City->GetHexCoord(), Owner->GetFaction(),
		FMath::Max(1, City->BesiegeRadius)).Num() > 0;
	if (!bEmergency)
	{
		Need = FMath::Min(Need, EnemyAI::ExtraConscriptableByManpower(Owner, City));
	}
	if (Need <= 0)
	{
		return false; // 人力已到上限（非紧急）：换别的城 / 下回合再说
	}

	return ConscriptCity(City, Need, Line, Cap, bEmergency);
}

bool UEnemyAIActionDevelop::ConscriptCity(AHexCity* City, int32 Need, int32 Line, int32 Cap, bool bEmergency)
{
	const int32 Accepted = City->OrderConscript(Need);
	if (Accepted <= 0)
	{
		UE_LOG(LogEnemyAI, Warning, TEXT("[EnemyAI]   发展失败：%s 征兵被拒（需求=%d，可能粮不足或本城额度已满）。"), *City->GetShortName(), Need);
		return false;
	}

	Owner->ConsumeBook();
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI]   发展：%s 征兵 +%d（需求=%d，阈值=%d，容量=%d，当前=%d，人口=%d%s，剩余书=%d）"),
		*City->GetShortName(), Accepted, Need, Line, Cap, City->GetTroops(), City->GetPopulation(),
		bEmergency ? TEXT("，被围-放开人力上限") : TEXT(""), Owner->Books());
	return true;
}

bool UEnemyAIActionDevelop::Execute()
{
	// 先造经济建筑加速征兵；造不了（已够/无空地/没钱/未配置）再走征兵兜底
	if (TryBuild() || TryConscript())
	{
		DevelopCountThisTurn++;
		return true;
	}
	return false;
}
