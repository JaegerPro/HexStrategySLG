# BuildingSubsystem 契约（Contract）

## 元信息
- 模块名：BuildingSubsystem（建造系统）
- 负责 agent：建造模块 agent
- 文件夹 / 文件：`SubSystem/BuildingSubsystem.*`, `Entity/BuildPreview.*`
- 基类：`UWorldSubsystem`
- 最后更新：2026-07-23

## 职责（一句话）
只管"按建造者内容类型查可建清单 + 命中吸附到格 + 范围内可建格"，以及维护建造目录 `BuildCatalog` 与建筑注册表 `BuildRegistry`。**不管真正的 Spawn 业务逻辑**（那由用户在蓝图里用 `HexMapSubsystem::SpawnEntity` 串）。

## 对外公开接口（用户 / 别的模块能用什么）
- `[Pure] GetBuildablesFor(EHexContentType ContentType, out TArray<EBuildingType> OutTypes) → bool`（返回建筑类型枚举数组，即 `BuildRegistry` 的 key）
- `[Pure] GetBuildInfo(EBuildingType Type, out FBuildableInfo OutInfo) → bool`（字段：`BuildingClass`、`DisplayName`、`Cost`(Map<EResourceType,int32> 下单从建造者 Stockpile 扣的造价)、`YieldBonus`(Map<EResourceType,int32> 建成归属城产出加成)、`BuildTurns`(int32 所需大回合数)）
- `[Pure] CanAffordBuild(EBuildingType Type, const AHexGarrisonEntity* Builder) → bool`（比对 `Builder->GetResource` 与 `FBuildableInfo::Cost`：建筑类型查不到视为免费/可建；任一所需资源库存不足即 false；仅判定不扣账，真正扣费由调用方下单时用 `Builder->SpendResource` 按 Cost 逐项扣）
- 使用约定：`EBuildingType` 枚举是 `BuildRegistry` 的**唯一 key**（不往 `FBuildableInfo` 里再存一份枚举）。蓝图流程：①`GetBuildablesFor` 拿 key 数组 → ②逐 key `GetBuildInfo` 取 `DisplayName`/`BuildingClass` 做按钮展示 → ③点击时直接用该 key 填 `mission.BuildType`（Construct 任务）。因此**没有也不需要的**「key+info 合步」函数，避免与 Registry 的 key 重复。
- `[Pure] SnapToGrid(FHexCoord Center, EHexContentType BuilderType) → bool`（悬停格直接读 `SelectionSubsystem.HoverCoord`，不再收坐标入参；需 `bHasHover` 为真，否则返回 false；返回 true = 该格可建（真实存在 + 空闲 + 非 Center 自身 + 落在以 Center 为圆心、半径取 BuilderType 在 `BuildRange` 的配置范围内），false = 不可建；Center 格此刻未必有建造者，故不从 Center.ContentType 反推；蓝图据此给 Ghost 染色 / 决定是否落建造）
- `[Pure] GetCanBuildTilesInRange(EHexContentType BuilderType, FHexCoord Center) → TArray<FHexCoord>`（半径取 BuilderType 在 `BuildRange` 的配置；内部已排除 Center 格）
- `[Pure] GetBuildRangeFor(EHexContentType BuilderType) → int32`（查不到回退 `DefaultBuildRange`）
- 属性：`BuildCatalog`（Map<EHexContentType, FBuildableList>）、`BuildRegistry`（Map<EBuildingType, FBuildableInfo>）、`BuildRange`(Map<EHexContentType, int32>)、`DefaultBuildRange`(int32，默认 2)，均 EditAnywhere/ReadWrite
- 枚举：`EBuildingType {None, Farm, Market, Arrow, Tower}`
- 结构：`FBuildableInfo {BuildingClass, DisplayName}`、`FBuildableList {Buildings}`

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
- `HexMapSubsystem`：`FindTile`（悬停格存在性 + 占用判定）、`IsCellFree`（范围内可建格收集），只读调用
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
