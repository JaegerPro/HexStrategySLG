# MODULE_INDEX.md — 公开 API 速查（各模块能给什么）

> 只列"对外节点名 + 一句话边界"。原理/细节去读对应 `.h`。
> `[Pure]`=BlueprintPure；`[Callable]`=BlueprintCallable；`[Assignable]`=BlueprintAssignable 委托。
> ⚠️ 只读真相：改别的模块接口先提提案（见 AGENTS.md §3）。

---

## Core（共享，只读！agent 勿改签名）

### AHexGridManager
- `[Callable] GenerateHexGrid(int32 Radius)` / `ClearAll()`
- `[Callable] AddTile(FHexCoord)→int32` / `RemoveTile(FHexCoord)→bool`
- `[Pure] FindTile / Contains / GetAllCoords / GetTileCount`
- `[Callable] SetTileContent / ClearTileContent / SetTileFaction / HighlightTile`
- 枚举：`EHexContentType{None,City,Building,Soldier,Resource}`、`EHexFaction{None=255,Neutral=0,Player=1,Faction2..Faction17=2..17,MAX=18}`、`EBuildingType{None,Farm,Market,Arrow,Tower}`、`EHexHighlightColor{Off,White,Green,Red,Blue,Yellow,Orange,Purple,Cyan,Magenta}`
- 结构：`FHexTile{InstanceID,TileType,bPassable,MoveCost,OwnerFaction,ContentType,bBlockMovement}`

### AStrategyGameMode
- `BeginPlay()` 内统一 `InitAllEntities()`（蓝图串各子系统/委托）

---

## SubSystem

### UHexMapSubsystem（核心门面）
- `[Callable] RegisterEntity / InitAllEntities / InitEntity / UnregisterEntity`
- `[Callable] UpdateEntityCell / SpawnEntity(TSubclassOf,AHexCoord,FHexEntityInfo)→AHexEntity*`
- `[Pure] GetEntityAt / GetGridManager / FindTile / ResolveHitCoord / GetTileWorldLocation`
- `[Pure] IsCellFree`（落子判定）/ `SnapWorldToGrid`（吸附）
- `[Callable] FindPath(Start,Goal,Mover=nullptr)→TArray<FHexCoord>`（A*；Mover 传自身则自己不挡自己）
- `[Callable] HighlightTile / SetTileFaction / HighlightTiles / SetTilesFaction`

### UTurnSubsystem（流式回合）
- `[Callable] StartClock / StopClock / ToggleClock / ResetClock / SetTurnInterval / AdvanceTurn / SkipTurns / SkipSubTurn`
- `[Pure] GetTurnCount / IsRunning / GetTurnProgress / GetTimeToNextTurn / GetSubTurnIndex / GetSubTurnProgress`
- `[Assignable] OnTurnAdvanced / OnClockStateChanged / OnSubTurn`
- 属性：`TurnInterval,bAutoStart,bPauseOnNewTurn,TurnCount,bRunning`（小回合：`bEnableSubTurns,SubTurnInterval,SubTurnIndex`）
- **对局结束**（2026-09-24）：`[Pure] IsGameEnded / GetWinnerFaction / GetGameEndReason`、`[Assignable] OnGameEnded(Winner)`；判据 = 只剩一个有城的阵营（统一）或玩家全灭（`Hex.EndOnPlayerOut 0` 可关）；`VictoryCityFraction` 默认 0 = 关（中途判胜只当节奏旋钮）

### UInteractionSubsystem（交互模式栈，独占）
- `[Callable] PushInteractionMode / PopInteractionMode / PopToMode`
- `[Pure] GetCurrentInteractionMode / IsInInteractionMode`
- `[Assignable] OnInteractionModeChanged`
- 枚举：`EStrategyInteractionMode{Normal,UI,Build,March}`

### USelectionSubsystem（选中/悬停/命名槽）
- 枚举：`ESelectionSlot{Primary,MoveTarget,BuildTarget}`；`Slots`(TMap，唯一数据源)
- `[Callable] HandleSelectClick / Select / ClearSelection / HandleHoverHit / SetHover / ClearHover / ClearSlot`
- `[Pure] GetSelectedCoord / GetSelectedEntity / HasSelection / GetSlotCoord / GetSlotEntity / HasSlot`
- `[Assignable] OnHoverChanged / OnSlotSelected / OnSlotCleared`

