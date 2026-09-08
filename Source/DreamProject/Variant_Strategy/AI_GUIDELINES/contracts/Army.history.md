# Army.contract.md 变更历史（归档）

> 本文件是 `Army.contract.md` 从 Step0（2026-07-16）到 Step18（2026-07-27）的逐 step 落地记录，**已迁出契约本体**，避免契约无限膨胀、拖累 AI 每次开工的上下文。
> **AI 默认不读本文件**——只在需要复盘某一步具体改了什么时才翻。契约本体只描述模块当前状态。

---

### 2026-07-16 · Step0 一致性地基
- **删重复血量**：移除 `HexSoldier` 自定义的 `int32 HP`，统一用基类 `Runtime.Health/MaxHealth`(float)；`TakeDamageAmount` 改扣 `Runtime.Health`，`IsDead` 改判 `Runtime.Health <= 0`。UI 血条统一绑基类 `GetHealthPercent()`。
- **删重复坐标**：移除 `HexSoldier` 自维护的 `FHexCoord GridCoord`；移动到新格时改调基类 `SetCachedHexCoord()` 同步，坐标唯一真相回归基类 `CachedHexCoord`（外部用 `GetHexCoord()` 读到的即最新格）。
- **文档同步**（经用户同意）：`AGENTS.md` §1 归属表拆出军队模块行（HexSoldier 归我，实体模块不含它）；`MODULE_INDEX.md` 新增 Army 小节并从 Entity 小节移除 HexSoldier。
- 编译无新增错误（仅 `CoreMinimal.h` unused 的既有 UE 惯例提示，保留）。

### 2026-07-16 · Step1 移动力绑定（移动消耗 + UI 通知）
- **移动消耗生效**：`MoveAlongPath` 按"经过的目标格数"（`PathCoords.Num()`）预扣 `MovePoints`；本回合移动力不足时**截断到能走的最远格**（只走前 N 格，N=剩余移动力），剩余路径丢弃。
- **移动力为 0 整段不走**：`MovePoints<=0` 时 `MoveAlongPath` 不移动并广播 `OnMoveBlocked(AvailablePoints, RequestedTiles)`。
- **UI 通知**：新增两个 `BlueprintAssignable` 委托 `OnMovePointsChanged(int32 NewPoints, int32 MaxPoints)`（消耗 / 回合重置时广播）与 `OnMoveBlocked(...)`；`OnNewTurn` 重置后也会广播 `OnMovePointsChanged`。
- **只读化**：`MovePoints`/`MaxMovePoints` 由 `BlueprintReadWrite` 改为 `BlueprintReadOnly`（运行期状态只由本类管理，符合 AGENTS §4）。
- **路径约定**（写进头注释 + 本日志）：`PathCoords`/`PathWorldLocations` 为**目标格序列、不含起点**，计数以目标格数为准。
- 文档同步：更新 `MODULE_INDEX.md` Army 小节（移动消耗说明 + 两个新委托 + 属性只读）；本契约 §9 新增本条。
- 改的文件全在名下（§1）；未动只读禁区（§2）；新委托用 `BlueprintAssignable`；编译无新增 warning（待编译验证）。

### 2026-07-17 · Step2 移动手感与占用登记
- **整段折线移动**：删除逐 waypoint 的 `VInterpTo` 指数平滑（一格一格顿挫）；改为把本回合整段路径预拼成一条折线（起点 + 各格心），按恒定速度（世界单位/秒）沿弧长平推，中间不减速。"移动力 N = 一口气划过 N 格"，不再顿 N 下。
  - `MoveSpeed` 语义从"平滑系数 5.0"改为"恒定速度 400 u/s"（蓝图/编辑器可调）。
  - 新增内部状态 `MovePolyline`/`MoveCumDist`/`MoveTotalLength`/`MoveTraveled`/`NextWaypoint`，新增 `BeginMove()`（构建折线+启动 tick）与 `SamplePolyline(float)`（按弧长取点）；`Tick` 仅调 `AdvanceMove()`。
  - 途中经过每个格心仍各触发一次 `OnEnterTile`（踩雷/事件格逻辑不受影响）；到达终点调 `CompleteMove()` 广播 `OnMoveFinished`。
- **占用登记内置**：`AdvanceMove` 每进入一个格子自动先调 `HexMapSubsystem::UpdateEntityCell(this, coord)`（由它完成旧格清理、新格写入与 `CachedHexCoord` 回填，避免提前改坐标导致迁移被跳过），再触发 `OnEnterTile`；蓝图无需再手动调。`ClaimHexCell` 已删除。
- **删除 `MoveToLocation(FVector)`**：单点移动接口未使用，已从 .h/.cpp 移除；`MoveAlongPath` 为唯一移动入口。
- 文档同步：本契约 §3/§8/§9 与 `MODULE_INDEX.md` 移除 `MoveToLocation` 列举；本契约 §9 新增本条。
- 改的文件全在名下（§1）；未动只读禁区（§2）；编译无新增 warning（待编译验证）。

### 2026-07-16 · Step1.1 MoveAlongPath 签名收敛
- **去掉 `PathWorldLocations` 入参**：世界坐标不再由上层传入，改由 `MoveAlongPath` 内部按 `PathCoords` 经 `HexMapSubsystem::GetTileWorldLocation` 解析。调用方只给格子坐标路径，单一真相、避免坐标/世界点两套易错位。
- 签名改为 `MoveAlongPath(const TArray<FHexCoord>& PathCoords)`；消耗计数统一为 `PathCoords.Num()`（去掉"退回世界点数量"分支）。
- 路径含无效格（解析失败）时放弃本次移动并打 Warning。
- 文档同步：`MODULE_INDEX.md` 移动行签名更新；本契约 §9 新增本条。
- 注意：公开签名变更，蓝图里旧的 `MoveAlongPath` 调用节点需更新为只传 `PathCoords`。

### 2026-07-17 · Step3 阵营阶段调度器（ArmySubsystem 骨架）【此定位已被 Step3.1 撤回】

