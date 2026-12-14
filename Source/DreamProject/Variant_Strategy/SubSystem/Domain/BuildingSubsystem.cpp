// BuildingSubsystem.cpp - 建造目录查询实现

#include "BuildingSubsystem.h"
#include "HexMapSubsystem.h"   // 格子查询 / SpawnEntity 透传
#include "SelectionSubsystem.h" // 读当前悬停格 HoverCoord
#include "Core/HexGridManager.h" // FHexTile / EHexContentType / EBuildingType
#include "HexMathLibrary.h"    // UHexMathLibrary::HexDistance
#include "HexGarrisonEntity.h" // AHexGarrisonEntity（建造者钱粮接口）
#include "HexActionLogSubsystem.h" // 军队行动谱：建造进谱
#include "HexOperationLog.h" // 操作谱（纯 debug）：谁下令造了什么
#include "HexCommandCall.h"    // 回放记录：一行 HEX_REPLAY_CALL
#include "HexBuilding.h"       // AHexBuilding（Cast 落子结果）
#include "HexCity.h"           // AHexCity::GetHexCoord / GetShortName（城造的地块判据：OwnerCity 非空时读它的区域）
#include "VariantStrategyLog.h" // LogVariantStrategy


bool UBuildingSubsystem::GetBuildablesFor(EHexContentType ContentType, TArray<EBuildingType>& OutTypes) const
{
	const FBuildableList* Found = BuildCatalog.Find(ContentType);
	if (Found)
	{
		OutTypes = Found->Buildings;
		return true;
	}
	OutTypes.Reset();
	return false;
}

bool UBuildingSubsystem::GetBuildInfo(EBuildingType Type, FBuildableInfo& OutInfo) const
{
	const FBuildableInfo* Found = BuildRegistry.Find(Type);
	if (Found)
	{
		OutInfo = *Found;
		return true;
	}
	OutInfo = FBuildableInfo{};
	return false;
}

bool UBuildingSubsystem::SnapToGrid(FHexCoord Center, EHexContentType BuilderType,
                                    EBuildingType BuildingType, EHexFaction BuilderFaction) const
{
	// 预览位置跟随光标：建造目的地取 Selection 的当前悬停格 HoverCoord（bHasHover=false 即光标不在地图格上，不可建）。
	// 这样 Build 模式里 Ghost/预览每帧 tick 都对齐鼠标悬停的格，而不是某个已提交的槽。
	USelectionSubsystem* Selection = GetWorld()->GetSubsystem<USelectionSubsystem>();
	if (!Selection || !Selection->bHasHover)
	{
		return false;
	}
	const FHexCoord HoverCoord = Selection->HoverCoord;

	// 不能建在建造者自己的格（Center）上
	if (HoverCoord == Center)
	{
		return false;
	}

	// 只跟地图子系统打交道，网格管理器是它内部缓存的细节，这里不碰
	UHexMapSubsystem* Map = GetWorld()->GetSubsystem<UHexMapSubsystem>();
	if (!Map)
	{
		return false;
	}

	// 悬停格必须真实存在于已生成网格内，否则视为无效格
	FHexTile Tile;
	if (!Map->FindTile(HoverCoord, Tile))
	{
		return false;
	}

	// 该格自身是否可建（空闲 + 非水域）：占用层由 RegisterEntity 同步到 Tile；
	// 水格（Terrain == EHexTerrain::Water）一律不可建——水上不放建筑。
	const bool bTileOk = IsBuildableTile(Tile);

	// 范围判定：以 Center（建造者格）为圆心，半径取调用方传入的建造者内容类型（BuilderType）在 BuildRange 里的配置，
	// 查不到回退 DefaultBuildRange。Center 格此刻未必有建造者，不再从 Center.ContentType 反推。
	const int32 Range = GetBuildRangeFor(BuilderType);
	const bool bInRange = (Range >= 0) && (UHexMathLibrary::HexDistance(Center, HoverCoord) <= Range);

	// 有效可建 = 存在(已校验) + 空闲 + 非水域 + 非 Center + 在范围内
	if (!(bTileOk && bInRange))
	{
		return false;
	}

	// "仅己方地"限制（农田/市场等）：该格归属必须 == 建造方阵营。
	// 未提供有效阵营时一律拒——不给"不知道谁的己方地"放行。
	if (RequiresOwnedTile(BuildingType))
	{
		if (BuilderFaction == EHexFaction::None || BuilderFaction == EHexFaction::Neutral)
		{
			return false;
		}
		if (Tile.OwnerFaction != BuilderFaction)
		{
			return false;
		}
		// 城造还必须是**本城地块**（区域）：Center 就是城自己的格，它的 RegionId 就是本城区域。
		// 军队造（BuilderType 非 City）不受限 —— 前线箭塔/塔楼就该能插在敌境。
		if (BuilderType == EHexContentType::City && !IsInBuilderRegion(Tile, Map->GetRegionIdAt(Center)))
		{
			return false;
		}
	}
	return true;
}