### UBuildingSubsystem（建造）
- `[Pure] GetBuildablesFor(Type)→TArray<EBuildingType>` / `GetBuildInfo(Type)→FBuildableInfo`
- `[Pure] CanAffordBuild(Type,Builder)→bool` / `SnapToGrid(Center,BuilderType)→bool` / `GetCanBuildTilesInRange / GetBuildRangeFor`（可建格一律排除水域 `FHexTile::IsWater()`；**城造还要求格在本城地块（区域）内**，判据 `IsInBuilderRegion`，军队自建的前线塔不受限）
- 属性：`BuildCatalog,BuildRegistry,BuildRange,DefaultBuildRange(=2)`
- 结构：`FBuildableInfo{BuildingClass,DisplayName,BuildingType,Cost,BuildTurns,bRequireOwnedTile}`（`YieldBonus` 已于 2026-09-29 删除：产出改由建筑岗位决定）

### ABuildPreview（Ghost Actor）
- `[Blueprintable]` 无碰撞空 mesh；spawn→设 `PreviewMesh`→随光标→确认时销毁并 `SpawnEntity` 真建筑。

### UHighlightSubsystem（高光展示器，World 级）
- `[Callable] SetHighlight(SourceId,Tiles,Color) / SetHighlightSingle / ClearSource / ClearAll`
- ⚠️ 全游戏唯一写高光的子系统；别处勿直接调 `HighlightTile`。

### UDiplomacySubsystem（外交，World 级）
- 关系：`[Callable] SetAlly / SetWar / BreakRelation / ResetDiplomacy`
- 结盟提议（须对方接受）：`[Callable] ProposeAlly / AcceptAlly / RejectAlly / ExpireProposals`
- 停战（结束战争 + 休战期）：`[Callable] ProposeCeasefire / AcceptCeasefire / RejectCeasefire`；`[Pure] IsInCeasefire / GetCeasefireRemaining / HasPendingCeasefireProposal / GetWarDuration`
- `[Pure] GetRelation / AreAllied / AreAtWar / IsHostileFaction / HasPendingAllyProposal / GetProposalsTo / GetRelations / GetFactionRelationsSummary / IsFactionAlive`
- 态度 / 信誉（AI 决策输入，事件自动记账，AI 只读）：`[Pure] GetAttitude / GetAttitudeLevel / GetReliability`；`[Callable] AddAttitude`
- 冷却：`[Pure] IsInAllyCooldown / IsInRelationCooldown / GetRelationCooldownRemaining`
- 阵营视觉（UI 与染色统一来源）：`[Pure] GetFactionColor / GetFactionPaletteIndex / GetFactionDisplayName`
- 消息（仅玩家相关）：`[Pure] GetMessages / GetUnreadMessageCount`；`[Callable] MarkMessageRead / DismissMessage / ClearMessages`
- 事件流（调试全量含 AI）：`[Pure] GetDiplomacyLogLast / GetDiplomacyLogText`；`[Callable] AppendDiplomacyLog / ClearDiplomacyLog`
- `[Assignable] OnDiplomacyProposalSent / OnDiplomacyProposalResolved / OnDiplomacyRelationChanged / OnDiplomacyMessagesChanged / OnDiplomacyMessageAdded / OnDiplomacyLogChanged`
- 枚举：`EHexRelation{Neutral,Allied,War}`、`EDiplomacyProposalType{Ally,Ceasefire}`、`EDiplomacyMessageType`
- 属性：`ProposalValidTurns(2)`、`AllyCooldownTurns(3)`、`RelationCooldownTurns(5)`、`CeasefireTurns(5)`、`DefaultRelation`、`InitialRelations`、`FactionPalette`、`MaxDiplomacyLog(200)`
- 态度/信誉旋钮：`Attitude*` / `Reliability*`（住 `Config/GameConfig.ini` 的 `[DiplomacySubsystem]` 段，改完要重启编辑器）
- ⚠️ `EHexRelation::Neutral`（关系）≠ `EHexFaction::Neutral`（中立方阵营），勿混。详见 `contracts/DiplomacySubsystem.contract.md`