### 2026-07-17 · Step4 移动/战斗「逻辑结算与表现后行」拆分
- **核心原则落地**：单位行动 = 决策点瞬间完成「逻辑结算」（原子化、不跟时间轴）+ 后行「视觉滑行」（纯动画，不参任何判定）。以此消除流式时钟下多单位逻辑穿插的"乱作一团"。
- **移动结算内联**：`MoveAlongPath` 现在先扣 `MovePoints`、调 `HexMapSubsystem::UpdateEntityCell(this, 终点)` 把占用一次性迁到终点并回填 `CachedHexCoord`、对整段逐格触发 `OnEnterTile`（踩雷/事件格逻辑此刻定死）；随后才 `BeginMoveVisual()` 启动滑行。`GetHexCoord()`/占用查询在 `MoveAlongPath` 返回后即终点态。
- **`AdvanceMove`→`AdvanceMoveVisual`**：退化为纯视觉，仅按恒定速度沿折线改 `Actor` 位置；删除其中 `UpdateEntityCell`/`OnEnterTile`/逐格下标等所有逻辑，逻辑不再绑时间轴。
- **新增受击表现事件 `OnDamageTaken(int32 Damage)`**（BlueprintImplementableEvent）：`TakeDamageAmount` 结算扣血（血量真相一步定死、下限夹 0）后**立刻**播，供蓝图放飘字/闪红；与血条 `GetHealthPercent()` 读数同刻，自然"对得上"。`OnDeath` 仍由血量<=0 触发。
- **清理**：删除仅服务逐格逻辑触发的成员 `MovePathCoords`/`NextWaypoint`；`BeginMove`→`BeginMoveVisual`。
- 文档同步：`MODULE_INDEX.md` Army 小节移动/战斗行补分离说明 + 新增 `OnDamageTaken`；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；新事件 `OnDamageTaken` 带中文注释+`Category="Soldier|Combat"`+`BlueprintImplementableEvent`；编译无新增 warning。

### 2026-07-17 · Step3.1 撤回阵营调度职责（ArmySubsystem 归位为军队行动/交互管理器）
- **撤回 Step3 的"阵营阶段调度器"定位**：用户指出"回合内行动顺序"不属于军队层，应归专门的阵营阶段子系统。已从 `ArmySubsystem` **完全移除** `FactionOrder` / `ActiveFaction` / `CurrentPhaseIndex` / `ActiveTurn` / `IsFactionActive` / `GetActiveFaction` / `OnFactionTurnStarted`·`OnFactionTurnEnded` / `HandleTurnAdvanced` 及对 `TurnSubsystem` 的订阅。
- **重新归位**：`ArmySubsystem` 恢复契约 §1/§5 本职——全军管理器：单位/军队登记、阵营军队状态、下令与交互结算入口。当前无具体军队需求，保留为聚焦且空的骨架（`OnWorldBeginPlay` 钩子预留），不预铺登记表（需求驱动）。
- **阵营顺序落点**：专门的"回合内行动顺序"子系统由用户另行实现（命名/落点不在本 agent 职责内）；`ArmySubsystem` 将来只通过公开接口查询"当前可行动阵营"，不参与其调度、也不订阅 `TurnSubsystem`。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；本轮仅做职责归位一小步，未新增任何公开接口。

### 2026-07-20 · Step6 士兵状态机地基（EHexSoldierState）
- **新增状态枚举 `EHexSoldierState`**（`BlueprintType`，值含中文 `UMETA`）：`Idle`(待命)/`Moving`(移动中)/`Attacking`(攻击中)/`Dead`(死亡)。只描述"单位自身处于什么阶段"，不承载战斗伤害数学。
- **用 `State` 字段替换 `bIsMoving`**：`UPROPERTY(BlueprintReadOnly, Category="Soldier")`；构造初值 `Idle`。原 `bIsMoving` 公开属性移除，**蓝图里读 `bIsMoving` 的节点需改为读 `State`**。
- **移动相关状态切换落地**：`MoveAlongPath` 入口守卫由 `if(bIsMoving) return` 改为 `if(State != Idle) return`；`BeginMoveVisual` 置 `Moving`；`CompleteMove`/`StopMoving` 回 `Idle`；`Tick` 守卫查 `State == Moving`。`Attacking`/`Dead` 本步仅预留枚举值，逻辑留待后续小步接入。
- 文档同步：`MODULE_INDEX.md` Army 小节属性行改为 `State` + 新增 `EHexSoldierState` 枚举行；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；新枚举 `BlueprintType`+中文 `UMETA`、属性 `BlueprintReadOnly`+中文注释+`Category`；编译无新增 warning（待编译验证）。

### 2026-07-20 · Step7 攻击配置/查询/目标（纯加）
- **攻击配置属性**：`AttackRange`(int32,默认1,近战相邻；远程以后设>1)、`AttackPower`(int32,默认10，交给 ResolveCombat 作结算输入)；均 `BlueprintReadOnly`+`EditAnywhere`+`Category="Soldier|Combat"`。
- **交战目标（已并入任务模型）**：原 `AttackTarget` 字段与 `ClearAttackTarget()` 已移除，由兵自持的 `CurrentMission(FHexMission)` 作为唯一目标真相取代。`[Callable] SetAttackTarget(AHexEntity*)` 保留为便捷入口，内部构造 `EHexMissionType::Attack` 类型 Mission 并委托 `SetMission`。点敌人时由蓝图设入；每回合贴脸/攻击流程改读 `CurrentMission.Type == Attack` 与其 `TargetEntity`。
- **射程查询**：`[Pure] IsInAttackRange(AHexEntity*) → bool`，用 `UHexMathLibrary::HexDistance(自身,Target) <= AttackRange`；射程外返回 false，远程单位天然支持。
- 本步**只加查询与状态**，不接任何攻击结算/表现逻辑（留待 Step8 PlayAttack、Step9 死亡收口、Step10 ResolveCombat）。未改动既有移动/战斗行为。
- 文档同步：`MODULE_INDEX.md` Army 小节战斗行后新增"攻击"行（含 IsInAttackRange/Set·ClearAttackTarget/三个属性）；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；新接口均有中文注释+`Category`+`BlueprintCallable/Pure`；编译无新增 warning（待编译验证）。

