# TurnSubsystem 契约（Contract）

## 元信息
- 模块名：TurnSubsystem（流式回合）
- 负责 agent：回合模块 agent
- 文件夹 / 文件：`SubSystem/TurnSubsystem.*`
- 基类：`UWorldSubsystem` + `FTickableGameObject`
- 最后更新：2026-07-21

## 职责（一句话）
按时间累计自动过回合（流式），提供启停 / 跳回合 / 查询进度。通过 `BlueprintAssignable` 委托通知"过回合"和"时钟状态变化"。**不持有任何游戏逻辑**，逻辑由用户蓝图绑定 `OnTurnAdvanced` 后自己写。

## 对外公开接口（用户 / 别的模块能用什么）
- `[Callable] StartClock()` / `StopClock()` / `ToggleClock()`
- `[Callable] ResetClock(bool bResetCount)` / `SetTurnInterval(float Seconds)`
- `[Callable] AdvanceTurn()` / `SkipTurns(int32 Count=1)` / `SkipSubTurn()`（手动推进一个小回合：序号+1 广播 `OnSubTurn`、重置小回合计时，并按 `SubTurnInterval` 累加 `TimeAccumulator`，累计到 `TurnInterval` 自动 `AdvanceTurn`；不依赖时间、停钟时也可调）
- `[Pure] GetTurnCount() → int32` / `IsRunning() → bool`
- `[Pure] GetTurnProgress() → float` / `GetTimeToNextTurn() → float`
- `[Pure] GetSubTurnIndex() → int32` / `GetSubTurnProgress() → float`
- `[Assignable] OnTurnAdvanced(int32 NewTurn)`
- `[Assignable] OnClockStateChanged(bool bIsRunning)`
- `[Assignable] OnSubTurn(int32 SubTurnIndex)`（小回合广播：每 `SubTurnInterval` 触发一次，纯广播、不指挥）
- 属性：`TurnInterval`(float, 默认5), `bAutoStart`(bool), `TurnCount`(int32), `bRunning`(bool) — BlueprintReadOnly
- 属性（小回合）：`bEnableSubTurns`(bool, 默认 true), `SubTurnInterval`(float, 默认1，应小于 TurnInterval), `SubTurnIndex`(int32, 本大回合内小回合序号) — BlueprintReadOnly

## 依赖的其它模块（我需要别人给我什么）
- 无硬依赖。其它模块通过绑定 `OnTurnAdvanced` 委托来响应回合，不主动调本模块（除非用户蓝图显式调控制函数）。

## 禁区（我绝不碰）
- 不在 `OnTurnAdvanced` 里直接调别的模块去改状态（保持"只广播、不指挥"）。
- 不修改 `Core/*` 共享类型。
- 不写代码进别的 `SubSystem/*.h/.cpp`。

## 待办 / 依赖（需要别人新增 / 修改的接口，提提案用）
- [x] 2026-07-21 已新增 `OnSubTurn` / `bEnableSubTurns` / `SubTurnInterval` / `SubTurnIndex` / `GetSubTurnIndex` / `GetSubTurnProgress`（本模块内完成）。
- [ ] Army 模块需订阅 `OnSubTurn` 实现军队自动决策（行进/交战/撤退）。战略指令字段 `EHexStrategicOrder` + `OrderTarget` 存于 `HexSoldier`、首版行为 `Advance + 交战` —— 属 Army 模块职责，提案登记在 `contracts/Army.contract.md` §6，本模块不越界实现。

## 变更记录
- 2026-07-16 新建契约（基于现有 TurnSubsystem.h 实际接口）。
- 2026-07-21 大回合+小回合时间结构：新增 `OnSubTurn` 委托（纯广播）+ `bEnableSubTurns`/`SubTurnInterval` 配置 + `SubTurnIndex` 状态 + `GetSubTurnIndex`/`GetSubTurnProgress` 查询；`Tick` 加独立小回合累计线，`AdvanceTurn`/`SkipTurns`/`ResetClock`/`OnWorldBeginPlay` 复位小回合状态。严守禁区：`OnSubTurn` 仅广播，不调用任何别的子系统。
- 2026-08-31 新增 `SkipSubTurn()`（手动推进一个小回合）：序号+1 并广播 `OnSubTurn`，重置小回合计时（`SubTurnAccumulator=0`）；不依赖时间、停钟时亦可调，用于"回车逐步步进模拟"；`bEnableSubTurns=false` 时为空操作。
- 2026-09-01 修复「手动步进只涨小回合、大回合永不到」：`SkipSubTurn()` 改为按 `SubTurnInterval` 累加 `TimeAccumulator`，累计到 `TurnInterval` 即 `AdvanceTurn()`（停钟时也必须在此推进——`Tick` 在 `!bRunning` 时直接 return，不会推进大回合）。同时 `AdvanceTurn()` 把 `SubTurnAccumulator`/`SubTurnIndex` 的复位**移出** `bPauseOnNewTurn` 分支，改为每个大回合无条件复位；否则该开关关闭时序号无限累加，大回合会被反复触发。
