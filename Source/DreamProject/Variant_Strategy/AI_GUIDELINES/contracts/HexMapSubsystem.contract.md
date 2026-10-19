# HexMapSubsystem 契约（Contract）

> agent 开工前读它：我能给别人什么、我要别人给什么、我绝不碰什么。

## 元信息
- 模块名：HexMapSubsystem（地图门面，**核心，改签名需提案**）
- 负责 agent：地图门面 agent
- 文件夹 / 文件：`SubSystem/HexMapSubsystem.*`
- 基类：`UWorldSubsystem`
- 最后更新：2026-09-18

## 职责（一句话）
地图门面：持有「格子坐标 ↔ 实体」登记表与网格管理器引用，是实体登记/占格/寻路/高光/领地的**唯一入口**。**不持有真相**——实体的类型与阵营真相在 `AHexEntity::Info`，本表只存弱引用、实时去实体取。

## 对外公开接口
- **登记**：`[Callable] RegisterEntity`（BeginPlay 只交引用）/ `InitEntity`（动态生成）/ `InitAllEntities`（GameMode 统一初始化）/ `UnregisterEntity` / `SpawnEntity(Class, Coord, Info) → AHexEntity*`
- **移动**：`[Callable] UpdateEntityCell(Entity, NewCoord)`（已登记实体换格：清旧格→写新格→回填坐标）
- **对象池**（削 AI 造兵分配尖峰）：`[Callable] ReleaseEntity` / `VerifyPool`；属性 `MaxSoldierPoolSize(256)`、`bEnableSoldierPool(true)`、`PoolHits`/`PoolMisses`/`ReleaseCount`/`PoolPeak`
  - 对照开关（控制台变量，无需重编译）：`Hex.PoolEnabled`（1=启用 / 0=关闭＝每兵新建+销毁）、`Hex.PoolOrder`（0=后进先出 / 1=先进先出，**验收专用**）。跑法：`Saved/runcmd/run_long_fast*.cmd`；度量脚本：`acc_pool_cost.ps1`；不变量测试：`acc_pool.ps1`。
- **格子查询**：`[Pure] GetEntityAt` / `IsCellFree` / `GetFreeAdjacentCoord` / `FindTile` / `ResolveHitCoord` / `GetTileWorldLocation` / `SnapWorldToGrid`
- **范围/阵营查询**：
  - `[Callable] FindHostileSoldiersInRange(Center, QueryFaction, Radius)` —— 范围内有谁（整表，按距离升序，敌对走外交判定）。**过渡期**：蓝图 BP_Army 还在直接调它；切到下面的选取版后本函数降为内部实现。
  - `[Callable] FindEngageTargetInRange(Center, QueryFaction, Radius)` —— 该打谁（在上面结果上筛掉已被击败者，取最近）；士兵与防御建筑共用，判据 `IsDefeated()` 与 `ArmySubsystem::ResolveCombat` 同名同义。
  - `GetCitiesOfFaction` / `GetSoldiersOfFaction` / `GetAllEntities`
  - 2026-09-18 订正：本条此前列出的 `[Pure] HasHostileSoldierNearby` **在代码中不存在**（文档幻影），已删除；全项目 C++ 与 407 个蓝图资产扫描均为 0 调用。
- **寻路**：`[Callable] FindPath(Start, Goal, Mover=nullptr)`（A*；`Mover` 传自身则自己不挡自己，解决"自己挡自己"绕路）
- **网格**：`[Callable] RegisterGridManager`；`[Pure] GetGridManager`
- **高光/阵营底色**：`[Callable] HighlightTile` / `HighlightTiles` / `SetTileFaction` / `SetTilesFaction`
- **涂色（改归属的唯一入口）**：`[Callable] SetTileFaction` / `SetTilesFaction` —— 持久写 `OwnerFaction`，行军与城池染地都走它
- **补给判定（只读）**：`[Pure] IsUnitSupplied` —— 沿己方 `OwnerFaction` BFS 连回己方城池；**绝不回写任何归属**
- **补给**：`[Pure] IsUnitSupplied`（沿己方领地 BFS 连回己方城即视为有补给）

## 依赖的其它模块
- `HexGridManager`（`Core/**只读**`）：网格数据与 HISM 写入；须先 `RegisterGridManager` 登记
- `HexMathLibrary`：`FHexCoord` / `ResolveHitCoord` / `GetTilesInRange`
- `DiplomacySubsystem`：`IsHostileFaction`（`FindHostileSoldiersInRange` 的敌对判定；缺失时回退"全阵营敌对"旧行为）
- `HexEntity` / `HexSoldier` / `HexCity`

