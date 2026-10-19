# 区域（Region）契约

**一句话**：区域是地图上的**地块划分**（每格一个 `RegionId`），城池建城时按半径认领，先到先得。
它不是"现在谁的地盘"（那是 `OwnerFaction` 涂色），而是**以后做占领要抢的那个单元**。

## 1. 数据住哪

| 东西 | 住哪 | 谁写 |
|---|---|---|
| 每格所属区域 | `FHexTile::RegionId`（`Core/HexGridManager.h`，0 = 未划区） | `AHexGridManager::ClaimRegionTiles`（唯一实现） |
| 城领到的区域 id | `AHexCity::RegionId` | `AHexCity::ClaimRegion`（建城时申请一个） |
| 城要圈多大 | `AHexCity::RegionRadius`（默认 3，编辑期可调） | —— |
| 区域 id 发号 | `AHexGridManager::NextRegionId`（从 1 起；`ClearAll` 归零） | `AllocateRegionId()` |

**★契约**：区域是**地图划分**，城池没了 / 易主都不改它。改它只有两个入口：
`ClaimRegionTiles`（划区）与 `ClearAll`（清场）。若让它跟着城的生死走，就等于又做了
一个 `OwnerFaction`（那已经有了），失去意义。

## 2. 划分规则（唯一实现在 `AHexGridManager::ClaimRegionTiles`）

1. **先到先得**：只圈还没划区的格（别人划过的格不动）；
2. **跳过水面**：区域是"可占领的地块"，水里没得占；
3. **城本格无条件夺回**：先建的城半径盖住后建城的本格时，后者仍拿回自己的本格 ——
   否则它的区域会变成"没有中心的环"。这是"先到先得"唯一的例外。

划分**依赖城的注册顺序**（同一关卡内稳定）。所以它进了指纹的 `reg=` 通道：
换掉 actor 遍历顺序、改半径、改规则，都会在 `accept.ps1` 的 `[1]` 里当回合显形。

## 3. 视觉：第三张"一格一像素"查询表

与 `HexOwnerTex` / `HexHighlightTex` 同规格、同映射（格号 `(Q,R)` → 像素 `(Q+Bias, R+Bias)`，256×256、Nearest）。

`HexRegionTex`（**SRGB = false**，材质按原始字节读）：

| 通道 | 含义 |
|---|---|
| R | 区域 id 低 8 位（0 = 未划区） |
| G | 区域 id 高 8 位（id 上限 65535） |
| B | **逐边**的 6 位掩码：这条边对面的格不在同一区域就置位（见下方位序） |
| A | 255 = "这格有数据" |

**位序（★契约：两边共用的接口）**：

| bit | 方向（轴坐标增量） | 材质端 idx |
|---|---|---|
| 0 | (+1, 0) | 0 |
| 1 | (-1, 0) | 1 |
| 2 | (0, +1) | 2 |
| 3 | (0, -1) | 3 |
| 4 | (+1, -1) | 4 |
| 5 | (-1, +1) | 5 |

为什么是"逐边"而不是"整格是不是边界"：一格只有一个像素，塞不下"格内第几个像素"；
但"**哪条边**是边界"是逐格信息，塞得下 —— 于是材质只要知道"这个像素离哪条边最近"，
就能只画那一条边，得到真正的边界线（而不是把整格染色）。

**已知取舍**：地图外沿也算边界（区域最外圈有线）；**每一处边界两侧都置位**（区域↔区域、区域↔未划区
一视同仁）⇒ 线的粗细全图一致；格不存在 → 视为不同区域；两侧都没划区 → 不置位（荒地内部不长线）。
想让线细就把 `LineWidth` 调小。

## 4. 材质要做的四步（资产：`Content/Variant_Strategy/Core/Arts/M_HexMap`）

**① 复制现有那个 Custom 节点**：图里那个黄色方块，代码开头是
`float2 P = (WorldPos.xy - GridOrigin.xy) / max(HexSize, 0.001);`。选中它 `Ctrl+W` 复制。
复制是为了白拿 `WorldPos / GridOrigin / HexSize` 三个输入（已经接好了）。

**② 复制出来的那个：删掉原来的输出连线**（不然两张查表贴图会被喂错 UV），
把代码全选换成下面这段，输出类型设成 **Float 1**：

