# Army.contract.md — 军队逻辑模块（本规范只约束"军队 AI"自己）

> 状态：生效中（用户于 2026-07-16 将"军队相关逻辑"整体移交本 agent 负责）
> 配套：沿用 `AGENTS.md` 第 3/4/6/7 节（模块通信、蓝图暴露、风格、增量工作流）
> 本文件即是"军队 AI 的自律规范"，每轮开工先读它，动手前看 `## 待办/依赖`。
> 最后更新：2026-09-20（断粮规则 + 任务规则层归属）；逐 step 变更历史已迁至 `Army.history.md`，本文只保留**当前**状态，不记历史。

---

## 1. 我的所有权（我**只**改这些）

| 文件 / 文件夹 | 说明 |
|---|---|
| `Entity/HexSoldier.h / .cpp` | 单个士兵/单位（移动、战斗、血量、回合重置） |
| `Entity/TroopVisualComponent.h / .cpp` | 军队小兵视觉组件：`HexSoldier` 在构造函数 `CreateDefaultSubobject` 创建；按兵力生成/管理小兵骨骼网格、阵营染色、idle/攻击/死亡动画、受击反馈 |
| `Entity/MissionRule.h / .cpp` + `Entity/MissionRule_*.cpp` | **任务规则层**（2026-09-20 经用户同意补入）。`GetMissionRule(Type)` 把"这个任务该去哪（ResolveGoal）/ 够不够得着（Readiness）/ 到站干什么（Execute）"按类型分文件回答：MoveTo 走基类默认，Attack / Capture / Construct / EnterCity 各一个文件。**归属理由**：它只服务 `HexSoldier` 的任务（`MissionRule.h` 直接 include `HexSoldier.h`），是士兵行为的一部分；且"落点/就位判断"一旦出错，表现就是"兵走错路 / 卡死 / 原地打转"——属军队模块的故障面。 |
| `Entity/HexArmy.h / .cpp`（**待建，见 §5**） | 军队编组容器（多单位成军、归属阵营） |
| `SubSystem/ArmySubsystem.h / .cpp`（**待建，见 §5**） | 全军管理器：单位登记表、阵营军队状态、下令/战斗结算入口 |

> **所有权再声明**：`HexSoldier` 原归"实体模块 agent"。自本规范生效起，士兵/单位相关逻辑**全部归我**（军队模块），实体模块 agent 不再改动 `HexSoldier`。其余 `Entity/*`（HexBuilding/HexCity/HexEntity）仍属实体模块，我不碰——**唯一例外是上表新增的任务规则层 `MissionRule*`**，它随本次一并划入，理由见该行。
> 若你也想把 `HexArmy` / `ArmySubsystem` 并入别处，告诉我即可调整。

---

## 2. 只读禁区（违反 = 越界）

- ❌ `Core/*` 全部（**军队逻辑一律用 `HexSoldier`**）。
- ❌ `SubSystem/TurnSubsystem.*`、`HexMapSubsystem.*`、`HexGridManager`（`Core`）、`FunctionLibrary/*`、`UI/*`、`Component/*`、`SelectionSubsystem.*`、`InteractionSubsystem.*`、`BuildingSubsystem.*` 的**签名/私有成员**。
- ✅ 可以"用"：通过 `GetWorld()->GetSubsystem<UXxx>()` 调它们的**公开** `BlueprintCallable/Pure`，绑它们的 `BlueprintAssignable` 委托。
- ✅ 可以"读"：只读它们的 `.h` 看能调什么，绝不打开 `.cpp` 抄实现。

---

## 3. 军队领域范围（进来 / 不进来）

**进来（我负责）：**
- 士兵单位的移动（沿路径插值 `ExecuteMove`、停止 `StopMoving`）。
- 战斗（受伤 `TakeDamageAmount`、死亡 `IsDead`/`OnDeath`、攻击结算）。
- 移动力 / 血量 等运行期数值，以及回合开始时的重置（`OnNewTurn`）。
- 军队编组：哪些单位属于同一支军、归属哪个阵营（`EHexFaction`）。
- 全军级操作入口：下令全军移动、结算两军交战、按阵营统计兵力。

