// BuildingSubsystem.h - 建造系统框架（先只放数据结构，不写功能）
// 设计：目录按“建筑类型枚举”索引，不直接持有 Class。
//   - BuildCatalog : 建造者内容类型 -> 能建哪些建筑类型（枚举）
//   - BuildRegistry: 建筑类型（枚举） -> 该类型的元数据（含 Class）
// preview / 建造都先拿到 EBuildingType，再 GetBuildInfo 取 Class 与展示信息。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexMapSubsystem.h"             // GetGridManager
#include "SelectionSubsystem.h"          // 读当前悬停格 HoverCoord
#include "Core/HexGridManager.h"         // EHexContentType / EHexFaction / EBuildingType(已从此头提升) / AHexGridManager / FHexTile
#include "HexEntity.h"                   // EResourceType（建造成本 / 产出加成用）
#include "HexGarrisonEntity.h"            // AHexGarrisonEntity（建造者：城/士兵，Cost 比对读 Stockpile）
#include "BuildingSubsystem.generated.h"

// 前向声明：建筑实体类（FBuildableInfo 只持有其子类引用，不在此强依赖其头文件）
class AHexBuilding;
// 前向声明：建造者（钱粮接口在 AHexGarrisonEntity 上，城与士兵都继承它）
class AHexGarrisonEntity;
class AHexCity;

// 注意：EBuildingType 枚举已提升到 Core/HexGridManager.h（作为 EHexContentType::Building 的细分），
// 此处通过 #include "Core/HexGridManager.h" 可见，不再在此重复定义，避免与 HexSoldier 形成循环依赖。
// 在此按需扩展建筑类型时，请到 HexGridManager.h 的 EBuildingType 中追加。

// 单个建筑类型的元数据：预览/生成都按枚举来这里取 Class 与展示信息。
USTRUCT(BlueprintType)
struct FBuildableInfo
{
	GENERATED_BODY()

	// 该建筑类型对应的实际类（生成时用）。用基类 AHexEntity* 收口，
	// 避免 BuildingSubsystem 强依赖 HexBuilding.h；spawn 后由调用方 Cast<AHexBuilding>。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	TSubclassOf<AHexEntity> BuildingClass;

	// 显示名（UI / 调试用）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	FText DisplayName;

	// 建筑类型枚举（实体反向记录“我是哪种建筑”，未来按类型查逻辑用）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	EBuildingType BuildingType = EBuildingType::None;

	// 建造成本：下单建造时从城的 Stockpile 扣除（资源类型 -> 数量）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<EResourceType, int32> Cost;

	// 建造所需大回合数（倒计时归零即完工）。<=0 表示立即完工（下单当回合就生效）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	int32 BuildTurns = 1;

	// 是否只能建在"己方归属"的格子上（农田/市场等经济建筑：必须建在自己领土里）。
	// false = 任意合法空格可建（箭塔/塔楼等军事设施，允许前推到敌境/边境）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	bool bRequireOwnedTile = false;
};

// UPROPERTY 的 TMap 不支持 TArray 直接当 value，所以用这个结构体包一层。
// 这里存“能建造哪些建筑类型（枚举）”，不直接存 Class。
USTRUCT(BlueprintType)
struct FBuildableList
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	TArray<EBuildingType> Buildings;
};