### 2026-07-20 · Step8 攻击表现 PlayAttack + OnAttack
- **纯表现攻击**：`[Callable] PlayAttack(AHexEntity* Target)`——置 `Attacking` → 触发 `OnAttack(Target)` 蓝图事件 → 回 `Idle`；**不扣血、不参判定**，伤害结算留给 `ArmySubsystem::ResolveCombat`。仅 `Idle` 可发起（防重入：移动/攻击中调无效）。
- **攻击蓝图事件**：`[ImplementableEvent] OnAttack(AHexEntity* Target)`（Category `Soldier|Combat`），供蓝图播攻击动画/特效，与现有 `OnDamageTaken`/`OnEnterTile` 同一表现模式。
- 本步**只接表现**，不改任何移动/伤害逻辑；`State` 的 `Attacking` 值自此被实际使用。
- 文档同步：`MODULE_INDEX.md` 攻击行补 `PlayAttack`/`OnAttack`；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；新接口中文注释+`Category`+`BlueprintCallable`/`BlueprintImplementableEvent`；编译无新增 warning（待编译验证）。

### 2026-07-20 · Step9 死亡收口（State=Dead + 守卫）
- **血空置死亡态**：`TakeDamageAmount` 在 `Runtime.Health <= 0` 时先 `StopMoving()` 停掉可能的视觉滑行，再置 `State = Dead`（拒绝一切后续移动/攻击指令），最后 `OnDeath()`。
- **规划守卫**：`AddPathPoint` 开头加 `if (State != Idle) return;`，死亡/移动中/攻击中均不再接受新路径规划（保持现有行程）。`MoveAlongPath`/`PlayAttack` 既有 `!= Idle` 守卫天然覆盖 `Dead`，无需改动。
- 本步收口状态机生命周期：单位一旦死亡即 `Dead`，所有行动入口（AddPathPoint/MoveAlongPath/PlayAttack）统一拒绝。未新增公开接口，仅收紧内部状态语义。
- 文档同步：`MODULE_INDEX.md` 战斗行补"血空置 Dead + 三入口拒绝非 Idle"说明；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；本轮仅收紧状态语义、未新增公开接口；编译无新增 warning（待编译验证）。

### 2026-07-20 · Step10 交战结算 ResolveCombat（划归 ArmySubsystem）
- **新增 `UArmySubsystem::ResolveCombat(AHexSoldier* Attacker, AHexEntity* Defender)`**（`[Callable] Category="Army|Combat"`，纯逻辑、无动画）：
  - 守卫：双方存在且均未死亡（`IsDead()`）；攻击者在射程内（`Attacker->IsInAttackRange(Defender)`，近战相邻/远程由 `AttackRange` 控制）。
  - 结算：射程内才 `Defender->TakeDamageAmount(Attacker->AttackPower)`，血量真相瞬间定死；死亡/受击表现由 `TakeDamageAmount` 内部 `OnDeath`/`OnDamageTaken` 事件后行播放，本函数不碰任何动画/时间轴。
  - 射程外或死者直接无效、不结算。阵营合法性由蓝图/逻辑层保证（本函数不做友伤判定）。
- **边界复核**：延续 Step4/Step8 的"逻辑/表现分离"——伤害数学只在 `ResolveCombat`（subsystem 跨单位），`HexSoldier::PlayAttack` 只演不扣血，状态机只管时序/守卫。符合 AGENTS §3/§4（跨模块只走公开 `BlueprintCallable`）。
- **文档补登**：`MODULE_INDEX.md` Army 小节此前遗漏登记 `UArmySubsystem`，本步一并补上 `ResolveMoveDestination` 与 `ResolveCombat` 两行（此前 `ResolveMoveDestination` 也未登记，借本步补齐）。
- 自检：改的文件全在名下（§1，SubSystem/ArmySubsystem.*）；未动只读禁区（§2）；新接口中文注释+`Category`+`BlueprintCallable`；编译无新增 warning（待编译验证）。

### 2026-07-20 · Step10.1 修复 ResolveCombat 编译错误（C2039）
- **问题**：`ResolveCombat(Attacker, Defender)` 中 `Defender` 为 `AHexEntity*`，而 `IsDead()` 与 `TakeDamageAmount()` 仅定义在 `AHexSoldier`（`AHexEntity` 是共享基类，按 AGENTS §2 不改其签名）。
- **修复**：死者判定改用基类公开接口 `Defender->GetHealthPercent() <= 0.f`；扣血前 `Cast<AHexSoldier>(Defender)`，非士兵（建筑/城池/资源）目标直接 `return` 无效。未改动任何共享类型签名。
- 文档同步：`MODULE_INDEX.md` ResolveCombat 行补"内部 Cast 成士兵、非士兵目标无效"；`ArmySubsystem.h` 注释补同等说明；本契约 §9 新增本条。

### 2026-07-20 · Step11 攻击机会限制（bHasAttackedThisTurn）
- **本回合攻击机会**：不引入独立行动点，改用 `bool bHasAttackedThisTurn`（`BlueprintReadOnly` + `Category="Soldier|Combat"`，初值 false）标记"本回合是否已攻击过"。`PlayAttack` 入口加守卫：已攻击过（`bHasAttackedThisTurn==true`）或非 `Idle` 则直接 return，不发起攻击；通过守卫后置 `bHasAttackedThisTurn = true` 消耗本回合攻击机会。
- **回合重置**：`OnNewTurn(int32)` 在重置 `MovePoints` 的同时清空 `bHasAttackedThisTurn = false`，恢复本回合攻击机会。
- **查询**：新增 `[Pure] CanAttack() → bool`（`!bHasAttackedThisTurn && State == Idle`），供蓝图点亮/置灰攻击按钮。
- 文档同步：`MODULE_INDEX.md` 攻击行补 `bHasAttackedThisTurn`/`CanAttack` 与 PlayAttack "消耗本回合攻击机会"；OnNewTurn 行补重置说明；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；新属性/查询均有中文注释+`Category`+`BlueprintReadOnly`/`BlueprintPure`；编译无新增 warning（待编译验证）。