**不进来（归别人 / 用户）：**
- 回合时钟本身 → `TurnSubsystem`（我只订阅 `OnTurnAdvanced`）。
- 网格/坐标数学、寻路 → `HexGridManager` / `HexMathLibrary`（我只调用）。
- 实体登记表 / 格子占用 → `HexMapSubsystem`（我只查、不改成它的签名）。
- 选中、悬停、交互模式栈 → `SelectionSubsystem` / `InteractionSubsystem`。
- 蓝图里的"总装"（把我的节点串起来、做 UI）→ 用户。

---

## 4. 接口与通信约定（严守 `AGENTS.md` 第 3/4 节）

- **对外能力**：只暴露 `UFUNCTION(BlueprintCallable)` / `BlueprintPure`，带中文注释 + `Category="Army|..."` / `Category="Soldier|..."`。
- **只读状态**：`UPROPERTY(BlueprintReadOnly)` 或 `BlueprintPure` 取值函数；内部 helper / 登记表 / 缓存一律 `private`。
- **跨模块通知**：用 `UPROPERTY(BlueprintAssignable)` 委托，命名 `OnXxx`（如 `OnArmyDefeated`、`OnUnitKilled`）。
- **回合驱动**：`HexSoldier::OnNewTurn(int32)`（订阅 `OnTurnAdvanced`，大回合战略重置占位）与 `OnTacticalStep(int32)`（订阅 `OnSubTurn`，每小回合重置 `bHasAttackedThisStep`）都在 `BeginPlay` 自动订阅；不要自己起定时器抢时钟。移动力已移除：每小回合固定走 1 格（`MoveAlongPath` 不再有移动力概念）。
- **取其它子系统**：`GetWorld()->GetSubsystem<UXxx>()`，不缓存裸指针跨模块持有。
- **需要别人加接口**：只在 `## 待办/依赖` 写 TODO，并在回复里**明确告知用户**，不自己动手改别人文件。

---

## 5. 待建资产（骨架，先定义后实现）

- `Entity/HexArmy`：`AHexEntity` 派生或独立 `UObject`，持有 `TArray<AHexSoldier*>` 成员 + `EHexFaction` 阵营；提供"成军/解散/按编制补员"接口。第一个小步：先定数据结构与 `UPROPERTY` 暴露，不写逻辑。
- `SubSystem/ArmySubsystem`：`UWorldSubsystem`，持有按阵营索引的军队表 `TMap<EHexFaction, TArray<AHexArmy*>>`；提供"注册单位/下令移动/结算交战"的公开入口。第一个小步：只建类 + 空 `OnWorldBeginPlay` 登记钩子。

> 这两个文件是否真要建，先看你给的第一个具体需求（比如"先让两个士兵能互相攻击"就不需要 `ArmySubsystem`）。**不预先铺摊子**——需求驱动。

---

## 6. 待办 / 依赖（跨模块需要别人做的事，写这里 + 告知用户）

- [ ] （空）需要 `HexMapSubsystem` 新增"按阵营枚举单位"接口时，在此登记并向用户提案。
- [ ] （空）需要 `SelectionSubsystem` 暴露"当前选中单位"供我下令时，在此登记并提案。
- [ ] **【待 Army 模块落地】大回合 + 小回合自动决策**：`TurnSubsystem` 已（2026-07-21）新增 `OnSubTurn` 广播（每 `SubTurnInterval` 触发，纯广播）。本模块需：① `BeginPlay` 订阅 `UTurnSubsystem::OnSubTurn` 跑 `RunSubTurn()`；② 按用户选择，战略指令存 `AHexSoldier` 字段（`EHexStrategicOrder {Hold, Advance, Defend, Retreat}` + `FHexCoord OrderTarget`，首版只用 Hold/Advance，其余预留）+ 新增 `IssueStrategicOrder(AHexSoldier*, EHexStrategicOrder, FHexCoord)`（玩家大回合期间写 Soldier 字段）；③ 首版 `RunSubTurn` 行为：遍历全军——射程内有敌 → `ResolveCombat`；否则若 `Advance` 且 `OrderTarget` 有效 → `HexMapSubsystem::FindPath` 取下一格 → `AddPathPoint` + `MoveAlongPath`（行进一格，逻辑瞬间结算、表现后行）。依赖现有接口：FindPath / IsInAttackRange / MoveAlongPath / AddPathPoint / ResolveCombat，均不新增。待补依赖：全军登记表（建议自维护 `TSet<AHexSoldier*> ArmyRoster`，各 Soldier BeginPlay 注册），或 `HexMapSubsystem::GetAllEntities()`。

