# CONTRIBUTING.md — 新模块怎么建（agent 指南）

当你要新增一个子系统 / 实体 / 组件 / 函数库时，按本流程走，保证它从出生起就符合协作公约。

---

## A. 新建一个 World 级子系统（最常见）

1. **放对位置**：`SubSystem/<Xxx>Subsystem.h/.cpp`。
2. **基类与宏**：
   ```cpp
   UCLASS(Blueprintable, Abstract)   // 需要蓝图派生的具体类时用 Blueprintable
   class UXxxSubsystem : public UWorldSubsystem
   {
       GENERATED_BODY()
   public:
       virtual void Initialize(FSubsystemCollectionBase& Collection) override;
   };
   ```
3. **对外能力**：每个想给用户/别的模块用的函数：
   ```cpp
   // 一句话中文说明：干什么、返回含义、边界
   UFUNCTION(BlueprintCallable, Category = "Xxx")
   void DoSomething();
   // 纯查询用 BlueprintPure
   UFUNCTION(BlueprintPure, Category = "Xxx")
   bool TryGet(int32& Out) const;
   ```
4. **跨模块通知**：用动态多播委托，别让别模块反过来调你。
   ```cpp
   DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnXxxChanged, int32, Value);
   UPROPERTY(BlueprintAssignable, Category = "Xxx")
   FOnXxxChanged OnXxxChanged;
   ```
5. **留用户实现钩子**：
   ```cpp
   UFUNCTION(BlueprintImplementableEvent, Category = "Xxx")
   void BP_OnXxxHappened();
   ```
6. **内部状态私有**：helper、`TMap` 缓存、`FTimerHandle` 等放 `private`，**不**加 `Blueprint*` 标记。
7. **取别的子系统**：`GetWorld()->GetSubsystem<UHexMapSubsystem>()`，不缓存裸指针跨模块持有。

---

## B. 新建一个地图实体

1. 放 `Entity/Hex<Xxx>.h/.cpp`，继承 `AHexEntity`。
2. 类型/阵营唯一真相放 `Info`（沿用 `FHexEntityInfo`）；不要自己另起一套坐标体系。
3. `BeginPlay` 里 `RegisterEntity`（已在 `HexMapSubsystem` 收口）；需要初始化坐标走 `InitEntity` / `InitAllEntities`。
4. 暴露给蓝图的能力同样用 `BlueprintCallable/Pure` + 中文注释 + `Category`。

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

见 `AGENTS.md` §5。重点：只动自己文件夹、公开接口有中文注释+Category、更新了 `MODULE_INDEX.md` 和契约、编译无新 warning。