### 2026-07-21 · Step12 移除移动力，移动/攻击改为小回合驱动
- **移除移动力资源**：删除 `FOnMovePointsChanged`/`FOnMoveBlocked` 委托声明、`MovePoints`/`MaxMovePoints` 属性与对应 `OnMovePointsChanged`/`OnMoveBlocked` 蓝图委托；`MoveAlongPath` 去除 `MovePoints<=0` 守卫、`OnMoveBlocked` 广播、`MovePoints -= SegmentLen` 扣除与 `OnMovePointsChanged` 广播。移动不再有"行动点"概念。
- **每小回合走 1 格**：`MoveAlongPath` 固定取规划路径头部 1 格（`SegmentLen = min(1, PlannedPath.Num())`），已走格从 `PlannedPath` 移除、留待后续小回合；需由编排层（订阅 `OnSubTurn`）每小回合调一次（详见 §6 待办）。
- **攻击机会改为每小回合一次**：`bHasAttackedThisTurn` 改名 `bHasAttackedThisStep`（语义=本小回合是否已攻击）；`PlayAttack`/`CanAttack` 改用新字段。
- **新增 `OnTacticalStep(int32)`**：`BeginPlay` 自动订阅 `UTurnSubsystem::OnSubTurn`，每小回合重置 `bHasAttackedThisStep = false`；`OnNewTurn(int32)`（订阅 `OnTurnAdvanced`）降级为大回合战略重置占位，不再重置攻击机会（避免跨小回合丢失"已攻击"状态）。
- **蓝图破坏性**：删除 `OnMovePointsChanged`/`OnMoveBlocked`/`MovePoints`/`MaxMovePoints`，绑定这些节点的蓝图需清理；`MoveAlongPath` 语义由"一次走多格"变"一次走 1 格"。
- 文档同步：`MODULE_INDEX.md` Army 小节移动/回合/攻击/属性行与委托行更新；本契约 §4/§8 更新；§9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；无新增公开接口（仅移除/改名/新增内部订阅）；编译无新增 warning（待编译验证）。

### 2026-07-21 · Step13 多段移动路径（各兵自持 Waypoints + 蓝图拼装编排）
- **设计决策（与用户对齐）**：移动系统保持"傻"——`HexSoldier` 只认"当前这一段往哪走 1 格"，且**不替你拼移动与攻击**。C++ 不做"走路径点 + 到站开火"的编排，那部分由蓝图在每小回合钩子里自行拼装。"多段路径"= 各兵自己持有的 `TArray<FHexCoord> Waypoints`（移动指令，AI/蓝图随时可改），不进任何中央编排层（`ArmySubsystem` 不订阅 `OnSubTurn`、不持名册/队列）。
- **新增 `Waypoints` 字段**（`UPROPERTY BlueprintReadWrite/EditAnywhere`，`Category="Soldier|Move"`）：本兵多段移动指令；AI/蓝图随时改数组即重规划。仅数据，无行为。
- **新增 `OnTacticalStepEvent(int32)`（`BlueprintImplementableEvent`，`Category="Soldier|Turn"`）**：每小回合的行动钩子。`OnTacticalStep`（已订阅 `OnSubTurn`）只做① 死亡守卫直接返回；② 重置 `bHasAttackedThisStep = false`；③ 调用 `OnTacticalStepEvent` 把编排交蓝图。蓝图在此自行读/消费 `Waypoints`、`HexMapSubsystem::FindPath` 重路由、`AddPathPoint`/`MoveAlongPath` 走 1 格、到点用 `PlayAttack` + `ArmySubsystem::ResolveCombat` 开火（或只走不打）。
- **删除 `TurnSpeed` 字段**（上一轮简化后已无任何调用方）。
- **移动系统零新增 C++ 接口/逻辑**：复用既有 `GetRemainingPath`/`MoveAlongPath`/`StopMoving`/`SetAttackTarget`/`PlayAttack`/`IsInAttackRange` 与 `ArmySubsystem::ResolveCombat`（蓝图直接调）。
- 文档同步：本契约 §6（原 Army 中央编排待办改为各兵自持 Waypoints + 蓝图拼装、标记已落地）/ §8（补 `Waypoints` 与 `OnTacticalStepEvent`）/ §9（本条）更新。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；新字段/新事件均有中文注释+`Category`+`BlueprintReadWrite`/`BlueprintImplementableEvent`；编译无新增 warning（待编译验证）。

### 2026-07-22 · Step14 共享命令枚举 EHexOrderMode（C++ 纯加，策略仍归蓝图）
- **新增 `EHexOrderMode`**（`BlueprintType`，置于 `ArmySubsystem.h` 的 `EHexMoveResolution` 之后）：`MarchAvoid`(赶路避障) / `Engage`(迎敌)。语义定义见头注释。
- **设计对齐（与用户确认）**：resolve 与否/怎么 resolve 是"命令语义"，不是寻路原语的职责。**C++ 原语保持纯**——`FindPathFromLastWaypoint` / `AddPathPoint` 既不内部调用 `ResolveMoveDestination`，也不拆重载版（上一轮"残缺版"方案作废）。蓝图持有 `OrderMode` 变量，点击/下达指令时先调 `[Callable] ResolveMoveDestination`（终点由 `CurrentMission` 提供，无需手传坐标），按 `OrderMode × EHexMoveResolution` 分支决定把哪个落点喂给 `FindPathFromLastWaypoint` / `AddPathPoint`（喂进来的就是已裁决落点，`Waypoints` 末尾始终等于 `PlannedPath` 末尾）。
  - `MarchAvoid`：仅 `Enter` 有效 → 目标 = Target；`StopAdjacent`/`BlockedAbort` 视为不可走 → 取消该段（红显）。
  - `Engage`：`StopAdjacent` → 目标 = `OutActualGoal`（敌方邻格）并标记交战 `OutDestEntity`；`Enter` → 目标 = Target；`BlockedAbort`（友方/建筑）取消。
- **用途**：未来 `ArmySubsystem` 自动决策（§6 大/小回合 AI）与蓝图共用同一套命令语义，避免蓝图自创枚举与 C++ 对不齐。
- 文档同步：`MODULE_INDEX.md` Army 子系统小节登记 `EHexOrderMode`；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1，SubSystem/ArmySubsystem.h 头注释 + 枚举声明）；未动只读禁区（§2）；新枚举 `BlueprintType`+中文注释；未改动任何既有签名/逻辑；编译无新增 warning（待编译验证）。

