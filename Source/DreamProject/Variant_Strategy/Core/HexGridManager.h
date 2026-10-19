// HexGridManager.h - 六边形地图网格管理器（独立 Actor，持有 InstancedStaticMesh）
// 自己渲染六边形 + 自己维护坐标->实例ID 映射，一个对象管到底

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "HexMathLibrary.h"
#include "HexGridManager.generated.h"

class UTexture2D;

// 格子上方的实体类型
UENUM(BlueprintType)
enum class EHexContentType : uint8
{
	None		UMETA(DisplayName = "空"),
	City		UMETA(DisplayName = "城池"),
	Building	UMETA(DisplayName = "建筑"),
	Soldier		UMETA(DisplayName = "士兵"),
	Resource	UMETA(DisplayName = "资源"),
};

// 格子地形类型：地形相关属性的唯一真相 —— 是否水域 / 可通行 / 移动代价 / 可否建都从它派生。
// ★契约：新增地形 = 在这里加一个枚举值，不许再加 bIsForest / bIsMountain 之类字段。
// 目前只写入 Land / Water（由 BakeTerrainHeights 问 Water 系统）；森林/山地等细分待接地形分类后再加值。
UENUM(BlueprintType)
enum class EHexTerrain : uint8
{
	Land  = 0 UMETA(DisplayName = "陆地"),
	Water = 1 UMETA(DisplayName = "水域"),
};

// 格子归属阵营：全局唯一阵营枚举（不再另立阵营类型，也不用裸 int 表示阵营）。
// 统一命名规则：固定位用语义名（None / Neutral / Player），AI 阵营一律 FactionN，且 N == 枚举值。
// 所有值显式写出：以后增删 / 调整声明顺序都不会悄悄改变已存盘数值，避免地图与存档错位。
UENUM(BlueprintType)
enum class EHexFaction : uint8
{
	None      = 255 UMETA(DisplayName = "无"),       // 哨兵：无效 / 未分配，永不用作真实阵营
	Neutral   = 0   UMETA(DisplayName = "中立"),     // 被动阵营，不与任何阵营自动敌对
	Player    = 1   UMETA(DisplayName = "玩家"),
	Faction2  = 2   UMETA(DisplayName = "AI阵营2"),  // 第 1 个 AI 阵营（旧名 Enemy，已统一为 FactionN）
	Faction3  = 3   UMETA(DisplayName = "AI阵营3"),
	Faction4  = 4   UMETA(DisplayName = "AI阵营4"),
	Faction5  = 5   UMETA(DisplayName = "AI阵营5"),
	Faction6  = 6   UMETA(DisplayName = "AI阵营6"),
	Faction7  = 7   UMETA(DisplayName = "AI阵营7"),
	Faction8  = 8   UMETA(DisplayName = "AI阵营8"),
	Faction9  = 9   UMETA(DisplayName = "AI阵营9"),
	Faction10 = 10  UMETA(DisplayName = "AI阵营10"),
	Faction11 = 11  UMETA(DisplayName = "AI阵营11"),
	Faction12 = 12  UMETA(DisplayName = "AI阵营12"),
	Faction13 = 13  UMETA(DisplayName = "AI阵营13"),
	Faction14 = 14  UMETA(DisplayName = "AI阵营14"),
	Faction15 = 15  UMETA(DisplayName = "AI阵营15"),
	Faction16 = 16  UMETA(DisplayName = "AI阵营16"),
	Faction17 = 17  UMETA(DisplayName = "AI阵营17"),
	MAX       = 18  UMETA(Hidden),                   // 哨兵：真实阵营上界，遍历 0..MAX-1 即全部真实阵营
};

// —— 阵营约定（哪些 AI 阵营真实存在由地图决定，见 UHexMapSubsystem::GetAIFactions）——
//   None(255)/MAX(18) 是哨兵；Neutral(0)=被动，Player(1)=玩家，Faction2..17=AI 阵营。
// ★契约："敌对"不是枚举语义 —— 是否敌对一律走 UDiplomacySubsystem::IsHostileFaction()。

