# TurnSubsystem 契约（Contract）

## 元信息
- 模块名：TurnSubsystem（流式回合）
- 负责 agent：回合模块 agent
- 文件夹 / 文件：`SubSystem/TurnSubsystem.*`
- 基类：`UWorldSubsystem` + `FTickableGameObject`
- 最后更新：2026-09-24

## 职责（一句话）
按时间累计自动过回合（流式），提供启停 / 跳回合 / 查询进度。通过 `BlueprintAssignable` 委托通知"过回合"和"时钟状态变化"。**不持有任何游戏逻辑**，逻辑由用户蓝图绑定 `OnTurnAdvanced` 后自己写。

## 对外公开接口（用户 / 别的模块能用什么）
- `[Callable] StartClock()` / `StopClock()` / `ToggleClock()`
- `[Callable] ResetClock(bool bResetCount)` / `SetTurnInterval(float Seconds)`
- `[Callable] AdvanceTurn()` / `SkipTurns(int32 Count=1)` / `SkipSubTurn()`（手动推进一个小回合：序号+1 广播 `OnSubTurn`、重置小回合计时，并按 `SubTurnInterval` 累加 `TimeAccumulator`，累计到 `TurnInterval` 自动 `AdvanceTurn`；不依赖时间、停钟时也可调）
- **AI 阶段守卫（2026-09-15）**：敌方 AI 分帧未跑完时，`Tick` 冻结整个时钟；`AdvanceTurn` / `SkipSubTurn` / `SkipTurns` 一律拒绝推进，各打一次 Warning（连按只报第一次）。
- `[Pure] GetTurnCount() → int32` / `IsRunning() → bool`
- `[Pure] GetTurnProgress() → float` / `GetTimeToNextTurn() → float`
- `[Pure] GetSubTurnIndex() → int32` / `GetSubTurnProgress() → float`
- `[Assignable] OnTurnAdvanced(int32 NewTurn)`
- `[Assignable] OnClockStateChanged(bool bIsRunning)`
- `[Assignable] OnSubTurn(int32 SubTurnIndex)`（小回合广播：每 `SubTurnInterval` 触发一次，纯广播、不指挥）
- 属性：`TurnInterval`(float, 默认5), `bAutoStart`(bool), `TurnCount`(int32), `bRunning`(bool) — BlueprintReadOnly
- 属性（小回合）：`bEnableSubTurns`(bool, 默认 true), `SubTurnInterval`(float, 默认1，应小于 TurnInterval), `SubTurnIndex`(int32, 本大回合内小回合序号) — BlueprintReadOnly
- 属性（诊断）：`SubTurnHoldWarnSeconds`(10s，表现门压钟报警), `EnemyPhaseWaitWarnSeconds`(10s，AI 阶段冻结报警)

### 对局结束（2026-09-24 新增，见下方"对局结束"一节）
- `[Pure] IsGameEnded() → bool` / `GetWinnerFaction() → EHexFaction` / `GetGameEndReason() → FString`
- `[Assignable] OnGameEnded(EHexFaction Winner)`（结束时广播一次；蓝图接它做结算/停 UI/播报）
- 属性：`bGameEnded` / `WinnerFaction` / `GameEndReason`（BlueprintReadOnly）、`VictoryCityFraction`（默认 **0 = 关**）
- CVar：`Hex.EndOnPlayerOut`（默认 1 = 玩家出局即结束；0 = 继续打到只剩一方）

## 依赖的其它模块（我需要别人给我什么）
- 唯一硬依赖：`SubSystem/EnemyAI/EnemyAISubsystem.h` —— **只读询问** `IsAIRunning()`（AI 阶段守卫用）。不读它的其它状态、也不指挥它；`OnTurnAdvanced` 广播里仍然不调任何模块。
- 其它模块通过绑定 `OnTurnAdvanced` 委托来响应回合，不主动调本模块（除非用户蓝图显式调控制函数）。

## 禁区（我绝不碰）
- 不在 `OnTurnAdvanced` 里直接调别的模块去改状态（保持"只广播、不指挥"）。
- 不修改 `Core/*` 共享类型。
- 不写代码进别的 `SubSystem/*.h/.cpp`。

## 对局结束（2026-09-24）

**原来没有任何结束条件**（一局可以无限打下去，"跑到头"在录制/回放里也无从表达）。现在判据只有一个家：
`UTurnSubsystem::CheckGameEnded()`（由 `AdvanceTurn()` 末尾调用，即"本回合产出/征兵/易主都已发生"之后）：

| 判据 | 结局 | 备注 |
|---|---|---|
| 场上**只剩一个有城的阵营** | 那一方胜（`WinnerFaction` = 它） | 与原作"统一 = 占全部州治所 + 消灭/吞并所有势力"同义 |
| **玩家阵营一座城都没有** | 玩家出局结束（`WinnerFaction = None`） | 单人局的正确行为；**可用 CVar `Hex.EndOnPlayerOut 0` 关掉**（观测长局/AI 对战录像用） |
| 某一方握有 ≥ `VictoryCityFraction` 的城 | 中途判胜 | **默认 0 = 关**。原作没有这条（它是"过半即胜"的简化），留着当节奏旋钮 |

触发时：`StopClock()`（画面上真的停住）+ 日志 `[对局] T? …` + 广播 `OnGameEnded`。
`Replay.Auto` 驱动器看到 `IsGameEnded()` 就提前收工（不必再猜回合数）。

**规则类改动一律默认 = 原行为**（2026-09-24 走过一段弯路：为"让 AI 滚雪球"放宽过玩法规则，
那是改难度而不是让 AI 变强 —— 已全部退回默认）。可选的难度旋钮（默认全部关闭）：

