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

// 士兵池的一个桶：键 = 兵种类（UClass 是 Actor 的不可变身份，跨类复用 = 拿 BP_Army 的实例执行
// BP_Archer 的规则（射程 2 / 外观），兵种被静默改写）。桶内仍是 LIFO/FIFO，由 Hex.PoolOrder 控制。
USTRUCT()
struct FSoldierPoolBucket
{
	GENERATED_BODY()

	// 桶键：该桶里全部实例的类
	UPROPERTY()
	TObjectPtr<UClass> Class = nullptr;

	// 该类回收的实例（停用但存活）
	UPROPERTY()
	TArray<TObjectPtr<AHexSoldier>> Items;
};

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

	// 实体对象池：士兵 Actor 回收入口（停用但不销毁，移出登记表入池）。下次 SpawnEntity 只从【同类】桶复用，
	// 跳过 SpawnActorDeferred/BeginPlay/24 组件创建，削大回合 AI 造兵分配尖峰。城/建筑不池化（其 Destroy 保留）。
	// bDeactivateNow（默认 true = 老行为）：是否同时把"看得见的部分"停用（隐藏 / 关碰撞 / 关 Tick）。
	// false = **只做逻辑入池**（Presence = Pooled + 池表 + 注销登记），Actor 留着把死亡动画演完，由表现侧再隐藏。
	// 拆开的原因：入池时机必须由逻辑时刻决定，不能由演出时长决定（否则"何时可复用"随动画变）。
	// 注：早期把"复用顺序影响走向"归因为执行次序，已被否证 —— 真凶是复用未复位三处状态（见 .cpp 池注释）。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Pool")
	void ReleaseEntity(AHexEntity* Entity, bool bDeactivateNow = true);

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

	// —— 调试：占位快照（专治"看着两个兵站在同一格"）——
	// 校验当前所有登记实体的占位，两项：
	//   ① 同一坐标挂了多个实体（真·占位冲突）
	//   ② 实体自称坐标 GetHexCoord() ≠ 登记表坐标（逻辑坐标与占位表脱节）
	// **无冲突时静默**（健康局零输出，不再逐格刷全表）；任一命中才用 Error/Warning 打出。
	// 想看逐格全表清单（含正常格）需把 LogVariantStrategy 开到 Verbose。
	// 随时可调；大回合末调一次最有用。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Debug")
	void DumpEntityOccupancy() const;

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
	// 是否敌对由【上层注入】的判定函数决定（默认由 AStrategyGameMode 注入外交的 IsHostileFaction）。
	// 【阶段 4 断环】本类原本自己 GetSubsystem<UDiplomacySubsystem>() 判定 —— 那是门面反向依赖外交（硬环）。
	// 现在改为注入：语义不变（结盟/和睦不算敌、中立恒不敌对），未注入时回退旧的全阵营敌对行为。
	// 中心格（Coord == CenterCoord，即查询者自己所在格）会被显式排除，不会把自身误算作敌人。
	// 非士兵实体（城池/建筑/资源）不计入"军队"。结果按到中心距离升序（最近排最前），AI 取首个即为最近目标。
	// 典型用法：防御建筑(AutoAttackComponent)/士兵蓝图自动接敌，用自身坐标 + 自身阵营查"附近有没有可打的敌军"。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Query")
	TArray<AHexSoldier*> FindHostileSoldiersInRange(const FHexCoord& CenterCoord, EHexFaction QueryFaction, int32 Radius) const;

	// 【2026-09-18 收成一个名字】此处曾有一个 FindEngageTargetInRange（"取最近可打目标"），
	// 它只是调上面那个查询再筛一遍存活 —— 实测去掉那层筛选行为不变，说明它没有独立判据，已删除。
	// 选目标的唯一做法：调上函数（已按距离升序、已排除已被击败者），**取 [0]**。
	// 注入敌对判定（阶段 4 断环）：组装点把 DiplomacySubsystem::IsHostileFaction 喂进来。
	// 不注入时回退旧行为（B 非中立 且 B≠A 即敌对），所以调用方无需关心是否注入过。
	void SetHostileChecker(TFunction<bool(EHexFaction, EHexFaction)> In) { HostileChecker = MoveTemp(In); }

	// ★契约：以下四个"枚举"查询的返回**已按逻辑序排序**（实体按 (Q,R)，阵营按枚举值）——
	//   不要依赖 Registry（TMap）的遍历顺序，它是插入/删除历史的副产品，池的配置能改它，而 AI 的
	//   "打平取先扫到的"会让它改走向（2026-09-22 实测：开池/关池在 T8/S1 派了不同部队打同一座城）。
	//   新加同类查询时照做：排序是这些函数的责任，不是调用方的。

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
	// 单格高光（写槽1，颜色索引；Off 即关闭）。只有 HighlightSubsystem 调（契约：别处不得直调），蓝图 0 命中。
	UFUNCTION()
	void HighlightTile(const FHexCoord& Coord, EHexHighlightColor Color = EHexHighlightColor::White);

	// 单格改阵营底色（仅影响底色，不改内容/阻挡）。C++ 调用方只有 AHexSoldier::ExecuteMove，蓝图 0 命中。
	UFUNCTION()
	void SetTileFaction(const FHexCoord& Coord, EHexFaction Faction, bool bRefreshVisual = true);

	// 只刷某格的归属底色显示（不改归属）。表现层在"兵走到该格"时调用，让染色跟着军队的移动表现走。
	UFUNCTION()
	void RefreshTileFactionVisual(const FHexCoord& Coord);

	// 批量改阵营底色（逐格调用上面的 SetTileFaction）。C++ 调用方只有 AHexCity::SpreadTerritory，蓝图 0 命中。
	UFUNCTION()
	void SetTilesFaction(const TArray<FHexCoord>& Coords, EHexFaction Faction);

	// 「这一片格能不能涂」的**唯一判据**：剔除"站着别阵营建筑/城池"的格（无主/自家设施不受影响）。
	// 为什么收成一处：城的扩散（AHexCity::SpreadTerritory）、区域占领（OccupyRegionTiles）与行军涂色
	//   （AHexSoldier::ExecuteMove）都要涂格；三处各写一遍 ⇒ 迟早出现"这里跳过、那里不跳"这种
	//   同一问题的两个答案（设施与脚下格错位 —— 实测：行军涂色原来就没有这条判据）。
	// 注：**地块易主**（建城认领 / 破城易主 / 区域占领）不走"跳过"，而是先把地上的别阵营设施一起接管
	//   （见 TakeOverStructuresInTiles）—— 那样区域内不留别人的房，本判据也就基本不再触发。
	TArray<FHexCoord> FilterPaintableTiles(const TArray<FHexCoord>& Raw, EHexFaction Faction) const;

	// 【地块一致性 · 2026-09-24】把这片地上的**别阵营设施**一起易帜（连脚下那格），返回接管座数。
	// 为什么要有它 —— 用户的原话："我明明看着是自己的地块，怎么会有别人的房？这本来就不允许"：
	//   地块（区域）易主时，地变了房没变 ⇒ 我的地块里站着别人的农田 —— 一眼就是错位。
	// 规则（一条）：**地的归属 = 地上的设施归属**。所以：
	//   · 破城易主 / 建城认领（AHexCity::SpreadTerritory）：区域内的别阵营设施归新主城（NewOwnerCity；
	//     原归属城立刻摘出名单，否则它的 YieldBonus 还在旧城头上算）；
	//   · 区域占领（OccupyRegionTiles）：归占领方，但没有城接手 ⇒ OwnerCity 置空（无主，谁都不产出）。
	//   · 行军涂色**不**接管（路过就抢房太野）：那条路是"跳过"别人的设施格（见 FilterPaintableTiles）。
	// 注意顺序：先接管再涂色 —— 否则涂色守门（SetTileFaction 里的错位警告）会先喊一声。
	int32 TakeOverStructuresInTiles(const TArray<FHexCoord>& Coords, EHexFaction NewFaction, AHexCity* NewOwnerCity);

	// —— 区域（划区）：区域是玩法概念（后面做占领要读），所以走门面，别让调用方自己去拿 Grid ——

	// 申请一个新区域 id（单调递增；0 = 未划区，所以第一个区域是 1）。
	int32 AllocateRegionId();

	// 把 Coords 划进 RegionId（"先到先得 / 跳过水面 / 本格夺回"的唯一实现见 AHexGridManager::ClaimRegionTiles）。
	// C++ 调用方只有 AHexCity::ClaimRegion，蓝图 0 命中。
	int32 ClaimRegionTiles(const TArray<FHexCoord>& Coords, int32 RegionId, const FHexCoord& AnchorCoord);

	// 某格所属区域（0 = 未划区）。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Region")
	int32 GetRegionIdAt(const FHexCoord& Coord) const;

	// 某区域的所有格（0 → 空）。
	TArray<FHexCoord> GetTilesOfRegion(int32 RegionId) const;

	// 【占领 · 2026-09-22】把某区域**实际涂成** Faction —— 区域"归属"的唯一表达就是格子色（+ 补给连通）。
	// 本函数只管效果：读区域 → 过 FilterPaintableTiles → 走 SetTilesFaction。**不校验、不记谱**（那是收口的事）。
	// 返回**实际改动的格数**：0 = 一格没变（区域已全是我方 / 全被别阵营设施踩着）⇒ 调用方据此判"没生效 ⇒ 别进谱"。
	// ★只改 OwnerFaction：**不动 RegionId**（区域划分只有 ClaimRegionTiles 与 ClearAll 两个写口，见 Region.contract.md）。
	int32 OccupyRegionTiles(int32 RegionId, EHexFaction Faction);

	// 某区域里**归属为 Faction** 的格数（"这块地我还握着多少"的唯一读法：区域划分与归属是两回事，
	// 产粮要的是两者的交集）。C++ 调用方只有 AHexCity::ProduceResources，蓝图 0 命中。
	int32 CountRegionTilesOfFaction(int32 RegionId, EHexFaction Faction) const;

	// 补给线（兵站）连通判定（只读）：从部队当前格做 BFS，沿「己方归属 (OwnerFaction)」相邻格扩展，
	// 能连回一座己方城池即视为供给正常。领地就是唯一系统——补给线即己方涂色链，不另设走廊。
	// 重要：本函数只判定连通性，绝不回写任何地块归属——断粮的后果是部队 debuff，不是地块改色。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Supply")
	bool IsUnitSupplied(const FHexCoord& UnitCoord, EHexFaction Faction) const;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