// 可建造建筑类型：是 EHexContentType::Building 的细分，表示"具体建哪种建筑"。
// 建造系统（BuildingSubsystem）按此枚举索引 BuildCatalog / BuildRegistry 目录与元数据；
// 同时也是士兵任务 FHexMission::Construct 时"建造什么"的精类型。
// 从 BuildingSubsystem.h 提升到此公共底层头，供 HexSoldier 等复用而不引入循环依赖。
UENUM(BlueprintType)
enum class EBuildingType : uint8
{
	None	UMETA(DisplayName = "None"),
	Farm	UMETA(DisplayName = "农田"),
	Market	UMETA(DisplayName = "市场"),
	Arrow	UMETA(DisplayName = "箭塔"),
	Tower	UMETA(DisplayName = "塔楼"),
};

// 高光颜色（离散调色板枚举）。
// 写入 HISM 槽1 的只是「颜色索引」(0/1/2…)；真正的 RGB 由材质按索引查内置配色表得到，
// 因此不增加 NumCustomDataFloats（仍是 2）。Off=0 表示关闭/无高光。
UENUM(BlueprintType)
enum class EHexHighlightColor : uint8
{
	Off     UMETA(DisplayName = "关闭"),       // 0：无高光（栈空/熄灭）
	White   UMETA(DisplayName = "白·选择"),     // 1：选中 / 悬停
	Green   UMETA(DisplayName = "绿·可移动"),   // 2：可移动范围
	Red     UMETA(DisplayName = "红·攻击"),     // 3：敌方 / 攻击目标
	Blue    UMETA(DisplayName = "蓝·建造"),     // 4：建造范围
	Yellow  UMETA(DisplayName = "黄·范围"),     // 5：技能 / 影响范围
	Orange  UMETA(DisplayName = "橙·路径"),     // 6：行军路径
	Purple  UMETA(DisplayName = "紫·友军"),     // 7：友军高亮
	Cyan    UMETA(DisplayName = "青·资源"),     // 8：资源点
	Magenta UMETA(DisplayName = "品红·警示"),   // 9：警示 / 危险
};

// 视觉全部由地形材质按格号采样查询表得到（归属 + 高光各一张），本类不持有任何渲染组件。

// "不可通行"的哨兵代价。语义：**代价 >= 这个值的边 = 硬阻挡，A* 必须直接跳过**。
// 不这么做的话，A* 会"贴着这个天价硬穿过去" —— 表现就是"再陡的山、水面，它也能给你找条路出来"。
static constexpr float HexImpassableCost = 1e30f;

// 单个格子的完整信息
USTRUCT(BlueprintType)
struct FHexTile
{
	GENERATED_BODY()

	// 该格子在 HISM 中的实例 ID
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	int32 InstanceID = INDEX_NONE;

	// ---- 地形层（静态，地图生成时定）----

	// 地形类型（唯一真相）：是否水域一律读它，不再单独存 bIsWater。
	// 由 AHexGridManager::BakeTerrainHeights() 写入 —— 问 Water 系统，那格真的有水 → Water，否则 Land。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexTile")
	EHexTerrain Terrain = EHexTerrain::Land;

	// 地形是否天然可通行（如河流/悬崖设为 false）
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	bool bPassable = true;

	// 行军消耗：进入此格的代价，用于 A* 加权（平地=1，森林/山地更高）
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	float MoveCost = 1.0f;

	// 地面高度（世界 Z）。由 AHexGridManager::BakeTerrainHeights() 从地形采出来，一格一个数。
	// 未烘焙时等于网格 Actor 的 Z（0）。
	// 它是"地形差异"的唯一原始数据：坡度 = 相邻两格的 Height 差，不需要额外存边数据。
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	float Height = 0.f;

	// 该格高度是否真的采到了（false = 射线打空：格在地形外，或地形没流送完）。
	// ★契约：靠它把"退化占位值"和"真高度"分开 —— 否则"真高 700 挨着占位 0"会被当成 700 落差。未采到的格视为地图外。
	UPROPERTY(BlueprintReadOnly, Category = "HexTile")
	bool bTerrainSampled = false;

