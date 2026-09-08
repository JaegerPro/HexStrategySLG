# InteractionSubsystem 契约（Contract）

> 交互模式栈（World 级子系统）。agent 改 `SubSystem/InteractionSubsystem.*` 前读它。

## 元信息
- 模块名：InteractionSubsystem
- 负责 agent：交互模块 agent
- 文件夹 / 文件：SubSystem/InteractionSubsystem.*
- 基类：UWorldSubsystem
- 最后更新：2026-07-23

## 职责（一句话）
维护「玩家当前在干嘛」的唯一真相：用栈管理嵌套交互模式（Normal/UI/Build/March），进出栈并广播变化；
PC 不再持有任何交互模式逻辑/转发/钩子，蓝图与 C++ 统一经本子系统接口与 `OnInteractionModeChanged` 委托。

## 对外公开接口
- [Callable] PushInteractionMode(EStrategyInteractionMode NewMode) — 压栈进入模式；与栈顶相同则忽略；变化后广播 OnInteractionModeChanged
- [Callable] PopInteractionMode() → EStrategyInteractionMode — 弹一层（不弹栈底 Normal）；返回退出前模式
- [Callable] PopToMode(EStrategyInteractionMode TargetMode) → EStrategyInteractionMode — 弹栈直到 TargetMode 到栈顶；若栈里无该模式则回退到底 Normal（永不出栈底）；返回回退后当前模式。场景：军->UI->建造 建完直接回 Normal，调 PopToMode(Normal) 一步到位。内部逐层 LIFO 广播（每层退出发一次 OnInteractionModeChanged），使按"模式退出"收摊的监听（关面板/清高光）能按顺序正确触发；所有广播在本次调用内同步完成，玩家看不到中间态被画出
- [Pure] GetCurrentInteractionMode() / IsInInteractionMode(EStrategyInteractionMode)
- [Assignable] OnInteractionModeChanged(EStrategyInteractionMode NewMode, EStrategyInteractionMode OldMode) — 栈顶变化时触发（Push/Pop 单次广播；PopToMode 逐层 LIFO 广播，每层退出发一次）。高光等纯视觉协调器订阅它重算

## 依赖的其它模块（只读公开面）
- 无强依赖；本模块定义并独占 `EStrategyInteractionMode` / `FStrategyInteractionState`（已从 Core/StrategyPlayerController.h 搬入本头）
- 取句柄：`GetWorld()->GetSubsystem<UInteractionSubsystem>()`

## 禁区（我绝不碰）
- 不改栈结构语义：栈底恒 Normal，外部不得直改 `InteractionState.Stack`
- 不直接写高光/选中/建造/行军逻辑（那是 Selection/Highlight/Building/Army 的职责）
- 不 #include 别模块私有成员、不写别人文件夹

## 设计取舍（单值模式 vs 栈）
- 现状：栈模型，支持严格嵌套（UI 盖 March 盖 Build），已加 `PopToMode` 做批量回退到任意锚点。
- 替代方案：单一 `CurrentMode` + 一个 `ReturnMode` 记住返回目标。优点：实现最简单、无栈越界风险；缺点：丢失分层能力（无法表达「UI 面板叠在 March 上」），多层模态建造/设置面板场景表达力差。
- 结论：对带模态建造/UI 面板的战略游戏，栈更合适，保留栈 + `PopToMode`。若未来确认永远只有单层模式，可降级为单值。此条为待定项，等维护者拍板。

## 待办 / 依赖
- [x] 契约新建（2026-07-23）
- [x] 从 PC 搬入并独占：移除 PC 的 Push/Pop/Get/Is/BP_OnInteractionModeChanged 转发与钩子，枚举搬入本头（2026-07-23）
- [x] 新增 PopToMode 解决「建造完成直接回 Normal」痛点（2026-07-23）
- [x] MODULE_INDEX.md 已登记本契约（见对应模块小节）
- [ ] 其它模块蓝图若曾绑 PC.BP_OnInteractionModeChanged，需改绑本子系统 OnInteractionModeChanged（迁移提示）

## 变更记录
- 2026-07-23 新建契约；将交互模式逻辑从 PC 完全迁入本子系统（PC 方法/钩子清除、枚举搬入），新增 PopToMode 批量回退
