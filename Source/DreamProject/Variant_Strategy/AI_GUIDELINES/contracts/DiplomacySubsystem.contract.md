# DiplomacySubsystem 契约（Contract）

> agent 开工前读它：我能给别人什么、我要别人给什么、我绝不碰什么。

## 元信息
- 模块名：DiplomacySubsystem
- 负责 agent：外交模块 agent
- 文件夹 / 文件：`SubSystem/DiplomacySubsystem.*`
- 基类：`UWorldSubsystem`
- 最后更新：2026-09-08

## 职责（一句话）
持有阵营**两两**外交关系（同盟/交战/中立）与结盟提议的请求-应答流程，对外广播关系变化与消息通知。**只回答"谁跟谁什么关系"，不结算战斗、不替 AI 决定外交策略。**

## 对外公开接口
- **关系读写**：`[Callable] SetAlly` / `SetWar` / `BreakRelation` / `ResetDiplomacy`
- **结盟提议**（须对方 `AcceptAlly` 才真正生效）：`[Callable] ProposeAlly` / `AcceptAlly` / `RejectAlly` / `ExpireProposals`
- **查询**：`[Pure] GetRelation` / `AreAllied` / `AreAtWar` / `IsHostileFaction` / `HasPendingAllyProposal` / `GetProposalsTo` / `GetRelations` / `GetFactionRelationsSummary` / `IsFactionAlive`
- **冷却**（防反复横跳）：`[Pure] IsInAllyCooldown` / `IsInRelationCooldown` / `GetRelationCooldownRemaining` / `IsProposalExpired`
- **阵营视觉**（UI 与实体染色统一来源）：`[Pure] GetFactionColor` / `GetFactionPaletteIndex` / `GetFactionDisplayName`
- **消息队列**（只记玩家相关，防 AI 互殴刷屏）：`[Pure] GetMessages` / `GetUnreadMessageCount`；`[Callable] MarkMessageRead` / `DismissMessage` / `ClearMessages`
- **事件流**（调试用全量，含 AI 之间与被拦截的）：`[Pure] GetDiplomacyLogLast` / `GetDiplomacyLogText`；`[Callable] AppendDiplomacyLog` / `ClearDiplomacyLog`
- `[Assignable]`：`OnDiplomacyProposalSent` / `OnDiplomacyProposalResolved` / `OnDiplomacyRelationChanged` / `OnDiplomacyMessagesChanged` / `OnDiplomacyMessageAdded` / `OnDiplomacyLogChanged`

枚举：`EHexRelation{Neutral,Allied,War}`、`EHexInitialRelation`、`EDiplomacyProposalType{Ally}`、`EDiplomacyMessageType{ProposalReceived,Sent,Accepted,Failed,RelationChanged}`
结构：`FHexRelationRule` / `FDiplomacyProposal` / `FDiplomacyMessage` / `FDiplomacyLogEntry`
属性：`ProposalValidTurns(2)`、`AllyCooldownTurns(3)`、`RelationCooldownTurns(5)`、`DefaultRelation`、`InitialRelations`、`FactionPalette`、`FactionPaletteIndex`、`FactionDisplayNames`、`MaxDiplomacyLog(200)`

> ⚠️ `EHexRelation::Neutral`（关系：互不侵犯）与 `EHexFaction::Neutral`（中立方，一个阵营）撞名但**毫无关系**，勿混用。

## 依赖的其它模块
- `TurnSubsystem`：`OnTurnAdvanced`（自动作废过期提议，勿在蓝图里手动轮询）
- `HexMapSubsystem`：`GetAllEntities`（`IsFactionAlive` 判定阵营是否团灭）
- `HexGridManager`：`EHexFaction`（只读枚举）

## 禁区（我绝不碰）
- 不改 `Core/*` 与 `HexMapSubsystem` 的公开签名。
- **不写战斗/伤害逻辑**：`IsHostileFaction` 只回答"是否敌对"，扣血与结算归 `ArmySubsystem`。
- 不替 AI 决定"该跟谁结盟"（那是 `EnemyAIAction_Diplomacy` 的职责）。
- 不暴露私有登记表 `Allies` / `Enemies` / `Inbox` 到蓝图。

## 待办 / 依赖
- [ ] `EDiplomacyProposalType` 当前只有 `Ally`；扩展 NonAggression/Ceasefire/Vassal 需同时加枚举值与处理分支。
- [ ] 调色板仅 10 槽而阵营有 18 个 → 必然撞色。要更多可区分色须扩展地板材质 `Palette`（属用户资产侧，非本模块）。

## 变更记录
- 2026-09-08 新建契约。此前模块已存在但无契约、未登记 `MODULE_INDEX`、未进所有权表（三无黑户），本次补齐。