	// 是否水面（Terrain == Water）。取代原先的 bIsWater，供建造/染色/寻路等只读判断。
	// 以后做船/桥时按 Terrain 放开，而不是再加一个 bool。
	bool IsWater() const { return Terrain == EHexTerrain::Water; }

	// ---- 归属层 ----

	// 归属阵营（唯一真相：底色显示与补给判定都读它）。谁涂的就是谁的，只有别人再涂一遍才会变。
	// ★契约：改归属只有两个来源 —— ① 部队行军（ExecuteMove→SetTileFaction）② 城池建城/易主（SpreadTerritory）。
	//   实体占用（SetTileContent/ClearTileContent）不写它；补给连通性是只读 BFS，不许反过来用连通性改颜色。
	UPROPERTY(BlueprintReadOnly, Category = "HexTile")
	EHexFaction OwnerFaction = EHexFaction::Neutral;

	// ---- 区域层（地图划分，不是城的属性）----

	// 所属区域 id（0 = 未划入任何区域）。由城池认领（AHexCity::ClaimRegion），先到先得。
	// ★契约：区域是**地图划分**，城池没了 / 易主都不改它 —— 它是"以后做占领"要抢的那个东西；
	//   若让它跟着城的生死走，就等于又做了一个 OwnerFaction（那已经有了），失去意义。
	//   改它只有两个入口：AHexGridManager::ClaimRegionTiles（划区）与 ClearAll（清场）。
	UPROPERTY(BlueprintReadOnly, Category = "HexTile")
	int32 RegionId = 0;

	// ---- 实体层（动态，放东西后变）----

	// 上方内容类型（无 / 建筑 / 士兵 / 资源）
	// 阶段 2-C4：运行期只读。写它只能走 SetTileContent / ClearTileContent（落子/迁移/清占的唯一收口）。
	UPROPERTY(BlueprintReadOnly, Category = "HexTile")
	EHexContentType ContentType = EHexContentType::None;

	// 是否被实体强制挡路（建筑、敌方单位等），寻路时视为障碍
	// 阶段 2-C4：运行期只读。写它只能走 SetTileContent / ClearTileContent（与实体占用同生共死）。
	UPROPERTY(BlueprintReadOnly, Category = "HexTile")
	bool bBlockMovement = false;

	FHexTile() = default;
	explicit FHexTile(int32 InInstanceID) : InstanceID(InInstanceID) {}

	// 是否可被单位走入（寻路判定：地形可通行 且 未被实体挡路）
	bool IsWalkable() const { return bPassable && !bBlockMovement; }

	// 进入此格的代价；不可走返回哨兵值（A* 只读这一个入口，以后做地形差异只改这里）
	float GetEnterCost() const { return bPassable ? MoveCost : HexImpassableCost; }
};

// 六边形格子管理器：自身持有 HISM，渲染和数据完全闭环
UCLASS(Blueprintable, BlueprintType)
class AHexGridManager : public AActor
{
	GENERATED_BODY()

public:
	AHexGridManager();

	// ---- 暴露给编辑器的配置 ----

	// 格子大小（六边形外接圆半径），WorldToHex / HexToWorld 都用这个值
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexGrid")
	float HexSize = 100.0f;

	// 可选：BeginPlay 时自动生成网格（半径 > 0 才触发）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexGrid|AutoGenerate")
	int32 AutoGenerateRadius = 0;

	// ---- 生成 / 清空 ----

	// 以 Actor 位置为中心，按给定半径生成整张六边形地图
	// 所有格子都从同一个 StaticMesh 实例化
	UFUNCTION(BlueprintCallable, Category = "HexGrid")
	void GenerateHexGrid(int32 Radius);

	// 清空所有格子和 ISM 实例
	UFUNCTION(BlueprintCallable, Category = "HexGrid")
	void ClearAll();

	// ---- 单个格子的添加 / 移除 ----

	// 添加一个格子：自动计算世界坐标并创建 ISM 实例，返回实例 ID（-1 表示失败/坐标重复）
	UFUNCTION(BlueprintCallable, Category = "HexGrid")
	int32 AddTile(const FHexCoord& Coord);

