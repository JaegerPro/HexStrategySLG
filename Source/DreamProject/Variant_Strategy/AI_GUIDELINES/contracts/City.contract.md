# City 模块契约（AHexCity 城市玩法）

> 归属：实体模块 agent（`Entity/HexCity.*` + 本文件能看到的 `Entity/HexEntity.h`）。
> 城市 = 资源产出点 / 出兵点 / 可被攻陷易主的占格实体。
> 跨模块依赖一律只走别人的公开 `UFUNCTION`，不碰私有。

## 职责边界（这个模块管什么）

- 资源：城市继承基类 `AHexGarrisonEntity` 的 `Stockpile`（库存）+ `YieldPerTurn`（每回合产出），提供原子的加/取/花接口。城池不再自己持有资源字段。
- 出兵：城市提供"能出什么兵 / 花多少 / 在哪里生成"的原子接口，真正 Spawn 走 `HexMapSubsystem::SpawnEntity`（公开入口）。
- 易主：血空由基类 `AHexEntity::TakeDamageAmount` 触发 `HandleDefeated` → 城市覆写 `CaptureCity` 改 `Info.OwnerFaction` 并广播易主事件。

## 不管什么（交给别的模块 / 蓝图总装）

- 资源"每隔多久加一次"的节奏：由蓝图在 `TurnSubsystem::OnTurnAdvanced` 里遍历城市调 `ProduceResources()`（城市不自己挂定时器/订阅）。
- 兵种数值、阵营总资源表、易主后库存是否随城走：蓝图在 `OnCityCaptured` 里定规则，C++ 不替用户定。
- 打城这件事的"允许城被伤害"：归 Army 模块（见下方待办）。

## 公开接口（蓝图可搜）

### 资源（继承自基类 AHexGarrisonEntity）
- `UPROPERTY TMap<EResourceType,int32> Stockpile` —— 当前库存（基类定义，EditAnywhere/ReadWrite）
- `UPROPERTY TMap<EResourceType,int32> YieldPerTurn` —— 每回合产出（基类定义，EditAnywhere/ReadWrite）
- `[Pure] GetResource(EResourceType) → int32` —— 取某资源库存（无则 0）
- `[Callable] AddResource(EResourceType, int32)` —— 增/减库存（负数为扣）
- `[Callable] SpendResource(EResourceType, int32 Amount) → bool` —— 够则扣并返回 true，不够返回 false
- `[Callable] ProduceResources()` —— 覆写基类：先 Super 累加裸 YieldPerTurn，再累加已完工建筑 YieldBonus
- `[ImplementableEvent] OnResourceProduced(EResourceType, int32 Amount)`
- `ConsumeUpkeep()` —— 基类方法，按 `Troops*FoodUpkeepPerTroop/100` 扣粮并广播 `OnResourceProduced(Food, -实际扣量)`。粮不够时按"缺口/应扣"比例**饿死兵**（完全断粮按 `FamineStarveRate` 每回合掉兵），减员走 `SetTroops` 并广播 `OnStarved(饿死数)` 供蓝图飘字。城池在 `ProduceResources` 覆写末尾自动调用（蓝图只调 `ProduceResources` 即可），士兵在 `OnNewTurn` 自动调用。**不要在蓝图单独调 `ConsumeUpkeep`（与 ProduceResources 内调用重复会双重扣）**。

### 征兵（守军池，主动指令，三国志14风格）
- `UPROPERTY int32 GoldPerTroop` —— 每兵耗金（Conscript 征兵单价；出兵粮/金由 IssueUnit 传参另算，花金部分走 GoldToSpend）
- `[Callable] Conscript(int32 Amount) → int32` —— 花粮食把兵补进守军池，返实际补兵数（受 MaxTroops 上限 + 粮食双重约束；粮尽/满员返 0）
- `[Pure] CanConscript(int32 Amount) → bool` —— 守军未满且粮食够（Amount<=0 按"至少1个"估）
- `[ImplementableEvent] OnGarrisonTrained(int32 Amount)

### 出兵（spawn 新兵 = 从守军划拨 + 扣城池钱粮，花金币造新军已弃用）
- `UPROPERTY TSubclassOf<AHexSoldier> DefaultSoldierClass` —— 出兵默认兵种（蓝图拖；留空退用 `AHexSoldier`，项目实际只用一种兵）
- `[Pure] CanRecruit(int32 Amount, int32 FoodToSpend=0, int32 GoldToSpend=0) → bool` —— 守军够拨 **且** 库存付得起传入的粮/金消耗
- `[Callable] IssueUnit(int32 Amount, int32 FoodToSpend=0, int32 GoldToSpend=0) → AHexSoldier*` —— 校验守军+钱粮→扣守军+扣城池粮/金→`HexMapSubsystem::SpawnEntity`→返回兵；守军不足/钱粮不够/无空格返空（已预扣的守军与钱粮退回）
- `[Callable] CancelUnit(AHexSoldier*)` —— 销毁预备队并把兵力退回守军池

### 易主（沿用基类 + 现有）
- `[Callable] CaptureCity(AHexSoldier* CapturingUnit)` —— 改 OwnerFaction（取 CapturingUnit 的阵营）+ 重涂 + 把其兵力并入守军（进驻）+ 广播
- `[ImplementableEvent] OnCityCaptured(AHexSoldier* CapturingUnit)`

## 枚举（定义落点）

`UENUM EResourceType { Gold, Food, Wood, Stone }` —— 定义在 `Entity/HexEntity.h`（实体模块共有，避免重复）。
> 注意：`HexEntity.h` 属于实体模块 agent 名下，不违反"不动共享文件"规则。

## 待办 / 依赖

- [x] **攻击建筑已落地**：`ArmySubsystem::ResolveCombat` 已加建筑分支——`Cast<AHexBuilding>` 时用 `BreakPower` 削建筑 `Health`（不反击），`Health<=0` 触发 `AHexBuilding::HandleDefeated` → 摧毁拆除（有归属城走 `OwnerCity->RemoveBuilding`，无归属城直接 `Destroy`）。
- [x] **攻击城池走 `ResolveSiege`**（非 `ResolveCombat`）：城池被 `TakeDamageAmount` 掉城防血，归零即易主，已由城池模块实现，无需再放宽 `ResolveCombat`。
- [ ] 出兵坐标合法性由调用方（蓝图）用 `HexMapSubsystem::IsCellFree` 判断；城市内部也做了空指针/库存校验兜底。
- [ ] 阵营总资源表若后续需要，应新建 `FactionResourceSubsystem`，不在本模块做。

## 自检记录

- 2026-08-03：初版落地资源/出兵/易主三个原子接口；易主打通依赖 Army 模块提案。