UCLASS(Blueprintable, Abstract)
class UBuildingSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	// 全局建造目录：键 = 建造者的内容类型，值 = 它能建造的建筑类型清单。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<EHexContentType, FBuildableList> BuildCatalog;

	// 建筑类型（枚举） -> 建筑信息（含 Class）。预览/生成都按枚举来这里取。
	// 阶段 2-C3：运行期只读（Class Defaults 里仍可配）。它是"建造规则表"（造价/产出/工期），
	// 运行期蓝图改它 = 绕过 ExecuteBuild 的账本，故收成只读。
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Build")
	TMap<EBuildingType, FBuildableInfo> BuildRegistry;

	// 建造范围半径：Build 模式以「选中的建造者格（Center）」为圆心计算可建造格。
	// 半径跟着建造者格的内容类型（Entity 类型）走，不再用全局常量——
	// 例如城池(City)可建范围大、建筑(Building)范围小，各自在这里配。
	// 查不到的类型回退到 DefaultBuildRange。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	TMap<EHexContentType, int32> BuildRange;

	// BuildRange 里查不到某内容类型时的回退半径。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Build")
	int32 DefaultBuildRange = 2;

	// 按建造者内容类型取可建造的建筑类型清单；查不到返回 false。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Build")
	bool GetBuildablesFor(EHexContentType ContentType, TArray<EBuildingType>& OutTypes) const;

	// 按建筑类型取元数据（Class / 显示名）；查不到返回 false 并把 OutInfo 置空。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Build")
	bool GetBuildInfo(EBuildingType Type, FBuildableInfo& OutInfo) const;

	// 取某建造者内容类型（Entity 类型）的建造半径；查不到回退 DefaultBuildRange。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Build")
	int32 GetBuildRangeFor(EHexContentType BuilderType) const;

	// 判断建造者 Builder 是否掏得起某建筑类型 Type 的造价（比对 Builder 的 Stockpile 与 FBuildableInfo::Cost）。
	// 建筑类型查不到（无造价配置）视为“免费/可建”返回 true；任一所需资源库存不足即 false。
	// 仅做判定，不扣账；真正扣费由调用方在下单时用 Builder->SpendResource 按 Cost 逐项扣。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Build")
	bool CanAffordBuild(EBuildingType Type, const AHexGarrisonEntity* Builder) const;

	// 判断建造目的地（预览位置跟随光标，直接读 SelectionSubsystem 的 HoverCoord，不在地图格上 bHasHover=false 即不可建）是否为有效可建格：
	// 必须真实存在、空闲（无占用）、**非水域**（FHexTile::IsWater()）、不是建造者所在的 Center 格，
	// 且落在以 Center 为圆心、半径取 BuilderType 在 BuildRange 配置的范围内。
	// Center 格此刻未必有建造者，建造者类型由调用方显式传入，不从 Center.ContentType 反推。
	// 若传入 BuildingType 且该类型要求"己方地"（bRequireOwnedTile，如农田/市场），还需悬停格归属 == BuilderFaction；
	// 此时必须同时传入有效 BuilderFaction，否则一律视为不可建（不给"不知道谁的己方地"放行）。
	// 返回 true = 可建，false = 不可建。蓝图据此给 Ghost 染色 / 决定是否落建造。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Build")
	bool SnapToGrid(FHexCoord Center, EHexContentType BuilderType,
	                EBuildingType BuildingType = EBuildingType::None,
	                EHexFaction BuilderFaction = EHexFaction::None) const;

	// 以 Center（选中的建造者格）为圆心，半径取调用方传入的建造者内容类型 BuilderType 在 BuildRange 里的配置，
	// 收集可建造格。Center 此刻未必有建造者，不再从 Center.ContentType 反推，建造者类型由调用方显式传入。
	// 一律排除：Center 格自身、已被占用的格、**水域格**（FHexTile::IsWater()）。
	// 若传入 BuildingType 要求"己方地"，再按 BuilderFaction 过滤（只收归属 == BuilderFaction 的格）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Build")
	TArray<FHexCoord> GetCanBuildTilesInRange(EHexContentType BuilderType, FHexCoord Center,
	                EBuildingType BuildingType = EBuildingType::None,
	                EHexFaction BuilderFaction = EHexFaction::None) const;

	/**
	 * 统一建造执行入口（建造动作收口到建造子系统，而非城/士兵各自实现）。
	 * 负责：取建造成本 -> 落点合法性 -> 从建造者账本扣费 -> spawn 建筑 -> SetupBuilding 回填进度/归属。
	 * 调用方只需传入建造者（城或士兵，二者皆继承 AHexGarrisonEntity、自带钱粮账本）与落点。
	 *
	 * @param Type       建筑类型枚举
	 * @param AtCoord    落点坐标（是否已落在建造范围内的预检由调用方用 SnapToGrid 完成）
	 * @param Builder    建造者实体（扣费来源 + 阵营来源）。城造传城、士兵造传士兵
	 * @param OwnerCity  归属城（用于 SetupBuilding 注册进 OwnedBuildings、承接产出加成）。
	 *                   军队造的无主防守建筑（箭塔/塔楼）传 nullptr —— 进度仍由建筑基类订阅 OnTurnAdvanced 自行推进
	 * @return 建成的 AHexBuilding（已 SetupBuilding）；任一环节失败返回 nullptr，且账本保持未扣状态
	 */
	UFUNCTION(BlueprintCallable, Category = "Build")
	AHexBuilding* ExecuteBuild(EBuildingType Type, const FHexCoord& AtCoord,
	                           AHexGarrisonEntity* Builder, AHexCity* OwnerCity = nullptr);

	/**
	 * 回放入口：建造者与归属城由 BuilderCoord 反查（回放不能存对象指针）。
	 * 语义与 ExecuteBuild 完全一致 —— 这里只负责"按坐标把指针找回来"。
	 */
	UFUNCTION(BlueprintCallable, Category = "Build")
	AHexBuilding* ExecuteBuildAt(EBuildingType Type, const FHexCoord& AtCoord, const FHexCoord& BuilderCoord);

	// 子系统初始化：在此注入默认建筑配置（仅在蓝图未配时），保证建造系统开箱即用
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