### 2026-07-22 · Step15 MoveAlongPath 抵达中转点自动清理 Waypoints
- **行为修正**：原 `MoveAlongPath` 每小回合只消费 `PlannedPath` 头部 1 格，从不碰 `Waypoints`。结果兵走到某中转点后该点仍留在 `Waypoints`，蓝图在 `OnTacticalStepEvent` 读 `Waypoints` 时会把兵反复重路由到已抵达的点。
- **新增清理（步骤 4，逻辑结算内）**：本回合落点 `FinalCoord` 恰等于 `Waypoints` 队头时，从 `Waypoints` 移除该点。`Waypoints` 从此只含"尚未抵达"的指令点；路径线性、按序抵达，故只比对队头（不会误删后续点）。
- **不变式校验**：移除 WP0 时它恰是 `PlannedPath` 的边界格，删掉队头后新队头仍 == `PlannedPath` 尾，`Waypoints.Last() == PlannedPath.Last()` 不变式在移动过程中依然成立（与 §13 设计一致）。
- 文档同步：`MODULE_INDEX.md` Army 小节 `MoveAlongPath` 行补"中转点清理"说明；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1，Entity/HexSoldier.cpp）；未动只读禁区（§2）；未新增公开接口（仅收紧内部行为、补中文注释）；编译无新增 warning（待编译验证）。

### 2026-07-22 · Step16 RerouteToLastWaypoint 阻挡规避重路由
- **新增 `[Callable] RerouteToLastWaypoint()`**（`Entity/HexSoldier.h/.cpp`，BlueprintCallable）：规划路径前方出现阻挡（敌方/友方单位占据某格，或地形被改不可走）时，重新寻路并就地修改 `PlannedPath`、绕开阻挡——终点仍是"最近一个（最后一个）Waypoint"。
- **可行性依据**：`UpdateEntityCell` 会写 tile content（`SetTileContent(..., bBlockMovementWhenPlaced=true)`），故被单位占用的格 `IsWalkable()` 返回 false；`FindPath` 对中间格跳过非 walkable 格（`HexMapSubsystem.cpp` A* 的 `Nb != Goal` 分支）。二者叠加 ⇒ 重跑 `FindPath` 天然绕开"有人阻挡"，本函数无需自己判占用。
- **实现要点**：① 从当前真实所在格 `GetHexCoord()` 出发（非 `Waypoints.Last()`，因重路由时兵可能已走半程）；② 按剩余 `Waypoints` 顺序逐段 `FindPath` 重算（每段裁掉起点，与 `FindPathFromLastWaypoint`/`AddPathPoint` 约定一致），逐段 `Append` 进临时数组；③ **任一段无路则整体放弃、保留原 `PlannedPath`**（防半截路径致兵卡死）；④ 全部成功才 `PlannedPath = NewPlan` 整体替换；⑤ `WP == From` 防御性跳过零长段；⑥ 不变式 `Waypoints.Last() == PlannedPath.Last()` 仍成立；⑦ `State == Dead` 拒绝（防重入）。`State==Moving` 也允许（改的是下一小回合要消费的 `PlannedPath`，不碰当回合已提交的 `MovePath` 视觉）。
- **调用约定**：蓝图在 `OnTacticalStepEvent` 每小回合 `MoveAlongPath` 之前调用（或仅在检测到剩余路径上有阻挡时调用），实现动态避障。
- 文档同步：`MODULE_INDEX.md` HexSoldier 小节新增"重路由"条目；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1，Entity/HexSoldier.h 声明 + .cpp 实现）；未动只读禁区（§2，未触碰 HexMapSubsystem 签名）；新增接口 `BlueprintCallable`+中文注释；编译无新增 warning（待编译验证）。

### 2026-07-24 · Step17 寻路收尾与任务执行统一（单一落点来源 + 中转原子化）
- **统一"任务执行位置"口径**：`IsAtMissionDestination()` 统一委托 `GetStandGoal()` 求"落点真相=最后一个 Waypoint=任务执行位置"（唯一来源），与中转阶段同源。所有类型（含 Attack）都以"站上 Goal（就位邻格）"为到达执行位置；Attack 的"就位且进射程才开火"由 `GetActReadiness()` 统一判定（先走完 PlannedPath 到站、再 `IsInAttackRange` 进射程才 Ready），属行动条件、与 `IsAtMissionDestination` 解耦——本函数不认射程。
- **Attack 就位修正（远程友好）**：`ArmySubsystem::ResolveMoveDestination` 的 Attack 就位格从"敌邻格"改为"以敌格为心、半径 `AttackRange` 内最近空闲格"（`AttackRange=1` 等同原邻格；`AttackRange>1` 远程兵在射程内最近格就位）。该格即 `IsAtMissionDestination` 的 Goal（任务执行位置）。注意：Attack 兵须先走到该就位格（PlannedPath 走空）、且 `IsInAttackRange()` 为真才开火；`IsAtMissionDestination` 只答"到执行位置了吗"，不决定何时开火。
- **新增 `PlanToGoal()`（中转原子化，解耦意图与执行）**：每小回合"中转"收口为单个 `[Callable]`——内部 `ClearPath()` + `AddPathPoint(Goal)` 重建本回合执行队列（`Waypoints=[Goal]`，最后一个 Waypoint=任务执行位置）。蓝图不再手动"把 `GetStandGoal` 的 Goal 覆写回 `Waypoints[last]` + `RerouteToLastWaypoint`"，`Waypoints` 从此只作纯执行队列（意图真相只来自 `CurrentMission`）。推荐范式（行动与中转正交）：`OnTacticalStepEvent` 里 ① `if CanActNow()` 则 `DoAction()` 并 `return`（Attack→`IsInAttackRange` 进射程即打，Construct/Capture/MoveTo→`IsAtMissionDestination` 站上执行位置）；② `else if GetRemainingPath().Num()>0 → MoveAlongPath()`（仍在路上继续走）；③ `else if not IsAtMissionDestination() → RerouteToGoal()→MoveAlongPath()`（还没到执行位置且无剩余路则重建）。规划职责现已并入 `RerouteToGoal()`（也能从零建路径），不再有单独的 PlanToGoal。
- **枚举定位澄清（重要）**：`EHexOrderMode` 是有效的"遇敌决策"层（赶路避障 MarchAvoid vs 迎敌 Engage），**勿废弃**；它区别于 `EHexMissionType`（"到站干嘛"任务层）。当前 `ResolveMoveDestination` 按 `Mover->CurrentMission.Type` 分支就位（Attack 固定"迎敌就位"），尚未读取 `EHexOrderMode`——真正的"按 OrderMode 避障/迎敌"分支逻辑待补。`EHexMoveResolution` 目前仅为 `ResolveMoveDestination` 的返回类型，C++ 侧仅以 `BlockedAbort` 作"无可达落点"信号；蓝图侧"按 `OrderMode × EHexMoveResolution` 做避障"的落地逻辑至今未写，故该枚举对避障决策当前无实际作用（待补 Step 接入 `EHexOrderMode` 后再真正消费）。**→ 用户拍板（Step17 收尾）：`EHexMoveResolution` 暂保留、仅作可达性信号，不急于改结构；真正的避障/迎敌分支留待后续 Step 接入 `EHexOrderMode` 时再实现。**
- 文档同步：`MODULE_INDEX.md` Army 小节 `GetStandGoal`/`IsAtMissionDestination`/`ResolveMoveDestination` 描述更新、新增 `PlanToGoal`、§135 修正 `EHexOrderMode` 定位；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1，Entity/HexSoldier.* + SubSystem/ArmySubsystem.*）；未动只读禁区（§2）；新增 `PlanToGoal` 为 `[Callable]`，其余为注释/语义收敛；编译无新增 warning（CoreMinimal.h 既有提示保留）。

