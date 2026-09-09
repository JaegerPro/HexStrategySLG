# MODULE_INDEX.md — 公开 API 速查（= 蓝图里能搜到的节点）

> 只列"对外节点名 + 一句话边界"。原理/细节去读对应 `.h`。
> `[Pure]`=BlueprintPure；`[Callable]`=BlueprintCallable；`[Assignable]`=BlueprintAssignable 委托。
> ⚠️ 只读真相：改别的模块接口先提提案（见 AGENTS.md §3）。

---

## Core（共享，只读！agent 勿改签名）

### AHexGridManager
- `[Callable] GenerateHexGrid(int32 Radius)` / `ClearAll()`
- `[Callable] AddTile(FHexCoord)→int32` / `RemoveTile(FHexCoord)→bool`
- `[Pure] FindTile / FindCoordByInstance / Contains / GetAllCoords / GetTileCount`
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
- `[Pure] CanAffordBuild(Type,Builder)→bool` / `SnapToGrid(Center,BuilderType)→bool` / `GetCanBuildTilesInRange / GetBuildRangeFor`
- 属性：`BuildCatalog,BuildRegistry,BuildRange,DefaultBuildRange(=2)`
- 结构：`FBuildableInfo{BuildingClass,DisplayName,Cost,YieldBonus,BuildTurns}`

### ABuildPreview（Ghost Actor）
- `[Blueprintable]` 无碰撞空 mesh；spawn→设 `PreviewMesh`→随光标→确认时销毁并 `SpawnEntity` 真建筑。

### UHighlightSubsystem（高光展示器，World 级）
- `[Callable] SetHighlight(SourceId,Tiles,Color) / SetHighlightSingle / ClearSource / ClearAll`
- ⚠️ 全游戏唯一写高光的子系统；别处勿直接调 `HighlightTile`。

### UDiplomacySubsystem（外交，World 级）
- 关系：`[Callable] SetAlly / SetWar / BreakRelation / ResetDiplomacy`
- 结盟提议（须对方接受）：`[Callable] ProposeAlly / AcceptAlly / RejectAlly / ExpireProposals`
- `[Pure] GetRelation / AreAllied / AreAtWar / IsHostileFaction / HasPendingAllyProposal / GetProposalsTo / GetRelations / GetFactionRelationsSummary / IsFactionAlive`
- 冷却：`[Pure] IsInAllyCooldown / IsInRelationCooldown / GetRelationCooldownRemaining`
- 阵营视觉（UI 与染色统一来源）：`[Pure] GetFactionColor / GetFactionPaletteIndex / GetFactionDisplayName`
- 消息（仅玩家相关）：`[Pure] GetMessages / GetUnreadMessageCount`；`[Callable] MarkMessageRead / DismissMessage / ClearMessages`
- 事件流（调试全量含 AI）：`[Pure] GetDiplomacyLogLast / GetDiplomacyLogText`；`[Callable] AppendDiplomacyLog / ClearDiplomacyLog`
- `[Assignable] OnDiplomacyProposalSent / OnDiplomacyProposalResolved / OnDiplomacyRelationChanged / OnDiplomacyMessagesChanged / OnDiplomacyMessageAdded / OnDiplomacyLogChanged`
- 枚举：`EHexRelation{Neutral,Allied,War}`、`EDiplomacyProposalType{Ally}`、`EDiplomacyMessageType`
- 属性：`ProposalValidTurns(2)`、`AllyCooldownTurns(3)`、`RelationCooldownTurns(5)`、`DefaultRelation`、`InitialRelations`、`FactionPalette`、`MaxDiplomacyLog(200)`
- ⚠️ `EHexRelation::Neutral`（关系）≠ `EHexFaction::Neutral`（中立方阵营），勿混。详见 `contracts/DiplomacySubsystem.contract.md`