	// 移除一个格子：同时从 ISM 移除实例（使用 swap-and-pop 保持索引对齐）
	UFUNCTION(BlueprintCallable, Category = "HexGrid")
	bool RemoveTile(const FHexCoord& Coord);

	// ---- 查询 ----

	// 坐标 → 格子数据
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool FindTile(const FHexCoord& Coord, FHexTile& OutTile) const;

	// 坐标是否存在
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool Contains(const FHexCoord& Coord) const { return TileMap.Contains(Coord); }

	// ---- 单格写入（占用层）----

	// 写入某格的占用内容（类型 / 阵营 / 是否挡路）。格子存在才生效并返回 true。
	// 业务规则（是否允许占用、重叠校验）由 HexMapSubsystem 负责，这里只管落数据。
	UFUNCTION(BlueprintCallable, Category = "HexGrid")
	bool SetTileContent(const FHexCoord& Coord, EHexContentType Type, EHexFaction Faction, bool bBlock);

	// 清空某格占用：类型回 None / 阵营回 Neutral / 不挡路。格子存在才生效并返回 true。
	UFUNCTION(BlueprintCallable, Category = "HexGrid")
	bool ClearTileContent(const FHexCoord& Coord);

	// 所有已注册的坐标（用于遍历 / 范围查询）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	TArray<FHexCoord> GetAllCoords() const;

	// 格子总数
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	int32 GetTileCount() const { return TileMap.Num(); }

	// 枚举所有格子坐标（供领地重算等批量遍历）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	TArray<FHexCoord> GetAllTileCoords() const;

	// ---- 阵营配色（写入"归属查询表"，由地形材质按格号采样） ----

	// 涂色：改某格归属阵营（只写 OwnerFaction，不动内容/阻挡）。归属 = 逻辑真相，补给判定与推演都读它。
	// bRefreshVisual=true 同时刷底色；行军涂色传 false，把"刷显示"留给表现层（染色跟军队移动走，不是一提交就整片亮）。
	// ★契约：这是唯一的改归属入口（行军涂色与城池染地都走它）。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Faction")
	void SetTileFaction(const FHexCoord& Coord, EHexFaction Faction, bool bRefreshVisual = true);

	// 只刷某格的归属底色显示（不改归属）。【底色 = 表现】由表现层在"兵走到该格"时调用。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Faction")
	void RefreshTileFactionVisual(const FHexCoord& Coord);

	// ---- 高光（写入"高光查询表"，由地形材质按格号采样） ----

	// 设置某格高光颜色。Off 即关闭该格高光（写入 alpha=0，材质据此判定无高光）。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Highlight")
	void HighlightTile(const FHexCoord& Coord, EHexHighlightColor Color = EHexHighlightColor::White);

protected:
	virtual void BeginPlay() override;

private:
	// 把世界坐标转为相对 Actor 的本地坐标，供 ISM AddInstance 使用
	FVector HexToLocalPosition(const FHexCoord& Coord) const;

public:
	// ========== 地形版换算（世界 ↔ 格子 + 地面高度）==========
	// 与材质的 GridOrigin/HexSize 同源：一律相对本 Actor 位置、用本 Actor 的 HexSize 换算。

	// 世界坐标 → 格子坐标（平顶六边形）。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	FHexCoord WorldToCoord(const FVector& WorldLocation) const;

	// 该世界 XY 处的地面高度：从上方向下打射线，取命中点 Z；打不到返回 FallbackZ。
	// 注意射线走 TerrainTraceChannel，请保证"只有地形响应"：见下方该属性注释。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	float GetTerrainHeightAt(const FVector& WorldLocation, float FallbackZ = 0.f) const;

	// 同上，但区分"到底有没有打到地形"：打到返回 true 并写 OutHeight；没打到返回 false（OutHeight 不动）。
	// 烘焙地形靠它区分"高度真的是 0"和"根本没采到"。
	bool TryGetTerrainHeightAt(const FVector& WorldLocation, float& OutHeight) const;

