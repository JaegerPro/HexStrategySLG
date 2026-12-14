# AGENTS.md — Variant_Strategy 全局协作公约（agent 必读，第一条规则）

本文件是所有负责本仓库 `Variant_Strategy` 代码的 agent 的**最高优先级约束**。
目标：多 agent 并行开发、互不干扰；每个 agent 只在自己的模块里提供 C++ 能力（**蓝图暴露 = 可选包装，不是交付要求**；2026-09-28 用户决定不再写蓝图）。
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
| 建造模块 agent | `SubSystem/Domain/BuildingSubsystem.*`, `Entity/BuildPreview.*` | 建造目录 / 注册表 / 预览 Ghost |
| **数据 / 配置层（共享）** | `Data/ConfigInject.*`, `Config/*.ini` | 数值配置中心：ini 段/键/值 → 字段反射注入（见 §6"数值只住一处"）。改它影响所有走配置的类，动前与用户确认 |
| 回合模块 agent | `SubSystem/TurnSubsystem.*` | 流式回合时钟 |
| 交互模块 agent | `SubSystem/InteractionSubsystem.*` | 交互模式栈 |
| 选中模块 agent | `SubSystem/SelectionSubsystem.*` | 选中 / 悬停状态 |
| 地图门面 agent | `SubSystem/HexMapSubsystem.*` | 实体登记表 + 网格门面（核心，改签名需提案）。见 `contracts/HexMapSubsystem.contract.md` |
| 外交模块 agent | `SubSystem/DiplomacySubsystem.*` | 阵营关系 / 结盟提议 / 消息与事件流。见 `contracts/DiplomacySubsystem.contract.md` |
| 敌方 AI 模块 agent | `SubSystem/EnemyAI/*` | 敌方决策总指挥 + 行为子类 + 共享查询。见 `contracts/EnemyAI.contract.md` |
| 实体模块 agent | `Entity/*` ——**不含 `HexSoldier.*` 与 `TroopVisualComponent.*`**（含 `HexEntity` / `HexCity` / `HexBuilding` / `AutoAttackComponent`） | 地图实体与驻防索敌组件 |
| 军队模块 agent | `Entity/HexSoldier.*`, `Entity/TroopVisualComponent.*`，及待建 `Entity/HexArmy.*` / `SubSystem/ArmySubsystem.*` | 士兵/单位（移动、战斗、血量、回合重置、编组）+ 小兵视觉表现。见 `contracts/Army.contract.md` |
| 高光模块 agent | `SubSystem/HighlightSubsystem.*` | 高光展示器（World 级，唯一写 HISM 槽1） |
| 消息模块 agent | `SubSystem/MessageSubsystem.*`, `UI/MessageLogWidget.*` | 全局消息中心（收/存/发 + 外交桥接）与右下角播报条。见 `contracts/MessageSubsystem.contract.md` |
| 记录/回放 agent | `SubSystem/Record/*`（**不含** `MessageSubsystem.*`） | 指令谱（录制 / 回放）+ 棋谱 / 状态指纹。新功能接入入口是 `HexCommandCall.h` 的 `HEX_REPLAY_CALL`，一律不改本模块。见 `contracts/Record.contract.md` |
| 函数库模块 agent | `FunctionLibrary/*` | 蓝图函数库（如 HexMathLibrary） |
| UI 模块 agent | `UI/*`（Widget 与 `HexBillboardRenderer.*`）+ `SubSystem/UIManagerSubsystem.*`（层级 UI 栈：是子系统故放 `SubSystem/`，仍归本 agent） | 界面层。见 `contracts/UIManagerSubsystem.contract.md` |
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
- 调能力：只调对方 **公开的** 接口（`.h` 里 `public` 的函数；带不带 `UFUNCTION(BlueprintCallable/Pure)` 都能调）。
- 收通知：只绑对方公开的**动态多播委托**（`DECLARE_DYNAMIC_MULTICAST_DELEGATE_*`；标 `BlueprintAssignable` 只是可选）。
- **给玩家看的事件播报统一走 `UMessageSubsystem::PostMessage`**（右下角播报条 / 消息面板订阅它），别各模块自己弹 UI；调试用的全量事件流另说。
- 想了解别人模块能干什么：**只读它的 `.h` 和 `contracts/<它>.contract.md`**，绝不打开 `.cpp`。
- 需要别人新增接口：在对方契约 `## 待办/依赖` 写一条 TODO，并**在回复里明确告知用户**，由用户协调。不要自己动手。