bool UBuildingSubsystem::IsInBuilderRegion(const FHexTile& Tile, int32 BuilderRegionId) const
{
	// 判据本身只有一行；重的是"它被谁调用"与"为什么要有它"（见头文件）。
	// 0 = 未划区（保留值）：建造方地块未知时不拦（见头文件的取舍说明），格子未划区而建造方有地块 ⇒ 拦。
	return BuilderRegionId == 0 || Tile.RegionId == BuilderRegionId;
}

int32 UBuildingSubsystem::GetBuildRangeFor(EHexContentType BuilderType) const
{
	if (const int32* Found = BuildRange.Find(BuilderType))
	{
		return *Found;
	}
	return DefaultBuildRange;
}

bool UBuildingSubsystem::RequiresOwnedTile(EBuildingType Type) const
{
	if (Type == EBuildingType::None)
	{
		return false;
	}
	FBuildableInfo Info;
	return GetBuildInfo(Type, Info) && Info.bRequireOwnedTile;
}

bool UBuildingSubsystem::IsBuildableTile(const FHexTile& Tile) const
{
	// 已被城/资源/建筑等静态内容占用的格不可建
	if (Tile.ContentType != EHexContentType::None)
	{
		return false;
	}
	// 水域不可建（水格由 AHexGridManager::BakeTerrainHeights 标记 Terrain = EHexTerrain::Water）：水上不放建筑
	if (Tile.IsWater())
	{
		return false;
	}
	return true;
}

bool UBuildingSubsystem::CanAffordBuild(EBuildingType Type, const AHexGarrisonEntity* Builder) const
{
	if (!Builder)
	{
		return false;
	}

	FBuildableInfo Info;
	if (!GetBuildInfo(Type, Info))
	{
		// 查不到该建筑类型（无造价配置）视为免费 / 可建
		return true;
	}

	// 逐项比对造价与建造者库存：任一资源不足即不够
	for (const TPair<EResourceType, int32>& CostPair : Info.Cost)
	{
		const int32 Need = CostPair.Value;
		if (Need <= 0)
		{
			continue; // 该资源不要钱，跳过
		}
		if (Builder->GetResource(CostPair.Key) < Need)
		{
			return false;
		}
	}
	return true;
}

TArray<FHexCoord> UBuildingSubsystem::GetCanBuildTilesInRange(EHexContentType BuilderType, FHexCoord Center,
                                                            EBuildingType BuildingType, EHexFaction BuilderFaction) const
{
	TArray<FHexCoord> Result;

	UHexMapSubsystem* Map = GetWorld()->GetSubsystem<UHexMapSubsystem>();
	if (!Map)
	{
		return Result;
	}

	// 半径跟着建造者内容类型（BuilderType）走：查该类型在 BuildRange 里的配置，
	// Center 此刻未必有建造者，不再从 Center.ContentType 反推。查不到回退 DefaultBuildRange。
	const int32 Range = GetBuildRangeFor(BuilderType);
	if (Range < 0)
	{
		return Result;
	}

	// "仅己方地"限制：该类型必须建己方地时，只收归属 == BuilderFaction 的格；
	// 若调用方没给有效阵营，则无法判定己方地 → 直接返回空（不可建）。
	const bool bNeedOwned = RequiresOwnedTile(BuildingType);
	const bool bFactionValid = (BuilderFaction != EHexFaction::None && BuilderFaction != EHexFaction::Neutral);
	if (bNeedOwned && !bFactionValid)
	{
		return Result;
	}

	// 城造还要求"格在本城地块内"（判据唯一实现：IsInBuilderRegion）。Center 就是城自己的格。
	// 为什么候选表也要过滤：AI/UI 若挑到"颜色是己方、地块是别人的"格，会被 ExecuteBuild 闸门拒掉
	// ⇒ 白费一次发展（EnemyAI 里那条注释说的就是这个坑）。
	const int32 CenterRegion = (bNeedOwned && BuilderType == EHexContentType::City)
		? Map->GetRegionIdAt(Center) : 0;

	// 几何范围交给 Library 算（与 SnapToGrid 同款六边形范围逻辑），这里只负责领域规则：
	// 仅收“真实存在、空闲、非水域”的格（FindTile 顺带校验存在，避免误收未生成格）。
	for (const FHexCoord& Coord : UHexMathLibrary::GetTilesInRange(Center, Range))
	{
		if (Coord == Center)
		{
			continue; // 不能建在建造者自己格上
		}
		FHexTile Tile;
		if (!Map->FindTile(Coord, Tile))
		{
			continue; // 格不存在（超出已生成网格）
		}
		if (!IsBuildableTile(Tile))
		{
			continue; // 已被占用 / 水域，不可建
		}
		if (bNeedOwned && Tile.OwnerFaction != BuilderFaction)
		{
			continue; // 非己方地，不收
		}
		if (!IsInBuilderRegion(Tile, CenterRegion))
		{
			continue; // 城造：不在本城地块里的格不收（CenterRegion == 0 时本判据放行，见头文件）
		}
		Result.Add(Coord);
	}
	return Result;
}

void UBuildingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	PopulateDefaultBuildConfig();

	// 启动自检（压成一行，不刷屏）：列出"要求己方地"的建筑类型。
	// 排查"建筑被建到非己方格 / 敌方格"看这一行就够：某类型【不在】这行里 = 它没开限制、哪都能建。
	//（C++ 默认表里农田/市场为"是"；若 BuildRegistry 由蓝图/配置提供且该项没勾，就不会出现在这里。）
	{
		FString OwnedTypes;
		for (const TPair<EBuildingType, FBuildableInfo>& Pair : BuildRegistry)
		{
			if (!Pair.Value.bRequireOwnedTile)
			{
				continue;
			}
			if (!OwnedTypes.IsEmpty())
			{
				OwnedTypes += TEXT("、");
			}
			OwnedTypes += Pair.Value.DisplayName.ToString();
		}
		UE_LOG(LogVariantStrategy, Log, TEXT("[Building] 要求己方地的类型：%s"),
			OwnedTypes.IsEmpty() ? TEXT("（无）") : *OwnedTypes);
	}
}

void UBuildingSubsystem::PopulateDefaultBuildConfig()
{
	// 仅在对应表为空时注入默认值，避免覆盖蓝图里的自定义配置。
	// 这样既能开箱即用，又允许设计师在 Details 面板里覆盖。

	if (BuildRegistry.Num() == 0)
	{
		const TSubclassOf<AHexEntity> BuildingClass = AHexBuilding::StaticClass();

		FBuildableInfo FarmInfo;
		FarmInfo.BuildingClass  = BuildingClass;
		FarmInfo.DisplayName    = FText::FromString(TEXT("农田"));
		FarmInfo.BuildTurns     = 2;
		FarmInfo.Cost.Add(EResourceType::Gold, 200);
		FarmInfo.bRequireOwnedTile = true;   // 农田：只能建在己方领土
		BuildRegistry.Add(EBuildingType::Farm, FarmInfo);

		FBuildableInfo MarketInfo;
		MarketInfo.BuildingClass = BuildingClass;
		MarketInfo.DisplayName   = FText::FromString(TEXT("市场"));
		MarketInfo.BuildTurns    = 3;
		MarketInfo.Cost.Add(EResourceType::Gold, 500);
		MarketInfo.bRequireOwnedTile = true; // 市场：只能建在己方领土
		BuildRegistry.Add(EBuildingType::Market, MarketInfo);

		FBuildableInfo ArrowInfo;
		ArrowInfo.BuildingClass = BuildingClass;
		ArrowInfo.DisplayName   = FText::FromString(TEXT("箭塔"));
		ArrowInfo.BuildTurns    = 2;
		ArrowInfo.Cost.Add(EResourceType::Gold, 150);
		BuildRegistry.Add(EBuildingType::Arrow, ArrowInfo);

		FBuildableInfo TowerInfo;
		TowerInfo.BuildingClass = BuildingClass;
		TowerInfo.DisplayName   = FText::FromString(TEXT("塔楼"));
		TowerInfo.BuildTurns    = 3;
		TowerInfo.Cost.Add(EResourceType::Gold, 300);
		BuildRegistry.Add(EBuildingType::Tower, TowerInfo);

		UE_LOG(LogVariantStrategy, Log, TEXT("[Building] BuildRegistry 为空，已注入默认建筑表：农田/市场/箭塔/塔楼。"));
	}

	if (BuildCatalog.Num() == 0)
	{
		FBuildableList& CityBuilds = BuildCatalog.FindOrAdd(EHexContentType::City);
		CityBuilds.Buildings = { EBuildingType::Farm, EBuildingType::Market, EBuildingType::Arrow, EBuildingType::Tower };
		UE_LOG(LogVariantStrategy, Log, TEXT("[Building] BuildCatalog 为空，已注入默认：城池可建造 农田/市场/箭塔/塔楼。"));
	}

	if (BuildRange.Num() == 0)
	{
		BuildRange.Add(EHexContentType::City, 2);
		BuildRange.Add(EHexContentType::Building, 1);
		UE_LOG(LogVariantStrategy, Log, TEXT("[Building] BuildRange 为空，已注入默认：城池范围2 / 建筑范围1。"));
	}
}