### UMessageSubsystem（全局消息中心，World 级）
- `[Callable] PostMessage(Text, Channel, Severity, Faction, bNeedsDecision) → int32 Id`（频道被关 / 文本为空返回 -1）
- `[Pure] GetMessages` / `GetRecentMessages(N)` / `GetMessagesByChannel(Ch)` / `GetUnreadCount` / `GetMessageCount` / `IsChannelEnabled(Ch)` / `GetFactionName(Faction)`（拼播报文本统一用它，别各自 include 外交）
- `[Callable] MarkRead(Id)` / `MarkAllRead` / `DismissMessage(Id)` / `ClearMessages` / `SetChannelEnabled(Ch,b)`
- 播报条：`[Callable] MountLogWidget(WidgetClass) → UUserWidget*`（蓝图显式挂载；已挂过则幂等返回）
- `[Assignable] OnMessageAdded(FHexMessage)` / `OnMessagesChanged()`
- 枚举：`EHexMessageChannel{System,Diplomacy,Battle,Build,Turn}`、`EHexMessageSeverity{Info,Warning,Critical}`；结构：`FHexMessage{Id,Channel,Severity,Text,Faction,Turn,bRead,bNeedsDecision,DisplayText}`
- 属性：`MaxMessages(100)`、`MessageExpireTurns(0)`、`bDedupeSameTurn(true)`、`bBridgeDiplomacy(true)`、`bBridgeDiplomacyProposal(false)`、`bBridgeDiplomacyRelation(true)`、`bAnnounceTurn(true)`、`bAnnounceEnemyPhase(true)`、`MessageLogWidgetClass`、`MessageLogZOrder(100)`、`ChannelEnabled`
- ⚠️ 只做收/存/发：不判定事件该不该发生；外交桥接只放"涉及玩家的关系变化"，AI 互殴不进播报；`bBridgeDiplomacyProposal` 默认关（结盟请求已由 Toast/弹窗负责，重复播报冲突）
- ℹ️ **情报来源：只推不拉**。消息来自①订阅别人已暴露的委托（外交 / 回合）、②事件发生处一行 `PostMessage`（战报、建筑完工）。
  - ⚠️ 曾试过"拉模式"（自己每回合扫 `GetAllEntities` 对比城池归属），**已移除**：它对初始化时序敏感，会把"阵营尚未初始化"误判成全场城池易主，无法可靠判定，别再走这条路。

### UEnemyAISubsystem（敌方 AI 总指挥，World 级）
- **只管调度与预算，行为逻辑全在 `UEnemyAIAction` 子类**；决策由 `TurnSubsystem::OnEnemyPhaseStart` 驱动
- 行动集 `Actions`（`TArray<UEnemyAIAction*>`，**数组顺序即优先级**，蓝图可增删/重排）
- 内置行为：`EnemyAIAction_CaptureCity`（攻城）/ `_HuntArmy`（攻军）/ `_Reinforce`（支援）/ `_Develop`（发展）/ `_Diplomacy`（外交）
- 属性：调度类 `CommandBudget(10)`、`CommandBudgetPerExtraCity(0)`、`AIFrameBudgetMs(2.0)`、`bAlsoDrivePlayerFaction`、`FixedWorldSeed`、`FactionPersonalities`；**决策期参数（基准值）全部收进 `FEnemyAIParams BaseParams`**（见下条）
- 【2026-09-30 架构定板 · 配置住在"读它的人"身上】① 被多处/共享查询读的参数 → `FEnemyAIParams`（`UEnemyAISubsystem::BaseParams`，**唯一一份实例**，Details 里折叠成一组）—— **加旋钮只改这一个结构体**；② **独占**参数 → 用它那个 action（范例 `UEnemyAIActionHuntArmy::HuntRange`）。CVar 改的是 `BaseParams.X`（`Hex.AI.TargetWeight` / `Hex.AI.ConscriptRatio`）。
- 【2026-09-30 · 上下文结构体已删】原来的 `FEnemyAITurn`（`World`+`Books`）已移除：`Score()` / `Execute()` **无参**，action 用 `Owner->GetMap()/GetFaction()/Books()/ConsumeBook()` 等问子系统；共享查询第一个参数收 `UEnemyAISubsystem*`。**加新行为 = 只加一个 action 文件。**
- 共享查询见 `SubSystem/EnemyAI/EnemyAIQueries.h`（`EnemyAI` 命名空间 free function，**非 UFUNCTION、蓝图不可见**）
- 势场（2026-10-19）：`FieldMode`(0=旧行为/1=读场) + `FieldThreatRatio` + `GetInfluenceField()`；`Hex.AI.Field <0|1> [比]` 控制台开关。场里 `HostileThreat` 只累计敌对阵营（盟友不计）
- ⚠️ 分帧执行 + 士兵对象池是为解决"同帧 spawn 大量士兵卡死"，**勿回退成同步循环**。详见 `contracts/EnemyAI.contract.md`