---

## 4. 蓝图暴露：**可选**（2026-09-28 起，不再是交付要求）

**背景**：用户 2026-09-28 决定不再写蓝图。本条从"必做"降级为"可选"：

- **不再要求**给新接口加 `UFUNCTION(BlueprintCallable/Pure)`、`UPROPERTY(BlueprintReadWrite/ReadOnly/Assignable)`、`BlueprintImplementableEvent`。C++ 调 C++ 直接用 `public` 函数即可。
- **已有的蓝图宏不要顺手删**：Content 下有 28 个蓝图资产仍在用其中一部分（有证据在用的：`BP_Army` 的 `OnAttack` / `OnTacticalStepEvent` / `FindHostileSoldiersInRange`，`BP_City`/`BP_Building` 的 `FactionColorParamName`，以及 28 个 `UCLASS(Blueprintable)` 子类）。要摘宏必须先确认资产，别谁看见谁删。
- 若某接口**确实**要给蓝图用（现在或将来），再按老格式加：`UFUNCTION(BlueprintCallable/Pure, Category="Xxx")` + 中文注释；跨模块通知用委托；枚举/结构体 `UENUM/USTRUCT(BlueprintType)`；`Category` 只在加了蓝图宏时才要求。
- **仍然不变的两条**：
  - 内部实现（helper、`Registry`、`ReferencedEntities`、缓存、计时器、裸指针）一律 `private` / `protected`，对外只留 public 函数；
  - **C++ 只写原子功能，不擅自拼装跨模块的多步玩法流程**（那是调用方/协调者的活）。
- 各 `contracts/*.contract.md` 里旧的"对外能力：只暴露 `BlueprintCallable/Pure`…"措辞属**历史措辞**，按本条理解，不逐份回改。

---

## 5. 提交前自检清单（回复里逐项打勾）

- [ ] 我改的文件全在我名下文件夹？是 / 否
- [ ] 我是否动了共享文件？否 / 已走提案流程
- [ ] 新公开接口都有中文注释（写在 `.h` 声明上方）？是（**蓝图宏可选**：加了才需要 `Category`；没加不算违规）
- [ ] 新跨模块通知都用动态多播委托（不互相直接回调）？是
- [ ] **我跑过验收门**并把判决行原样贴在回复里（`accept.ps1`，见 §8）？是
- [ ] 若有行为变化：我是"**先看到门变红**、才重存基线"？是 / 无行为变化
- [ ] 我在 `MODULE_INDEX.md` 登记了新公开接口？是
- [ ] 我在 `contracts/` 下新建/更新了本模块契约（只改**当前**接口/规则，未追加历史日志）？是
- [ ] 编译无新增 warning？是
- [ ] 我这步只做了一小步，并已用中文汇报"改了什么 / 为什么 / 下一步"？是
- [ ] 我的回复**结论先行、≤10 行、没写成文章**（`RULE.mdc` 铁律 8）？是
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
- **数值只住一处（2026-09-29 立）**：可调数值一律放 `Config/*.ini`（纯文本，段/键/值 + 行尾注释；键带 `.` 可写 TMap 键与结构体成员），由 `Data/ConfigInject` 按类名反射注入；**类里不写加载/查询配置的代码**，字段就是普通 `UPROPERTY`。禁止"同一个数值在代码 + 蓝图资产 + 配置表各存一份"——那就是"同一问题两个答案"，必然互相打架。

---

## 7. 工作节奏与规范维护（运行时铁律见 `RULE.mdc`，已 `alwaysApply` 自动生效）

> `RULE.mdc` 是每次对话自动注入的唯一硬铁律（底线 8 条 + 灵活工作节奏），你不用等用户提醒，自己照做；执行方式保持灵活，别死板。本节约作 AGENTS.md 侧的补充与兜底。