---

## 7. 提交前自检（每轮打勾，回复里汇报）

- [ ] 改的文件全在我名下（§1）？ 是 / 否
- [ ] 是否动了只读禁区（§2）？ 否 / 已提案
- [ ] 新公开接口都有中文注释 + `Category` + `BlueprintCallable/Pure`？ 是
- [ ] 新跨模块通知都用 `BlueprintAssignable` 委托？ 是
- [ ] 本步只做了一小步，并用中文汇报"改了什么 / 为什么 / 下一步"？ 是
- [ ] 编译无新增 warning？ 是

---

## 8. 已知现状（接手时已有，非我本次新增）

- `HexSoldier` 已具备：`AddPathPoint` / `MoveAlongPath`（每小回合走 1 格，无移动力）/ `StopMoving`、`TakeDamageAmount` / `IsDead`、`OnNewTurn(int32)`（订阅 `OnTurnAdvanced`，大回合战略占位）与 `OnTacticalStep(int32)`（订阅 `OnSubTurn`，每小回合重置攻击机会后触发 `OnTacticalStepEvent` 供蓝图拼装 `Waypoints` 多段移动 + 终点开火）、`OnMoveFinished` / `OnEnterTile` / `OnDeath` 蓝图事件。
- `HexSoldier` 新增 `TArray<FHexCoord> Waypoints`：本兵的多段移动指令，AI/蓝图随时可改来做重规划；C++ 不编排，只提供原子接口，由蓝图在 `OnTacticalStepEvent` 里消费。
- 这些接口即军队逻辑的现有底座，后续在我名下迭代。

