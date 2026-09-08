// BuildingSubsystem.cpp - 建造目录查询实现

#include "SubSystem/BuildingSubsystem.h"
#include "HexMapSubsystem.h"   // 格子查询 / SpawnEntity 透传
#include "SelectionSubsystem.h" // 读当前悬停格 HoverCoord
#include "Core/HexGridManager.h" // FHexTile / EHexContentType / EBuildingType
#include "HexMathLibrary.h"    // UHexMathLibrary::HexDistance
#include "HexGarrisonEntity.h" // AHexGarrisonEntity（建造者钱粮接口）
#include "HexBuilding.h"       // AHexBuilding（Cast 落子结果）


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

bool UBuildingSubsystem::SnapToGrid(FHexCoord Center, EHexContentType BuilderType) const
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

	// 该格是否空闲：查格子占用层（RegisterEntity 已同步到 Tile）
	const bool bCellFree = (Tile.ContentType == EHexContentType::None);

	// 范围判定：以 Center（建造者格）为圆心，半径取调用方传入的建造者内容类型（BuilderType）在 BuildRange 里的配置，
	// 查不到回退 DefaultBuildRange。Center 格此刻未必有建造者，不再从 Center.ContentType 反推。
	const int32 Range = GetBuildRangeFor(BuilderType);
	const bool bInRange = (Range >= 0) && (UHexMathLibrary::HexDistance(Center, HoverCoord) <= Range);

	// 有效可建 = 存在(已校验) + 空闲 + 非 Center + 在范围内
	return bCellFree && bInRange;
}

int32 UBuildingSubsystem::GetBuildRangeFor(EHexContentType BuilderType) const
{
	if (const int32* Found = BuildRange.Find(BuilderType))
	{
		return *Found;
	}
	return DefaultBuildRange;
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

TArray<FHexCoord> UBuildingSubsystem::GetCanBuildTilesInRange(EHexContentType BuilderType, FHexCoord Center) const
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

	// 几何范围交给 Library 算（与 SnapToGrid 同款六边形范围逻辑），这里只负责领域规则：
	// 仅收“真实存在且空闲”的格。IsCellFree 内部已 FindTile 校验存在，避免误收未生成格。
	for (const FHexCoord& Coord : UHexMathLibrary::GetTilesInRange(Center, Range))
	{
		if (Map->IsCellFree(Coord) && Coord != Center)
		{
			Result.Add(Coord);
		}
	}
	return Result;
}

void UBuildingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	PopulateDefaultBuildConfig();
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
		FarmInfo.YieldBonus.Add(EResourceType::Food, 100);
		BuildRegistry.Add(EBuildingType::Farm, FarmInfo);

		FBuildableInfo MarketInfo;
		MarketInfo.BuildingClass = BuildingClass;
		MarketInfo.DisplayName   = FText::FromString(TEXT("市场"));
		MarketInfo.BuildTurns    = 3;
		MarketInfo.Cost.Add(EResourceType::Gold, 500);
		MarketInfo.YieldBonus.Add(EResourceType::Gold, 150);
		BuildRegistry.Add(EBuildingType::Market, MarketInfo);

		FBuildableInfo ArrowInfo;
		ArrowInfo.BuildingClass = BuildingClass;
		ArrowInfo.DisplayName   = FText::FromString(TEXT("箭塔"));
		ArrowInfo.BuildTurns    = 2;
		ArrowInfo.Cost.Add(EResourceType::Gold, 150);
		ArrowInfo.YieldBonus.Add(EResourceType::Gold, 20);
		BuildRegistry.Add(EBuildingType::Arrow, ArrowInfo);

		FBuildableInfo TowerInfo;
		TowerInfo.BuildingClass = BuildingClass;
		TowerInfo.DisplayName   = FText::FromString(TEXT("塔楼"));
		TowerInfo.BuildTurns    = 3;
		TowerInfo.Cost.Add(EResourceType::Gold, 300);
		TowerInfo.YieldBonus.Add(EResourceType::Gold, 40);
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

	// 落点合法性（轻量判定：已占格不可建；不存在的格由 spawn 失败兜底）
	if (!MapSys->IsCellFree(AtCoord))
	{
		return nullptr;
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

	// 回填建筑数据 + 绑定归属城（SetupBuilding 内部会 RegisterBuilding 进 OwnedBuildings；OwnerCity 可为空）
	Building->SetupBuilding(Type, BuildInfo.YieldBonus, OwnerCity, BuildInfo.BuildTurns);
	return Building;
}