### Record（指令谱 / 棋谱 / 回放，World 级）
- **新功能接入只有一句**：`HEX_REPLAY_CALL(World, 目标, 发起阵营, 函数名, 参数...)`（`SubSystem/Record/HexCommandCall.h`）。前提：入口标 `UFUNCTION`、参数只收简单值（整数/浮点/布尔/字符串/名字/坐标/纯数据 USTRUCT）。
- ⚠️ **发起阵营是必填项**（回放器只喂 `Player` 发起的指令；子系统目标没有阵营可推断，漏了就等于玩家操作不重演 —— 2026-10-20 修过一次）。
- `UHexCommandCall`（通用指令）：`TargetClass + FunctionName + Args(FHexArg[])`；回放按类路径/坐标找目标 → 按名字找函数 → 填参 → `ProcessEvent`。⚠️ 改入口函数名 = 旧回放文件作废。
- `UHexCommandRecorderSubsystem`：`[Pure] GetCommandCount / GetCurrentFilePath / IsRecording`，属性 `bAutoRecord(true)`；每大回合落盘一次（`Saved/Replay/commands_*.replay`）。
- `UHexCommandPlayerSubsystem`：`[Callable] BeginPlayback / StopPlayback`、`[Pure] IsPlaying / GetStatusText`；按 (大回合, 小回合) 到点喂回。
- `UHexActionLogSubsystem`（棋谱/状态指纹/自动跑局）：`[Callable] BeginReplay / LogStateHash / ClearActions / DumpToLog`、`[Pure] GetActionCount / GetActionsCopy`；驱动标注 `PushDriver / PopDriver / SetDriver`；属性 `bAutoDumpAtTurnEnd / bLogStateHashPerSubTurn / bCaptureCallstack`。
- 旧指令族已于 2026-10-19 全部删除（现在只有 `UHexCommandCall` 一种指令）：**旧 .replay 里这些类型读不回来**（Warning 跳过），要重演需按新格式重录。详见 `contracts/Record.contract.md`

---

## Entity

### 基类链
- `AHexEntity`：坐标/类型/阵营真相；血量 `Runtime.Health/MaxHealth`，`GetHealthPercent()`；坐标 `CachedHexCoord`。
- `AHexGarrisonEntity`（士兵+城池共用）：兵力 `Troops/MaxTroops`（写入口 `SetTroops`）；资源容器 `Stockpile`（`GetResource/AddResource/SpendResource`）+ 维持费 `ConsumeUpkeep()`。**军队带资源、吃资源但不产资源** ⇒ 产出与 `YieldPerTurn` 只在 `AHexCity`。
- `AHexBuilding`（`Entity/Building/`）/ `AHexCity`：派生实体，详见各自 `.h` + `contracts/`。