### TroopVisualComponent 视觉组件（当前状态）
- **归属**：`HexSoldier` 在构造函数 `CreateDefaultSubobject<UTroopVisualComponent>(TEXT("TroopVisual"))` 创建并 `SetupAttachment(GetRootComponent())`；BP 派生类组件面板可配置其属性。运行时 `IssueUnit` spawn 的兵也自带（C++ 拥有，不依赖蓝图 SCS）。
- **动画方案（2026-08-17 定，2026-08-17 晚补蒙太奇可选混合）**：**默认全走单节点 `PlayAnimation`（零 AnimInstance / 零动画蓝图 / 零 Slot，切换硬切）**；可选配 `TroopAnimBlueprint`（只需含一个 Slot 节点连到 Output、无状态机的最小 ABP）启用 `PlaySlotAnimationAsDynamicMontage` 交叉淡入淡出（idle↔移动↔攻击↔死亡全部带 BlendIn/BlendOut，不再硬切）。该属性留空则完全回退原单节点行为，零破坏性。
  - idle：`TroopAnimation`（UAnimationAsset）单节点循环。
  - 移动：`TroopMoveMontage`（UAnimationAsset）单节点**循环**；`PlayMove()` 播它，未配则回退 `TroopAnimation`（行为不退化）。停止由 `PlayIdle()` 切回 `TroopAnimation`。
  - 攻击：`TroopAttackMontage`（UAnimationAsset）一次性播放，播完定时器回 idle。
  - 死亡：`TroopDeathMontage`（UAnimationAsset）一次性播放。**每个被移除的小兵都各自播一次死亡动画、播完才销毁**——覆灭（`Troops<=0`）时 `PlayDeath`→`PlayDeathOnAllMeshes` 把全部在场小兵逐个走 `KillMeshWithDeathAnim` 并移出数组由各自定时器销毁；普通减员（兵力减少）时 `RefreshTroopMeshes` 减员分支同样对每个被移除 mesh 调 `KillMeshWithDeathAnim`。两条路完全统一，含最后一个兵。
  - **资产要求（2026-08-17 补，2026-08-17 晚更新）**：①蒙太奇路径（配了 `TroopAnimBlueprint`）：攻击/移动/idle/死亡**序列或 montage 均可**——`PlaySlotAnimationAsDynamicMontage` 直接吃 `UAnimSequenceBase`（序列原样、montage 取首个 Slot track 序列），且自带 BlendIn/BlendOut 混合。②回退路径（未配 ABP，单节点 `PlayAnimation`）：攻击/死亡**建议普通动画序列（UAnimSequence）**；若配 montage，单节点播不出其 Slot track 姿势，`PlayOneShotOnAll`/`KillMeshWithDeathAnim` 会自动提取首个 Slot track 序列兜底（提取失败打日志跳过）。
  - **减员是否播死亡，由"战斗路径显式驱动"（2026-08-17 修正，无隐藏状态）**：`RefreshTroopMeshes` 的减员分支（兵力减少时从尾部移除尾巴 mesh）**永远静默 `DestroyComponent`、不播死亡**（语义=和平调动）；逐 mesh 死亡动画只由战斗路径显式触发：
    - 战斗损失：`AHexSoldier::TakeDamageAmount` 未致命分支在 `SetTroops` 前直接调 `TroopVisual->PlayCombatLossDeath(NewTroops)`——它用与刷新完全相同的 `ceil(NewTroops/TroopsPerInstance)` 封顶 `MaxVisualTroops` 公式算出要移除的尾巴 mesh 数，逐个 `KillMeshWithDeathAnim` 并立即移出管理数组，随后 `SetTroops(NewTroops)` 的通用刷新看到 mesh 已同步、不会二次增删。覆灭（`Troops<=0`）走 `PlayDeath`→`PlayDeathOnAllMeshes`（整队死亡），不依赖此分支。
    - 和平调动（`SetTroops` 直接改兵力：出兵/并队/补充/断粮等，不经 `TakeDamageAmount`）→ 通用刷新静默销毁、**不播死亡**。
    - 之所以不改用"委托加参数"方案：减员发生在 `OnTroopsChanged(int32)` 委托回调里，该委托签名写死 `int32` 且 `BlueprintAssignable`（士兵+城池共用的 UI/飘字绑定），加参数须改基类签名并破坏所有蓝图绑定，得不偿失；显式战斗方法无需动委托与蓝图。
    - **背景（用户报"刚出兵时多出来的 mesh 播死亡动画"）**：出兵是把"多出来的兵"从原单位平滑转移走（和平调动），旧实现却让减员分支一律播死亡，看着像在战死。修正后这类调动静默销毁，真实战斗减员照常播死亡。早期版本曾用"0.3s 出生稳定窗口"与"pending 标记"兜底，均属不当/隐式状态，已删除——根因不在占位兵力预建（`Troops`/`MaxTroops` 类默认均为 0）。
  - 调用入口：移动 `PlayMove()`/`PlayIdle()` 由 `HexSoldier` 状态机在 `BeginMoveVisual`/`CompleteMove`/`StopMoving` 转发（C++ 名下、无需蓝图接）；攻击 `PlayAttack()` 由蓝图 `OnTacticalStepEvent` 主动调；死亡 `PlayDeath()` 由 `TakeDamageAmount`→`HandleDefeated` 转发（逐 mesh 播死亡动画，`OnDeath` 自动延后到动画结束），`FlashHit()` 由 `TakeDamageAmount` 转发受击染色。
  - **尸体不再被攻击（2026-08-17 补）**：士兵进入 `State==Dead`（致命命中 `HandleDefeated` 内即置）后，①`HexSoldier::TakeDamageAmount` 顶部早退，任何攻击者对其再次 `TakeDamageAmount` 都不响应（杜绝死亡动画/受击被反复触发）；②`AutoAttackComponent::TryAttack`（建筑自动攻击，位于 `Entity/`，不在只读禁区）选目标时跳过 `IsDead()` 的士兵，建筑不再锁定/攻击尸体。`HexMapSubsystem::FindHostileSoldiersInRange` 属只读禁区，不动其签名；尸体在其死亡动画播完（`OnDeathAnimFinished` → `Owner->Destroy()`）前仍占位，靠上述两层过滤避免被攻击。
  - **`TroopAnimBlueprint`（2026-08-17 晚重新引入，可选、非破坏性）**：蒙太奇混合需要 AnimInstance+Slot 才能显示，而 Slot 节点在 ABP 资产里（属用户蓝图总装范围），C++ 无法凭空造。故做成**可选属性**：留空=彻底回退单节点行为、零 ABP 依赖；配了=组件给每个兵挂上该 ABP（只需一个 `DefaultSlot` 节点连 Output，无状态机），之后所有切换走 `PlaySlotAnimationAsDynamicMontage` 带 BlendIn/BlendOut。需要用户在编辑器里建一个"1 节点 Slot ABP"资产并填到组件面板的 `TroopAnimBlueprint`（身体若用同类骨骼可复用同一 ABP）。
