# DiplomacySubsystem 契约（Contract）

> agent 开工前读它：我能给别人什么、我要别人给什么、我绝不碰什么。

## 元信息
- 模块名：DiplomacySubsystem
- 负责 agent：外交模块 agent
- 文件夹 / 文件：`SubSystem/DiplomacySubsystem.*`
- 基类：`UWorldSubsystem`
- 最后更新：2026-10-20

## 职责（一句话）
持有阵营**两两**外交关系（同盟/交战/中立）、结盟与停战提议的请求-应答流程，并维护休战期、开战时长、态度与信誉；对外广播关系变化与消息通知。**只回答"谁跟谁什么关系、为什么"，不结算战斗、不替 AI 决定外交策略。**

## 对外公开接口
- **关系读写**：`[Callable] SetAlly` / `SetWar` / `BreakRelation` / `ResetDiplomacy`
- **结盟提议**（须对方 `AcceptAlly` 才真正生效）：`[Callable] ProposeAlly` / `AcceptAlly` / `RejectAlly` / `ExpireProposals`
- **停战**（只用于"交战→中立"，是战争唯一出口）：`[Callable] ProposeCeasefire` / `AcceptCeasefire` / `RejectCeasefire`；接受后双方进入 `CeasefireTurns` 回合休战期，期内 `IsHostileFaction=false` 且禁止 `SetWar`
- **查询**：`[Pure] GetRelation` / `AreAllied` / `AreAtWar` / `IsHostileFaction` / `HasPendingAllyProposal` / `HasPendingCeasefireProposal` / `GetProposalsTo` / `GetRelations` / `GetFactionRelationsSummary` / `IsFactionAlive`
- **AI 判据**：`[Pure] IsInCeasefire` / `GetCeasefireRemaining` / `GetWarDuration`（这场仗打了多少回合，未交战 0）
- **态度 / 信誉**（AI 决策输入；事件自动记账，AI 只读不改）：`[Pure] GetAttitude(From,To)` / `GetAttitudeLevel` / `GetReliability(F)`；`[Callable] AddAttitude`
  - 态度 = **有方向**的记忆（A 怎么看 B，-100..100）：宣战 / 被宣战 / 结盟 / 背刺 / 停战 / 求和被拒都自动记账；没记过账的按当前关系给基准（交战 -55 / 同盟 +50 / 中立 0）。
  - 每回合记账：态度朝 0 回落、**有共同敌人互加好感**（合纵的数值来源）、信誉回升。纯整数运算、无随机 ⇒ 回放可复现。
  - 信誉 0..100（默认 60）：背刺 -30 / 宣战 -10 / 停战 +5 / 每回合 +1。AI 签约意愿应乘这个系数。
- **冷却**（防反复横跳）：`[Pure] IsInAllyCooldown` / `IsInRelationCooldown` / `GetRelationCooldownRemaining` / `IsProposalExpired`
- **阵营视觉**（UI 与实体染色统一来源）：`[Pure] GetFactionColor` / `GetFactionPaletteIndex` / `GetFactionDisplayName`
- **消息队列**（只记玩家相关，防 AI 互殴刷屏）：`[Pure] GetMessages` / `GetUnreadMessageCount`；`[Callable] MarkMessageRead` / `DismissMessage` / `ClearMessages`
- **事件流**（调试用全量，含 AI 之间与被拦截的）：`[Pure] GetDiplomacyLogLast` / `GetDiplomacyLogText`；`[Callable] AppendDiplomacyLog` / `ClearDiplomacyLog`
- `[Assignable]`：`OnDiplomacyProposalSent` / `OnDiplomacyProposalResolved` / `OnDiplomacyRelationChanged` / `OnDiplomacyMessagesChanged` / `OnDiplomacyMessageAdded` / `OnDiplomacyLogChanged`

枚举：`EHexRelation{Neutral,Allied,War}`、`EHexInitialRelation`、`EDiplomacyProposalType{Ally,Ceasefire}`、`EDiplomacyMessageType{ProposalReceived,Sent,Accepted,Failed,CeasefireProposed,Accepted,Failed,RelationChanged}`、`EHexAttitudeLevel{Hostile,Cold,Neutral,Warm,Friendly}`
结构：`FHexRelationRule` / `FDiplomacyProposal` / `FDiplomacyMessage` / `FDiplomacyLogEntry`
属性：`ProposalValidTurns(2)`、`AllyCooldownTurns(3)`、`RelationCooldownTurns(5)`、`CeasefireTurns(5)`、`DefaultRelation`、`InitialRelations`、`FactionPalette`、`FactionPaletteIndex`、`FactionDisplayNames`、`MaxDiplomacyLog(200)`
态度/信誉旋钮：`Attitude*` / `Reliability*` 全部住 `Config/GameConfig.ini` 的 `[DiplomacySubsystem]` 段（`Initialize` 里 `ConfigInject::ApplyTo(this)`；改完要重启编辑器）。

## 回放（★契约）
- 唯一记录点在 `AppendDiplomacyLog`：一行 `HEX_REPLAY_CALL(this, this, ApplyRecordedEvent, Type, Relation, From, To)`，
  回放按 `EDiplomacyMessageType` 再分派。**新增外交动作 = 加枚举值 + 加 `ApplyRecordedEvent` 分支，别在别处埋点。**
- 一个动作只记一条：`AcceptCeasefire` 不再额外记 `RelationChanged`，否则回放会走两遍。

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
- [ ] `EDiplomacyProposalType` 现有 `Ally` / `Ceasefire`；再扩展 NonAggression / Vassal 需同时加枚举值与 `ApplyRecordedEvent` 分支。
- [ ] 调色板仅 10 槽而阵营有 18 个 → 必然撞色。要更多可区分色须扩展地板材质 `Palette`（属用户资产侧，非本模块）。
- [ ] 停战/结盟目前只改关系、不带交换条件（割城 / 赔款 / 贡赋）。要做"有条件求和"需资源与城池交割接口，属跨模块提案。

## 变更记录
- 2026-09-08 新建契约。此前模块已存在但无契约、未登记 `MODULE_INDEX`、未进所有权表（三无黑户），本次补齐。
- 2026-10-20 加停战（休战期 + 开战时长）；回放改为走 `ApplyRecordedEvent` 单入口。
- 2026-10-20 加态度（有方向，-100..100）与信誉（0..100）：事件自动记账 + 每回合共同敌人互加/回落。行为不变（尚无消费者）。
