# HexMapSubsystem 契约（Contract）

> agent 开工前读它：我能给别人什么、我要别人给什么、我绝不碰什么。

## 元信息
- 模块名：HexMapSubsystem（地图门面，**核心，改签名需提案**）
- 负责 agent：地图门面 agent
- 文件夹 / 文件：`SubSystem/HexMapSubsystem.*`
- 基类：`UWorldSubsystem`
- 最后更新：2026-09-08

## 职责（一句话）
地图门面：持有「格子坐标 ↔ 实体」登记表与网格管理器引用，是实体登记/占格/寻路/高光/领地的**唯一入口**。**不持有真相**——实体的类型与阵营真相在 `AHexEntity::Info`，本表只存弱引用、实时去实体取。

## 对外公开接口
- **登记**：`[Callable] RegisterEntity`（BeginPlay 只交引用）/ `InitEntity`（动态生成）/ `InitAllEntities`（GameMode 统一初始化）/ `UnregisterEntity` / `SpawnEntity(Class, Coord, Info) → AHexEntity*`
- **移动**：`[Callable] UpdateEntityCell(Entity, NewCoord)`（已登记实体换格：清旧格→写新格→回填坐标）
- **对象池**（削 AI 造兵分配尖峰）：`[Callable] ReleaseEntity` / `VerifyPool`；属性 `MaxSoldierPoolSize(256)`、`bEnableSoldierPool(true)`、`PoolHits`/`PoolMisses`/`ReleaseCount`/`PoolPeak`
- **格子查询**：`[Pure] GetEntityAt` / `IsCellFree` / `GetFreeAdjacentCoord` / `FindTile` / `ResolveHitCoord` / `GetTileWorldLocation` / `SnapWorldToGrid`
- **范围/阵营查询**：`[Callable] FindHostileSoldiersInRange(Center, QueryFaction, Radius)`（按距离升序，敌对走外交判定）/ `GetCitiesOfFaction` / `GetSoldiersOfFaction` / `GetAllEntities`；`[Pure] HasHostileSoldierNearby`
- **寻路**：`[Callable] FindPath(Start, Goal, Mover=nullptr)`（A*；`Mover` 传自身则自己不挡自己，解决"自己挡自己"绕路）
- **网格**：`[Callable] RegisterGridManager`；`[Pure] GetGridManager`
- **高光/阵营底色**：`[Callable] HighlightTile` / `HighlightTiles` / `SetTileFaction` / `SetTilesFaction`
- **领地**：`[Callable] RecomputeSphere` / `RecomputeTerritory` / `SetTilesSphere` / `SetTileClaim` / `SetTilesClaim`
- **补给**：`[Pure] IsUnitSupplied`（沿己方领地 BFS 连回己方城即视为有补给）

## 依赖的其它模块
- `HexGridManager`（`Core/**只读**`）：网格数据与 HISM 写入；须先 `RegisterGridManager` 登记
- `HexMathLibrary`：`FHexCoord` / `ResolveHitCoord` / `GetTilesInRange`
- `DiplomacySubsystem`：`IsHostileFaction`（`FindHostileSoldiersInRange` 的敌对判定；缺失时回退"全阵营敌对"旧行为）
- `HexEntity` / `HexSoldier` / `HexCity`

## 禁区（我绝不碰）
- **改签名需提案**：本模块被 `AGENTS.md` §2 列为共享类型，与 `Core/*` 同级保护。
- 不缓存实体裸指针跨模块持有——登记表用 `TWeakObjectPtr`。
- 不暴露 `Registry` / `SoldierPool` / `ReferencedEntities` 到蓝图。
- **不做业务判定**：只回答"这格是谁/空不空/怎么走/归谁领地"，不回答"能不能打/能不能建"。

## 待办 / 依赖
- [ ] 仅士兵池化，城/建筑未池化——大规模建造场景可能仍有分配尖峰。

## 变更记录
- 2026-09-08 新建契约。此前仅登记在 `MODULE_INDEX.md`、无契约，本次补齐。