### UEnemyAISubsystem（敌方 AI 总指挥，World 级）
- **只管调度与预算，行为逻辑全在 `UEnemyAIAction` 子类**；决策由 `TurnSubsystem::OnEnemyPhaseStart` 驱动
- 行动集 `Actions`（`TArray<UEnemyAIAction*>`，**数组顺序即优先级**，蓝图可增删/重排）
- 内置行为：`EnemyAIAction_CaptureCity`（攻城）/ `_HuntArmy`（攻军）/ `_Reinforce`（支援）/ `_Develop`（发展）/ `_Diplomacy`（外交）
- 属性：`CommandBudget(4)`、`AIFrameBudgetMs(2.0)`、`AttackLine(0=自适应)`、`ReserveFraction(0.6)`、`MinReserve(1500)`、`MinLaunchForce(30)`、`SupplyRange(8)`、`EngageRange(3)`、`HuntRange(5)`、`DefendRange(4)`、`DefenseReserveFraction(0.5)`、`EmergencyReserveFraction(0.25)`、`EmergencyMinKeep(10)`、`DevelopCap(4)`、`DevelopBuildingType(Market)`、`MaxDevelopBuildings(2)`、`bAttackNeutral(true)`、`FactionPersonalities`
- 共享查询见 `SubSystem/EnemyAI/EnemyAIQueries.h`（`EnemyAI` 命名空间 free function，**非 UFUNCTION、蓝图不可见**）
- ⚠️ 分帧执行 + 士兵对象池是为解决"同帧 spawn 大量士兵卡死"，**勿回退成同步循环**。详见 `contracts/EnemyAI.contract.md`

---

## Entity

### 基类链
- `AHexEntity`：坐标/类型/阵营真相；血量 `Runtime.Health/MaxHealth`，`GetHealthPercent()`；坐标 `CachedHexCoord`。
- `AHexGarrisonEntity`（士兵+城池共用）：兵力 `Troops/MaxTroops`（写入口 `SetTroops`）；资源 `Stockpile/YieldPerTurn`；维持费 `ConsumeUpkeep()`。
- `AHexBuilding` / `AHexCity`：派生实体，详见各自 `.h` + `contracts/`。

### AHexCity（资源/出兵/易主）
- 资源：`[Pure] GetResource` / `[Callable] AddResource(负=扣)` / `SpendResource→bool` / `ProduceResources`（含扣粮）/ `ConsumeUpkeep`
- 征兵：`[Callable] Conscript(Amount)→实际补兵数` / `[Pure] CanConscript`
- 出兵：`[Pure] CanRecruit` / `[Callable] IssueUnit(Amount,Food=0,Gold=0)→AHexSoldier*`
- 易主：`[Callable] CaptureCity` / `[ImplementableEvent] OnCityCaptured`
- 枚举：`EResourceType{Gold,Food}`

### AHexSoldier（移动/战斗/任务）
- 移动：`[Callable] MoveAlongPath / RerouteToGoal`（@deprecated `RerouteToLastWaypoint`）
- 回合：`[Callable] OnNewTurn / OnTacticalStep`
- 战斗：`[Callable] TakeDamageAmount` / `[Pure] IsDead`；攻击 `IsInAttackRange / SetAttackTarget / PlayAttack / CanAttack`
- 任务：`[Callable] SetMission / ClearMission`；枚举 `EHexMissionType{MoveTo,Attack,Construct,Capture,EnterCity,Idle}`
- 判定：`[Pure] IsAtMissionDestination / GetMissionDestinationCoord / GetStandGoal`
- 事件：`OnMoveFinished / OnEnterTile / OnDamageTaken / OnAttack / OnDeath`；状态机 `EHexSoldierState{Idle,Moving,Attacking,Dead}`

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
- 自动在射程内索敌开火；**跳过已死单位**（尸体不再被打）
- 选敌走 `HexMapSubsystem::FindHostileSoldiersInRange`（敌对判定经外交，不打盟友）

### AHexBuilding（建筑实体）
- 派生自 `AHexEntity`；易主时随城池重涂阵营色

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

---

## 约定
加新公开接口后：在本文件对应模块追加一行 + 新建/更新 `contracts/<模块>.contract.md`。
