// HexGridManager.h - 六边形地图网格管理器（独立 Actor，持有 InstancedStaticMesh）
// 自己渲染六边形 + 自己维护坐标->实例ID 映射，一个对象管到底

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "HexMathLibrary.h"
#include "HexGridManager.generated.h"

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
//   · None(255) 与 MAX(18) 都是哨兵，不是真实阵营；
//   · Neutral(0)=被动，Player(1)=玩家，Faction2..Faction17(2..17)=AI 阵营；
//   · "敌对"不是枚举语义：是否敌对一律走 UDiplomacySubsystem::IsHostileFaction() 判定。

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

// 注意：旧的多层高光（EHexHighlightLayer 位掩码）已移除。
// 现在颜色按阵营（OwnerFaction）区分，高光只用一个开关。
// CustomData 双槽布局见下方 HexCD_* 常量。

// 单个格子的完整信息
USTRUCT(BlueprintType)
struct FHexTile
{
	GENERATED_BODY()

	// 该格子在 HISM 中的实例 ID
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	int32 InstanceID = INDEX_NONE;

	// ---- 地形层（静态，地图生成时定）----

	// 地形类型（0=平原, 1=森林, 2=山地, 3=河流, 4=城池 ...）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexTile")
	int32 TileType = 0;

	// 地形是否天然可通行（如河流/悬崖设为 false）
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	bool bPassable = true;

	// 行军消耗：进入此格的代价，用于 A* 加权（平地=1，森林/山地更高）
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	float MoveCost = 1.0f;

	// ---- 归属层 ----

	// 归属阵营
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	EHexFaction OwnerFaction = EHexFaction::Neutral;

	// 有效归属（实际显示与补给判定用）：由 MapSubsystem::RecomputeTerritory 连通性推导。
	// 连得上本土(势力圈/己方占用)的格归己方；连不上的回弹到 SphereFaction（势力圈底层）。
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	EHexFaction TerritoryFaction = EHexFaction::None;

	// 势力圈底层归属：由城池 SpreadTerritory / MapSubsystem::RecomputeSphere 写入，
	// 标记该格"属于哪座城的圈子"（三国志14 的府/地域圈）。
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	EHexFaction SphereFaction = EHexFaction::None;

	// 占领线（兵站）：由行军沿途持久写入（SetTilesClaim），标记该格"被哪方行军线踩过"。
	// 与势力圈不同——它不靠城，而是靠兵走过；只要这条线与本土(势力圈/己方占用)连通就保持归属，
	// 一旦被切断就回弹到势力圈底层(SphereFaction)。即"走过去不立刻回弹、被切断才丢"。
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	EHexFaction ClaimFaction = EHexFaction::None;

	// ---- 实体层（动态，放东西后变）----

	// 上方内容类型（无 / 建筑 / 士兵 / 资源）
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	EHexContentType ContentType = EHexContentType::None;

	// 是否被实体强制挡路（建筑、敌方单位等），寻路时视为障碍
	UPROPERTY(BlueprintReadWrite, Category = "HexTile")
	bool bBlockMovement = false;

	FHexTile() = default;
	explicit FHexTile(int32 InInstanceID) : InstanceID(InInstanceID) {}

	// 是否可被单位走入（寻路判定：地形可通行 且 未被实体挡路）
	bool IsWalkable() const { return bPassable && !bBlockMovement; }

	// 进入此格的代价；不可走返回一个大数（A* 只读这一个入口，以后做地形差异只改这里）
	float GetEnterCost() const { return bPassable ? MoveCost : 1e30f; }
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

	// 实例ID → 坐标（O(1) 稀疏数组，命中 HISM 射线后反查用）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool FindCoordByInstance(int32 InstanceID, FHexCoord& OutCoord) const;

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

	// 实例ID 是否有效
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	bool IsValidInstance(int32 InstanceID) const
	{
		return InstanceToCoord.IsValidIndex(InstanceID) && InstanceToCoord[InstanceID].Q != TNumericLimits<int32>::Min();
	}

	// 所有已注册的坐标（用于遍历 / 范围查询）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	TArray<FHexCoord> GetAllCoords() const;

	// 格子总数
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	int32 GetTileCount() const { return TileMap.Num(); }

	// 枚举所有格子坐标（供领地重算等批量遍历）
	UFUNCTION(BlueprintPure, Category = "HexGrid")
	TArray<FHexCoord> GetAllTileCoords() const;

	// ---- 多槽材质（CustomData）布局 ----
	// 在 HexMesh 组件的 Details 面板把 NumCustomDataFloats 设为 2。
	//   槽0 = 阵营索引（0=中立 / 1=玩家 / 2=敌方），材质按此查配色表
	//   槽1 = 高光颜色索引（0=关闭 / 1=白 / 2=绿 / 3=红 …），材质按索引查配色表叠加对应高光色
	static constexpr int32 HexCD_Faction   = 0;
	static constexpr int32 HexCD_Highlight = 1;

	// ---- 阵营配色（写槽0） ----

	// 直接改某格阵营（仅影响底色，不改内容/阻挡）。格子存在才生效。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Faction")
	void SetTileFaction(const FHexCoord& Coord, EHexFaction Faction);

	// 改某格"势力圈底层归属"（仅写 SphereFaction，不参与显示/补给；有效归属由 TerritoryFaction 派生）。
	void SetTileSphere(const FHexCoord& Coord, EHexFaction Faction);

	// 批量改势力圈底层归属。
	void SetTilesSphere(const TArray<FHexCoord>& Coords, EHexFaction Faction);

	// 改某格"占领线"归属（仅写 ClaimFaction：行军沿途持久踩下的兵站线）。
	void SetTileClaim(const FHexCoord& Coord, EHexFaction Faction);

	// 批量改占领线归属。
	void SetTilesClaim(const TArray<FHexCoord>& Coords, EHexFaction Faction);

	// ---- 高光（写槽1，颜色索引） ----

	// 设置某格高光颜色。写入 EHexHighlightColor 的枚举索引（0=关闭 / 1=白 …），
	// 材质按索引查内置配色表叠加对应高光色。Off 即关闭该格高光。
	UFUNCTION(BlueprintCallable, Category = "HexGrid|Highlight")
	void HighlightTile(const FHexCoord& Coord, EHexHighlightColor Color = EHexHighlightColor::White);

protected:
	virtual void BeginPlay() override;

private:
	// 把世界坐标转为相对 Actor 的本地坐标，供 ISM AddInstance 使用
	FVector HexToLocalPosition(const FHexCoord& Coord) const;

	// HISM 组件 —— 所有六边形实例都画在这个上
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexGrid", meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UHierarchicalInstancedStaticMeshComponent> HexMesh;

	// 坐标 → 格子数据
	UPROPERTY(VisibleAnywhere, Category = "HexGrid")
	TMap<FHexCoord, FHexTile> TileMap;

	// 反向索引：下标 = 实例ID，值是坐标
	// Sentinel 标记空位：Q = INT32_MIN
	UPROPERTY(VisibleAnywhere, Category = "HexGrid")
	TArray<FHexCoord> InstanceToCoord;
};