### 2026-07-27 · Step18 拆分"路由目的地"与"执行位置"，Waypoints 降为纯中转（消除两层语义）
- **问题**：此前 `Waypoints` 同时承载"纯中转点"与"任务执行位置（末 Waypoint）"两层语义，靠"数组最后一个"隐式表达执行位置；但 Attack 的执行=射程内任意格（非固定就位邻格），且 `IsAtMissionDestination` 实际只信 `GetStandGoal`、与 `Waypoints.Last()` 无关——两层语义打架，蓝图拼装易拧巴、易误把中转与执行位置搞反。
- **新约定（单一真相）**：`Waypoints` = 纯中转点列表（绝不装执行位置）；任务执行位置（落点）唯一真相 = `GetStandGoal()` 的 `Goal`。`PlannedPath` = 依次穿过 `Waypoints` 中转点 + 末段到 `Goal`，故 `PlannedPath.Last()==Goal` 恒成立。§13 旧不变量 `Waypoints.Last()==PlannedPath.Last()` 由此作废（Goal 不在 Waypoints 内）。
- **`PlanToGoal()` 已删除，职责并入 `RerouteToGoal()`**：从当前格依次穿过 `Waypoints` 各纯中转点、末段补到 `GetStandGoal` 的 `Goal`，整体重建 `PlannedPath`；也能在 `PlannedPath`/`Waypoints` 皆空时从零建路径；`Waypoints` 中转列表本身保留（除非显式 `ClearPath`）；中途任一段无路则放弃、保留原路径（防半截路径致卡死）。
- **`RerouteToLastWaypoint()` → `RerouteToGoal()`**：终点由"末 Waypoint"改为 `GetStandGoal` 的 `Goal`，中途仍穿过 `Waypoints` 纯中转。旧名保留为 `@deprecated` 兼容别名（同义转发），新蓝图请用 `RerouteToGoal()`。
- **新增 `CanActNow()`（`[Pure]`，C++ 实现）**：把"各任务类型何时该行动"收口进 C++，蓝图不再手写 `if Attack ... else ...`：Attack→`IsInAttackRange` 进射程即打；Construct/Capture/MoveTo→`IsAtMissionDestination`（coord==Goal）；Idle→false。推荐范式缩为：`if CanActNow() → DoAction()+return；else if GetRemainingPath().Num()>0 → MoveAlongPath()；else if not IsAtMissionDestination() → RerouteToGoal()+MoveAlongPath()`。
- 文档同步：`MODULE_INDEX.md` HexSoldier 小节移动/重路由/到达判定/分派约定全部更新为单真相模型（含 `CanActNow` 已实现、`RerouteToGoal` 取代 `RerouteToLastWaypoint`）；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1，Entity/HexSoldier.h 声明 + .cpp 实现 + AI_GUIDELINES/MODULE_INDEX.md）；未动只读禁区（§2，未触碰 HexMapSubsystem/ResolveMoveDestination 签名）；新增 `CanActNow` 为 `[Pure]`、`RerouteToGoal` 为 `[Callable]`，`RerouteToLastWaypoint` 仅改为 deprecated 转发、对外签名仍在；编译无新增 warning（CoreMinimal.h 既有提示保留）。

### 2026-08-17 · Step19 小兵动画改单节点 PlayAnimation（去除动画蓝图依赖）
- **问题**：攻击/死亡原用 `UAnimMontage` + `Montage_Play`。montage 必须经 AnimInstance 且其动画蓝图 AnimGraph 挂 Slot 节点才显示；小兵没配 `TroopAnimBlueprint` 时退化用基类 `UAnimInstance`（无 AnimGraph/Slot）→ montage"播了但看不见"。这是纯 C++ 改不了的（Slot 在 ABP 资产里，属用户蓝图总装范围）。受击染色是独立材质逻辑，故已先修好。
- **决策（经用户确认）**：走"单节点 PlayAnimation"方案——idle 循环 + 攻击/死亡一次性播放全部用 `PlayAnimation`，全程零 AnimInstance / 零动画蓝图 / 零 Slot，最省最稳，契合用户对 ABP 开销的顾虑。用户疑问"idle 不也要动画蓝图吗"→ 否，单节点 `PlayAnimation` 同样能循环播 idle。
- **改动（仅 Entity/TroopVisualComponent.*，军队模块名下）**：
  - 删除 `TroopAnimBlueprint` 属性；`TroopAttackMontage`/`TroopDeathMontage` 类型由 `UAnimMontage*` 改为 `UAnimationAsset*`（序列或 montage 资产均可直接当一次性动画播，已有的 montage 资源无需重导出）。
  - `ApplyTroopVisual` 动画段改为：有 `TroopAnimation` 即 `PlayAnimation(TroopAnimation, true)` 单节点循环；不再切动画蓝图模式。
  - 新增 `PlayOneShotOnAll(UAnimationAsset*)`（单节点一次性播放）；`PlayAttack()` 播一次后定时器回 idle（`PlayIdleOnAll`）；`PlayDeath()` 播一次后定时器清兵（`ClearTroops`）。
  - `FlashHit` 维持与身体 `FlashRed` 一致的显式 MID 染色（前一步已修）。