- **阵营染色**：复用 `AHexEntity::ApplyFactionTint`（`FactionColors` + `FactionColorParamName`），与队长身体同色。受击 `FlashHit` **复用建兵时已创建的阵营 MID** 直接写 `HitFlashColor`，延时 `RestoreFactionTint` 写回阵营色（不再每次受击新建 MID，避免大回合成千上万次分配/GC 抖动）。
- **画面 / 性能（当前默认值，改动属画面取舍须用户点头）**：`MaxVisualTroops=24`（决定"军队看着有多大"）、`TroopsPerInstance=25`（每个 mesh 代表多少兵力）、`bCastTroopShadows=true`、`bTroopVisibleInRayTracing=true`。要压 GPU 负载按此顺序：① 先确认小兵网格**没勾 Support Ray Tracing**（见下条，最大单项）→ ② 收方向光的 Dynamic Shadow Distance（远处不投影、近处保留画面）→ ③ 才动 `MaxVisualTroops`。小兵恒不参与碰撞/trace（命中检测与几百个骨骼物理体求交会打爆 Input，真实踩坑）。
- ⚠️ **`TroopSkeletalMesh` 资产禁止勾选 `Support Ray Tracing`（资产级开关，优先级高于一切组件级/skin cache 开关）**：
  - `USkinnedMeshComponent::IsSkinCacheAllowed()` 第一步即"网格支持光追 && 光追开着 → 直接 `return true`"——其后的 `SkinCacheUsage`、`r.SkinCache.DefaultBehavior`、`r.SkinCache.Mode` **全部轮不到**。`ESkinCacheUsage::Disabled` 的官方注释亦明写："if Support Ray Tracing is enabled on the mesh, the skin cache will still be used for Ray Tracing updates"。
  - 后果：小兵被**强制**拉进 GPU skin cache，每帧多一份蒙皮，且动态网格的光追加速结构**每帧都要重建**（姿势一直在变，无法像静态几何那样只建一次）。实测开/关这一项就是"卡出屎"与流畅的分界。
  - 组件级 `bTroopVisibleInRayTracing` 只控制"实例进不进光追场景"，**不解除上述强制**；关它帧率会稳，但 skin cache 仍是绿。两者独立，**根治只靠资产级这一个**（已验证：资产关掉后组件勾回来依然红）。
  - 验证用 `r.SkinCache.Visualize Overview`：**绿=在用 skin cache，红=没在用，蓝=在重算切线**（颜色定义见引擎 `BaseEngine.ini`）。
