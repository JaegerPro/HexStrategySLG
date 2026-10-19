# BuildingSubsystem 契约（Contract）

## 元信息
- 模块名：BuildingSubsystem（建造系统）
- 负责 agent：建造模块 agent
- 文件夹 / 文件：`SubSystem/Domain/BuildingSubsystem.*`, `Entity/BuildPreview.*`
- 基类：`UWorldSubsystem`
- 最后更新：2026-09-24

## 职责（一句话）
只管"按建造者内容类型查可建清单 + 命中吸附到格 + 范围内可建格"，以及维护建造目录 `BuildCatalog` 与建筑注册表 `BuildRegistry`。**不管真正的 Spawn 业务逻辑**（那由用户在蓝图里用 `HexMapSubsystem::SpawnEntity` 串）。

## 对外公开接口（用户 / 别的模块能用什么）
- `[Pure] GetBuildablesFor(EHexContentType ContentType, out TArray<EBuildingType> OutTypes) → bool`（返回建筑类型枚举数组，即 `BuildRegistry` 的 key）
- `[Pure] GetBuildInfo(EBuildingType Type, out FBuildableInfo OutInfo) → bool`（字段：`BuildingClass`、`DisplayName`、`BuildingType`、`Cost`(Map<EResourceType,int32> 下单从建造者 Stockpile 扣的造价)、`BuildTurns`(int32 所需大回合数)、`bRequireOwnedTile`(bool 是否只能建在己方归属格)。**`YieldBonus` 已于 2026-09-29 删除**：产出改由建筑【岗位 × 每岗位产出】决定，数值住 `Config/GameConfig.ini`，`SetupBuilding` 同步去掉 `InYieldBonus` 参数）
- `[Pure] CanAffordBuild(EBuildingType Type, const AHexGarrisonEntity* Builder) → bool`（比对 `Builder->GetResource` 与 `FBuildableInfo::Cost`：建筑类型查不到视为免费/可建；任一所需资源库存不足即 false；仅判定不扣账，真正扣费由调用方下单时用 `Builder->SpendResource` 按 Cost 逐项扣）
- 使用约定：`EBuildingType` 枚举是 `BuildRegistry` 的**唯一 key**（不往 `FBuildableInfo` 里再存一份枚举）。蓝图流程：①`GetBuildablesFor` 拿 key 数组 → ②逐 key `GetBuildInfo` 取 `DisplayName`/`BuildingClass` 做按钮展示 → ③点击时直接用该 key 填 `mission.BuildType`（Construct 任务）。因此**没有也不需要的**「key+info 合步」函数，避免与 Registry 的 key 重复。
- `[Pure] SnapToGrid(FHexCoord Center, EHexContentType BuilderType) → bool`（悬停格直接读 `SelectionSubsystem.HoverCoord`，不再收坐标入参；需 `bHasHover` 为真，否则返回 false；返回 true = 该格可建（真实存在 + 空闲 + **非水域** `FHexTile::IsWater()` + 非 Center 自身 + 落在以 Center 为圆心、半径取 BuilderType 在 `BuildRange` 的配置范围内），false = 不可建；Center 格此刻未必有建造者，故不从 Center.ContentType 反推；蓝图据此给 Ghost 染色 / 决定是否落建造；**城造（BuilderType=City）且该类型要求己方地时，还要求悬停格落在本城地块（区域）内** —— 见下方"地块一致性"）
- `[Pure] GetCanBuildTilesInRange(EHexContentType BuilderType, FHexCoord Center) → TArray<FHexCoord>`（半径取 BuilderType 在 `BuildRange` 的配置；内部已排除 Center 格、已被占用的格、**水域格** `FHexTile::IsWater()`；要求己方地的类型再按 `BuilderFaction` 过滤；**城造再加一条"在本城地块内"**，与 `SnapToGrid` / `ExecuteBuild` 同一判据）
- `[Pure] GetBuildRangeFor(EHexContentType BuilderType) → int32`（查不到回退 `DefaultBuildRange`）
- 属性：`BuildCatalog`（Map<EHexContentType, FBuildableList>）、`BuildRegistry`（Map<EBuildingType, FBuildableInfo>）、`BuildRange`(Map<EHexContentType, int32>)、`DefaultBuildRange`(int32，默认 2)，均 EditAnywhere/ReadWrite
- 枚举：`EBuildingType {None, Farm, Market, Arrow, Tower}`
- 结构：`FBuildableInfo {BuildingClass, DisplayName, BuildingType, Cost, BuildTurns, bRequireOwnedTile}`、`FBuildableList {Buildings}`