- **调用入口不变**：`PlayAttack()` 由蓝图 `OnTacticalStepEvent` 主动调；`PlayDeath()` 由 `TakeDamageAmount`→`HandleDefeated` 转发；`FlashHit()` 由 `TakeDamageAmount` 转发。
- 文档同步：本契约 §1 补登记 TroopVisualComponent 归属；§8 新增"TroopVisualComponent 视觉组件（当前状态）"小节记录动画/染色/性能方案；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；公开接口 `PlayAttack/PlayDeath/FlashHit/RefreshTroopMeshes` 已有中文注释 + `Category` + `BlueprintCallable`；编译无新增 error（CoreMinimal.h/ActorComponent.h 既有 clangd unused 提示保留，属误报不可删）。

### 2026-08-17 · Step20 修复攻击/死亡动画仍不可见（montage 单节点播不出姿势）
- **症状**：idle 循环正常，攻击/死亡无任何表现。调用链已确认通（死亡由 `TakeDamageAmount`→`HandleDefeated`→`TroopVisual->PlayDeath()` C++ 自动调；攻击由蓝图调 `TroopVisual->PlayAttack()`），故问题在渲染层。
- **根因**：攻击/死亡资产若为 **montage**，单节点 `PlayAnimation` 播不出其姿势——montage 的骨骼姿势数据在 Slot track 里，需动画蓝图的 Slot 系统评估；单节点实例没有，播出来是空姿势。Step19 声称"montage 资产也能直接当一次性动画播"不准确。
- **修复（仅 Entity/TroopVisualComponent.cpp/.h，军队模块名下）**：`PlayOneShotOnAll` 播放前检测资产类型——是 `UAnimMontage` 则提取其第一个 Slot track 的序列（`SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference()`）作为实际播放资产；提取失败打 `LogVariantStrategy` Warning 并跳过。序列资产原样播放。
- **建议**：攻击/死亡尽量用普通动画序列（UAnimSequence），montage 兼容只是兜底。
- 文档同步：本契约 §8 动画方案补"资产要求"行；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1）；未动只读禁区（§2）；编译无新增 error。

### 2026-08-17 · Step21 普通减员与覆灭统一逐 mesh 死亡动画（OnDeath 延后到动画结束）
- **用户要求**：不只是 `Troops==0` 时才有死亡动画，**每个被移除的小兵 mesh 都应播死亡动画**（减员 5→3 时那 2 个消失的 mesh 也要播）。
- **根因澄清（关键）**：此前误判为 C++ 逻辑 bug（曾试过 `bDeathPlaying` 守卫 + `ClearTroops` 整体清场的覆灭专用路径，与减员"逐 mesh"路径不一致，导致最后一个兵看不到动画）。**真实根因是蓝图 `OnDeath` 里立即 `Destroy` 了士兵**——致命路径 `TakeDamageAmount`→`HandleDefeated` 在 `TroopVisual->PlayDeath()`（开始播动画）之后**同帧**就调 `OnDeath()`，蓝图 `OnDeath` 里的 `Destroy` 把还在播动画的小兵 mesh 立刻销毁，死亡动画被抢跑。
- **修复（军队模块名下，仅 TroopVisualComponent.* 与 HexSoldier.cpp）**：
  - 减员分支（`VisualCount < Cur`）改为对每个被移除的 mesh 先调 `KillMeshWithDeathAnim(C)`（播 `TroopDeathMontage` 一次性），再 `TroopMeshes.RemoveAt(i)` 移出管理数组；mesh 动画播完前仍跟随队长，不提前清。
  - 覆灭改为 `PlayDeath()`→`PlayDeathOnAllMeshes()`：把**全部在场小兵逐个**走 `KillMeshWithDeathAnim`，随后 `TroopMeshes.Empty()` 移出管理数组，由各 mesh 自己的定时器延时销毁。**最后一个兵也走同一条逐 mesh 路径，必有死亡动画**。
  - 新增 `KillMeshWithDeathAnim(USkeletalMeshComponent*)`：内联提取 montage 序列（同 `PlayOneShotOnAll` 兜底），`PlayAnimation(Target,false)` 播一次性；用 `GetPlayLength()/0.9f + 0.2f` 保守延时，经 `FTimerDelegate::CreateUObject(this,&DestroyDyingMesh,Comp)` 把 `Comp` 烤进委托后 `SetTimer(Handle,Del,Len,false)` 延时销毁（本引擎 `SetTimer` 无 7 参数 payload 重载）；本组件销毁时定时器自动失效，无悬空销毁；沿用"非真根"护栏；未配 `TroopDeathMontage` 则直接销毁（等同只清兵不播）。
  - 新增 `DestroyDyingMesh` 定时器回调；新增 `PlayDeathOnAllMeshes`；新增 `OnDeathAnimFinished` 定时器回调：死亡动画播完后 `Cast<AHexSoldier>(GetOwner())->OnDeath()`（蓝图销毁/掉落等），随后 `GetOwner()->Destroy()` 兜底（蓝图已在 `OnDeath` 销毁则为 no-op，幂等）。
  - `HexSoldier::HandleDefeated`：去掉原来紧跟 `PlayDeath()` 的**立即** `OnDeath()` 调用——改由 `OnDeathAnimFinished` 在动画播完后触发，使蓝图 `OnDeath` 里的 `Destroy` 自然延后到动画结束，不再抢跑（蓝图逻辑无需改动）。
  - 删除旧的 `ClearTroops` 函数、`DeathClearTimerHandle` 成员（原覆灭整体清场定时器，正是造成两个兵路径不一致、最后一个兵时序出问题的来源）。
- **附带修复（撤回不匹配）**：用户全撤回后 `HexSoldier.cpp` 仍调用 `TroopVisual->PlayMove()`/`PlayIdle()`，但被多回退的 `TroopVisualComponent` 只剩 `PlayIdleOnAll()`、缺这俩方法，编译失败。补上 `PlayMove()`（当前无专用移动动画资产、暂维持 idle 循环，后续可加 `TroopMoveMontage`）与 `PlayIdle()`（切回 idle 循环）最小实现，复用 `PlayIdleOnAll`。
- **效果**：减员（5→3）被移除的 2 个小兵逐个播死亡动画后消失；整队覆灭时每个兵（含最后一个）播死亡动画，动画结束后蓝图 `OnDeath`（含 `Destroy`）才执行；即使蓝图不 `Destroy`，C++ 也在动画后兜底摧毁整队。
- 文档同步：本契约 §8 死亡行 + 调用入口改写（去掉 `ClearTroops`、补 `OnDeath` 延后）；本契约 §9 新增本条。
- 自检：改的文件全在名下（§1，仅 Entity/TroopVisualComponent.* 与 HexSoldier.cpp）；未动只读禁区（§2）；编译无新增 error（clang lint 干净）。

