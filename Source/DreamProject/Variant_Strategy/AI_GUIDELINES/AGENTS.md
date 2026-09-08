# AGENTS.md — Variant_Strategy 全局协作公约（agent 必读，第一条规则）

本文件是所有负责本仓库 `Variant_Strategy` 代码的 agent 的**最高优先级约束**。
目标：多 agent 并行开发、互不干扰；每个 agent 只把"能力"暴露成蓝图接口，由用户在蓝图里总装。
**最终决策权与责任始终在人（用户）手里**：agent 只建议、不拍板；任何改动用户保留随时否决与回滚的权利。

---

## 0. 开工顺序（每次任务第一步）

1. 读 `MODULE_INDEX.md` —— 看现有所有公开 API（别人能给我什么）。
2. 读你要改/新建模块对应的 `contracts/<模块>.contract.md`（没有就按 `templates/module_contract.md` 新建）。
3. 新建模块额外读 `CONTRIBUTING.md`。
4. 如需改共享类型，先读其契约里的"待办/依赖"，确认是否已授权。

---

## 1. 目录所有权表（你只改自己名下的）

| 所有者（agent 角色） | 文件夹 / 文件 | 说明 |
|---|---|---|
| 建造模块 agent | `SubSystem/BuildingSubsystem.*`, `SubSystem/BuildPreview.*` | 建造目录 / 注册表 / 预览 |
| 回合模块 agent | `SubSystem/TurnSubsystem.*` | 流式回合时钟 |
| 交互模块 agent | `SubSystem/InteractionSubsystem.*` | 交互模式栈 |
| 选中模块 agent | `SubSystem/SelectionSubsystem.*` | 选中 / 悬停状态 |
| 地图门面 agent | `SubSystem/HexMapSubsystem.*` | 实体登记表 + 网格门面（核心，改签名需提案）。见 `contracts/HexMapSubsystem.contract.md` |
| 外交模块 agent | `SubSystem/DiplomacySubsystem.*` | 阵营关系 / 结盟提议 / 消息与事件流。见 `contracts/DiplomacySubsystem.contract.md` |
| 敌方 AI 模块 agent | `SubSystem/EnemyAISubsystem.*`, `SubSystem/EnemyAIAction.h/.cpp`, `SubSystem/EnemyAIAction_*.h/.cpp`, `SubSystem/EnemyAIQueries.*` | 敌方决策总指挥 + 行为子类 + 共享查询。见 `contracts/EnemyAI.contract.md` |
| 实体模块 agent | `Entity/*` ——**不含 `HexSoldier.*` 与 `TroopVisualComponent.*`**（含 `HexEntity` / `HexCity` / `HexBuilding` / `AutoAttackComponent`） | 地图实体与驻防索敌组件 |
| 军队模块 agent | `Entity/HexSoldier.*`, `Entity/TroopVisualComponent.*`，及待建 `Entity/HexArmy.*` / `SubSystem/ArmySubsystem.*` | 士兵/单位（移动、战斗、血量、回合重置、编组）+ 小兵视觉表现。见 `contracts/Army.contract.md` |
| 高光模块 agent | `SubSystem/HighlightSubsystem.*` | 高光展示器（World 级，唯一写 HISM 槽1） |
| 函数库模块 agent | `FunctionLibrary/*` | 蓝图函数库（如 HexMathLibrary） |
| UI 模块 agent | `UI/*`（含 `UIManagerSubsystem.*` 与 `HexBillboardRenderer.*`） | 界面与层级 UI 栈。见 `contracts/UIManagerSubsystem.contract.md` |
| **架构守护者 / 用户（只读！）** | `Core/HexGridManager.*`, `Core/StrategyGameMode.*`, `Core/StrategyPawn.*`, `Core/StrategyPlayerController.*`, `Core/VariantStrategyLog.*` | 共享基类 / 玩家层 / 总装入口 / 统一日志分类 |

> 规则：agent **只写自己名下的 `.h`/`.cpp`**。上面"架构守护者"一行的文件**只能读、不能改签名**。
> 要改必须先在对应契约 `## 待办/依赖` 提提案，等用户拍板。

---

## 2. 禁区清单（违反 = 任务失败）

- ❌ 修改自己文件夹外的任何 `.h`/`.cpp`。
- ❌ 在别人的 `.cpp` 里加代码 / 调别人的私有成员。
- ❌ 直接 `#include` 别模块私有实现去改它的状态。
- ❌ 修改共享类型（`HexGridManager` / `StrategyGameMode` / `StrategyPawn` / `StrategyPlayerController` / `HexMapSubsystem`）的公开签名、枚举、结构体布局。
- ❌ 改 `AI_GUIDELINES/` 与 `.codebuddy/rules/` 下的规范文件（它们是规矩本身，改需用户同意）。
- ❌ 把内部 helper / Registry / 缓存 / 原始指针暴露到蓝图或别的模块。

---

## 3. 模块间通信规范（只走公开面）

- 取别的子系统：`GetWorld()->GetSubsystem<UXxx>()`，**不要缓存裸指针跨模块持有**。
- 调能力：只调对方 **公开的** `UFUNCTION(BlueprintCallable)` / `BlueprintPure`。
- 收通知：只绑对方 **`BlueprintAssignable`** 委托（`DECLARE_DYNAMIC_MULTICAST_DELEGATE_*`）。
- 想了解别人模块能干什么：**只读它的 `.h` 和 `contracts/<它>.contract.md`**，绝不打开 `.cpp`。
- 需要别人新增接口：在对方契约 `## 待办/依赖` 写一条 TODO，并**在回复里明确告知用户**，由用户协调。不要自己动手。