## 禁区（我绝不碰）
- **改签名需提案**：本模块被 `AGENTS.md` §2 列为共享类型，与 `Core/*` 同级保护。
- 不缓存实体裸指针跨模块持有——登记表用 `TWeakObjectPtr`。
- 不暴露 `Registry` / `SoldierPool` / `ReferencedEntities` 到蓝图。
- **不做业务判定**：只回答"这格是谁/空不空/怎么走/归谁领地"，不回答"能不能打/能不能建"。

## 已知现状 / 风险（2026-09-18 实测，接手前必读）

- **结论（2026-09-18 已结案）：池化本身没问题 —— 问题是"复用没有把状态复位干净"。**
  三处漏点同属一个家族，全部已修 + 已进机器断言：
  1. `bSupplied`（补给翻转标记）：复用兵继承上一世的断粮状态；
  2. `Stockpile`（每实体粮草 / 资金）：复用兵继承上一世没花完的粮 → 那笔粮参与出兵携带与按比例分配，
     造成"两支军队各差 6 粮、总量守恒"的分配错位 → 累积到 T8/S5 之后触发一次断粮饥荒（亏 210 兵）；
  3. `TroopsFraction`（战斗扣兵的小数余数）：残留 ≈0.99 与 0 的差别，让一笔**完全相同**的 1.780884 伤害
     一个并入 1 兵、另一个并入 2 兵（首差 T15/S4 差 ±1 兵）。
  修法统一收在 `AHexGarrisonEntity::ResetForReuse`（复位到**类默认**，不是"清空"）；断言在 `AHexSoldier::ResetForReuse` 末尾。
- **已被实测否证的假设（记录在此以免重挖）**：
  - "池取法会改变派发顺序" —— 抹掉 Actor 名后，LIFO / FIFO 的派发顺序（坐标 + 阵营序列）**完全一致**（探针已撤除）；
  - "颜色统一 / 布局扰动 / 网格登记时机 / 触碰外交子系统"影响模拟 —— 逐项实测均无影响。
- **本次真正的教训：判据缺通道。** 状态指纹此前缺 `res`(粮金) / `sup`(补给) / `hp`(耐久) 三个通道，
  且 `trp` 未含兵力的小数余数 —— 于是"看不见的量"连续三轮把推理带偏（每次都误当成次序问题）。
  **规则：任何"每实例一份、且参与分配 / 取整 / 判定"的状态，必须同时进指纹与复位清单。**
- **验收（当前全绿）**：
  - `verify.ps1 -Mode golden` → `IDENTICAL`（同构建可复现）
  - `acc_pool.ps1`（池取法 LIFO vs FIFO）→ **PASS**：换复用哪个 Actor 不再影响走向
  - `acc_pool_cost.ps1`（开池 vs 关池）→ **IDENTICAL**：池已**语义透明**（有池与无池走出同一局）
- **性能（无头快进跑法）**：开池 21.3s vs 关池 19.2–20.2s —— 此跑法量不到池的收益（它的目标是削单帧尖峰，
  需正常演出模式另测）。池既已语义透明，默认保持开启无风险；要对照时用 `Hex.PoolEnabled 0`。

## 待办 / 依赖
- [ ] 仅士兵池化，城/建筑未池化——大规模建造场景可能仍有分配尖峰。
- [x] ~~派发次序改由逻辑决定~~ —— **不需要**：该假设已被实测否证（顺序本来一致），真凶是复位不全（见上节）。
- [ ] 补测池的真实收益：正常演出模式跑开/关各一遍，比"单次最大帧耗时"（`DumpTurnTiming`）。
- [ ] 把"复位覆盖度断言"推广到其它会被复用的类型（当前只覆盖士兵 / 驻军实体）。

## 变更记录
- 2026-09-08 新建契约。此前仅登记在 `MODULE_INDEX.md`、无契约，本次补齐。
- 2026-09-18 补记"执行顺序依赖"这一风险与池对照开关；新增 `Hex.PoolEnabled` 控制台变量（`SpawnEntity`/`ReleaseEntity` 两处与属性取与）。
- 2026-09-18 **结案更正**：真凶是"复用未复位三处状态"（`bSupplied` / `Stockpile` / `TroopsFraction`），已修并加断言；
  状态指纹新增 `res` / `sup` / `hp` 通道与兵力小数余数；`acc_pool`（池取法）与"开池 vs 关池"双双转绿 ⇒ 池已语义透明。
  此前记录的"执行顺序依赖 / 需改派发排序"结论**已被实测否证**，一并更正。
