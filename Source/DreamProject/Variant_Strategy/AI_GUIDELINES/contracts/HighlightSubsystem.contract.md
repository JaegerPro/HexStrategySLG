# HighlightSubsystem 契约（Contract）

> 高光纯展示器，World 级子系统。agent 改 `SubSystem/HighlightSubsystem.*` 前读它。

## 元信息
- 模块名：HighlightSubsystem
- 负责 agent：高光模块 agent
- 文件夹 / 文件：SubSystem/HighlightSubsystem.*
- 基类：UWorldSubsystem
- 最后更新：2026-07-17

## 职责（一句话）
整个游戏里**唯一**往 HISM 槽1 写高光的地方。本类不订阅任何状态、不含任何高光规则、不自动刷新——只提供命令式 API 给「规则层」调用，持有唯一真相 `SourceTiles`（每来源集合）+ `HighlightStack`（每格高光栈）并差量写入。不管真正 Spawn / 业务逻辑，也不管"该亮哪些格"的决策。

按来源记录、自算差量：每条规则源用 `SourceId`（如 "Selection"/"Build"/"March"）标识，调用 `SetHighlight(SourceId, Tiles, Color)` 时传"自己当前想要的格"和颜色；本类记住该源上一帧集合、自行算差量、维护每格的高光栈并改写 HISM。调用方无需"先 Clear 再 Set"——旧集合由本类保管。每格维护一个有序栈（元素 = (来源, 颜色)）：**栈顶颜色 = 该格显示的高光色，栈空 = 无高光**（后写覆盖）。多个规则源可共存于同一格、后写者颜色胜出；某来源撤掉时其条目出栈、栈顶下探或熄灭。

## 对外公开接口
- `[Callable] SetHighlight(SourceId, Tiles, Color=EHexHighlightColor::White)` — 设置某来源的期望高光集合 + 颜色（`Tiles` 为 `TArray<FHexCoord>`，允许重复，内部去重；`Color` 为该来源高光色，默认白）。本类记录旧集合、自行 diff 并改 HISM。同名覆盖；重调（即使集合不变）会用新 `Color` 刷新栈顶并让自己重新成为胜出方。
- `[Callable] SetHighlightSingle(SourceId, Tile, Color=EHexHighlightColor::White)` — 单格重载：等价于只含 Tile 一个元素的数组版 `SetHighlight`，便于只亮/改单格时调用。
- `[Callable] ClearSource(SourceId)` — 移除某来源的全部贡献；仍被其它源覆盖的格栈顶下探、保持点亮。
- `[Callable] ClearAll()` — 立刻移除所有来源并关闭所有高光。

> 内部 `SourceTiles` / `HighlightStack` / `GetMap` 全部 `private`，不对外暴露。
> 枚举 `EHexHighlightColor {Off, White, Green, Red, Blue, Yellow, Orange, Purple, Cyan, Magenta}` 定义在 `Core/HexGridManager.h`，索引写槽1、材质查配色表，`NumCustomDataFloats` 仍为 2。

## 接线（无自动订阅）
- 本子系统**不**订阅任何委托、不自动刷新。何时算、算什么、算完调 `SetHighlight` 完全由调用方（蓝图 override 或 Selection / Building / Soldier 等领域逻辑）决定。
- 不再提供 `Refresh` / `HandleXxx` 等自动重算入口。

## 依赖的其它模块（只读公开面）
- `HexMapSubsystem`：`HighlightTile(C, Color)` 门面（唯一授权调用方，写槽1 颜色索引）。

> 已不再依赖 `InteractionSubsystem` / `SelectionSubsystem` / `BuildingSubsystem`：那些领域各自负责算出高光集合后调用 `SetHighlight`。

## 禁区（我绝不碰）
- 不修改 `Core/*` 任何类型签名；`EStrategyInteractionMode` 已搬入 `SubSystem/InteractionSubsystem.h`（不再在 Core），改其签名需提案。
- 不 `#include` 别模块私有成员；如需 `HexMapSubsystem` 句柄仅经 `GetWorld()->GetSubsystem<UHexMapSubsystem>()` 取。
- 不写高光规则以外的任何逻辑（Spawn、阵营底色、军队高光等都不归本子系统）；也**不**把"该亮哪些格"的规则搬回本子系统。
- `HighlightTile` 是本子系统**专属**的写入通道；别处（蓝图或其它子系统）不得直接调 `HexMapSubsystem::HighlightTile`，否则与本子系统争同一个槽位。

## 待办 / 依赖
- [ ] 规则层（蓝图或 Selection / Building / Soldier 等领域）需各自算出高光集合并调用 `SetHighlight`；目前这些调用点尚未接入（谁拥有对应领域谁负责接）。

## 变更记录
- 2026-07-16 由 `UHighlightComponent`（挂 PC 的 UActorComponent）重构为 `UHighlightSubsystem`（WorldSubsystem），改为自动订阅委托触发 Refresh。
- 2026-07-17 削去全部委托订阅与 `GatherXxx` / `Refresh` / `HandleXxx`，退化为纯命令式展示器，只留 `SetHighlight` / `ClearAll`；"该亮哪些格"的规则移交规则层（蓝图或逻辑领域）。
- 2026-07-17（续）存储由 `TSet<FHexCoord>` 改为 `TMap<FHexCoord, int32>` 引用计数：`SetHighlight` +1、`ClearHighlight` -1、`>0` 亮 `==0` 灭，支持多规则源叠加点亮。
- 2026-07-17（再续）改为「按来源记录、自算差量」：接口变为 `SetHighlight(SourceId, Tiles)` / `ClearSource(SourceId)`，本类保管各源旧集合并自行维护计数与 HISM，调用方不再需要成对 Clear。
- 2026-07-17（颜色化）高光由"纯开关"升级为"带颜色"：`EHexHighlightColor` 调色板枚举写入槽1（索引，非 RGB，`NumCustomDataFloats` 仍为 2）；`SetHighlight`/`SetHighlightSingle` 增加可选 `Color` 参数（默认白，旧调用自动兼容）；底层由整数引用计数 `Counts` 改为每格「高光栈」`HighlightStack`（后写覆盖：栈顶色=显示色，栈空=无高光），支持多规则源共存且颜色胜出明确。