	// 一步到位：世界坐标 → (格子坐标 + 该处地面高度)。鼠标点地形取格用这个。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	bool GetCoordAndHeightAt(const FVector& WorldLocation, FHexCoord& OutCoord, float& OutHeight) const;

	// 某格中心的完整世界坐标：XY 取格心，Z 取该处地形高度。实体摆放 / 吸附请用这个
	// （旧的 HexToLocalPosition 只有 XY，Z=0）。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	bool GetTileWorldLocationOnTerrain(const FHexCoord& Coord, FVector& OutLocation) const;

	// 某格的地面高度（读 FHexTile::Height；未烘焙时是网格 Actor 的 Z）。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	float GetTileHeight(const FHexCoord& Coord) const;

	// 某格"该显示成什么颜色的地"：水 → 蓝；其余按归一化高度做 低地→丘陵→岩石 的渐变。
	// 只影响未归属格（被占领格仍显示阵营色）。表现层靠它，不需要改材质。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	FLinearColor GetTerrainTint(const FHexTile& Tile) const;

	// 【A* 的代价入口】这条边的代价 = GetEnterCost × (1 + 坡度 × SlopeCostFactor)；
	//   落差 > CliffDropThreshold → 不可通行（大数）；可通行值按 MaxTileMoveCost 夹上限（防"算得出却永远走不动"）。
	// ★契约：用 |落差| 保持对称（A→B 与 B→A 同价，路径可逆）；这里不判 bBlockMovement（实体阻挡由 A* 自己处理）。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	float GetEdgeCost(const FHexCoord& From, const FHexCoord& To) const;

	// 【地形烘焙】量出每格地面高度写进 FHexTile::Height（编辑器 Details 面板上的按钮）。
	// ★契约：只采高度 —— 不动 bPassable / MoveCost，所以寻路与玩法零变化。结果写入 Baked* 供核对。
	UFUNCTION(CallInEditor, Category = "HexGrid|Terrain")
	void BakeTerrainHeights();

	// 取地面高度用的射线通道。默认 Visibility。
	// ★契约：建议新建一条只让 Landscape 响应的通道（如 Terrain）—— 否则瓦片/装饰/实体会被先命中，取到错误地面。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	TEnumAsByte<ECollisionChannel> TerrainTraceChannel = ECC_Visibility;

	// 高度射线从目标 XY 上下各探多远（要能覆盖最大高差）。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	float TerrainTraceRange = 50000.f;

	// BeginPlay 时自动烘焙一次地形高度（地形还在反复改的时候省心：改了自动跟上）。
	// 想改成"编辑器点按钮烤一次、结果存进关卡"的方式，把这里关掉即可 —— 关掉后运行时不再采样。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	bool bBakeTerrainOnBeginPlay = true;

	// 【软件层】地形是否影响移动代价（坡越陡越贵）。默认开 —— 它只会让路变贵，不会让路消失。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	bool bTerrainAffectsCost = true;

	// 【硬件层】地形是否硬阻挡移动（陡崖上不去、水当墙）。默认关。
	// ★契约：打开前先看烘焙日志的 `隔离`，隔离 = 0 才安全 —— 否则地图被切成互不连通的区域，部队寻路返回空。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	bool bTerrainBlocksMovement = false;

	// 落差超过这个值（世界单位）判为"崖"：这一面走不上去。设 0 或负数 = 不判崖。
	// 刻度参照：相邻格心距 = √3 × HexSize（HexSize=100 时 ≈ 173）→ 173 ≈ 45°、150 ≈ 41°、50 ≈ 16°。
	// 该拧到多少，看烘焙出的 BakedMaxNeighborDrop（它 = 最陡那一面）。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	float CliffDropThreshold = 150.f;

	// 坡度加价强度：进入代价 ×= (1 + 坡度 × 该系数)。设 0 = 只按落差判崖、不额外加价。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	float SlopeCostFactor = 1.0f;

	// 水是否直接当屏障（不可通行）。仅在 bTerrainBlocksMovement 打开时才有意义；默认关。
	// 关着时水属"代价层"：能涉但慢（WaterMoveCost），地图保持连通；硬挡会切断地图、部队寻路返回空。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	bool bWaterIsBarrier = false;

