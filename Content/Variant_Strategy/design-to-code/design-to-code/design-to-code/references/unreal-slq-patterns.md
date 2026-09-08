# Unreal SLG 开发常见模式参考

## 1. 六边形/正方形网格系统

### 蓝图原型方案
- 使用 `Instanced Static Mesh Component` 渲染大量格子
- 坐标系统：Axial（六边形）或 Grid（正方形）
- 核心函数：`TileToWorld`、`WorldToTile`、`GetNeighbors`
- 推荐用 `DataTable` 存储格子属性（地形类型、归属、资源产量）

### C++ 重构方案
```cpp
// 推荐类结构
UCLASS()
class UGridSystem : public UObject
{
    // 网格数据存储在 TMap<FIntPoint, FTileData> 中
    // 坐标转换用纯函数
    // GetNeighbors 考虑六边形奇偶行偏移
};

USTRUCT()
struct FTileData
{
    UPROPERTY() EterrainType Terrain;
    UPROPERTY() int32 OwnerFaction;
    UPROPERTY() TMap<EResourceType, int32> ResourceOutput;
};
```

### 常见坑
- 六边形奇数行和偶数行的邻居偏移不同
- Instanced Mesh 超过一定数量需要分批次

---

## 2. 回合制游戏循环

### 蓝图原型方案
- 用 `GameMode` 或 `GameState` 管理回合状态
- 状态枚举：`PreTurn → PlayerAction → AIAction → Resolution → NextTurn`
- 每个状态用 `Timer` 或 `Delay` 驱动过渡
- 用 `GameInstance` 持有跨关卡的全局数据

### C++ 重构方案
```cpp
UENUM()
enum class ETurnPhase : uint8
{
    PreTurn,
    PlayerAction,
    AIAction,
    Resolution,
    TurnEnd
};

UCLASS()
class ATurnManager : public AActor
{
    void AdvancePhase();
    void ExecuteAIActions();
    void ProcessEndOfTurnEvents();
};
```

---

## 3. A* 寻路

### 蓝图原型方案
- 纯蓝图实现 A* 可行但慢（适合小地图 < 100x100）
- 用 `TArray` 存 Open/Closed 列表
- 用 `FIntPoint` 作为节点标识

### C++ 重构方案
```cpp
// 性能关键路径，强烈建议 C++ 实现
// 推荐使用优先队列（二叉堆）优化 Open 列表
// 考虑预计算路径缓存、流场寻路等优化
TArray<FIntPoint> FindPath(FIntPoint Start, FIntPoint Goal, 
    const TArray<TArray<int32>>& CostMap);
```

### 关键参数
- 移动消耗（不同地形不同代价）
- 最大搜索深度（防止大地图卡死）
- 启发函数权重（速度和最优性的平衡）

---

## 4. 战争迷雾 (Fog of War)

### 蓝图原型方案
- 用 `Texture2D` 动态绘制：Render Target + 材质
- 视野范围：每个单位有一个圆形/扇形探测范围
- 迷雾分层：未探索（全黑）→ 已探索但无视野（灰色）→ 可见

### C++ 重构方案
```cpp
UCLASS()
class UFogOfWarSystem : public UObject
{
    // 用位数组 (TBitArray) 存储每个格子的可见性
    // 每帧增量更新，而不是全量重算
    void UpdateVisibility(const TArray<FVector>& ViewerLocations, float ViewRange);
    void RevealArea(FIntPoint Center, int32 Radius);
};
```

---

## 5. 数据驱动设计

### 蓝图方案
- 使用 `DataTable` (.csv 导入) 驱动单位、建筑、科技等配置
- 使用 `DataAsset` 存储复杂对象的配置
- 使用 `Struct` 定义数据行结构