### AHexCity（资源/人口/出兵/易主）
- 资源：`[Pure] GetResource` / `[Callable] AddResource(负=扣)` / `SpendResource→bool` / `ProduceResources`（每回合总结算）/ `ConsumeUpkeep`（守军吃粮）
- **人口也是资源**：存 `Stockpile[EResourceType::Population]`，与金/粮共用 `Get/Add/Spend` 接口；`[Pure] GetPopulation()` 就是读它。
- 产出：`[Pure] GetFoodPerTurn`（净粮，可负）`/ GetGoldPerTurn / GetTurnsToGrow / GetFarmlandCount`；规则结构 `FCityPopulationRule Pop`（上限/每人吃粮/增长门槛）；**城心保底** `YieldPerTurn`
- 建筑与岗位：`[Callable] BuildBuilding / RemoveBuilding`、`OwnedBuildings`；**产出 = Σ 建筑(在岗人数 × 每岗位产出)**，人口按"农田优先"自动上工（私有 `AssignWorkersToBuildings`）
- 征兵：`[Callable] OrderConscript(Amount)→实际接单数 / ProcessPendingConscript` / `[Pure] CanConscript / GetMaxConscript`；**兵源来自人口** ⇒ 征兵同时扣【`GoldPerTroop` 金 + `TroopsPerCitizen` 人口】（抽丁抽到只剩 1 人）
- 出兵：`[Pure] CanRecruit` / `[Callable] IssueUnit(Amount,Food=0,Gold=0)→AHexSoldier* / CancelUnit`
- 易主：`[Callable] CaptureCity` / `[ImplementableEvent] OnCityCaptured`
- 枚举：`EResourceType{Gold,Food,Population}`（`Population` 加在末尾，不动前两个的枚举值）

### AHexSoldier（移动/战斗/任务）
- 移动：`[Callable] ExecuteMove / RerouteToGoal`（@deprecated `RerouteToLastWaypoint`）
- 回合：`[Callable] OnNewTurn / OnTacticalStep`
- 战斗：`[Callable] TakeDamageAmount` / `[Pure] IsDead`；攻击 `IsInAttackRange / SetAttackTarget / PlayAttack / CanAttack`
- 任务：`[Callable] SetMission / ClearMission`；枚举 `EHexMissionType{MoveTo,Attack,Construct,Capture,EnterCity,Idle}`
- 判定：`[Pure] IsAtMissionDestination / GetMissionDestinationCoord / GetStandGoal`
- 事件：`OnAttack`（**唯一活着的蓝图事件**）；状态机 `EHexSoldierState{Idle,Moving,Attacking,Dead}`
  - 2026-09-18 清理：OnMoveFinished / OnEnterTile / OnDamageTaken / OnDeath / OnUnitRemoved / OnSupplyChanged 全部删除 —— 407 个资产 0 命中，从未有人实现。

### UTroopVisualComponent（军队小兵视觉组件，AHexSoldier 持有）
- 表现：`[Callable] PlayMove / PlayIdle / PlayAttack / PlayDeath / FlashHit`
- 刷新：`[Callable] RefreshTroopMeshes(bool bForceRebuild=false)`（**只增不删**；减员走 `PlayCombatLossDeath` / `SilentlyRemoveTroops`）
- 诊断：`[Callable] GetTroopMeshCount`（本队小兵数）/ `[Pure] GetOnScreenTroopMeshCount`（其中本帧真在屏幕内被渲染的）
- 属性：`MaxVisualTroops(24)`,`TroopsPerInstance(25)`,`TroopSpacing(20)`,`TroopScale(0.7)`,`bCastTroopShadows(true)`,`bTroopVisibleInRayTracing(true)`,`bOnlyTickPoseWhenRendered(true)`,`bEnableTroopURO(true)`,`bEditorPreviewFull(false)`,`TroopSkeletalMesh`,`TroopAnimBlueprint`,`TroopAnimation/TroopMoveMontage/TroopAttackMontage/TroopDeathMontage`
- 控制台诊断：`DumpTroopStats`（打印全场/屏内/屏外）、`TroopScreenDebug`（屏幕常驻显示开关）

### UArmySubsystem（军队管理，World 级）
- `[Callable] ResolveMoveDestination→EHexMoveResolution` / `ResolveCombat` / `ResolveSiege` / `ResolveEnterCity`
- 枚举：`EHexMoveResolution{Enter,StopAdjacent,BlockedAbort}`、`EHexOrderMode{MarchAvoid,Engage}`

### UAutoAttackComponent（驻防建筑自动索敌攻击组件）
- 自动在射程内索敌开火；**跳过已被击败的单位**（尸体不再被打）
- 选敌走 `HexMapSubsystem::FindEngageTargetInRange`（拿"射程内最近的可打敌军"；敌对判定经外交，不打盟友）。
  2026-09-18 订正：本节此前写的是 `FindHostileSoldiersInRange` —— 那之后已收口，避免"取第一个活着的"这条判据在建筑与士兵两处各写一遍。

