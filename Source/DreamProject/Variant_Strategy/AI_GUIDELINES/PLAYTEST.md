# PLAYTEST.md — agent 自己看效果（观测与对照手册）

> 改完**不要问用户"你跑跑试试"**。一局游戏、一份日志、一张对照表，你自己就能看见效果。
> 本文件讲"**怎么看见效果**"；"**有没有改坏**"见 `AGENTS.md` §8（验收门 `accept.ps1`）。

---

## 1. 跑一局给自己看（无人值守，一条命令）

**首选**：`Saved\runcmd\playtest.ps1` —— 它包了下节那条命令，并把结果直接打成摘要（跑完顺手把这一局录成可回放文件，连"给人看"的两行命令一起给你）：

```powershell
powershell -File d:\UnrealProjects\DreamProject\Saved\runcmd\playtest.ps1
powershell -File d:\UnrealProjects\DreamProject\Saved\runcmd\playtest.ps1 -Seed 1001 -Turns 320 -Tag after -ExtraCmds "Hex.AI.TargetWeight 300"
```

输出形如（真实一次）：
```
end T200 (cap 200)   early-end=no   seconds=53.4
game end: none (still fighting at T200)
leader: F5 = 9/25 (36%)    factions alive: 8
captures=32    entity peak=256    warnings=66317
AI failure profile: famine=1681  path-fail=50164  no-path=3549  recruit-denied=4684
recorded replay: .../commands_20260929_165156.replay
```

等价手写版（脚本内部就是这条；`-ExtraCmds` 会插在中间）：

```bat
"D:\Program Files\Epic Games\UE_5.7\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" ^
  d:\UnrealProjects\DreamProject\DreamProject.uproject -game -nullrhi -unattended -nosplash ^
  -Map=/Game/Variant_Strategy/LVL_Strategy ^
  -abslog=d:/UnrealProjects/DreamProject/Saved/Replay/mycheck.log ^
  -ExecCmds="Hex.PlayerAI 1,Hex.EndOnPlayerOut 0,Replay.Auto 18627 200"
```

- `Replay.Auto <种子> <回合数>` —— 自动逐小回合推进、跑完**自动退出**；中途 `[对局]` 结束会自己收工（回合数给大点没关系）。**顺手把这一局录成 `Saved/Replay/commands_*.replay`**，可以直接拿去回放 / 给人看。
- `Hex.PlayerAI 1` —— 玩家阵营也交给 AI。**不开的话那一家全程静止，你量到的是"半个游戏"。**（跑完记得它是内存开关，不影响默认。）
- `Hex.EndOnPlayerOut 0` —— 玩家被灭不结束，长局能一直打到只剩一方。
- 耗时：320 回合约 40~70s（headless）。
- 另有校验模式：`Replay.Auto <种子> <回合数> <期望指纹文件>` —— 逐小回合比指纹，不一致当场点名（回归用）。

**多配置 / 多种子对照**直接用现成的对照台（它包了上面这条命令并打印一张表）：

```powershell
powershell -File d:\UnrealProjects\DreamProject\Saved\runcmd\ai_sweep.ps1 -Seeds 18627,1001,4242 -Turns 320 -Tag before
# ...改代码 / 换旋钮...
powershell -File d:\UnrealProjects\DreamProject\Saved\runcmd\ai_sweep.ps1 -Seeds 18627,1001,4242 -Turns 320 -Tag after -ExtraCmds "Hex.AI.TargetWeight 300"
```

输出：`种子 | 结束回合 | 是否提前收场 | 领跑者(城数/占比) | 存活势力数 | 城池易主次数`。

---

## 2. 怎么"看"：日志里该读哪几行