- **诊断**：`[Pure] GetOnScreenTroopMeshCount`（本队屏内小兵数）、`[Callable] GatherOnScreenTroopLODCounts`（返回网格 LOD 级数 + 屏内按级分布）；控制台 `DumpTroopStats`（打一次）、`TroopScreenDebug`（屏幕常驻显示开关，不打 log）。**屏外数量即纯白开销**，是降负载时第一优先要消的部分。
  - ⚠️ 屏内判定用**固定 50ms 时间窗**比对 `GetLastRenderTime()`，**不要用 `WasRecentlyRendered`**——它的窗口是 `max(容差, 上一帧时长)`，帧率越低窗口越宽，卡顿时会把几帧前还在屏幕里的也算成屏内，数字完全失真（曾因此报出"屏内=81/全场=87"的假数据）。

### 断粮（补给线断绝）——当前规则（2026-09-18 新增）
> 上一节标题里的"非我本次新增"指**接手基线**；本小节是新增的**常驻规则**，单列以免误导。

- **两个概念别混**（排查时最容易搞错的一对）：
  - **粮尽** = `Stockpile[Food] == 0`。由 `ConsumeUpkeep()` 处理（缺口按比例饿死；完全无粮按 `FamineStarveRate`）。**早已存在**。军队头顶条（军粮条）画的就是它。
  - **断粮** = 补给线被切断（`bSupplied == false`）。由 `IsUnitSupplied` 沿己方涂色链 BFS 连回母城判定。**本轮起才有后果**。头顶条上看不出来（部队自带粮可能还是满的），靠 `IsStarving()` + HUD 红标"断粮"表现。
- **断粮的后果**（对标三国志14"下回合起：混乱 + 兵力下降"）：
  - **降攻**：`GetAttackPower() × StarveAttackMultiplier`（默认 0.5）。判据是**实时** `IsStarving()`——战斗在小回合结算，等大回合才降攻等于白挨打。
  - **减员**：`ApplyStarvation()` 每大回合按 `StarveTroopLossRate`（默认 0.05）饿散，至少 1 兵，走 `OnTroopsSilentlyLost` + `SetTroops`（非战斗减员，不播死亡动画）。
  - 两条**独立、可叠加**（同时粮尽 + 断粮约 10%/回合）。各由一个 `EditAnywhere` 属性控制，设 0 / 1 可单独关掉。
- **`OnNewTurn` 的顺序是契约，不要随手调整**：`CheckSupply()` → `ApplyStarvation()` → `ConsumeUpkeep()`。
  `CheckSupply()` 必须排在 `ApplyStarvation()` **之前**，否则结算读的是旧状态、白送一个回合的宽限。
- **没有"连续断粮回合数"这类新状态（有意）**：只在大回合结算本身就给出"下回合起"。改这里时**不要引入此类计数器而不进 `ResetForReuse` 与状态指纹**——那正是历史上反复踩的坑（每实例状态 + 池复用 + 不进指纹 = 隐身）。
- **进谱**：`EHexActionType::Starved`（切断 / 每回合减员）、`Supplied`（恢复）；状态翻转时另对玩家阵营发一条战报（**只发一次**，不刷屏）。
- **HUD**：`UI/HexBillboardRenderer` 在军队头顶条右端外侧画红底"断粮"徽标（`bShowStarveBadge` 可关）。该文件属只读禁区，本轮是用户直接要求才动的。

## 9. 变更日志（已归档）

> 本模块从 Step0（2026-07-16）到 Step18（2026-07-27）的完整落地历史已迁至 `contracts/Army.history.md`，**不在此处保留**，避免本契约无限膨胀、拖累 AI 每次开工的上下文。
> 本契约只描述模块**当前**状态（归属 / 接口 / 规则 / 依赖）；改动请"改写现有描述"，不要在本文追加历史日志。
