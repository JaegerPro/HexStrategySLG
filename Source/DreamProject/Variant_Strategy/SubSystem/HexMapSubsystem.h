// HexMapSubsystem.h - 地图管理（World 级子系统）
// 维护 格子坐标 -> 实体 的登记表 + 网格管理器引用，跟随当前关卡生命周期，关卡切换自动重建。
// 实体的类型/阵营唯一真相在 AHexEntity::Info；登记记录只持有实体弱引用，坐标/位置/类型/阵营都从实体实时取。

#pragma once

#include "CoreMinimal.h"
// 士兵对象池扩展（SoldierPool / AcquireSoldierFromPool 见 private 区）
#include "Subsystems/WorldSubsystem.h"
#include "Engine/EngineTypes.h"   // FHitResult
#include "HexMathLibrary.h"
#include "HexGridManager.h"   // EHexContentType / EHexFaction / AHexGridManager / FHexTile
#include "HexEntity.h"   // AHexEntity / FHexEntityInfo 完整定义（本文件 UFUNCTION 需要其反射可见）
#include "HexSoldier.h"   // AHexSoldier* 返回（查敌方军队用）
#include "HexMapSubsystem.generated.h"

// 前向声明：避免与 HexCity.h→BuildingSubsystem.h→本文件 形成循环依赖。
// 返回类型只需指针前向声明即可；完整定义在 .cpp 中 #include "HexCity.h"。
class AHexCity;

