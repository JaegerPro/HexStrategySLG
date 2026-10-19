# Variant_Strategy · 多 Agent 协作宪法（人类阅读版）

这个文件夹是给 **AI agent** 看的"协作规矩"，也是给你（项目所有者 / 裁决者）看的"边界说明书"。
你**不必逐行读 C++**，但保留随时翻阅 `.h` 源码的权利——agent 每次交付都会附"实现摘要"（非代码）让你掌握脉络，**最终决策权与责任在你手里**，agent 只建议不拍板。

---

## 1. 这个文件夹里有什么

| 文件 | 给谁看 | 干什么 |
|---|---|---|
| `AGENTS.md` | agent（必读） | 全局公约：目录所有权表、禁区、通信规范、蓝图暴露（**2026-09-28 起可选**）、自检清单 |
| `MODULE_INDEX.md` | agent + **你** | 所有模块真实公开 API 速查表（C++ 侧唯一真相；`[Pure]/[Callable]` 是沿用旧蓝图口径的标记） |
| `CONTRIBUTING.md` | agent | 新模块怎么建、怎么暴露、怎么提依赖 |
| `templates/module_contract.md` | agent | 模块契约模板（一个模块一份，声明它对外给什么、依赖别人什么、绝不碰什么） |
| `contracts/*.contract.md` | agent | 各模块契约（一模块一份：对外给什么 / 依赖什么 / 绝不碰什么） |
| `contracts/history/*.history.md` | **你**（复盘时才翻） | 契约变更史归档，**AI 默认不读**（契约本体只记当前状态） |
| `PLAYTEST.md` | agent（写行为类改动时） | **自己看效果**：无人值守跑一局 / 日志读哪几行 / A-B 纪律 / 看画面 / 怎么把回放交给你 |

另外还有自动加载钩子：仓库根 `.codebuddy/rules/variant_strategy_conventions/RULE.mdc`
——**你不用管它**，它会让 CodeBuddy 每次聊到 `Variant_Strategy` 代码时自动带上上面这些规矩。

还有三个"不在本目录、但 agent 必须知道"的东西：

- `Saved/runcmd/accept.ps1` —— **验收门唯一入口**（一条命令一个判决，见 `AGENTS.md` §8）；
- `Saved/runcmd/playtest.ps1` —— **一条命令跑一局并打效果摘要**（"自己看效果"首选，见 `PLAYTEST.md`）；
- `Saved/runcmd/ai_sweep.ps1` —— 多局对照台（AI 决策/参数改动时用，单局不算数）；
- `Saved/Replay/verify_report.txt` —— 红灯时的指纹差异就在里面。

---

## 2. 你的角色（你不必亲写每一行 C++，但握控制权）

- **当总架构师**：决定模块边界（谁负责哪个文件夹）。
- **当裁决者**：当 agent 说"我需要 X 模块加个接口"，你拍板，让对应 agent 去改。
- **串联由 C++ 侧完成**：模块之间的流程拼接（子系统 / 协调者）不再走蓝图 —— **2026-09-28 起蓝图不是必经环节**（用户决定不写蓝图）。

---

## 3. 让 agent 干活的标准流程

1. 你开一个 CodeBuddy 对话，只聊**一个模块**的任务。
2. CodeBuddy 会自动加载公约（见 `RULE.mdc`），agent 会自己读 `AGENTS.md` / `MODULE_INDEX.md` / 对应契约。
3. 你给的 prompt 照下面模板改（见末尾）。
4. agent 改完，会在回复里贴"自检清单"。你**不用 review 代码**，只看：
   - 它是否只动了自己文件夹；
   - `MODULE_INDEX.md` / 契约有没有更新；
   - 它给的公开接口清单（谁给什么）；
   - **它自己跑过验收门、并原样贴了判决行**（`Saved\runcmd\accept.ps1`，见 `AGENTS.md` §8；只看"我测过了"不算）。

> 原则：**agent 之间不直接对话、不直接改对方文件**。需要协作就通过"提案"经你中转。

---

## 4. 各模块能给你什么

直接看 [`MODULE_INDEX.md`](./MODULE_INDEX.md)。每个子系统的公开函数 / 委托 / 属性都列在那儿；蓝图宏只是**可选包装**（2026-09-28 起不再要求）。

---

## 5. 给 agent 的任务 prompt 模板（复制改括号里的内容）

```
你是 Variant_Strategy 的「<模块名>」模块负责 agent。
只改文件夹：Source/DreamProject/Variant_Strategy/<你的文件夹>。
任务：<一句话描述要做什么>

开工前先读：AGENTS.md → MODULE_INDEX.md → contracts/<本模块>.contract.md（没有就按 templates/module_contract.md 新建）；新模块能力另读 CONTRIBUTING.md。

要求：
- 对外能力 = `public` + 中文注释（蓝图宏可选，加了才要 Category）；跨模块通知用动态多播委托；
- 不要改其它文件夹的文件；
- 先拆 3~7 步小计划给我看，一次只做一步，每步中文精简汇报「改了什么/为什么/下一步」，不贴整段代码、说人话；
- 新约定写回 AGENTS.md；改完更新 MODULE_INDEX.md 和本模块契约；
- **收尾自己跑验收门**：`Saved\runcmd\accept.ps1`（碰了对象池/指令层/回放加 `-Full -Feed`），把判决行原样贴给我；红灯先讲差异根因，别自己重存基线；
- 回复里贴自检清单 + 公开接口清单。
```

---

## 6. 加新模块怎么办

让 agent 按 `CONTRIBUTING.md` 新建子系统 + 在 `MODULE_INDEX.md` 登记 + 新建 `contracts/<新模块>.contract.md`。串联由 C++ 侧（子系统 / 协调者）完成 —— 2026-09-28 起蓝图不是必经环节。
