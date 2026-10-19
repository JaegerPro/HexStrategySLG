# MessageSubsystem 契约（Contract）

> agent 开工前读它：我能给别人什么、我要别人给什么、我绝不碰什么。

## 元信息
- 模块名：MessageSubsystem（全局消息中心）
- 负责 agent：消息模块 agent
- 文件夹 / 文件：`SubSystem/MessageSubsystem.*`、`UI/MessageLogWidget.*`
- 基类：`UWorldSubsystem`（`UMessageSubsystem`）/ `UUserWidget`（`UMessageLogWidget`）
- 最后更新：2026-09-09

## 职责（一句话）
全游戏唯一的"播报台"：任何模块 / 蓝图只管 `PostMessage` 丢一句话进来，本模块负责编号、打回合戳、限长归档、按频道过滤并广播给 UI。**不判定事件该不该发生、不实现任何玩法规则**——只做消息的收 / 存 / 发。

> **情报来源：只推不拉**：① 订阅别人已暴露的委托（`TurnSubsystem` / `DiplomacySubsystem`）；② 事件发生处一行 `PostMessage`（战报、建筑完工）。
> ⚠️ **拉模式（自己扫世界做 diff）已废弃**：曾用它采"城池易主"，但快照对初始化时序敏感（基线拍早 → 全场城池被误判成易主），且日志会刷屏。**不要再用"自己对比世界状态"来产出消息**——事件类信息必须在发生处广播。
> 另：本模块**不写 UE_LOG**（消息出口是 UI；本项目日志级别开着 Verbose，降级拦不住，写 log = 双份噪音）。

## 对外公开接口
- **投递**：`[Callable] PostMessage(Text, Channel=System, Severity=Info, Faction=None, bNeedsDecision=false) → int32 Id`（频道关闭 / 空文本返回 `INDEX_NONE`）
- **查询**：`[Pure] GetMessages` / `GetRecentMessages(N)` / `GetMessagesByChannel(Ch)` / `GetUnreadCount` / `GetMessageCount` / `IsChannelEnabled(Ch)`
- **已读 / 移除**：`[Callable] MarkRead(Id)` / `MarkAllRead` / `DismissMessage(Id)` / `ClearMessages` / `SetChannelEnabled(Ch,b)`
- **广播**：`[Assignable] OnMessageAdded(FHexMessage)` / `OnMessagesChanged()`
- 枚举：`EHexMessageChannel{System,Diplomacy,Battle,Build,Turn}`、`EHexMessageSeverity{Info,Warning,Critical}`
- 结构：`FHexMessage{Id, Channel, Severity, Text, Faction, Turn, bRead, bNeedsDecision, DisplayText}`
- 属性：`MaxMessages(100)`、`MessageExpireTurns(0=不过期)`、`bBridgeDiplomacy(true)`、`bBridgeDiplomacyProposal(false)`、`bBridgeDiplomacyRelation(true)`、`bAnnounceTurn(true)`、`bAnnounceEnemyPhase(true)`、`MessageLogWidgetClass`、`MessageLogZOrder(100)`、`ChannelEnabled`
- **播报条 `UMessageLogWidget`**（`UI/MessageLogWidget.*`）：C++ 自建控件（蓝图里不必摆控件），构造时自动绑 `OnMessageAdded`；`[Callable] ShowMessage(FHexMessage)`；属性 `MaxLines(5)`、`LineLifeTime(8)`、`FadeTime(1)`、`FontSize(14)`、`InfoColor/WarningColor/CriticalColor`、`bUseDisplayText(true)`
- **挂载播报条**：`[Callable] MountLogWidget(WidgetClass) → UUserWidget*`（蓝图里 Create 的替代方案，幂等）；或建 BP 子类在 Class Defaults 填 `MessageLogWidgetClass` 让其自动挂载

> ⚠️ 本类是**具体类（非 Abstract）**，无需 BP 子类即可用。**不要建 BP 子类**——引擎会给每个具体派生类各建一个实例，导致两个消息中心。

> 需拍板（`bNeedsDecision=true`，如收到结盟请求）的消息：播报条常驻不淡出，且不被条数上限 / 回合过期挤掉。