// 地图管理（World 级）：实体登记表 + 网格管理器引用。
UCLASS(Blueprintable, Abstract)
class UHexMapSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	// 实体 BeginPlay 时调用：只把"自身引用"交给 Map，不依赖 Grid（不算坐标）。
	// 坐标计算 + 写 Registry + 占格，统一在 InitAllEntities 阶段处理。
	UFUNCTION(BlueprintCallable, Category = "HexEntity")
	void RegisterEntity(AHexEntity* Entity);

	// GameMode 在 BeginPlay 时调用：统一初始化所有已登记的实体
	// （算坐标、写 Registry、占格）。此时 Grid 必已就绪。
	UFUNCTION(BlueprintCallable, Category = "HexEntity")
	void InitAllEntities();

	// 动态生成的实体初始化用：算坐标 + 写 Registry + 占格（坐标唯一算一次并回填实体）。
	// 运行期注册（已全量 Init 后）的实体直接走这里，不必走 InitAllEntities。
	UFUNCTION(BlueprintCallable, Category = "HexEntity")
	void InitEntity(AHexEntity* Entity);

	// 实体在运行期移动到新格子后调用：把占用从旧格迁到新格（清旧格、写新格），并回填实体坐标。
	// 与 InitEntity 区别：本函数会先清掉旧格占用，专用于"已登记实体的位置变更"（如士兵逐格移动）。
	// 新格已被别人占用则跳过迁移（不覆盖），并打印警告。
	UFUNCTION(BlueprintCallable, Category = "HexEntity")
	void UpdateEntityCell(AHexEntity* Entity, const FHexCoord& NewCoord);

	// 动态生成实体入口：MapSubsystem 收口 Info，延迟生成 -> 写 Info -> 登记。
	// 用 SpawnActorDeferred 把 BeginPlay 延后，保证 BeginPlay 跑 RegisterEntity 时 Info 已就位，
	// 从而正确初始化（类型/阵营来自 Entity->Info，Registry / Grid 直接读实体）。
	// Class 指定子类，Coord 指定落点，Info 是初始化规格；失败（坐标无法解析/格子已占）返空。
	UFUNCTION(BlueprintCallable, Category = "HexEntity")
	AHexEntity* SpawnEntity(TSubclassOf<AHexEntity> Class, const FHexCoord& Coord, const FHexEntityInfo& Info);

	// 实体对象池：士兵 Actor 回收入口（停用但不销毁，移出登记表入池）。下次 SpawnEntity 同类型时优先复用，
	// 跳过 SpawnActorDeferred/BeginPlay/24 组件创建，削大回合 AI 造兵分配尖峰。城/建筑不池化（其 Destroy 保留）。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Pool")
	void ReleaseEntity(AHexEntity* Entity);

	// 士兵池容量上限（溢出真 Destroy）。按峰值在场士兵数设，默认 256。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexEntity|Pool")
	int32 MaxSoldierPoolSize = 256;

	// 是否启用士兵池（关闭则 ReleaseEntity 退回原 Destroy 行为）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexEntity|Pool")
	bool bEnableSoldierPool = true;

	// —— 对象池自检 / 统计（验证池正确性，替代手动挨个核对）——
	// 一键全量自检：扫描池中兵与在场兵，校验不变量——池中兵必须"已停用/未登记/无任务"、
	// 在场兵的任务目标不得指向池中兵（悬空引用）、池不超上限。异常逐条打 Error 日志。
	// 跑一局（或自动压测）后调一次即可；返回问题数，0 表示全部通过。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Pool")
	int32 VerifyPool();

	// 统计（跑完看数即可判断池是否生效：PoolHits 明显 > 0 说明真的复用了）
	UPROPERTY(BlueprintReadOnly, Category = "HexEntity|Pool")
	int32 PoolHits = 0;      // 从池复用成功的次数
	UPROPERTY(BlueprintReadOnly, Category = "HexEntity|Pool")
	int32 PoolMisses = 0;    // 士兵但池空、被迫新建的次数
	UPROPERTY(BlueprintReadOnly, Category = "HexEntity|Pool")
	int32 ReleaseCount = 0;  // 回收次数（含溢出后真销毁）
	UPROPERTY(BlueprintReadOnly, Category = "HexEntity|Pool")
	int32 PoolPeak = 0;      // 池历史峰值（据此调 MaxSoldierPoolSize）

	// 实体 EndPlay 时调用：仅当仍是自己才从登记表移除并清格子占用
	UFUNCTION()
	void UnregisterEntity(const FHexCoord& Coord, AHexEntity* Entity);

	// 坐标 -> 实体（点击某格查它上面的实体用）
	UFUNCTION(BlueprintPure, Category = "HexEntity")
	AHexEntity* GetEntityAt(const FHexCoord& Coord) const;

	// 坐标 -> 实体弱引用（只含弱引用，其余从 Entity 实时取，C++ 用）
	const TWeakObjectPtr<AHexEntity>* FindEntityPtr(const FHexCoord& Coord) const { return Registry.Find(Coord); }

	// —— 范围敌对查询（与 GetEntityAt / FindPath 同类：只查登记表 + 坐标，纯查询、无副作用）——
	// 用 GetTilesInRange 枚举以 CenterCoord 为心、半径 Radius（六边形距离）内的格子，逐格查登记表，非全表扫描。
	// QueryFaction 必须传【查询者自身阵营】：返回范围内"与 QueryFaction 实际交战(IsHostileFaction 为真)"的军队（士兵）。
	// 是否敌对统一走 UDiplomacySubsystem::IsHostileFaction 判定（结盟/和睦阵营不算敌，中立恒不敌对），
	// 不再用朴素的"非中立且非自身"判断，避免盟友被自动索敌互殴。外交子系统缺失时回退到旧的全阵营敌对行为。
	// 中心格（Coord == CenterCoord，即查询者自己所在格）会被显式排除，不会把自身误算作敌人。
	// 非士兵实体（城池/建筑/资源）不计入"军队"。结果按到中心距离升序（最近排最前），AI 取首个即为最近目标。
	// 典型用法：防御建筑(AutoAttackComponent)/士兵蓝图自动接敌，用自身坐标 + 自身阵营查"附近有没有可打的敌军"。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Query")
	TArray<AHexSoldier*> FindHostileSoldiersInRange(const FHexCoord& CenterCoord, EHexFaction QueryFaction, int32 Radius) const;

	// 同上条件的纯布尔版（只回答"有没有"，不分配数组），适合 AI 的"是否进入交战/追击"分支。
	UFUNCTION(BlueprintPure, Category = "HexEntity|Query")
	bool HasHostileSoldierNearby(const FHexCoord& CenterCoord, EHexFaction QueryFaction, int32 Radius) const;

	// 按阵营枚举全部城池（纯读 Registry，无副作用；AI 找敌城发展/出兵、找非敌城作攻城目标用）
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Query")
	TArray<AHexCity*> GetCitiesOfFaction(EHexFaction Faction) const;

	// 地图上实际存在、需要 AI 接管的阵营：拥有至少一座城、且非玩家/中立。
	// 由地图内容决定（你摆了哪个阵营的城，哪个阵营就自动被 AI 接管），无需额外配置数量。
	TArray<EHexFaction> GetAIFactions() const;

	// 按阵营枚举全部军队（士兵）（纯读 Registry，无副作用；AI 找敌兵下令 / 空闲兵用）
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Query")
	TArray<AHexSoldier*> GetSoldiersOfFaction(EHexFaction Faction) const;

	// 取登记表内全部有效实体（含城池/士兵/建筑/资源；血条 HUD / 小地图等全量遍历用）
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Query")
	TArray<AHexEntity*> GetAllEntities() const;

	// 网格管理器 BeginPlay 时主动登记自己，实体统一从这里取（避免各自 GetActorOfClass）
	UFUNCTION(BlueprintCallable, Category = "HexGrid")
	void RegisterGridManager(AHexGridManager* Grid);

	// 取网格管理器（算坐标 / 吸附用）；优先用已登记引用，没登记时惰性回退全局查找并缓存
	// const 方法（惰性缓存写 mutable 成员），返回非 const 供写入类调用（SetTileContent 等）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	AHexGridManager* GetGridManager() const;

	// —— 格子查询透传：内部统一用缓存的 GridManager，调用方不必再 GetGridManager ——

	// 坐标 -> 格子数据（内部 FindTile）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool FindTile(const FHexCoord& Coord, FHexTile& OutTile) const;

	// 命中 -> 所在格子坐标（内部统一走 UHexMathLibrary::ResolveHitCoord，不再依赖 GridManager）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool ResolveHitCoord(const FHitResult& Hit, FHexCoord& OutCoord) const;

	// 单格中心世界坐标（含网格原点偏移）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool GetTileWorldLocation(const FHexCoord& Coord, FVector& OutLocation) const;

	// 该格是否空闲（无占用者），建造落子前判断用
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool IsCellFree(const FHexCoord& Coord) const;

	// 取 CenterCoord 周围第一个空闲格（出兵落点用）。找不到空闲邻居返 false（OutCoord 不保证有效）。
	// 用于"城格已占，出兵得落在城外相邻空格"的场景，避免与城池同格冲突（一格一 entity 规则）。
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool GetFreeAdjacentCoord(const FHexCoord& CenterCoord, FHexCoord& OutCoord) const;

	// 世界坐标 -> 最近格子中心（含网格原点偏移）；不在已生成网格内返回 false。
	// 内部统一走缓存的 GridManager，调用方不必传。
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool SnapWorldToGrid(const FVector& WorldLocation, FVector& OutSnapLocation) const;

	// A* 最短可走路径（含起终点）：绕开 bBlockMovement 的格；不可达/起终点不可走返回空数组。
	// 内部统一走缓存的 GridManager，调用方不必传。
	// Mover：移动方自身（传 this 即可）。传入后，移动方"自己的当前格"对自己永远不视为障碍，
	// 解决"自己挡自己"导致寻路绕开选中军队 / 被自身占位挤到无路。
	// 注意：仅豁免 Mover 自身所在格；同阵营队友、敌人、建筑等其它占用格仍照常阻挡。
	// 不传（默认 nullptr）时保持原行为：所有被占格都是障碍。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|AStar")
	TArray<FHexCoord> FindPath(const FHexCoord& Start, const FHexCoord& Goal, const AHexEntity* Mover = nullptr) const;

	// —— 高光 / 阵营底色（写 HISM 槽，统一透传给 Grid；功能 Subsystem 只调这里）——
	// 单格高光（写槽1，颜色索引；Off 即关闭）
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Highlight")
	void HighlightTile(const FHexCoord& Coord, EHexHighlightColor Color = EHexHighlightColor::White);

	// 单格改阵营底色（仅影响底色，不改内容/阻挡）
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Highlight")
	void SetTileFaction(const FHexCoord& Coord, EHexFaction Faction);

	// 批量高光（逐格调用上面的 HighlightTile）
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Highlight")
	void HighlightTiles(const TArray<FHexCoord>& Coords, EHexHighlightColor Color = EHexHighlightColor::White);

	// 批量改阵营底色（逐格调用上面的 SetTileFaction）
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Highlight")
	void SetTilesFaction(const TArray<FHexCoord>& Coords, EHexFaction Faction);

	// 补给线（兵站）连通判定：从部队当前格做 BFS，沿「己方领地 (TerritoryFaction)」相邻格扩展，
	// 能连回一座己方城池即视为供给正常。领地就是唯一系统——补给线即己方领地链，不另设走廊。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Supply")
	bool IsUnitSupplied(const FHexCoord& UnitCoord, EHexFaction Faction) const;

	// —— 领地（势力圈 + 占领线 + 占用）维护 ——
	// 势力圈底层：每格归「离它最近、且在该城补给范围(CaptureSpreadRadius)内」的城池所属势力；
	// 无任何城覆盖则中立(None)。由所有城池当前归属推导，城易主/增减时重算。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Territory")
	void RecomputeSphere();

	// 有效领地（实际显色+补给判定用）：连通性推导。
	// 以「己方城势力圈 / 己方占用格」为种子，沿「己方势力圈 ∪ 己方占领线(ClaimFaction) ∪ 己方占用」相邻格泛洪，
	// 连得上的格归己方；连不上的（被切断 / 孤悬敌境）回弹到势力圈底层(SphereFaction)。
	// 效果：行军沿途留下持久"占领线"，不会一走就回弹；但只要与本土断开就被切断、回弹敌色。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Territory")
	void RecomputeTerritory();

	// 批量改势力圈底层归属（城 SpreadTerritory 用）
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Territory")
	void SetTilesSphere(const TArray<FHexCoord>& Coords, EHexFaction Faction);

	// 单格/批量改占领线归属（行军沿途踩线用）
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Territory")
	void SetTileClaim(const FHexCoord& Coord, EHexFaction Faction);
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Territory")
	void SetTilesClaim(const TArray<FHexCoord>& Coords, EHexFaction Faction);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