	// 不硬挡时水格的移动代价（默认 3 = 平地的 3 倍，对标三国志14「川/平地 = 7.5/2.5」）。
	// ★契约：别调到接近 AHexSoldier::MovePointsPerTurn —— 坡度加成是乘法，水价一旦等于总额，
	//   任何一点坡度都超总额 → 水格永远进不去（见 MaxTileMoveCost）。仅在 bWaterIsBarrier 关闭时生效。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	float WaterMoveCost = 3.f;

	// 单格移动代价上限（只夹可通行格，不动不可通行的哨兵值）。默认 6 = 机动总额 8 的 75%，贴近原作固定表。
	// ★契约：必须 < AHexSoldier::MovePointsPerTurn。理由：ExecuteMove 余额不够就停、且不触发重路由，
	//   代价一旦超过一回合总额，那格永远进不去，部队会卡在路径头空转。从数值上夹住 = 从根上杜绝这类死锁。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain")
	float MaxTileMoveCost = 6.f;

	// —— 烘焙结果（只读，供 Details 面板核对；不参与任何逻辑）——
	// 采到高度的格数 / 没采到的格数（通常是地形分块还没流送完，或格子在图外）
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	int32 BakedTileCount = 0;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	int32 BakedMissCount = 0;
	// 采到的高度范围（世界 Z）—— 一眼看出地形起伏到底有没有被采到
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	float BakedMinHeight = 0.f;
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	float BakedMaxHeight = 0.f;
	// 相邻两格之间的最大落差 —— CliffDropThreshold 该拧到多少，看这个数（它是"最陡那一面"）
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	float BakedMaxNeighborDrop = 0.f;
	// 找到的水体个数。为 0 = 场上没有 Water Body → 一格都不判为水。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	int32 BakedWaterBodyCount = 0;
	// 判定为水面的格数
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	int32 BakedWaterTileCount = 0;
	// —— 连通性自检（部队"走不动"时看这两个数）——
	// 从一格出发、只走"可通行的边"，能到达多少格
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	int32 BakedReachableTileCount = 0;
	// 被隔离、谁都走不到的格数。> 0 就说明地形（水/崖）把地图切成了互不连通的区域，
	// 落在小区域里的部队会"寻路返回空、只能原地一步一步挪"。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid|Terrain|Baked")
	int32 BakedIsolatedTileCount = 0;

	// —— 地表配色（未归属格按"地形"上色，走的是现有的归属查询表通道，材质不用改）——
	// 水的蓝
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain|Colors")
	FLinearColor WaterTileColor = FLinearColor(0.08f, 0.32f, 0.72f, 1.f);
	// 低地（低海拔）
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain|Colors")
	FLinearColor LowLandColor = FLinearColor(0.18f, 0.45f, 0.18f, 1.f);
	// 中段（丘陵 / 干土）
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain|Colors")
	FLinearColor MidLandColor = FLinearColor(0.55f, 0.45f, 0.22f, 1.f);
	// 高处（岩石）
	UPROPERTY(EditAnywhere, Category = "HexGrid|Terrain|Colors")
	FLinearColor HighLandColor = FLinearColor(0.45f, 0.43f, 0.40f, 1.f);

	// 水判定全自动（无手填参数），两种方式 —— 实际走哪种，每次运行都会写进日志：
	//   首选：逐格向下打射线（WorldStatic）—— 跟画面一致，不受河宽/缩放/旋转/凹形湖影响（需水体有碰撞）。
	//   兜底：形状法 —— 湖 = 闭合样条内点判定；河 = 到中心线距离 ≤ 河宽（河宽是本地量，要乘横向缩放）。

	// 调试：把所有格子强制涂成品红，用来验证"查询表 → 材质"这条链路是否通。
	// 勾上后地形整片变品红 = 链路通（问题在阵营数据）；没变 = 材质没采样。确认后置回 false。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Debug")
	bool bDebugPaintAllTilesMagenta = false;