AHexBuilding* UBuildingSubsystem::ExecuteBuild(EBuildingType Type, const FHexCoord& AtCoord,
                                               AHexGarrisonEntity* Builder, AHexCity* OwnerCity)
{
	if (!Builder)
	{
		return nullptr; // 无建造者（扣费/阵营来源缺失）
	}

	// 取该类型的建造元数据（建造成本 / 产出加成 / 建造回合 / 实体类）
	FBuildableInfo BuildInfo;
	if (!GetBuildInfo(Type, BuildInfo) || !BuildInfo.BuildingClass)
	{
		return nullptr; // 该类型未登记或无实体类
	}

	UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>();
	if (!MapSys)
	{
		return nullptr;
	}

	// 落点合法性：格必须存在、空闲、且非水域（水上一律不落建筑）。
	// 这里是权威校验——即使调用方绕过 SnapToGrid 直接调本函数，也不会建到水里。
	FHexTile BuildTile;
	if (!MapSys->FindTile(AtCoord, BuildTile) || !IsBuildableTile(BuildTile))
	{
		return nullptr;
	}

	// "仅己方地"硬闸门（农田/市场等）：目标格归属必须 == 建造者阵营。
	// 这是权威校验；SnapToGrid / GetCanBuildTilesInRange 只是给 UI/AI 的提示，最终以本闸门为准。
	// 注意：本闸门只在 BuildInfo.bRequireOwnedTile 为真时生效 —— 该标志来自 BuildRegistry，
	// 为假则本类型可建在任意空格（含敌方格）。每个需要限制的类型都必须在登记表里打开它。
	if (BuildInfo.bRequireOwnedTile)
	{
		FHexTile OwnedTile;
		const bool bFound = MapSys->FindTile(AtCoord, OwnedTile);
		if (!bFound || OwnedTile.OwnerFaction != Builder->Info.OwnerFaction)
		{
			// 只在真的拒绝时出声（通过时不打，避免刷屏）：想确认"有没有拦"，看这行在不在即可。
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[Building] 拒绝 %s @ (%d,%d)：要求己方地，格归属=%d ≠ 建造者阵营=%d"),
				*BuildInfo.DisplayName.ToString(), AtCoord.Q, AtCoord.R,
				bFound ? (int32)OwnedTile.OwnerFaction : -1,
				(int32)Builder->Info.OwnerFaction);
			return nullptr; // 非己方地，拒绝建造
		}

		// 【地块一致性 · 2026-09-24】城造（OwnerCity 非空）还必须落在**本城地块**里：
		// 区域是先到先得划的，只按颜色判会允许"城 A 在城 B 的区域里盖房"（实测农田#13 @(12,-9) 属区域 18 = City(10,-6)）。
		// 军队自建（OwnerCity == 空）不受限：前线箭塔/塔楼本来就该能插在敌境。
		if (OwnerCity)
		{
			const int32 CityRegion = MapSys->GetRegionIdAt(OwnerCity->GetHexCoord());
			if (!IsInBuilderRegion(OwnedTile, CityRegion))
			{
				UE_LOG(LogVariantStrategy, Warning,
					TEXT("[Building] 拒绝 %s @ (%d,%d)：城造只能盖在本城地块内（该格区域=%d，%s 的区域=%d）"),
					*BuildInfo.DisplayName.ToString(), AtCoord.Q, AtCoord.R,
					OwnedTile.RegionId, *OwnerCity->GetShortName(), CityRegion);
				return nullptr;
			}
		}
	}

	// 逐项校验并预扣建造成本（任一不足则整体放弃，不动账本）
	for (const TPair<EResourceType, int32>& Cost : BuildInfo.Cost)
	{
		const int32 Need = Cost.Value;
		if (Need > 0 && Builder->GetResource(Cost.Key) < Need)
		{
			return nullptr; // 建造者资源不足，放弃
		}
	}
	for (const TPair<EResourceType, int32>& Cost : BuildInfo.Cost)
	{
		if (Cost.Value > 0)
		{
			Builder->SpendResource(Cost.Key, Cost.Value); // 已确认够付，这里必成功
		}
	}

	// spawn 建筑实体（写入 Info、登记、占格统一走 MapSubsystem）
	FHexEntityInfo SpawnInfo;
	SpawnInfo.EntityType = EHexContentType::Building;
	SpawnInfo.OwnerFaction = Builder->Info.OwnerFaction;   // 建筑继承建造者阵营
	SpawnInfo.DisplayName = BuildInfo.DisplayName;

	AHexEntity* Spawned = MapSys->SpawnEntity(BuildInfo.BuildingClass, AtCoord, SpawnInfo);
	AHexBuilding* Building = Cast<AHexBuilding>(Spawned);
	if (!Building)
	{
		// spawn 失败兜底：退回已扣成本（按建造者账本）
		for (const TPair<EResourceType, int32>& Cost : BuildInfo.Cost)
		{
			if (Cost.Value > 0)
			{
				Builder->AddResource(Cost.Key, Cost.Value);
			}
		}
		return nullptr;
	}

	// 建成留名：带【建筑实名】（市场#8 (BP_Market_C_8)），
	// 这样"按建筑名过滤日志"能一路追到这一座（grep BP_Market_C_8 或 市场#8）。
	// 一并打出【落点格归属】：这一条就能判定"是不是建在自己的地上"——
	// 若"要求己方地"的类型却落在 格归属≠阵营 的格上，说明限制没生效。
	UE_LOG(LogVariantStrategy, Log,
		TEXT("[Building] 建成 %s @ (%d,%d) 阵营=%d 格归属=%d 建造者=%s"),
		*Building->GetLogName(), AtCoord.Q, AtCoord.R,
		(int32)Building->Info.OwnerFaction,
		(int32)BuildTile.OwnerFaction,
		*Builder->GetLogName());

	// 【军队行动谱】建造进谱：谁在哪一格造了什么、什么阵营。
	// Actor 取【新建的建筑】：按建筑名过滤日志时能直接看到它是怎么来的。
	if (UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr)
	{
		LogSys->AppendEvent(EHexActionType::Build, Building, AtCoord, Builder,
			FString::Printf(TEXT("建造 %s (阵营%s, 建造者 %s)"),
				*BuildInfo.DisplayName.ToString(),
				*UEnum::GetValueAsString(Builder->Info.OwnerFaction),
				*Builder->GetShortName()));
	}

	// 【操作谱】纯 debug：谁下令在哪造了什么。
	// ExecuteBuild 是建造的唯一收口（玩家 / 城 / AI 共用），埋这里不会漏。
	HexOperationLog::RecordFrom(this, Builder, TEXT("建造"),
		FString::Printf(TEXT("建造 %s @(%d,%d) 建造者=%s"),
			*BuildInfo.DisplayName.ToString(), AtCoord.Q, AtCoord.R, *Builder->GetShortName()));

	// 【指令谱】建造：回放要重演"谁在哪一格造了什么"。
	// 建筑类型记【枚举名】而不是枚举值：以后增删枚举值，旧文件仍能按名字回查，不会错位。
	// 建造者记坐标（回放按坐标找回它，并自带宽窄：城造归城、军队造无主）。
	HEX_REPLAY_CALL(this, this, Builder->Info.OwnerFaction, ExecuteBuildAt, Type, AtCoord, Builder->GetHexCoord());

	// 回填建筑数据 + 绑定归属城（SetupBuilding 内部会 RegisterBuilding 进 OwnedBuildings；OwnerCity 可为空）
	Building->SetupBuilding(Type, OwnerCity, BuildInfo.BuildTurns);
	return Building;
}

AHexBuilding* UBuildingSubsystem::ExecuteBuildAt(EBuildingType Type, const FHexCoord& AtCoord, const FHexCoord& BuilderCoord)
{
	UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
	AHexGarrisonEntity* Builder = MapSys ? Cast<AHexGarrisonEntity>(MapSys->GetEntityAt(BuilderCoord)) : nullptr;
	if (!Builder)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[建造] 回放：(%d,%d) 上没有建造者，跳过"),
			BuilderCoord.Q, BuilderCoord.R);
		return nullptr;
	}
	return ExecuteBuild(Type, AtCoord, Builder, Cast<AHexCity>(Builder));
}
