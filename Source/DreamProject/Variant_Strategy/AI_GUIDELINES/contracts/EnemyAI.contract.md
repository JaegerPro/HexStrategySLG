# EnemyAI 契约（Contract）

> agent 开工前读它：我能给别人什么、我要别人给什么、我绝不碰什么。

## 元信息
- 模块名：EnemyAI（总指挥 `UEnemyAISubsystem` + 行为 `UEnemyAIAction` 子类 + 查询命名空间 `EnemyAI`）
- 负责 agent：敌方 AI 模块 agent
- 文件夹 / 文件：`SubSystem/EnemyAI/*`（含 `EnemyAISubsystem` / `EnemyAIAction` 基类 / `EnemyAIAction_*` 行为子类 / `EnemyAIQueries`）
- 基类：`UWorldSubsystem`（同时继承 `FTickableGameObject` 做分帧）
- 最后更新：2026-09-08

## 职责（一句话）
敌方阵营的回合决策总指挥——定命令书预算、按回合计、循环挑最高分 action 执行。**只管调度与预算，不写任何行为逻辑**（行为全在 `UEnemyAIAction` 子类里）。

## 对外公开接口
> 本模块对蓝图暴露的主要是**可调参数**；决策循环由 `TurnSubsystem::OnEnemyPhaseStart` 自动驱动。

- **行动集**：`Actions`（`TArray<UEnemyAIAction*>`）——**数组顺序即优先级**，蓝图可增删/重排，无需改 C++
- **内置行为**：`EnemyAIAction_CaptureCity`（攻城）/ `_HuntArmy`（攻军）/ `_Reinforce`（支援）/ `_Develop`（发展）/ `_Diplomacy`（外交）
- **预算与节奏**：`CommandBudget(4)`（每回合命令书上限）、`AIFrameBudgetMs(2.0)`（每帧时间预算）、`DevelopCap(4)`
- **阈值**：`AttackLine(0=自适应)`、`ReserveFraction(0.6)`、`MinReserve(1500)`、`MinLaunchForce(30)`
- **范围**：`SupplyRange(8)`、`EngageRange(3)`、`HuntRange(5)`、`DefendRange(4)`
- **留守底线**：`DefenseReserveFraction(0.5)`、`EmergencyReserveFraction(0.25)`、`EmergencyMinKeep(10)`
- **发展**：`DevelopBuildingType(Market)`、`MaxDevelopBuildings(2)`、`bAttackNeutral(true)`
- **个性**：`FactionPersonalities`（逐阵营评估权重覆盖；留空则按枚举值+本局随机种自动派生）

**共享查询**（`EnemyAIQueries.h`，`EnemyAI` 命名空间的 free function，**非 UFUNCTION，蓝图不可见**）：
`GetEffectiveAttackLine` / `FindWeakestReachableCity` / `FindHostileArmyNear` / `FindHostileArmyNearOurCities` / `FindThreatenedOwnCity` / `CountIdleSoldiers` / `CountOverflowCities` / `CountBelowThresholdCities` / `CountDraftableCities` / `TryBuild` / `TryConscript` / `AcquireCombatUnit`

## 依赖的其它模块
- `TurnSubsystem`：`OnEnemyPhaseStart`（在 `OnTurnAdvanced` 之后广播，本模块据此同步决策）
- `HexMapSubsystem`：`GetAIFactions` / `GetCitiesOfFaction` / `GetSoldiersOfFaction` / `FindPath`
- `DiplomacySubsystem`：`IsHostileFaction`（选敌时过滤盟友，避免盟友互打）
- `HexCity`：`GetTroops` / `Conscript` / `IssueUnit`
- `ArmySubsystem`：`ResolveMoveDestination` / `ResolveCombat`
- `BuildingSubsystem`：建造能力

## 禁区（我绝不碰）
- **不在 Subsystem 里写行为逻辑**——新增行为必须新建 `UEnemyAIAction` 子类并挂进 `Actions`。
- 不改 `Core/*`、`HexMapSubsystem` 的公开签名。
- **不在同一帧集中 spawn 大量士兵**（历史踩坑：同帧 spawn 带骨骼网格的士兵导致卡死/崩溃）。已用「分帧 + 时间预算 + 士兵对象池」解决，**勿回退成同步 while 循环**。
- 不直接读写 `HexSoldier` 私有状态，一律走公开接口或委托。

## 待办 / 依赖
- [ ] `EHexOrderMode`（MarchAvoid/Engage）尚未被决策消费——`ResolveMoveDestination` 目前只按 `CurrentMission.Type` 分支，见 `Army.contract.md` Step17 收尾。
- [ ] `EnemyAIAction_Diplomacy` 与 `DiplomacySubsystem` 的接入深度待实跑验证。

## 变更记录
- 2026-09-08 新建契约。此前本模块（16 个文件，占 SubSystem 近半）无任何契约、未登记 `MODULE_INDEX`、未进所有权表，本次补齐。
- 2026-09-09 16 个 EnemyAI 文件整体搬入 `SubSystem/EnemyAI/`。组内互为相对 include，搬移不影响；`Build.cs` 已新增该目录的 include 路径。