	// 调试：把区域表整片写成"边界"（B=255）。
	// 用途同上：材质里连上 HexRegionTex 后勾上它，整片地形刷出描边色 = 链路通；
	// 没变化 = 材质没采样这个参数（不是区域数据错）。确认后置回 false。
	UPROPERTY(EditAnywhere, Category = "HexGrid|Debug")
	bool bDebugAllTilesAreRegionBorder = false;

	// ========== 归属查询表（给地形材质采样）==========
	// 一格 = 一个像素：C++ 写"这格归谁"，材质按格号查色。格号 (Q,R) → 像素 (Q+Bias, R+Bias)，Filter 必须 Nearest。
	static constexpr int32 OwnerTexSize = 256;
	static constexpr int32 OwnerTexBias = 128;   // 支持 |Q|,|R| < 128

	// 取归属查询表（可能为空，用前判空）。材质里连到一个 Texture 参数。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	UTexture2D* GetOwnerTexture() const { return OwnerTexture; }

	// 按 TileMap 全量重刷查询表并上传（初始化 / 大范围变动后用）。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Terrain")
	void RebuildOwnerTexture();

	// 高光查询表（与归属表同规格、同映射）：一格一像素，存该格高光色。
	// 材质用与归属表相同的 UV 采样它，叠加到地表上。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	UTexture2D* GetHighlightTexture() const { return HighlightTexture; }

	// 高光枚举 → 颜色（现在直接存 RGB，材质不用再查索引表）
	static FLinearColor HighlightColorToLinear(EHexHighlightColor Color);

	// ========== 区域查询表（给地形材质画区域边界）==========
	// 与上面两张同规格、同映射（一格一像素）。通道约定（贴图 SRGB=false，材质按原始字节读）：
	//   R,G = 区域 id 低 8 位 / 高 8 位（0,0 = 未划区）      A = 255（"这格有数据"）
	//   B   = **逐边**的 6 位掩码：这条边对面的格不在同一区域就置位
	//         bit0=(+1,0) bit1=(-1,0) bit2=(0,+1) bit3=(0,-1) bit4=(+1,-1) bit5=(-1,+1)
	//   ★契约：位序是两边共用的接口 —— 材质端按这个顺序取位画线（见 contracts/Region.contract.md 的
	//          Custom 节点代码）。改顺序不会报错，只会让线接错误的边，所以必须两边同时改。
	// 为什么边界在 C++ 算、不让材质比邻居：材质里省掉 6 次邻域采样（少一堆节点）；而"什么算边界"
	//   这条规则只住在一个函数里（RebuildRegionTexture），将来改判定不用碰材质。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Terrain")
	UTexture2D* GetRegionTexture() const { return RegionTexture; }

	// 按 TileMap 全量重刷区域表（划区后调一次）。边界是全局量（一格变了，邻居的边界位也变），
	// 所以不搞逐格增量 —— 全量重刷只多一次遍历，换掉一整类"漏刷邻居"的错。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Terrain")
	void RebuildRegionTexture();

	// 申请一个新区域 id（单调递增，从 1 起；0 保留给"未划区"）。谁划区谁申请一个。
	int32 AllocateRegionId() { return ++NextRegionId; }

	// 把 Coords 划进 RegionId。★规则（本函数是唯一实现）：
	//   ① 只圈【还没划区】的格（先到先得）；
	//   ② 跳过水面（区域是"可占领的地块"，水里没得占）；
	//   ③ AnchorCoord（城的本格）无条件夺回本区域 —— 否则先建的城会把后建城的本格圈走，
	//      后者的区域就成了没有中心的环。有变化时顺手重刷区域表。
	int32 ClaimRegionTiles(const TArray<FHexCoord>& Coords, int32 RegionId, const FHexCoord& AnchorCoord);

	// 某格所属区域（0 = 未划区 / 格不存在）。
	UFUNCTION(BlueprintPure, Category = "HexGrid|Region")
	int32 GetRegionIdAt(const FHexCoord& Coord) const;