- **回复格式是硬要求（铁律 8）**：结论先行、默认 ≤10 行 / ≤5 个要点、不贴代码；细节写进文档只给指针。**这条最易在多轮后漂移**（用户反馈过），每次回复前自查一遍；用户要"展开"再展开。

- **动手前先沟通确认**：改代码前先对齐"问题是什么 + 怎么解决"，达成共识再动手，不闷头自决方向；小修可边做边说，改接口/方案/多文件等大动作必须先给思路等用户点头。
- **高危操作必须停下等确认**：改共享类型签名 / 删改公开接口 / 动基类或别人文件夹——无权自决，先汇报等用户点头。
- **改动是"改写"不是"追加"**：契约/`MODULE_INDEX` 只记当前状态，历史留 `contracts/<模块>.history.md`，单契约≤~80行、MODULE_INDEX≤~150行，超限就压缩旧描述、把历史外移。
- **新约定写回**：确立的新约定写入本文件与 `CONTRIBUTING.md`，汇报提一句。

---

## 8. 自检与验收（**agent 自己就能跑，不要等人问**）

验收脚本在 `Saved/runcmd/`。**唯一入口 `accept.ps1`**：一条命令、一个判决（`ALL GREEN` / `SEE ABOVE`），报告落在 `Saved/Replay/accept_report.txt`。新加的判据一律接进 `accept.ps1`（不许再造第二个门）。

| 你动了什么 | 跑什么 | 耗时 |
|---|---|---|
| 任何 C++（收尾必跑） | `powershell -NoProfile -ExecutionPolicy Bypass -File d:\UnrealProjects\DreamProject\Saved\runcmd\accept.ps1` | ~30s |
| 对象池 / 实体生命周期 | `accept.ps1 -Full`（+[2] 池顺序、[3] 池开关） | ~115s |
| 指令层 / 回放 / 指令谱 | `accept.ps1 -Feed`（+[F] 每种玩家指令都到达自己的处理器） | ~90s |
| 全部（交差前、或上面几处都碰了） | `accept.ps1 -Full -Feed` | ~175s |
| AI 决策/参数（单局不算数） | `ai_sweep.ps1 -Seeds 18627,1001,4242 -Turns 320 -Tag <标签>` 前后各跑一次 | 分钟级 |
| 只想尽快"看见效果"（不是看坏没坏） | `playtest.ps1`（跑一局 + 打印效果摘要 + 录出可回放文件，见 `PLAYTEST.md`） | ~1 分钟/局 |

判据含义：`[1]` 同构建两跑**逐小回合指纹一致**（实体/兵力/外交/任务/资源/归属/区域…）· `[S]` 结构（塔穿透、未登记文件、池残留告警、指令自检、指令层）· `[2]` 池复用**别人**不影响战局 · `[3]` 开池/关池不影响战局 · `[F]` 每种玩家指令都到达自己的处理器。

**四条纪律（都是踩过坑写下的）**
1. **没编译就没有门**：`verify.ps1` 有陈旧二进制守卫（源码比 DLL 新 → 直接判 `INVALID`，不出判决）。先 `Build.bat DreamProjectEditor Win64 Development -Project=<...>.uproject`，再跑门。
2. **行为改了 ⇒ 门必须先变红 ⇒ 才有资格重存基线**：`verify.ps1 -Mode savegolden`。顺序不能倒（先存后看 = 把 bug 盖章成真相）；也**不许为了让门变绿去改判据**（判据是规矩，动它要用户拍板）。
3. **红灯先读差异，别重跑碰运气**：`Saved/Replay/verify_report.txt` 列了前几处指纹差异（第几回合 / 哪个字段变了），按字段定位根因。
4. **AI 行为改动，单局不算数**：同种子前后对照（`ai_sweep.ps1` 换 `-Tag`）说话；"我看了一局觉得变强"不是证据。

> 汇报时**原样贴判决行**（含 GREEN/RED 与关键差异），不要只写"我测过了"。
>
> 想知道某个改动的**效果**（而不是"坏没坏"）：照 `PLAYTEST.md` 自己跑一局 —— 一条 `Replay.Auto <种子> <回合数>` 就能无人值守跑完、顺手录出一份可回放的文件。**别只让用户"跑跑试试"。**