## 地块一致性：城造只能盖在**本城地块**内（2026-09-24）

**判据只有一个家**：`UBuildingSubsystem::IsInBuilderRegion(Tile, BuilderRegionId)`
（`BuilderRegionId == 0` 表示建造方地块未知 ⇒ 放行；否则要求 `Tile.RegionId == BuilderRegionId`）。
三处调用点同源，免得"提示说能建、闸门说不行"：

| 调用点 | 用法 |
|---|---|
| `SnapToGrid` | `BuilderType == City` 时传 `Map->GetRegionIdAt(Center)`（Center = 城自己的格） |
| `GetCanBuildTilesInRange` | 同上；**AI/UI 的候选表也必须过滤**，否则挑到会被闸门拒的格 = 白费一次发展 |
| `ExecuteBuild`（权威） | `OwnerCity != nullptr` 时传 `GetRegionIdAt(OwnerCity->GetHexCoord())`，拒时打 Warning |

**为什么**：区域是先到先得划的，而"能不能建"原来只看**格子颜色** ⇒ 城 A 能在城 B 的地块里盖房
（实测：`农田#13` 由 `City(14,-11)` 盖在 `(12,-9)`，那格属区域 18 = `City(10,-6)`）。
后果肉眼可见：地块边框一画出来，"房"站在"别人的地"里；地块易主（破城 / 区域占领）时，
房（随城）与脚下那块地（随区域）各走各的 —— 就是"阵营和地块不匹配"。

**边界**：军队自建的前线箭塔/塔楼（`ExecuteBuild` 传 `OwnerCity = nullptr`）**不受限** ——
在敌境插塔本来就是它们的用途；它们的"地"是行军涂色，不是城的区域。

**这只是"不变量"的一半**：它保证"建的时候不跨地块"。另一半是"**地变的时候连房一起拿**" ——
`UHexMapSubsystem::TakeOverStructuresInTiles`，由 `AHexCity::SpreadTerritory`（建城认领 / 破城易主）
与 `OccupyRegionTiles`（区域占领）调用；行军涂色那条路则是"不涂别人设施脚下的格"（`FilterPaintableTiles`）。
三条合起来 = **地的归属 = 地上的设施归属**，详见 `Region.contract.md` §7。

**代价**：AI 落点因此变化（同阵营两座相邻的城不再互相借地）⇒ golden 重存过一次（180 指纹 / 1285 书行），
`[1] IDENTICAL`、`[2]/[3]`、`[S]`、`[F]` 全绿；基线跑里"被闸门拒" = 0（说明候选表过滤有效）、
设施-地块错位 = 0。接管的另两处（易主 / 行军跳过）在基线里从未触发 ⇒ 不额外动基线。

## 伴随类：ABuildPreview（建造预览 Ghost）
- 文件：`Entity/BuildPreview.*`（是 Actor 故放 `Entity/`，仍属建造模块）
- 基类：`AActor`，`UCLASS(Blueprintable)`
- 用途：建造时光标处显示半透明 Ghost。无碰撞、默认空 mesh。
- 用法：spawn 它 → 给 `PreviewMesh` 设上要建建筑的网格（半透明材质）→ 随光标移动 → 确认时销毁并 spawn 真建筑（用 `HexMapSubsystem::SpawnEntity`）。
- 公开成员：
  - `RootComp`（C++ 类型 `USceneComponent*`，`VisibleAnywhere`/`BlueprintReadOnly`，Category=`Preview`）— 根节点，无碰撞。
  - `PreviewMesh`（C++ 类型 `UStaticMeshComponent*`，`VisibleAnywhere`/`BlueprintReadOnly`，Category=`Preview`）— 占位空 mesh 组件，默认无网格、关闭碰撞；蓝图/代码给 `Mesh` 赋值即可当 Ghost。
