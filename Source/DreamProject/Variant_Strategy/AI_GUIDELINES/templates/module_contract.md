# <模块名> 契约（Contract）

> 一个模块一份。agent 开工前读它，知道"我能给什么、我要用别人什么、我绝不碰什么"。
> 复制本模板到 `contracts/<模块名>.contract.md` 填写。

## 元信息
- 模块名：<如 BuildingSubsystem>
- 负责 agent：<如 建造模块 agent>
- 文件夹 / 文件：<如 SubSystem/BuildingSubsystem.*, Entity/BuildPreview.*>
- 基类：<如 UWorldSubsystem>
- 最后更新：<YYYY-MM-DD>

## 职责（一句话）
<这个模块负责什么，不负责什么。例如：只管"按建造者类型查能建什么 + 命中吸附 + 范围格"，不管真正 Spawn 后的业务逻辑。>

## 对外公开接口（用户 / 别的模块能用什么）
> 与 MODULE_INDEX.md 保持一致。列出函数（Callable/Pure）、委托（Assignable）、属性、枚举、结构体。
- `[Callable] GetBuildableInfosFor(...) → ...`
- `[Assignable] OnXxxChanged(...)`
- 枚举 / 结构：<...>

## 依赖的其它模块（我需要别人给我什么）
- `HexMapSubsystem`：`IsCellFree` / `SnapWorldToGrid` / `GetGridManager`（只读调用）
- `SelectionSubsystem`：`OnSlotSelected` / `OnSlotCleared` 委托（绑定，不主动调；监听主选中筛 `Slot==Primary`）
> 只列"公开接口 + 委托"，不列实现细节。

## 禁区（我绝不碰）
- 不修改 `Core/*` 共享类型签名。
- 不 `#include` 别模块私有成员。
- 不写代码进 `SubSystem/TurnSubsystem.*` 等别人文件夹。

## 待办 / 依赖（需要别人新增 / 修改的接口，提提案用）
- [ ] <如：需要 HexMapSubsystem 增加 BatchIsCellFree，待用户协调>
- [ ] <...>

## 自检（收尾必做）
- 跑验收门并把判决行原样贴进汇报：`Saved\runcmd\accept.ps1 -Full -Feed`（新模块/大改动）；行为有变 → 先看门变红、再由用户决定是否重存基线。判据与纪律见 `AGENTS.md` §8。

## 变更记录
- <YYYY-MM-DD> 新建契约。