### C++ 重构方案
```cpp
// DataTable 行结构
USTRUCT(BlueprintType)
struct FUnitData : public FTableRowBase
{
    UPROPERTY(EditAnywhere) FText DisplayName;
    UPROPERTY(EditAnywhere) int32 Attack;
    UPROPERTY(EditAnywhere) int32 Defense;
    UPROPERTY(EditAnywhere) int32 Movement;
    UPROPERTY(EditAnywhere) TSoftObjectPtr<UStaticMesh> Mesh;
};

// 数据管理器
UCLASS()
class UDataManager : public UGameInstanceSubsystem
{
    UDataTable* UnitTable;
    UDataTable* BuildingTable;
    UDataTable* TechnologyTable;
    
    template<typename T>
    T* GetData(UDataTable* Table, FName RowName);
};
```

---

## 6. 存档系统

### 蓝图方案
- 使用 `SaveGame` 对象
- 序列化 `GameState` 的关键变量
- 注意：`Actor` 引用不能直接序列化，需要保存标识符再重建

### C++ 重构方案
```cpp
UCLASS()
class USLGSaveGame : public USaveGame
{
    // 用 TArray 存所有需要持久化的数据
    UPROPERTY() TArray<FTileSaveData> Tiles;
    UPROPERTY() TArray<FUnitSaveData> Units;
    UPROPERTY() TArray<FFactionSaveData> Factions;
    UPROPERTY() int32 CurrentTurn;
    UPROPERTY() FDateTime SaveTime;
};
```

---

## 7. AI 对手

### 蓝图方案
- 使用 `Behavior Tree` + `Blackboard`（Unreal 原生方案）
- 战略层 AI：用简单的效用函数（Utility AI），手动设置每个行动的权重
- 战术层 AI：行为树控制单位移动、攻击、使用技能

### C++ 重构方案
```cpp
// 战略 AI：评估系统
UCLASS()
class UStrategicAI : public UObject
{
    // 为每个可能的行动计算效用分数
    float EvaluateBuildArmy(FFactionState State);
    float EvaluateResearchTech(FFactionState State);
    float EvaluateDeclareWar(FFactionState State, int32 TargetFaction);
    // 选择最高分的行动
    EAIAction DecideNextAction();
};

// 战术 AI：行为树 Task 节点
UCLASS()
class UBTTask_MoveToStrategicTarget : public UBTTaskNode
{
    // C++ 实现行为树 Task 节点
};
```

---

## 8. UI 系统 (UMG)

### 通用模式
- 大地图 HUD：Overlay 层，显示资源栏、回合按钮、小地图
- 弹出面板：城市详情、科技树、外交界面，用独立的 UMG Widget
- 数据绑定：UI 订阅 GameState/PlayerState 的事件，自动刷新

### C++ 基类 + 蓝图层
```cpp
// C++ 提供数据接口
UCLASS()
class UUnitInfoWidget : public UUserWidget
{
    UFUNCTION(BlueprintCallable)
    FUnitData GetUnitData(FName UnitID);
};

// 蓝图做布局和动画
// 在蓝图中继承 UUnitInfoWidget，设计 UI 布局
```

---

## 9. 大地图性能优化

### 关键策略
- **LOD 系统**：远处格子用低精度 Mesh / 合并渲染
- **分帧计算**：AI、寻路、资源结算不要在同一帧完成
- **对象池**：频繁创建/销毁的单位、特效使用对象池
- **异步加载**：大地图分块加载，用 World Composition 或 Level Streaming

### C++ 实现要点
```cpp
// 分帧处理示例
void ATurnManager::ProcessAllFactions()
{
    // 把 N 个势力的结算分散到 N 帧
    CurrentProcessingIndex = 0;
    GetWorldTimerManager().SetTimer(
        ProcessTimer,
        this,
        &ATurnManager::ProcessNextFaction,
        0.016f, // 每帧
        true
    );
}
```

---

## 10. 模块间通信模式

### 推荐架构
```
GameInstance (全局数据、存档管理)
  └── GameMode (规则、回合管理)
       ├── GameState (当前局的状态)
       │    ├── GridSystem (地图数据)
       │    ├── FogOfWar (迷雾数据)
       │    └── FactionManager (势力数据)
       ├── PlayerController (输入)
       └── AIController (AI 控制)
```

### 通信方式
- 子系统之间用 `GameInstanceSubsystem` 互相访问
- UI 监听 `GameState` 的事件委托
- 单位行为通过 `AIController` / `PlayerController` 下发命令
