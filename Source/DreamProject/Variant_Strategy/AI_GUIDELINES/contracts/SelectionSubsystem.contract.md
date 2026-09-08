# SelectionSubsystem 契约（Contract）

> 选中/悬停状态（World 级子系统）。agent 改 `SubSystem/SelectionSubsystem.*` 前读它。

## 元信息
- 模块名：SelectionSubsystem
- 负责 agent：选中模块 agent
- 文件夹 / 文件：SubSystem/SelectionSubsystem.*
- 基类：UWorldSubsystem
- 最后更新：2026-07-24

## 职责（一句话）
只回答"现在选了哪格 / 哪格被悬停"、以及"各角色的目标格在哪"，维护坐标+实体状态并用 BlueprintAssignable 委托广播；
不写高光（由规则层订阅委托后调 UHighlightSubsystem::SetHighlight），不抢 UI/建造/行军的点击处理职责。
移动/建造等多目的地通过 `ESelectionSlot` 命名槽分别持有，hover 只做悬停可视化、不再承载任何目的地语义。

## 对外公开接口
- 枚举 `ESelectionSlot {Primary, MoveTarget, BuildTarget}`（选中槽角色；同一格坐标可按不同角色同时持有多个目的地，hover 不在此列）
- 结构 `FSelectionSlotData {Coord(FHexCoord), Entity(AHexEntity*)}`
- 属性(BlueprintReadOnly)：Slots(TMap<ESelectionSlot, FSelectionSlotData>，**唯一数据源**；含 Primary，其它角色如 MoveTarget/BuildTarget 一并存于此，不再有独立 SelectedCoord 等字段) / HoverCoord / bHasHover（hover 仅悬停可视化，不承载目的地语义）
- [Callable] HandleSelectClick(FHitResult Hit) — 解析命中格+实体，按当前交互模式决定行为（仅 Normal 选格；其余模式（含 March）的点击不在此处理，由蓝图/规则层直接调用 Selection/Hex 公开接口拼装逻辑）
- [Callable] Select(FHexCoord, AHexEntity*, ESelectionSlot Slot=Primary) — 统一写 Slots[Slot]（含 Primary），切换同角色旧值前广播 OnSlotCleared；Slot=Primary 时额外同步一次悬停(SetHover)，保留"选哪亮哪" UX；各角色互不干扰、可同时持有多目的地
- [Callable] ClearSelection() — 清空所有槽（含 Primary）并逐个广播 OnSlotCleared
- [Pure] GetSelectedCoord() / GetSelectedEntity() / HasSelection() — 主选中便捷封装（等价 GetSlotCoord/GetSlotEntity/HasSlot(Primary)），蓝图可读真相
- [Callable] HandleHoverHit(FHitResult) / SetHover(FHexCoord) / ClearHover() — 悬停更新/广播（仅可视化）
- [Pure] GetSlotCoord(ESelectionSlot) / GetSlotEntity(ESelectionSlot) — 取槽坐标/实体（无该槽返回默认/ null）
- [Pure] HasSlot(ESelectionSlot) — 是否持有该槽
- [Callable] ClearSlot(ESelectionSlot) — 清某槽（广播 OnSlotCleared 后移除）
- [Assignable] OnHoverChanged(FHexCoord, bool bHasHover) — 悬停变化（高光协调器订阅）
- [Assignable] OnSlotSelected / OnSlotCleared(ESelectionSlot Slot, FHexCoord Coord, AHexEntity* Entity) — 槽设置/更新、槽清除广播（**已无 OnSelected/OnDeselected**，所有选中变化统一走这俩槽委托；想监听主选中就筛 Slot==Primary）

## 依赖的其它模块（只读公开面）
- InteractionSubsystem：GetCurrentInteractionMode()（决定 HandleSelectClick 行为）
- HexMathLibrary / HexMapSubsystem：ResolveHitCoord 解析命中格（与建造同源）
> 取句柄仅经 GetWorld()->GetSubsystem<UInteractionSubsystem>()

## 禁区（我绝不碰）
- 不改 InteractionSubsystem 的 `EStrategyInteractionMode` 签名（已搬入 SubSystem/InteractionSubsystem.h，不再在 Core；改签名需提案）
- 不 #include 别模块私有成员、不写别人文件夹
- 不写高光：不得直接调 HexMapSubsystem::HighlightTile，统一由 UHighlightSubsystem 经 SourceId 写入
- 不暴露内部 helper（ResolveHit 等 private）
- 不在 Selection 内写行军/进攻逻辑：Army::ResolveMoveDestination 应在"准备进攻"时由规则层/蓝图调用，纯移动不调；Selection 只提供选中/悬停状态

## 待办 / 依赖
- [x] 契约新建（2026-07-22）
- [ ] MODULE_INDEX.md 是否补一行指向本契约（待维护 agent 统一索引确认）
- [ ] "Selection" 高光源（OnSlotSelected/OnHoverChanged → SetHighlight）由规则层接入，本模块不写，确认归属

## 变更记录
- 2026-07-22 新建契约；明确 Selection 只维护选中/悬停状态，不处理 March 等模式的点击逻辑（交由蓝图/规则层直接拼装，ResolveMoveDestination 仅用于准备进攻）
- 2026-07-24 新增 `ESelectionSlot` 命名槽机制：移动/建造等多目的地各自走 `MoveTarget`/`BuildTarget` 槽，`HoverCoord` 仅作悬停可视化、不承载已提交目的地语义；`Select` 增加 `Slot` 参数（默认 Primary 向后兼容），新增 `Slots`/`GetSlotCoord`/`GetSlotEntity`/`HasSlot`/`ClearSlot` 与 `OnSlotSelected`/`OnSlotCleared`；`ClearSelection` 连带清空所有命名槽。注：`BuildingSubsystem::SnapToGrid` 的实时预览位置仍跟随光标，读 `HoverCoord`（bHasHover=false 返回 false），不读 `BuildTarget` 槽；`BuildTarget` 槽仅用于"已确认/已提交"的建造目的地。
- 2026-07-24 整合为「纯一套」：删除独立的 `SelectedCoord`/`SelectedEntity`/`bHasSelection` 字段与 `OnSelected`/`OnDeselected` 委托，`Slots` 成为唯一数据源，Primary 只是普通槽角色（与其它角色无区别地存于 `Slots`）；新增 `GetSelectedCoord`/`GetSelectedEntity`/`HasSelection` 便捷封装（等价 Primary 槽的 getter）。所有选中变化统一经 `OnSlotSelected`/`OnSlotCleared`，蓝图监听主选中筛 `Slot==Primary` 即可。