private:
	/** 注入默认建筑配置（仅在对应表为空时）。让建造系统开箱即用：
	 *  未配 BuildRegistry / BuildCatalog / BuildRange 时也能造农田/市场等。
	 *  一旦蓝图中配置了任意一项，该项不覆盖，尊重设计师自定义。 */
	void PopulateDefaultBuildConfig();

	// 该建筑类型是否要求建在己方归属格（None / 查不到 → false，不限制）。
	bool RequiresOwnedTile(EBuildingType Type) const;

	// 【地块一致性 · 2026-09-24】"这一格是不是建造者自己城的地块（区域）" —— **唯一判据**。
	// 为什么要有它：区域（FHexTile::RegionId）是建城时先到先得划出来的，而"能不能建"原来只看**格子颜色**
	//   ⇒ 城 A 可以在城 B 的地块里盖房（实测：农田#13 由 City(14,-11) 盖在 (12,-9)，那格属区域 18 = City(10,-6)）。
	//   后果肉眼可见：地块边框一画出来，"房"站在"别人的地"里；地块易主（破城 / 区域占领）时，
	//   房（随城）与脚下那块地（随区域）各走各的 —— 就是"阵营和地块不匹配"。
	// 谁调它：① SnapToGrid（UI 悬停/幽灵可否落）② GetCanBuildTilesInRange（候选表，UI 与 AI 共用）
	//   ③ ExecuteBuild（权威闸门，OwnerCity 非空时）。三处同源，免得又出现"提示说能建、闸门说不行"。
	// 军队自建的前线箭塔/塔楼（OwnerCity == nullptr）**不受本判据约束** —— 在敌境插塔本来就是它们的用途。
	// BuilderRegionId == 0 表示"建造方的地块未知/尚未划区"：此时放行（宁可漏拦一次，也不要把一座城锁死）。
	bool IsInBuilderRegion(const FHexTile& Tile, int32 BuilderRegionId) const;

	// 某格本身是否为合法建造落点：空闲（无占用）且非水域（FHexTile::IsWater()）。
	// 只判"格自身"；Center 排除 / 范围 / 己方地等上下文规则由调用方另行判断。
	bool IsBuildableTile(const FHexTile& Tile) const;
};
