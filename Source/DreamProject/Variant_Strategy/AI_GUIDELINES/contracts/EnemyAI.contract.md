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
- **预算与节奏**：`CommandBudget(10)`（每回合命令书基数，2026-09-24 由 4 定板为 10，与玩家 `PlayerCommandMax` 同额）、`CommandBudgetPerExtraCity(0)`、`AIFrameBudgetMs(2.0)`（每帧时间预算）
- **决策期参数表（2026-09-30 定板）**：阈值 / 范围 / 留守底线 / 发展类旋钮**全部收进 `FEnemyAIParams`**（`UEnemyAISubsystem::BaseParams`，Details 折叠成一组）：`AttackLine(0=自适应)`、`ReserveFraction(0.6)`、`MinReserve(1500)`、`MinLaunchForce(30)`、`SupplyRange(0=不设限；2026-09-24 由 8 定板为 0)`、`EngageRange(3)`、`DefendRange(4)`、`DefenseReserveFraction(0.5)`、`EmergencyReserveFraction(0.25)`、`EmergencyMinKeep(10)`、`bAttackNeutral(true)`、`TargetDistanceWeight(100)`、`MaxConscriptionRatio(0.3)`。
（`DevelopCap` / `DevelopBuildingType` / `MaxDevelopBuildings` 已随 `TryBuild`/`TryConscript` 搬进 `EnemyAIActionDevelop` **自己的字段** —— 见下"共享查询"节。）
- **规则（加新参数前先看这条）**：**配置住在"读它的人"身上**。① 被多处 / 共享查询读 → `FEnemyAIParams`（加旋钮只改这一个结构体，不用再动别处）；② **独占** → 用它那个 action，范例 `UEnemyAIActionHuntArmy::HuntRange`（按性格调制的公式也一并搬进该 action）。**参数表只有一份实例** `UEnemyAISubsystem::BaseParams`（ini / Details / 控制台改它）；"按阵营个性调制出来的生效值"由子系统 `GetXxxRange(Faction)` 现算，不再往别处拷副本。CVar 改的是 `BaseParams.X`。
- **上下文结构体已删除（2026-09-30）**：原先的 `FEnemyAITurn`（`World` + `Books` 的"上帝结构体"）已移除。action 的 `Score()` / `Execute()` 改成**无参**，要什么问 `Owner`（= `UEnemyAISubsystem`）：
  `Owner->GetMap()` / `GetBuild()` / `GetDip()` / `GetFaction()` / `GetTurn()` / `Books()` / `ConsumeBook()`，按个性调制的走 `Owner->GetSupplyRange(Faction)` 等。
  本回合"已用过"的记号（已出兵的城 / 已指挥的兵 / 剩余命令书）本来就是子系统成员，`Ledger` 随之消失。**加新行为 = 只加一个 action 文件，不碰任何共享结构。**
- **参数表可外部化（2026-09-30）**：`FEnemyAIParams`（`BaseParams`）的旋钮可写进 `Config/GameConfig.ini` 的 `[EnemyAISubsystem]` 段，键为 `BaseParams.字段名`（如 `BaseParams.EngageRange = 4`）；由 `UEnemyAISubsystem::OnWorldBeginPlay` 最前面调 `ConfigInject::ApplyTo(this)` 注入。⚠ 配置表在**进程内只读一次**（`ConfigInject.cpp` 的 `LoadTable` 是函数内 static），改完 ini 要**重启编辑器**（只重开 PIE 不重读）；不用重编译。段内也能写子系统自身字段（`CommandBudget` 等，无前缀）。⚠ ini 里的值是**基准值**，按阵营个性调制后才生效（`SupplyRange` / 各 `*ReserveFraction` 等），运行期真实值看 `[EnemyAI] === T? 阵营? 开始` 日志。
- **个性**：`FactionPersonalities`（逐阵营评估权重覆盖；留空则按枚举值+本局随机种自动派生）
- **势场开关（2026-10-19）**：`FieldMode`（0=旧行为，1=读影响力场；`Hex.AI.Field <0|1> [受压门槛]`）+ `FieldThreatRatio`（敌我影响力比超过它才算"被压"）+ `GetInfluenceField()`（本回合场快照，只读）。
  接线只动一处：`FindThreatenedOwnCity` 在 `FieldMode>0` 时改判"敌对影响力压过我"（不再是"半径内有没有敌兵"）。`FEnemyAIInfluenceField::HostileThreat` 是按外交关系筛过的"只算敌人"通道（盟友/中立不计）。

**共享查询**（`EnemyAIQueries.h`，`EnemyAI` 命名空间的 free function，**非 UFUNCTION，蓝图不可见**）：
第一个参数统一是"要问谁拿世界 / 状态"：只读查询收 `const UEnemyAISubsystem*`，会改状态 / 扣书的（`AcquireCombatUnit`）收 `UEnemyAISubsystem*`。
`GetEffectiveAttackLine` / `FindWeakestReachableCity` / `FindHostileArmyNear` / `FindThreatenedOwnCity` / `CountIdleSoldiers` / `CountOverflowCities` / `AcquireCombatUnit` / `IsHuntableEnemy` / `CollectHostileSoldiers` / `CollectHostileCities` / `IsManpowerLimited` / `ExtraConscriptableByManpower` / `GetManpowerTroopCap`
**这儿只放"真有 ≥2 个消费者"的东西**（2026-09-30 定板）。判据是**数"谁调它"**（含内部调用），只数 1 个就搬走：
- 1 个消费者 → 搬进那个 action（已搬：`TryBuild`/`TryConscript`/`CountBelowThresholdCities` → `UEnemyAIActionDevelop`；`CountDraftableCities` → `_Reinforce`；`FindHostileArmyNearOurCities` → `_HuntArmy`）
- 随它搬的还有**只被它读的旋钮**：那些旋钮变成该 action 自己的 `UPROPERTY`，ini 段名 = 类名（如 `[EnemyAIActionDevelop]`）—— 由 `UEnemyAISubsystem::OnWorldBeginPlay` 对每个 action 调 `ConfigInject::ApplyTo` 注入
- 被"搬走的函数 + 留在共享层的函数"共用的私有助手，提为公开（`CollectHostileSoldiers` / `CollectHostileCities` 就是这么来的）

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
- [ ] 外交已提供停战能力（`ProposeCeasefire` / `AcceptCeasefire` / `IsInCeasefire` / `GetWarDuration`），但 AI 侧还没有人会用它：
      缺 `EnemyAIAction_Ceasefire`（打分：开战回合数 × 战损比 × 战线数 → 主动求和）与 `_ConsiderCeasefire`（应答方）。
      另需 `EnemyAIActionDeclareWar` 在休战期内跳过目标（否则会每回合尝试失败刷事件流）。

## 变更记录
- 2026-09-08 新建契约。此前本模块（16 个文件，占 SubSystem 近半）无任何契约、未登记 `MODULE_INDEX`、未进所有权表，本次补齐。
- 2026-09-09 16 个 EnemyAI 文件整体搬入 `SubSystem/EnemyAI/`。组内互为相对 include，搬移不影响；`Build.cs` 已新增该目录的 include 路径。