| 旋钮 | 默认 | 打开后的效果 |
|---|---|---|
| `AHexCity::CaptureHealthRestoreFraction` | 1.0 | 调低 = 破城后残墙接手（赢家能乘势再推） |
| `AHexCity::CaptureGarrisonKeepFraction` | 1.0 | 调低 = 攻城兵只并入一部分，主力留野继续推 |
| `AHexCity::bEnableSiegeBlockade` | false | 开 = 被围的城补兵停摆 + 粮产减半 |
| `EnemyAISubsystem::CommandBudgetPerExtraCity` | 0 | 调大 = 每多一城多几本命令书（大国行动力更多） |
| `UTurnSubsystem::VictoryCityFraction` | 0 | 调大 = 握有超过该比例的城即判胜 |

**命令书本身是玩法节奏参数（2026-09-24 定板 = 10）**，不算难度旋钮：
`EnemyAISubsystem::CommandBudget` 与 `UTurnSubsystem::PlayerCommandMax` **同额 10**（原为 4 / 4）。
书=4 时谁都推不动谁（几百回合分不出胜负 = "半天跑不完一局"）；书=10 时同种子 T200 已握 21/23 城。
代价是每回合行动多 ⇒ 实体多 ⇒ 渲染负载高。**它同时改写 AI 落点与玩家侧回放食量 ⇒ golden 重存过一次**。

## 待办 / 依赖（需要别人新增 / 修改的接口，提提案用）
- [x] 2026-07-21 已新增 `OnSubTurn` / `bEnableSubTurns` / `SubTurnInterval` / `SubTurnIndex` / `GetSubTurnIndex` / `GetSubTurnProgress`（本模块内完成）。
- [ ] Army 模块需订阅 `OnSubTurn` 实现军队自动决策（行进/交战/撤退）。战略指令字段 `EHexStrategicOrder` + `OrderTarget` 存于 `HexSoldier`、首版行为 `Advance + 交战` —— 属 Army 模块职责，提案登记在 `contracts/Army.contract.md` §6，本模块不越界实现。

## 变更记录
- 2026-07-16 新建契约（基于现有 TurnSubsystem.h 实际接口）。
- 2026-07-21 大回合+小回合时间结构：新增 `OnSubTurn` 委托（纯广播）+ `bEnableSubTurns`/`SubTurnInterval` 配置 + `SubTurnIndex` 状态 + `GetSubTurnIndex`/`GetSubTurnProgress` 查询；`Tick` 加独立小回合累计线，`AdvanceTurn`/`SkipTurns`/`ResetClock`/`OnWorldBeginPlay` 复位小回合状态。严守禁区：`OnSubTurn` 仅广播，不调用任何别的子系统。
- 2026-08-31 新增 `SkipSubTurn()`（手动推进一个小回合）：序号+1 并广播 `OnSubTurn`，重置小回合计时（`SubTurnAccumulator=0`）；不依赖时间、停钟时亦可调，用于"回车逐步步进模拟"；`bEnableSubTurns=false` 时为空操作。
- 2026-09-01 修复「手动步进只涨小回合、大回合永不到」：`SkipSubTurn()` 改为按 `SubTurnInterval` 累加 `TimeAccumulator`，累计到 `TurnInterval` 即 `AdvanceTurn()`（停钟时也必须在此推进——`Tick` 在 `!bRunning` 时直接 return，不会推进大回合）。同时 `AdvanceTurn()` 把 `SubTurnAccumulator`/`SubTurnIndex` 的复位**移出** `bPauseOnNewTurn` 分支，改为每个大回合无条件复位；否则该开关关闭时序号无限累加，大回合会被反复触发。
- 2026-09-15 修「AI 阶段被回合推进甩掉」：敌方 AI 是每帧 2ms 预算分帧执行的（`AIFrameBudgetMs`），一个阶段要跨几十帧；此前 `AdvanceTurn()` 没有任何守卫，只要回合推得比 AI 快，下一次敌人阶段就会撞上 `EnemyAISubsystem::HandleEnemyPhase` 的防重入分支 —— **那一回合 AI 整个被跳过**（连续按回车、跳 N 回合都能复现；该分支注释里本来就写着"仅当玩家手动恢复时钟导致重叠时可能发生"）。现在三处守卫：`Tick` 在 AI 阶段冻结时钟、`SkipSubTurn` 挡在 `OnSubTurn` 广播之前（否则 Army 决策会跑在 AI 半途）、`AdvanceTurn` 兜底（覆盖蓝图直调），各打一次 Warning；`SkipTurns` 跳到一半遇到 AI 阶段会当次停手并报告已跳几个。另：两处「先扣 `TimeAccumulator` 再调 `AdvanceTurn`」的写法各补了 AI 条件，否则被拒时会白丢一个大回合（扣了时间却没推进）。新增 `EnemyPhaseWaitWarnSeconds`(10s) 报警 —— 把"AI 卡死冻结时钟"与"演出没交差"区分开。
- 2026-09-15 记一条"别再改回去"的理由：实现"等 AI"**不要**改用表现门压钟项（`AddSubTurnHold`）。压钟项交差时会把冻结时长（wall-clock 累加的 `DeltaTime`，上限一个 `SubTurnInterval`）补进小回合与大回合两个累计器（见 `RemoveSubTurnHold`），而回放校验依赖「每 `TurnInterval/SubTurnInterval` 步恰好推一个大回合」这个固定节拍 —— 两次跑的真实帧耗时不同，"大回合落在第几步"就会漂，指纹必然假报警。冻结时钟不引入任何时间量，回放路径零改动（旧指纹文件依然有效）。