### AHexBuilding（建筑实体，`Entity/Building/`）
- 派生自 `AHexEntity`；易主时随城池重涂阵营色
- 岗位：`WorkSlots / FoodPerWorker / GoldPerWorker`（**数值由 `Config/GameConfig.ini` 按类名自动注入**，类里不写读配置的代码）；`[Pure] GetAssignedWorkers / GetFreeWorkSlots / GetCurrentYield`；写入口 `SetAssignedWorkers`（仅 C++）

---

## UI

### UUIManagerSubsystem（层级 UI 栈管理器）
- ⚠️ **GameInstance 级**（非 World 级）：关卡切换不重建；文件在 `SubSystem/`（它是子系统），但归 UI 模块所有
- 基类标 `Abstract` → 须在编辑器建 `BP_UIManager` 继承，业务钩子在 BP 里重写
- 入栈：`[Callable] PushWidget(WidgetClass, ZOrder=0, OwnerActor=null) → UUserWidget*`
- 出栈：`[Callable] PopWidget / PopToBase / ClearAllUI / SetTopWidgetVisibility`
- 详情面板：`[Callable] ShowDetailFor(AHexEntity*) → UUserWidget*` / `HideDetail()`
- `[Pure] PeekTop / GetStackDepth`
- `[ImplementableEvent] OnWidgetPushed / OnWidgetPopped`
- 属性：`MenuMap`、`DetailMap`（均 `EHexContentType → WidgetClass`）
- 取用：`GetGameInstance()->GetSubsystem<UUIManagerSubsystem>()`

### AHexBillboardRenderer（世界空间公告板渲染器）
- 非 Widget：用 Canvas 绘制跟随世界物体的标记（血条 / 兵力数等）

### Widget 类
- `StrategyHUD` / `StrategyMainUI` / `StrategyUI` / `StrategyToastLayer` / `HexDetailUI` / `DiplomacyMessagePopup`
- `MessageLogWidget`（右下角消息播报条，C++ 自建控件、蓝图无需摆控件；构造时自动绑 `UMessageSubsystem`）
  - `[Callable] ShowMessage(FHexMessage)`；属性：`MaxLines(5)`、`LineLifeTime(8)`、`FadeTime(1)`、`FontSize(14)`、`InfoColor/WarningColor/CriticalColor`、`bUseDisplayText(true)`

---

## 约定
加新公开接口后：在本文件对应模块追加一行 + 新建/更新 `contracts/<模块>.contract.md`。

## 数据 / 配置（2026-09-29）
- **可调数值一律住 `Config/GameConfig.ini`**（纯文本，段/键/值 + 行尾 `#` 注释）：
  `[类名]`（BP 写 `BP_Farm`，自动忽略 `_C` 后缀）+ `字段 = 值`；**键带 `.` 就往下钻一层**（`Stockpile.Gold` 走 TMap 键、`Pop.FoodPerPop` 走结构体成员）。
- 由 `Data/ConfigInject.h/.cpp` **反射自动注入**（自写解析，非引擎 `GConfig`）：挂在 `AHexEntity::BeginPlay()` **最前面**（不能挂 `PostInitProperties` —— 那时还没完成"从 CDO/蓝图默认值拷值"，灌进去会被盖掉），实体子类**零代码**；只注带 `EditAnywhere` 的字段，CDO 不注，对不上的段/键打一次 `Warning`。
- **类里不写"读配置"的代码**：字段就是普通 `UPROPERTY`，出生时被填上。改数值 = 改 ini + **重启编辑器**（配置表在进程内只读一次，只重开 PIE 不重读；不用重编译）。
- **非实体对象（子系统等）也能用**：在初始化最前面自己调一次 `ConfigInject::ApplyTo(this)` 即可 —— 段名用 `UClass::GetName()`（C++ 类不带 `U/A` 前缀，如 `UEnemyAISubsystem` 写 `[EnemyAISubsystem]`），键写字段名，结构体字段用 `字段.子字段` 下钻（如 `Config.EngageRange`）。范例：`UEnemyAISubsystem::OnWorldBeginPlay`。