private:

	// —— 阶段 1-B 打扫：从 public 收进来的内部接口（全资产扫描 0 蓝图命中，且只有本子系统内部调用）——
	// 动态生成的实体初始化用：算坐标 + 写 Registry + 占格（坐标唯一算一次并回填实体）。
	// 运行期注册（已全量 Init 后）的实体直接走这里，不必走 InitAllEntities。
	void InitEntity(AHexEntity* Entity);

	// 【阶段 4 断环】外部注入的敌对判定（空 = 用兜底规则）。只用于查询，不参与任何状态写。
	TFunction<bool(EHexFaction, EHexFaction)> HostileChecker;

	// 统一走注入判定；未注入时回退旧行为（B 非中立 且 B≠A 即敌对）。
	bool ResolveHostile(EHexFaction A, EHexFaction B) const;

	// 批量高光（逐格调用 HighlightTile）
	void HighlightTiles(const TArray<FHexCoord>& Coords, EHexHighlightColor Color = EHexHighlightColor::White);

	// 士兵对象池：按兵种类分桶（见 FSoldierPoolBucket 的说明）。总容量仍由 MaxSoldierPoolSize 控（跨桶合计）。
	UPROPERTY()
	TArray<FSoldierPoolBucket> SoldierPools;

	// 取 Class 对应的桶；bCreate=false 且不存在时返回 nullptr。
	FSoldierPoolBucket* FindSoldierPoolBucket(TSubclassOf<AHexSoldier> Class, bool bCreate);

	// 池内（全部桶）实例总数
	int32 TotalSoldierPoolSize() const;

	// 从池取一个"该类"的可用士兵（顺带剔除已失效条目）；该类的桶空则 nullptr。
	AHexSoldier* AcquireSoldierFromPool(TSubclassOf<AHexSoldier> Class);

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