```hlsl
// 输入：WorldPos / GridOrigin / HexSize（复制时自带）
//       RegionMask(float) ← 接 HexRegionTex 采样框的 B 通道
//       LineWidth(float)  ← 线宽，0.05 ~ 0.15 好看；越大线越粗
float2 P = (WorldPos.xy - GridOrigin.xy) / max(HexSize, 0.001);
float q = (2.0 / 3.0) * P.x;
float r = (-1.0 / 3.0) * P.x + 0.5773503 * P.y;

// 立方坐标取最近格心：先各自 round，再修正一个轴让三者和为 0（★★这两步缺一不可：
// 只 round q/r 不做修正时，分数会落到 [-1,1] 之外 ⇒ 满屏都算"边界"，且形状与格子无关）
float cq = q, cr = r, cs = -q - r;
float rx = round(cq), ry = round(cs), rz = round(cr);
float ex = abs(rx - cq), ey = abs(ry - cs), ez = abs(rz - cr);
if (ex > ey && ex > ez)      rx = -ry - rz;
else if (ey > ez)            ry = -rx - rz;
else                         rz = -rx - ry;

float fq = cq - rx;                         // 相对本格中心的三个分量，各落在 [-0.5, 0.5]
float fr = cr - rz;
float fs = cs - ry;

// 归一化"到边的距离"：三者和为 0 ⇒ max-min 就是 0（格心）到 1（格边）的六边形半径。
// ★别用 max(|fq|,|fr|,|fs|)：那个量在**顶点**处会涨到 0.667（边中点才 0.5），
//   于是每个角上有一小块三角区被判成"在线上"⇒ 一坨亮斑，看起来就是锯齿。
float n = max(max(fq, fr), fs) - min(min(fq, fr), fs);

float w = max(LineWidth, fwidth(n));        // 至少一个像素宽 ⇒ 不出像素级锯齿
float LineMask = saturate((n - (1.0 - w)) / w);

// 六条边里是哪一条：三条"面对"(fq-fr / fr-fs / fs-fq) 里差最大的那条，用符号定方向（与 C++ 的 bit 位序一致）
float dqr = abs(fq - fr), drs = abs(fr - fs), dsq = abs(fs - fq);
float idx;
if (dqr >= drs && dqr >= dsq)      idx = (fq > fr) ? 4.0 : 5.0;   // (+1,-1) / (-1,+1)
else if (drs >= dsq)               idx = (fr > fs) ? 2.0 : 3.0;   // (0,+1)  / (0,-1)
else                               idx = (fq > fs) ? 0.0 : 1.0;   // (+1,0)  / (-1,0)

// 从 RegionMask(B 通道, 0..1) 里取出这一位 → 0 或 1
float byteVal = floor(RegionMask * 255.0 + 0.5);
float shifted = floor(byteVal / exp2(idx));
float bit = shifted - 2.0 * floor(shifted * 0.5);

return LineMask * bit;                      // 1 = 这里要画边界线
// 两个坑（都是实测踩的，别再踩）：
//   ① 变量别叫 `line` —— 它是 HLSL 关键字（几何着色器图元），报 "modifiers must appear before type"；
//   ② `LineWidth` 既然做成节点输入了，代码里就**不要再声明**它，否则报 "redefinition"。
```

**③ 给这个节点加两个输入**：`RegionMask`（接 `HexRegionTex` 采样框的 **B**）、
`LineWidth`（新建一个 Scalar Parameter，默认 `0.08`，以后调粗细就改它）。

**④ 用它**：输出 0~1 → `Lerp(原底色, 边界线颜色, 遮罩)` 接回 BaseColor；
想更醒目就直接接 Emissive。然后 Apply / Save。

**验证链路通没通**：勾 `AHexGridManager.bDebugAllTilesAreRegionBorder` →
整片地形**每条六边形边都亮** = 通了；没变化 = 采样参数名或输出连线不对（不是区域数据错）。确认后置回 false。

> C++ 侧已经先把 `HexRegionTex` 设上去了：材质里没有这个参数时 `SetTextureParameterValue`
> 是**静默空操作**，不会报错 —— 所以 C++ 可以先合，材质慢慢来。

## 4.5 区域与归属（谁的地盘）—— 2026-09-22 变更

