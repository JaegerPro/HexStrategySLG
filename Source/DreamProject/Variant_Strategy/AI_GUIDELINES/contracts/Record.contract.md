# Record 契约（Contract）

## 元信息
- 模块名：Record（指令谱 / 棋谱 / 回放）
- 负责 agent：记录 / 回放 agent
- 文件夹 / 文件：`SubSystem/Record/*`（**不含** `MessageSubsystem.*` / `UI/MessageLogWidget.*`，那两个归消息模块）
- 基类：`UWorldSubsystem`（`UHexActionLogSubsystem` 另实现 `FTickableGameObject`）
- 最后更新：2026-10-19

## 职责（一句话）
记录"玩家/AI 下达的**入口**动作"并能原样重演；不判定事件该不该发生、不改变玩法。

## 对外公开接口（用户 / 别的模块能用什么）

### 新功能接入（唯一推荐路径）
- 一行记录：`HEX_REPLAY_CALL(World, 目标, 发起阵营, 函数名, 参数...)`（`HexCommandCall.h`）
  - 前提：入口函数标 `UFUNCTION`；参数只能是简单值（整数 / 浮点 / 布尔 / 字符串 / 名字 / 坐标 / 纯数据 USTRUCT）；
  - 位置：必须放在**唯一收口**、且**已经生效**之后（记实际生效值，例如征兵记接单量）；
  - ⚠️ **发起阵营必填**：回放器只喂 `EHexFaction::Player` 发起的指令（AI 阵营由它自己推演，重复喂会双执行）。
    子系统目标（外交/建造）身上没有阵营可推断，所以这一项不能省 —— 省了玩家操作就不会被重演。
  - ⚠️ 改入口函数名 = 改谱格式 = 旧回放文件作废。
- 不需要记录的东西：派生效果（AI 决策、结算、冷却、人口增长）。它们由重演自己再算一遍。

### 指令谱
- `UHexCommandCall`：`TargetClass + FunctionName + Args(FHexArg[])`（`FHexArg{Type,Int,Num,Bool,Str,Name,Coord,StructType,StructJson}`；结构体按 JSON 存，可放 `FHexArmyPolicy` 这类纯数据 USTRUCT）
- `UHexCommandRecorderSubsystem`：`[Pure] GetCommandCount / GetCurrentFilePath / IsRecording`，属性 `bAutoRecord(true)`；每大回合落盘一次。
- `UHexCommandPlayerSubsystem`：`[Callable] BeginPlayback / StopPlayback`、`[Pure] IsPlaying / GetStatusText`；属性 `bInjectAIFactions(false)`、`bSelfCheckCommands(true)`。
- `HexCommandIO`：`FormatHeader / FormatLine / ParseHeader / ParseLine / SelfCheckRoundTrip`（行格式唯一实现，不认识任何具体指令）。
- 控制台：`HexReplay.CallDemo`（示范）、`HexReplay.CommandInfo`（状态）、`HexReplay.Play <文件>`。

### 棋谱 / 指纹 / 自动跑局
- `UHexActionLogSubsystem`：`[Callable] AppendEvent / BeginReplay / LogStateHash / ClearActions / DumpToLog`、`[Pure] GetActionCount / GetActionsCopy / GetDriverChain`；驱动标注 `PushDriver / PopDriver / SetDriver / ClearDriver`；属性 `bAutoDumpAtTurnEnd / bLogStateHashPerSubTurn / bCaptureCallstack`。
- 控制台：`Replay.Auto <种子> <回合数> [期望指纹文件]`。

## 依赖的其它模块（我需要别人给我什么）
- `UTurnSubsystem`：`OnTurnAdvanced`（落盘时机）、`OnSubTurn`（打指纹）、`GetTurnCount / GetSubTurnIndex`
- `UEnemyAISubsystem`：`GetWorldSeed`（文件头记种子）
- `UHexMapSubsystem`：`GetEntityAt`（按坐标找回实体）
- 各业务子系统：只在**它们的收口**里调 `HEX_REPLAY_CALL`，Record 不反向依赖业务。

## 禁区（我绝不碰）
- 不改业务模块文件（记录那一行由业务模块自己加）。
- 不改 `Core/*` 共享类型签名。
- 不在 `HexCommandIO` / Recorder / Player 里出现任何业务类名（Record 不得反向依赖玩法模块；由 `dep_survey` 的层级上行检查兜底）。
      2026-10-20 起只有一种指令，原 `chk_cmdlayer.ps1` 的“加一种指令=加一个文件”判据已退役。
- 不记录派生状态（会让重演与实际互相打架）。

## 待办 / 依赖（需要别人新增 / 修改的接口，提提案用）
- [ ] 参数标签可由 7 种压到 3 种（数字 / 文字 / 坐标），等用户确认。
- [ ] `[1]/[F]` 两个验收判据仍回放 2026-09 的老 `.replay`（旧类型已删 → 那些行会被 Warning 跳过）。
      要恢复"回放旧局"的能力需按新格式重录 fixture；重存基线由用户决定。
- [ ] 若将来"一格多实体"，身份需从 `(坐标, 阵营)` 扩成 `(坐标, 阵营, 槽位/类型)`，
      并给 `UHexMapSubsystem` 加 `GetEntitiesAt`（共享门面改动，需提案）。

## 自检（收尾必做）
- 跑验收门并把判决行原样贴进汇报：`Saved\runcmd\accept.ps1 -Feed`（碰指令层时）；行为有变 → 先看门变红、再由用户决定是否重存基线。

## 变更记录
- 2026-10-19 新建契约；新增通用指令 `UHexCommandCall` + `HEX_REPLAY_CALL`（行为无变化）。