- 禁区：本类只做"显示 Ghost"，不持有任何建造规则 / 占用判定逻辑（那些在 `UBuildingSubsystem`）。

## 依赖的其它模块（我需要别人给我什么）
- `HexMapSubsystem`：`FindTile`（悬停格存在性 + 占用判定 + 地形判定 `FHexTile::Terrain` / 水域 `FHexTile::IsWater()`），只读调用（可建格收集中已不再使用 `IsCellFree`：它只看 `ContentType`，本模块还需读地形类型判水域，故统一走 `FindTile`）
- `SelectionSubsystem`：`HoverCoord` / `bHasHover`（只读当前悬停格；`SnapToGrid` 内部直接取，不再由调用方传坐标）
- `HexGarrisonEntity`（含 `AHexCityEntity`/`AHexSoldierEntity`）：`GetResource(EResourceType)` 只读建造者库存，供 `CanAffordBuild` 比对造价（不改它）

## 禁区（我绝不碰）
- 不修改 `Core/*` 共享类型签名（尤其 `HexGridManager`）。
- 不 `#include` 别模块私有成员去改状态（只读 `SelectionSubsystem` 的 public 悬停状态，不改它）。
- 不写代码进 `SubSystem/TurnSubsystem.*` / `SelectionSubsystem.*` 等别人文件夹。
- 不把内部 `BuildCatalog`/`BuildRegistry` 以外的私有数据暴露给蓝图。

## 待办 / 依赖（需要别人新增 / 修改的接口，提提案用）
- [ ] 暂无；如要支持"批量落子占用校验"需 HexMapSubsystem 增 `BatchIsCellFree`，待用户协调。