**领地色 = 城的区域**。建城（`OnGridRegistered`：先 `ClaimRegion` 再 `SpreadTerritory`）与破城易主
（`CaptureCity`）都调用 `SpreadTerritory`，它现在涂的是**本城区域的全部格**，不再是"城周围半径 2"。

| | 以前 | 现在 |
|---|---|---|
| 建城涂色范围 | 城周围 `CaptureSpreadRadius`（默认 2） | 本城区域的全部格 + 可选的区域外额外半径 |
| `CaptureSpreadRadius` | 涂色半径 | **降级**为"区域之外额外多染一圈"，默认 **0** |
| 破城易主 | 只翻转半径 2 内的格 | **整个区域**一起换色 |
| 行军涂色 | 走到哪涂到哪 | **不变**（那是"推着战线走"的手感，也是补给线的来源） |

后果要说清楚（这是**故意的行为变更**，不是"没坏"）：领地从 ~19 格涨到一整个区域（最大 37 格），
`IsUnitSupplied` 的补给 BFS 走的是己方染色格 ⇒ **补给范围随之变大**，AI 行为与整条基线都变了
（2026-09-22 的 golden 因此重存过一次，diff 180/180 行）。

**为什么不让行军涂色也按区域**：那等于把"部队推进改归属"这条来源删掉 —— 玩法和 AI 都要重调，
是另一件事。要做就先改 `AHexSoldier::ExecuteMove` 那一处，并准备好重存基线。

## 5. 判据（怎么知道它没坏）

- `accept.ps1` 的 `[1]`：`reg=` 通道必须每次复现同一值（划分漂了 = 当场红）；
- `Saved/Replay/golden_hashes_before_reg.txt`：加 `reg` 通道**之前**的那一版基线，
  用来核对"这次改动是不是只多了这一个 token"；
- 日志：每座城建城时会打 `[区域] <城> 认领区域 <id>：半径 N 内圈到 M 格` ——
  "先到先得"是设计（不是失败），但不打这条日志的话，看到的只会是"某块区域奇形怪状"。

## 6. 占领一个区域（2026-09-22 落地）

"**单独占一个区域、而没占城**"这块空白补上了：一条指令 + 一个收口 + 一个效果。

| 东西 | 住哪 |
|---|---|
| 指令（**输入**） | `UHexCommandOccupyRegion`（`SubSystem/Record/`，载荷只有一个 `RegionId`） |
| 收口（**唯一记录点**） | `AHexSoldier::OccupyRegion(int32 RegionId)`（`BlueprintCallable`；UI 加个按钮就调它） |
| 效果（**唯一实现**） | `UHexMapSubsystem::OccupyRegionTiles(RegionId, Faction)` → 返回**实际改了几格**（内部走 `SetTileFaction`） |

**为什么"占哪个区域"一个 id 就够重演**：区域划分（`RegionId` 本身）在占领期间**不动**（写口仍只有
`ClaimRegionTiles` / `ClearAll` 两个）；格子颜色与补给连通都是"谁占了这块区域"派生出来的结果。
反过来说：**"格子变色"是结果，永远不许记成指令**（记了回放会双执行，同"占领城池"那次的坑）。

**判据**（任一不满足 = 拒绝且**不进谱**，与"进谱的指令 = 真生效过的指令"同规矩）：

1. `RegionId != 0`（0 是"未划区"保留值，不是一个区域）；
2. **必须站在该区域内**：`GetRegionIdAt(自己脚下) == RegionId` —— 占领只能实地占，不能隔着半张地图"宣布"；
3. **必须真改了格**：`OccupyRegionTiles` 返回 0（区域已经全是我方）⇒ 不进谱。

**效果边界**：区域内**除别阵营建筑/城池脚下**的格全部改归我方。这条判据与城的扩散**共用同一个家**
`UHexMapSubsystem::FilterPaintableTiles`（城的扩散原来自己写了一遍，现已改为调它）。
说清后果：**敌城还在，但它那一整片区域归你了** —— 城本格不动，避免出现"设施是 A、脚下格是 B"的错位。

**与"破城易主"的分界**：两条路都只改 `OwnerFaction`。破城易主 = 整区换色（城易主）；占领 = 城不动、区域换色。
两者不冲突也不互相回滚：谁最后动谁算（与行军涂色的规矩一致）。

**测试覆盖**（都进了门，不靠人记）：