| 你想知道 | 关键词（`-abslog` 那份日志里） |
|---|---|
| AI 每回合在干什么 | `[EnemyAI] === T<t> 阵营<F> 开始：命令书=… 发展封顶=… 城=… SupplyRange=… 阈值=…` 与 `… 结束：剩余书=…，攻城/攻军=… 次，支援=… 次，发展=… 次` |
| 逐个决策（谁、第几回合、什么令、谁驱动） | `[操作谱] T<t>/S<s> 阵营<F> … \| 驱动=` |
| 破城易主 | `[City(q,r)] CaptureCity: 易主=… 守军变更 … 城防=…` |
| 结局 | `[对局] T<t> 对局结束：…`（只剩一方 = 统一；玩家出局） |
| 逐小回合状态（两版对比看这个） | `[Replay] T<t>/S<s> hash=… 实体=… fac=… trp=… mis=… dip=… res=… sup=… hp=… own=… reg=… rel=…` |
| 回放/录制状态 | `[指令回放] …`、`[指令谱] 状态=…`、`HexReplay.CommandInfo` |
| AI 是不是在干傻事 | `Warning` 里的 `断粮饥荒` / `断粮减员` / `取执行位置失败` / `FindPath 不可达` / `征兵被拒` —— 这些涨了就是"兵在饿 / 在撞墙 / 在空转" |
| 负载代价 | 指纹里 `实体=` 的最大值、整局耗时、日志行数（报"峰值实体 203→212"比"感觉变卡了"强） |

一次把关键行摘出来（PowerShell）：

```powershell
$f = 'd:\UnrealProjects\DreamProject\Saved\Replay\mycheck.log'
Select-String $f -Pattern '\[对局\]|CaptureCity: 易主' | Select-Object -Last 20 -ExpandProperty Line   # 结局 + 最后几次易主
Select-String $f -Pattern '阵营6 结束' | Select-Object -Last 12 -ExpandProperty Line                  # 某一家每回合动作构成
Select-String $f -Pattern '断粮饥荒|取执行位置失败' | Measure-Object | Select-Object -ExpandProperty Count  # 失败画像条数
```

---

## 3. A/B 的纪律（不然"看得见"也白看）

1. **同种子、同回合数、只动一个变量** —— 一次换两个，你就分不清是谁的功劳。
2. **参数类先试 CVar，别重编译**：`Hex.AI.Budget <基数> <每城加书>` / `Hex.AI.TargetWeight <权重>` / `Hex.PoolEnabled` / `Hex.PoolOrder` / `Hex.TroopLight` / `Hex.TroopMeshBudget` / `Hex.EndOnPlayerOut`。
3. **一局不算数**：至少 3 个种子看**趋势**（都变好 / 都变坏），别拿单局特例下结论。
4. **汇报写数字**：如"领跑者 21/23(91%)→12/23(52%)、易主 32→64、断粮报警 4962→14440"，而不是"感觉更活跃了"。
5. **"回放指纹变了"是正常信息，不是错误**：绝大多数行为改动都会让指纹变。门红了就按 `AGENTS.md` §8 读差异、判断是否预期；**是否重存基线由用户拍板**，不是你能自己决定的。

---

## 4. 要看画面（视觉类改动）

- 去掉 `-nullrhi`、加窗口：`-game -windowed -resx=1920 -resy=1080`，再用引擎自带的 `HighResShot 1920x1080`（或 `Shot showui`）截图。
- 截图落点由引擎决定，本机上出现过 `Saved/AutoScreenshot.png`；找最新图：
  `Get-ChildItem d:\UnrealProjects\DreamProject\Saved -Recurse -Filter *.png | Sort-Object LastWriteTime -Descending | Select-Object -First 3 FullName`
- 兵多先压负载（这两项是"GPU 尖峰"的第一刀）：`Hex.TroopLight 1`（每队≤8、关阴影/光追）、`Hex.TroopMeshBudget <N>`（每帧建兵上限）。
- 注意：带渲染跑会比 headless 慢很多，且本机有过 GPU 挂起(TDR)史 ⇒ **别在无人值守的长跑里开高画质**。

---

## 5. 交给人看（需要演示时）

别只说"你跑跑试试"。直接把**文件路径 + 两行命令**给他：

```
Hex.EndOnPlayerOut 0
HexReplay.Play d:/UnrealProjects/DreamProject/Saved/Replay/commands_<时间戳>.replay
```

- 回放**必须从第 0 回合的新局开始**（已经过回合会被明确拒绝并提示怎么起步）。
- 要看带动画：末尾加参数 `-1 0 0.1 1 30`（= 全速跳到 T30，之后每小回合停 0.1 秒、带演出，跑到结束）；想短一点把 `-1` 换成回合数（如 `120`）。
- 这些谱基本都是"玩家那家第 9 回合就被灭"的 AI 对战局 ⇒ **`Hex.EndOnPlayerOut 0` 必须先敲**，否则一开局就收场。