---

## 4. 蓝图暴露规范（用户要拿来组装）

每个子系统 / 实体对"用户"暴露的，只有蓝图节点。请遵守：

- 对外能力：`UFUNCTION(BlueprintCallable)` 或 `BlueprintPure`，带 **中文注释** 和 `Category="Xxx"`。
- 只读状态：`UPROPERTY(BlueprintReadOnly)` 或 `BlueprintPure` 取值函数；不要暴露 private。
- 跨模块通知：`UPROPERTY(BlueprintAssignable)` 委托，命名 `OnXxx`。
- 留用户实现逻辑：`UFUNCTION(BlueprintImplementableEvent)`（如 `HexSoldier` 的 `OnMoveFinished`）。
- 枚举 / 结构体：`UENUM(BlueprintType)` + `UMETA(DisplayName=...)`；`USTRUCT(BlueprintType)` + `UPROPERTY(EditAnywhere, BlueprintReadWrite)`。
- 子系统类：`UCLASS(Blueprintable)`（允许蓝图派生的具体类）；若仅供 C++ 继承且不需蓝图派生，可 `Abstract`。
- 内部实现（helper、`Registry`、`ReferencedEntities`、缓存、计时器）一律 `private` / `protected`，不暴露、不加 `Blueprint*` 标记。
- **C++ 只写原子功能，不拼装玩法流程**：每个节点做一件事（计算/查询/状态变更）。跨模块多步流程（点击→验证→生成、战斗→结算→回合推进）留给蓝图串。C++ 是积木，蓝图是搭积木的手。

---

## 5. 提交前自检清单（回复里逐项打勾）

- [ ] 我改的文件全在我名下文件夹？是 / 否
- [ ] 我是否动了共享文件？否 / 已走提案流程
- [ ] 新公开 `UFUNCTION` 都有中文注释 + `Category` + `BlueprintCallable`/`Pure`？是
- [ ] 新跨模块通知都用 `BlueprintAssignable` 委托？是
- [ ] 我在 `MODULE_INDEX.md` 登记了新公开接口？是
- [ ] 我在 `contracts/` 下新建/更新了本模块契约（只改**当前**接口/规则，未追加历史日志）？是
- [ ] 编译无新增 warning？是
- [ ] 我这步只做了一小步，并已用中文汇报"改了什么 / 为什么 / 下一步"？是
- [ ] 我已附**实现摘要（3~5 句人话，不贴代码）**：动了哪几个类、用了什么机制（委托/子系统/override 等）、关键决策点？是
- [ ] 我是否触及"高危操作"（改共享类型签名 / 删公开接口 / 动基类）？否 / 已停下等用户确认
- [ ] 我确立的新约定是否已写回 `AGENTS.md` / `CONTRIBUTING.md`？是（若无新约定填"否"）

---

## 6. 风格约定（只记反直觉铁律，代码里能看出的不写）

- **注释只写为什么/边界/陷阱**：一句话能说清就别写三行；禁止论文式长段、自我重复、解释显而易见的东西。
- **函数注释要简短**：只一句话说清"这个函数干什么" + 必要参数含义；不写长篇背景、不重复函数名已表达的信息、不堆示例。
- **注释不替代 log**：运行时应让用户（不读源码）知道的事（实体生成/销毁、回合推进、易主、寻路失败、资源不足扣减等）必须用 `UE_LOG`，不要写成注释或 `ensure` 吞掉。
- **统一日志分类**：所有项目自身日志用 `LogVariantStrategy`（见 `Core/VariantStrategyLog.h`）。分级：`Log`=流程/状态变化、`Warning`=异常分支、`Error`=不该发生；调试临时输出禁止提交（或包 `#if WITH_EDITOR`）。
- **禁止纯转接函数**：只转发、无额外逻辑/语义的空壳包装一律不要写（如 `SetGarrisonTroops` 直接转 `SetTroops`）。调用方直接调底层；要收口就改底层。
- **函数体过长必须有拆分理由**：单函数超过 ~30 行需说明为何不能拆；禁止为"显得严谨"写冗长分支。

---

## 7. 工作节奏与规范维护（运行时铁律见 `RULE.mdc`，已 `alwaysApply` 自动生效）

> `RULE.mdc` 是每次对话自动注入的唯一硬铁律（底线 4 条 + 灵活工作节奏），你不用等用户提醒，自己照做；执行方式保持灵活，别死板。本节约作 AGENTS.md 侧的补充与兜底。

- **动手前先沟通确认**：改代码前先对齐"问题是什么 + 怎么解决"，达成共识再动手，不闷头自决方向；小修可边做边说，改接口/方案/多文件等大动作必须先给思路等用户点头。
- **高危操作必须停下等确认**：改共享类型签名 / 删改公开接口 / 动基类或别人文件夹——无权自决，先汇报等用户点头。
- **改动是"改写"不是"追加"**：契约/`MODULE_INDEX` 只记当前状态，历史留 `contracts/<模块>.history.md`，单契约≤~80行、MODULE_INDEX≤~150行，超限就压缩旧描述、把历史外移。
- **新约定写回**：确立的新约定写入本文件与 `CONTRIBUTING.md`，汇报提一句。