- `[S] cmd layer`：新种类 2 个文件、必须自己实现 `Execute`、必须登记为塔第 4 层（脚本按文件名自动发现）；
- `[S] cmd selfcheck`：字段往返覆盖**每一种**（含新种类，反射自动纳入）；
- `[F]`：喂回样本尾部补了两条玩家令（占领 / 改策略），断言"每条都进过自己的处理者"（63/63）；
- 实测痕迹（2026-09-22）：喂回时打 `[占领] 区域 19 → Faction7：1 格（区域共 31 格，跳过别阵营设施 0 格）`，
  且**写侧**在新谱里留下 `"type":"/Script/DreamProject.HexCommandOccupyRegion"` —— 指令、效果、进谱三段都在。

## 7. 地块一致性：地的归属 = 地上的设施归属（2026-09-24）

区域不只是"要抢的单元"，它同时是**城的直辖地盘**。不变量一句话：

> **一块地是谁的，站在它上面的设施就是谁的** —— 任何时候都不许出现"我的地块里站着别人的房"。

原来三处都会破坏它，现在各补一处（**别再加第四处**）：

| 会破坏它的地方 | 现在的做法 |
|---|---|
| **建的时候**：城能盖在别人的地块里（判据只看格子颜色） | `UBuildingSubsystem::IsInBuilderRegion`（唯一判据）—— 城造（`OwnerCity != nullptr`）要求 `格.RegionId == 本城区域`；三处同源：`SnapToGrid`（UI 悬停）/ `GetCanBuildTilesInRange`（UI+AI 候选表）/ `ExecuteBuild`（权威闸门）。**军队自建的前线塔不受限**（插塔于敌境本来就是它的用途） |
| **地变的时候**：地块易主只换色，把别人的房留在原地 | `UHexMapSubsystem::TakeOverStructuresInTiles` —— **先接管再涂色**：区域内的别阵营设施一起易帜（连脚下格），原归属城立刻 `UnregisterBuilding`（否则产出还记在旧主头上）。调用点：`AHexCity::SpreadTerritory`（建城认领 / 破城易主，新主=本城）、`OccupyRegionTiles`（区域占领，占领方是军队 ⇒ `OwnerCity` 置空） |
| **路过的时候**：行军涂色逐格无条件刷，走过去就把别人设施脚下那格刷成自己的色 | 行军涂色也过"这一片格能不能涂"的唯一判据 `FilterPaintableTiles` —— **不涂**别人设施脚下的格；行军**不接管**设施（路过就抢房太野），不涂它也不动它 |

**判据归一**：`FilterPaintableTiles`（能不能涂）继续是唯一判据，三个涂色路径（城扩散 / 区域占领 / 行军涂色）都走它；
接管是另一件事（`TakeOverStructuresInTiles`），只在"地变"的两条路径上做。涂色守门
（`UHexMapSubsystem::SetTileFaction` 里的 `[领地] 错位警告`）永久保留 —— 谁再绕过上面这两条，当场喊。

**实测（2026-09-24）**：`农田#13` 由 `City(14,-11)` 盖在 `(12,-9)`，那格属**先到先得**划给 `City(10,-6)` 的区域 18；
玩家打下 `City(10,-6)` 后，那块地成了玩家的（用户原话："我明明看着是自己的地块"），
可房是 `City(14,-11)` 的（还没易主）⇒ "我的地块里站着别人的农田"。上面两条各堵一半：
建的时候就禁止跨地块，地变的时候连房一起拿。

**代价**：建城判据让 AI 落点变化 ⇒ golden 重存一次（180 指纹 / 1285 书行）；
接管与行军跳过在基线里**从未触发**（基线无"跨地块的房"，也无行军踩别人设施），`[1] IDENTICAL`、全门仍绿。
详见 `BuildingSubsystem.contract.md` 的"地块一致性"一节。

## 8. 还没做的（说清楚，别以为有了）

- **AI 还不会占领**：收口与指令都有了，但没有任何 AI 行动调用它 —— "AI 会抢区域"是下一步的玩法；
- 区域的**产出 / 名字 / UI**：没有（UI 要触发占领 = 一行蓝图调 `AHexSoldier::OccupyRegion`）；
- 性能：划区与涂色都是"全量重刷"，二十几座城无所谓；将来若上千区域再谈增量。
