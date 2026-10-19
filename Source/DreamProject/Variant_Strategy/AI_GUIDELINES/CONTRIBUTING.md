# CONTRIBUTING.md — 新模块怎么建（agent 指南）

当你要新增一个子系统 / 实体 / 组件 / 函数库时，按本流程走，保证它从出生起就符合协作公约。

---

## A. 新建一个 World 级子系统（最常见）

1. **放对位置**：`SubSystem/<Xxx>Subsystem.h/.cpp`。
2. **基类与宏**：
   ```cpp
   UCLASS(Abstract)                  // 只有"将来要被蓝图继承"时才加 Blueprintable（2026-09-28 起非必需）
   class UXxxSubsystem : public UWorldSubsystem
   {
       GENERATED_BODY()
   public:
       virtual void Initialize(FSubsystemCollectionBase& Collection) override;
   };
   ```
3. **对外能力**：每个想给别的模块用的函数 = `.h` 里 `public` + 一句话中文注释（干什么、返回含义、边界）。
   只有"确实要给蓝图用"时才加蓝图宏（2026-09-28 起非必需）：
   ```cpp
   UFUNCTION(BlueprintCallable, Category = "Xxx")   // 可选
   void DoSomething();
   ```
4. **跨模块通知**：用动态多播委托，别让别模块反过来调你。
   ```cpp
   DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnXxxChanged, int32, Value);
   UPROPERTY(BlueprintAssignable, Category = "Xxx")   // 标 BlueprintAssignable 可选
   FOnXxxChanged OnXxxChanged;
   ```
5. **蓝图事件钩子**：**已停用**（用户不写蓝图）。别再新增 `BlueprintImplementableEvent`；现存活的只剩 `AHexSoldier::OnAttack`（BP_Army 在用）。
6. **内部状态私有**：helper、`TMap` 缓存、`FTimerHandle` 等放 `private`，**不**加 `Blueprint*` 标记。
7. **取别的子系统**：`GetWorld()->GetSubsystem<UHexMapSubsystem>()`，不缓存裸指针跨模块持有。

---

## B. 新建一个地图实体

1. 放 `Entity/Hex<Xxx>.h/.cpp`，继承 `AHexEntity`。
2. 类型/阵营唯一真相放 `Info`（沿用 `FHexEntityInfo`）；不要自己另起一套坐标体系。
3. `BeginPlay` 里 `RegisterEntity`（已在 `HexMapSubsystem` 收口）；需要初始化坐标走 `InitEntity` / `InitAllEntities`。
4. 对外能力保持 `public` + 中文注释；蓝图宏可选（见 A.3）。

---

## C. 新建后必须登记（否则别的 agent 不知道你能给什么）

1. 在 `MODULE_INDEX.md` 对应小节追加你的公开接口（函数 / 委托 / 属性 / 枚举 / 结构体）。
2. 在 `contracts/` 下新建 `Xxx.contract.md`，按 `templates/module_contract.md` 填写（对外接口、依赖、禁区、待办）。
3. 若新模块依赖别的模块新增接口，在对方 `contracts/*.contract.md` 的 `## 待办/依赖` 写 TODO，并在回复告知用户。

---

## D. 想改共享类型（HexGridManager / StrategyGameMode / HexMapSubsystem…）

**不要直接改签名。** 流程：
1. 在对应契约 `## 待办/依赖` 写提案（要改什么、为什么）。
2. 回复里明确告诉用户"需要 X 模块改 Y，请协调"。
3. 等用户拍板后，由"架构守护者"或用户授权的 agent 执行。

---

## E. 自检（交付前）

见 `AGENTS.md` §5。重点：只动自己文件夹、公开接口有中文注释、更新了 `MODULE_INDEX.md` 和契约、编译无新 warning。

**另外：收尾必须自己跑验收门** —— `Saved\runcmd\accept.ps1 -Full -Feed`（新模块/大改动），判决行原样贴进汇报；红灯先读差异说明根因，**不要自己重存基线**（那是用户的决定）。判据清单与四条纪律见 `AGENTS.md` §8。

**改的是"行为"**（AI 决策 / 数值 / 规则）时，还要**自己看见效果**：动手前先按 `PLAYTEST.md` 记一份基线（`Replay.Auto <种子> <回合数>` 跑一局，或 `ai_sweep.ps1` 三种子），改完再跑同一个种子，汇报里写"改前 → 改后"的数字。别只让用户跑跑试。
