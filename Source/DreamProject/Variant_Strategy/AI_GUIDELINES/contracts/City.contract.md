# City 模块契约（AHexCity 城市玩法）

> 归属：实体模块 agent（`Entity/HexCity.*` + 本文件能看到的 `Entity/HexEntity.h`）。
> 城市 = 人口与产出的载体 / 出兵点 / 可被攻陷易主的占格实体。
> 跨模块依赖一律只走别人的公开 `UFUNCTION`，不碰私有。

## 职责边界（这个模块管什么）

- **资源账本**：城市继承基类 `AHexGarrisonEntity` 的 `Stockpile`（库存），提供原子的加/取/花接口；`YieldPerTurn` 是**城心保底裸产出**（不依赖建筑/人口，保证新城能起步）。**人口也是一个资源**：存 `Stockpile[EResourceType::Population]`，与金/粮同一套接口。
- **人口与产出**（对齐文明6）：人口是唯一的"人"；产出由**建筑的岗位**决定 —— `粮/金 = Σ 建筑(在岗人数 × 每岗位产出) + 城心保底`。人口每回合按"农田优先"自动上工（私有 `AssignWorkersToBuildings`）。
- **人口增减**：净粮（产出 − 人口吃粮 − 军队维持费）累积够 `Pop.FoodToGrowPerPop` 就 +1 人（封顶 `MaxPopulation`）；缺粮按比例饿死。
- **出兵**：提供"能出什么兵 / 花多少 / 在哪里生成"的原子接口，真正 Spawn 走 `HexMapSubsystem::SpawnEntity`。
- **易主**：`CaptureCity` 改 `Info.OwnerFaction` 并广播。

## 不管什么（交给别的模块 / 蓝图总装）

- 资源"每隔多久加一次"的节奏：蓝图在 `TurnSubsystem::OnTurnAdvanced` 里遍历城市调 `ProduceResources()`（城市不自己挂定时器/订阅）。
- **建筑的数值**（岗位数 / 每岗位产出）：住 `Config/GameConfig.ini`，由 `Data/ConfigInject` 按类名注入 —— 本模块不读表。
- 兵种数值、阵营总资源表、易主后库存是否随城走：蓝图在 `OnCityCaptured` 里定规则。
- 打城这件事的"允许城被伤害"：归 Army 模块。

## 公开接口（蓝图可搜）

### 资源（库存继承自基类 AHexGarrisonEntity）
- `UPROPERTY TMap<EResourceType,int32> Stockpile` —— 当前库存（基类定义；**含人口**：`Stockpile[EResourceType::Population]`）
- `UPROPERTY TMap<EResourceType,int32> YieldPerTurn` —— **城心保底**裸产出（城自己定义，EditAnywhere/ReadWrite）
- `[Pure] GetResource(EResourceType) → int32` / `[Callable] AddResource(负=扣)` / `[Callable] SpendResource → bool`
- `[Callable] ProduceResources()` —— **每回合总结算**，顺序：分配人口上工 → 产粮/产金 → 守军吃粮 → 人口吃粮/涨人/饿死
- `ConsumeUpkeep()` —— 基类方法，按 `Troops*FoodUpkeepPerTroop/100` 扣粮；不够按"缺口/应扣"比例饿死兵（完全断粮按 `FamineStarveRate`）。**城池由 `ProduceResources` 内部自动调，别在蓝图单独调（会双重扣）**；士兵在 `OnNewTurn` 调。

### 人口与产出
- `UPROPERTY FCityPopulationRule Pop` —— 人口规则（一组）：`MaxPopulation / FoodPerPop(每人吃粮) / FoodToGrowPerPop(增长门槛)`（人口"有多少"是资源，见上）
- `UPROPERTY int32 FoodGrowthProgress` —— 净粮累积器（只读，运行期状态）
- `[Pure] GetPopulation / GetFoodPerTurn`（净粮，可负）`/ GetGoldPerTurn / GetTurnsToGrow`（净粮≤0 → -1；封顶 → 0）
- `[Pure] GetFarmlandCount()` —— 本城区域内已完工农田数（**仅供展示**，不再参与产出）
- 私有 `AssignWorkersToBuildings()` —— 每回合重排岗位（先喂产粮建筑，再喂其余；不产出的塔不占人）
- ⚠️ 被围（`bEnableSiegeBlockade` 开时）粮产减半。

### 建筑（产出与岗位的载体）
- `UPROPERTY TArray<AHexBuilding*> OwnedBuildings`（只读）/ `[Callable] BuildBuilding / RemoveBuilding / ProcessBuildings`
- `RegisterBuilding` / `UnregisterBuilding` —— 仅 C++（建造落成 / 设施随地块易主时摘出名单）
- 产出数值不在这里：见 `AHexBuilding` 的 `WorkSlots / FoodPerWorker / GoldPerWorker`（配置注入）。旧字段 `FoodPerRegionTile / DefaultFoodYield / GetBuildingBonusYield` 已于 2026-09-29 删除。

### 征兵（守军池，主动指令；**兵源来自人口**）
- `UPROPERTY int32 GoldPerTroop`（每兵耗金）`/ TroopsPerCitizen`（每 1 人口出几个兵）`/ ConscriptPerTurn`（每回合下单上限）；`[ReadOnly] int32 PendingConscript`
- `[Callable] OrderConscript(Amount) → 实际接单数` —— **同时扣【金 + 人口】**：
  `接单量 = min(意愿, 本回合额度, 守军空位, 金/GoldPerTroop, (人口-1)×TroopsPerCitizen)`；抽丁抽到只剩 1 人（抽空 = 城死）。两笔任一失败则整体放弃并退回。
- `ProcessPendingConscript() → 实际补兵数`（下回合到账；被围则停摆）
- `[Pure] CanConscript / GetMaxConscript / GetGarrison`（三者都已含人口约束；UI 拉条用 `GetMaxConscript`）

### 出兵
- `UPROPERTY TSubclassOf<AHexSoldier> DefaultSoldierClass`
- `[Callable] IssueUnit(Amount, FoodToSpend=0, GoldToSpend=0) → AHexSoldier*` / `CancelUnit` / `[Pure] CanRecruit`
- `Reinforce(Unit, Amount=0)` —— 仅 C++（`ArmySubsystem::ResolveEnterCity`）

### 易主
- `[Callable] CaptureCity(AHexSoldier*)` / `CaptureCity` 前置闸门 `[Pure] CanBeCaptured`
- `[ImplementableEvent] OnCityCaptured` / `[Pure] IsBesieged`

## 枚举（定义落点）

`UENUM EResourceType { Gold, Food, Population }` —— 定义在 `Entity/HexEntity.h`（实体模块共有）。`Population` 加在末尾，不动 Gold/Food 已有的枚举值。

## 待办 / 依赖

- [ ] **建筑数值仍分两处**：岗位/产出在 `Config/GameConfig.ini`，成本/建造回合在 `BuildingSubsystem::FBuildableInfo`。想"一座建筑一行"需与建造模块一起把目录也搬进配置表。
- [ ] `UHexMapSubsystem::CountRegionTilesOfFaction` 已无 C++ 调用（旧区域产粮的调用者已删）—— 待地图门面侧清理或改用途。
- [ ] 阵营总资源表若后续需要，应新建 `FactionResourceSubsystem`，不在本模块做。