private:

	// 士兵对象池：回收的士兵 Actor（停用但存活），SpawnEntity 同类型时优先取用。
	UPROPERTY()
	TArray<TObjectPtr<AHexSoldier>> SoldierPool;

	// 从池取一个可用士兵（顺带剔除已失效条目）；空则 nullptr。
	AHexSoldier* AcquireSoldierFromPool();

	// 格子坐标 -> 实体（弱引用；坐标/位置/类型/阵营都从 Entity 实时取）
	UPROPERTY()
	TMap<FHexCoord, TWeakObjectPtr<AHexEntity>> Registry;

	// BeginPlay 阶段只收的"引用集合"（不依赖 Grid，不存坐标）；待 InitAllEntities 统一处理
	UPROPERTY()
	TSet<TWeakObjectPtr<AHexEntity>> ReferencedEntities;

	// 全量 Init 是否已跑过：之后动态生成的实体走"当场 Init"分支
	bool bAllEntitiesInitialized = false;

	// 关卡里的网格管理器（实体算坐标 / 吸附时统一从这里拿，不再各自 GetActorOfClass）
	// mutable：GetGridManager() 为 const 方法但需惰性缓存回填
	UPROPERTY()
	mutable TObjectPtr<AHexGridManager> GridManager = nullptr;
};