## 事件 → 消息映射（要加/找播报看这张表，不用翻全场）
| 事件 | 发出位置 | 频道 / 级别 | 文本 |
|---|---|---|---|
| 城池易主 | `AHexCity::CaptureCity`（**推**，攻占发生的那一行旁边） | 战斗 / Warning；玩家丢城=Critical | `A 占领了 B` / `我方 B 被 A 攻占` |
| 部队被歼灭（涉玩家） | `UArmySubsystem::ResolveCombat`（**推**，一行调用） | 战斗 / Warning | `A 的部队被歼灭` |
| 建筑被摧毁（涉玩家） | 同上 | 战斗 / Warning | `A 的 B 被摧毁` |
| 建筑完工 | `AHexBuilding::SetupBuilding` / `AdvanceBuild` | 建造 / Info | `A 的 B 建造完成` |
| 新回合 | 本模块 `HandleTurnAdvanced`（订阅 `TurnSubsystem`） | 回合 / Info | `第 N 回合开始` |
| 敌方阶段 | 本模块 `HandleEnemyPhaseStart` | 回合 / Info | `敌方行动中…` |
| 外交关系变化（涉玩家） | 本模块 `HandleDiplomacyMessageAdded`（订阅外交） | 外交 / Info~Warning | 外交预生成文本 |

> 新增播报的**唯一动作**：在事件发生的那一行旁边加一句
> `GetWorld()->GetSubsystem<UMessageSubsystem>()->PostMessage(...)`；不改任何签名、不新增委托。
> 拼阵营名统一用 `GetFactionName`，别各自 include 外交子系统。

## 依赖的其它模块
- `TurnSubsystem`：`OnTurnAdvanced`（打回合戳 + 过期清理 + 播报"第 N 回合"）、`OnEnemyPhaseStart`（播报"敌方行动中"）
- `DiplomacySubsystem`：`OnDiplomacyMessageAdded`（**只订阅、不回写**：默认只放行涉及玩家的"结果类"关系变化；结盟请求默认不桥接——它已由 `StrategyToastLayer` / `DiplomacyMessagePopup` 弹窗负责接受/拒绝；AI 之间的外交一律不进播报台）
- `HexGridManager`：`EHexFaction`（只读枚举）

## 禁区（我绝不碰）
- 不改 `Core/*`、`HexMapSubsystem`、`DiplomacySubsystem`、`TurnSubsystem` 的任何签名；对外交 / 回合**只读订阅委托**，绝不改它们的状态。
- 不判定事件该不该发生（是否宣战 / 能否建造 / 战斗结算都不归我）。
- 不替别的模块决定"要不要播报"——由调用方自己 `PostMessage`；我只提供频道开关。
- 不暴露私有 `Messages` 数组的可写口（只有 `BlueprintPure` 只读引用）。

## 待办 / 依赖
- [x] 城池易主曾用**拉模式**实现，因对初始化时序敏感、误报刷屏，**已整块移除**（含日志）。要用就按事件源广播：`AHexCity` 加 `OnCityCaptured` 委托。
- [ ] **仍缺的只有"过程细节"**（拉模式看不到）：谁打了谁、伤害/伤亡多少、建筑完工、资源不足。这些确实要源头配合，按需再加，别一次铺一堆：
  - 最值一条：`ArmySubsystem::OnCombatResolved(Attacker, Defender, Damage)`（战斗频道战报）。
  - `AHexBuilding` 的 `OnBuildingCompleted` 已是委托，但需 `HexMapSubsystem::OnEntitySpawned` 才能批量订阅（否则要遍历全场绑事件）。
- [ ] 结盟请求的播报与 UI 分工已定：**决策归 `StrategyToastLayer` / `DiplomacyMessagePopup`（带按钮），消息中心不重复播报**（`bBridgeDiplomacyProposal=false`）。若日后要合并成单一消息面板，需先给消息项加"可操作按钮"能力。
- [ ] `MessageExpireTurns` 默认 0（不过期，只按 100 条上限归档）；若觉得历史太杂，可在 Class Defaults 里设成 5~10 回合。

## 变更记录
- 2026-09-09 新建契约并登记 `MODULE_INDEX.md` / `AGENTS.md` 所有权表（新模块立项）。
- 2026-09-11 定为"推 + 拉"双来源；结盟请求不桥接（交还 Toast 弹窗）；城池易主改拉模式；经用户授权在 `ArmySubsystem.cpp` / `HexBuilding.cpp` 各加一行战报调用（未改签名、未加委托）。