	// 某区域的所有格。RegionId == 0 → **返回空**（0 是"没有区域"，不是一个区域 ——
	// 若把"未划区"当成一个区域返回全图荒地，调用方一句"涂这块地"就会把整张地图涂了）。
	TArray<FHexCoord> GetTilesOfRegion(int32 RegionId) const;

	// 把三张查询表喂给场上所有地形的动态材质实例（参数 HexOwnerTex / HexHighlightTex / HexRegionTex）。BeginPlay 自动调一次。
	// ★契约：地形必须开 "Use Dynamic Material Instance"，否则跳过并告警 —— 不做运行时重注册组件的补救（会毁掉地形碰撞）。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Terrain")
	void ApplyLookupTexturesToLandscape();

	// ========== 阵营色来源注入（阶段 4 断环用）==========
	// 为什么注入而不是自己 GetSubsystem：本类属 Core（最底层），按分层不该认识任何 SubSystem。
	// 组装点 AStrategyGameMode::BeginPlay 在 InitAllEntities 之前喂进来；未注入时走兜底（中立=地形色、其它=灰），行为不变。
	void SetFactionColorProvider(TFunction<FLinearColor(EHexFaction)> In) { FactionColorProvider = MoveTemp(In); }

private:
	// 外部注入的阵营色查询（空 = 用兜底色）。仅用于"归属查询表"上色，不参与任何玩法判定。
	TFunction<FLinearColor(EHexFaction)> FactionColorProvider;

	// 归属 → 查询表颜色（中立 / 无效 = 该格地形色；真实阵营 = 注入的阵营色；未注入 = 灰）
	FLinearColor ResolveFactionTexColor(EHexFaction F, const FLinearColor& NeutralColor) const;

	// 注意：本类是"纯逻辑 Actor"——不持有任何渲染组件，界面上只有一个看不见的坐标/数据对象。
	// 视觉（地形上的网格线、归属色、高光）全部由 Landscape + 材质负责。

	// 坐标 → 格子数据
	UPROPERTY(VisibleAnywhere, Category = "HexGrid")
	TMap<FHexCoord, FHexTile> TileMap;

	// —— 一格一像素查询表（归属 + 高光 + 区域）——
	// 三张表同规格、同映射：格号 (Q,R) → 像素 (Q+Bias, R+Bias)。材质用同一套 UV 采样。
	UPROPERTY()
	TObjectPtr<UTexture2D> OwnerTexture;
	UPROPERTY()
	TObjectPtr<UTexture2D> HighlightTexture;
	UPROPERTY()
	TObjectPtr<UTexture2D> RegionTexture;
	TArray<uint8> OwnerTexPixels;            // CPU 镜像（BGRA）
	TArray<uint8> HighlightTexPixels;
	TArray<uint8> RegionTexPixels;           // 区域表是**数据**（id + 边界位），不是颜色：SRGB=false

	// 区域 id 发号器（0 = 未划区，所以第一个区域是 1）
	int32 NextRegionId = 0;

	// 通用：写一个像素到 CPU 镜像（不触发上传）
	static void SetTexelCPU(TArray<uint8>& Pixels, const FHexCoord& Coord, const FLinearColor& Color);
	// 通用：把 CPU 镜像整体上传
	static void UploadTexture(UTexture2D* Texture, const TArray<uint8>& Pixels);
	// 通用：建一张 Size×Size、Nearest、Clamp 的运行时查询表。
	// bSRGB=false 给**数据表**用（区域 id 是原始字节，不能让 sRGB 曲线把它弯了）。
	static UTexture2D* CreateLookupTexture(const TCHAR* DebugName, bool bSRGB = true);

	// 通用：按原始字节写一个像素（不做任何颜色空间转换，给数据表用）
	static void SetTexelBytes(TArray<uint8>& Pixels, const FHexCoord& Coord, uint8 R, uint8 G, uint8 B, uint8 A);

	// 归属表 / 高光表：单格写入（CPU + 立即上传）
	void WriteOwnerTexel(const FHexCoord& Coord, const FLinearColor& Color);
	void WriteHighlightTexel(const FHexCoord& Coord, const FLinearColor& Color);
};