## 变更记录
- 2026-07-16 新建契约（基于现有 BuildingSubsystem.h 实际接口）。
- 2026-07-16 维护：删除 `FBuildableInfo` 中多写的 `Range` 字段（代码与 MODULE_INDEX 均无，以代码为真相）；新增伴随类 `ABuildPreview` 登记。
- 2026-07-16 维护：`SnapToGrid` 新增 `Center`(FHexCoord) 入参与 `bInRange`(bool) 出参，加入以选中建造者格为圆心、`BuildRange` 为半径的范围判定。
- 2026-07-23 维护：删除冗余的 `GetBuildableInfosFor`（key+info 合步函数，与 `BuildRegistry` 的 key 重复）；明确「枚举即 key、`GetBuildInfo` 按需取信息、key 直接喂 `mission.BuildType`」的用法约定。
- 2026-07-23 维护：建造范围不再从 Center 格的 ContentType 反推建造者类型（调用时 Center 未必有建造者，如士兵尚未站上），改为 `GetBuildRangeFor`/`SnapToGrid`/`GetCanBuildTilesInRange` 显式接收 `EHexContentType BuilderType` 入参；`BuildRange` 仍按建造者内容类型（EHexContentType）索引。
- 2026-07-23 维护：`SnapToGrid` 简化——去掉 `FHitResult` 入参与 `OutLocation`/`bCellFree`/`bInRange` 三个出参，改由调用方直接传入悬停格坐标 `HoverCoord`、只返回 `bool`（true = 该格可建：真实存在 + 空闲 + 落在 BuilderType 的 `BuildRange` 范围内）；移除已不再使用的 `Engine/EngineTypes.h` 头与 `GetTileWorldLocation` 调用。
- 2026-07-23 维护：`SnapToGrid` 进一步简化——去掉 `HoverCoord` 入参，改为内部直接读 `SelectionSubsystem` 的 `HoverCoord`（需 `bHasHover` 为真），并显式排除建造者所在的 `Center` 格（不可建在自己脚下）；`BuildingSubsystem.h` 新增 `#include "SelectionSubsystem.h"`，契约依赖项补 `SelectionSubsystem`（只读 public 悬停状态）。
- 2026-08-10 新增：`CanAffordBuild(EBuildingType Type, const AHexGarrisonEntity* Builder) → bool`（纯判定建造者是否掏得起该建筑造价：比对 `Builder->GetResource` 与 `FBuildableInfo::Cost`，建筑类型查不到视为免费/可建，任一资源不足即 false；不扣账）。`BuildingSubsystem.h` 新增 `#include "HexGarrisonEntity.h"`，契约依赖项补 `HexGarrisonEntity`（只读库存）。同步 `GetBuildInfo`/`FBuildableInfo` 文档，补回此前漏同步的 `Cost`/`YieldBonus`/`BuildTurns` 字段。
- 2026-09-15 维护：**建造落点一律排除水域**（此前只判占用，水上可建）。四处改动：①新增私有判定 `UBuildingSubsystem::IsBuildableTile(const FHexTile&)`＝空闲（`ContentType==None`）+ 非水域（`!Tile.IsWater()`）；②`SnapToGrid` 用它替换原 `bCellFree`；③`GetCanBuildTilesInRange` 由 `IsCellFree` 改为 `FindTile` + `IsBuildableTile`（顺带复用同一 Tile 做己方地判定，依赖项去掉 `IsCellFree`）；④`ExecuteBuild` 落点校验由 `IsCellFree` 改为 `FindTile` + `IsBuildableTile`，作为**权威兜底**——绕过 `SnapToGrid` 直接调用也不会建到水里。水格由 `AHexGridManager::BakeTerrainHeights` 标记 `Terrain = EHexTerrain::Water`。
- 2026-09-15 维护（诊断）：排查"建筑被迫建到非己方/敌方格"时新增两条日志——①`Initialize` 启动时逐条打印 `BuildRegistry` 各类型的「仅己方地」开关（`[Building] 登记建筑：X 仅己方地=是/否`）；②`ExecuteBuild` 的己方地闸门命中时打印`格归属`与`建造者阵营`及通过/拒绝结果。**要点**：己方地限制由 `FBuildableInfo::bRequireOwnedTile` 驱动（`SnapToGrid` / `GetCanBuildTilesInRange` / `ExecuteBuild` 三处同源），该标志为 `false` 时农田/市场即可建在任意空格；C++ 默认表虽置 `true`，但 `PopulateDefaultBuildConfig` 仅在 `BuildRegistry` 为空时注入，故由蓝图/配置接管登记表时必须自行勾选该标志。
- 2026-09-15 维护（Core 类型调整）：`FHexTile::bIsWater` 重构为地形枚举 `EHexTerrain Terrain`（`Core/HexGridManager.h` 新增 `EHexTerrain { Land, Water }`）。原因：按属性逐个加 bool 不可扩展（加地形就得加 `bIsForest`/`bIsMountain`…），改为**单一地形字段作唯一真相**，`FHexTile::IsWater()` 由它派生；同时删除从无任何引用的死字段 `int32 TileType`（魔法数字 0=平原/1=森林…，误导性强）。写入方：`AHexGridManager::BakeTerrainHeights` 按 Water 探测结果写 `Terrain`；读取方：`AHexGridManager::GetTerrainTint`、`UBuildingSubsystem::IsBuildableTile` 改读 `IsWater()`。**蓝图影响**：原 `bIsWater`（`BlueprintReadOnly`）变量已移除，蓝图若引用过请改读 `Terrain`（`BlueprintReadWrite`）并与 `EHexTerrain::Water` 比较。**以后新增地形＝在 `EHexTerrain` 加一个枚举值**，不再加 bool。