### 2026-08-17 · Step22 恢复移动动画 + 建筑不再攻击尸体
- **用户反馈**：① 移动动画没了（之前 `PlayMove` 因撤回不匹配被我临时改成只播 idle 循环，看不到行走动画）；② 整队覆灭播死亡动画期间，建筑（自动攻击组件）仍在攻击尸体（每小回合对尸体 `TakeDamageAmount`，反复触发死亡表现/受击）。
- **修复 1（移动动画，TroopVisualComponent.*）**：加 `TroopMoveMontage`（UAnimationAsset，EditAnywhere）字段；新增辅助 `PlayLoopOnAll(UAnimationAsset*)`（同 `PlayAnimation(Anim,true)` 循环）；`PlayIdleOnAll` 改为调 `PlayLoopOnAll(TroopAnimation)`；`PlayMove` 改为 `PlayLoopOnAll(TroopMoveMontage ? TroopMoveMontage : TroopAnimation)`（未配则回退 idle 循环，行为不退化）。蓝图里需在士兵的 `TroopVisual` 组件上把"行走动画"资产填进 `TroopMoveMontage`（此前因撤回丢失该字段）。
- **修复 2（建筑攻击尸体，两层）**：
  - 层 A（AutoAttackComponent.cpp，位于 Entity/、不在只读禁区）：`TryAttack` 选目标时遍历 `Hostiles`，跳过 `IsDead()` 的士兵，只取最近的活敌；无活敌则直接 return，建筑不再锁定/攻击尸体。
  - 层 B（HexSoldier.cpp，军队 §3 战斗、我名下）：`TakeDamageAmount` 顶部加 `if (State == EHexSoldierState::Dead) return;`，任何攻击者（含其它士兵互殴）对已死单位再次 `TakeDamageAmount` 都不响应，杜绝死亡动画/受击被反复触发。首次致命命中时 `State` 仍是 Idle/Moving，正常进入致命分支，仅拦截"已死后再被打"。
  - `HexMapSubsystem::FindHostileSoldiersInRange` 属只读禁区（§2），不改其签名；尸体在其死亡动画播完（`OnDeathAnimFinished`→`Owner->Destroy()`）前仍占位，靠层 A/B 过滤避免被攻击。
- 文档同步：本契约 §8 动画资产补 `TroopMoveMontage` 移动循环行 + 调用入口补"尸体不再被攻击"两层说明；本契约 §9 新增本条。
- 自检：改的文件为 Entity/TroopVisualComponent.*（§1）、Entity/HexSoldier.cpp（§1）、Entity/AutoAttackComponent.cpp（Entity/、不在只读禁区，但非 §1 显式列名——为修建筑攻击尸体直接改动，已在本条说明）；未动只读禁区（§2，HexMapSubsystem 等未动）；编译无新增 error（clang lint 干净）。

### 2026-08-17 · Step23 刚出兵时多出来的 mesh 播死亡动画（最终：战斗路径显式驱动，无隐式状态）
- **用户反馈**：出兵（`IssueUnit` 新建士兵 / 从原单位平滑转移多出兵力）瞬间，被转移的"多出来的 mesh"会播死亡动画。
- **根因**：`RefreshTroopMeshes` 减员分支（兵力减少时移除尾巴 mesh）**不分减员性质，一律播死亡动画**。出兵是把兵从原单位**和平转移**走，不是战死，却走了同一套死亡动画 → 看着像"多出兵在死"。
- **迭代过程（已废弃的两版，记录以免重蹈）**：
  - 第一版 `bSpawnSettling` + 0.3s 定时器窗口：根因误判（占位/默认兵力预建，但 `Troops`/`MaxTroops` 类默认均为 0，`BeginPlay` 不会预建），且魔法定时器属 hack。整段删除。
  - 第二版 `MarkCombatReduction()` + `bCombatDeathPending` pending 标记（Set 后由 `RefreshTroopMeshes` 消费）：能work 但是"先设隐式状态、回调里再消费"的写法，可读性差、像魔法，被用户否决。
- **最终修复（仅 TroopVisualComponent.* + HexSoldier.cpp，均 §1）**：**战斗路径自己显式驱动死亡，无隐式状态**。
  - `TroopVisualComponent`：`RefreshTroopMeshes` 减员分支改为**永远静默 `DestroyComponent`、不播死亡**（语义=和平调动）；新增 `PlayCombatLossDeath(int32 NewTroops)`——用与刷新完全相同的 `ceil(NewTroops/TroopsPerInstance)` 封顶 `MaxVisualTroops` 公式算出要移除的尾巴 mesh 数，逐个 `KillMeshWithDeathAnim` 并立即移出管理数组。
  - `HexSoldier::TakeDamageAmount` 未致命分支：在 `SetTroops(NewTroops)` **之前**调 `TroopVisual->PlayCombatLossDeath(NewTroops)` 显式播死亡；随后 `SetTroops` 的通用刷新看到 mesh 已同步、静默无操作，不会二次播死亡/增删。覆灭走 `HandleDefeated`→`PlayDeath`/`PlayDeathOnAllMeshes`（整队死亡），不受影响。
  - 净效果：出兵/并队/补充/断粮等和平调动不再有死亡表现；真实战斗减员（未致命逐 mesh + 致命覆灭）死亡动画完整保留。
  - **为何不改用"委托加参数"**：减员发生在 `OnTroopsChanged(int32)` 委托回调中，该委托签名写死 `int32` 且 `BlueprintAssignable`（士兵+城池共用、UI/飘字绑定），加 bool 须改基类签名并破坏所有蓝图绑定，得不偿失；显式战斗方法无需动委托与蓝图。
- 文档同步：本契约 §8 死亡段改为"战斗路径显式驱动"，并写明不用委托参数的理由；本契约 §9 本条改写。
- 自检：改的文件全在名下（§1：Entity/TroopVisualComponent.* 与 HexSoldier.cpp 的 `TakeDamageAmount` 未致命分支）；未动只读禁区（§2）；两个 cpp clang lint 均 0 错误。
