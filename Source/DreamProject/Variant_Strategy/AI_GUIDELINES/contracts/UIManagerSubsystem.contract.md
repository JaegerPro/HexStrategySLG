# UIManagerSubsystem 契约（Contract）

> agent 开工前读它：我能给别人什么、我要别人给什么、我绝不碰什么。

## 元信息
- 模块名：UIManagerSubsystem
- 负责 agent：UI 模块 agent
- 文件夹 / 文件：`SubSystem/UIManagerSubsystem.*`（是子系统故放 `SubSystem/`，但**归 UI 模块 agent 所有**）
  > ⚠️ 本类是 Subsystem 但因历史原因放在 `UI/` 而非 `SubSystem/`，与 `CONTRIBUTING.md` §A 不一致。搬移需同步改 include 与本契约，见「待办」。
- 基类：`UGameInstanceSubsystem`（注意：**不是** World 级，是 GameInstance 级 → 关卡切换不重建）
- 最后更新：2026-09-08

## 职责（一句话）
层级 UI 的**栈管理器**：C++ 只管栈与 Widget 生命周期，**不管 Widget 内部长什么样、不写界面业务**。开/关界面的业务钩子交给 BP 子类 `BP_UIManager` 重写。

## 对外公开接口
- **入栈**：`[Callable] PushWidget(WidgetClass, ZOrder=0, OwnerActor=null) → UUserWidget*`（ZOrder 越大越靠上）
- **出栈**：`[Callable] PopWidget`（弹栈顶）/ `PopToBase`（回到栈底主菜单层）/ `ClearAllUI`（全清，临时覆盖层用）
- **显隐**：`[Callable] SetTopWidgetVisibility(bool)`
- **详情面板**：`[Callable] ShowDetailFor(AHexEntity*) → UUserWidget*`（按 EntityType 查 `DetailMap`，换选自动替换；null/无映射则关闭）/ `HideDetail()`
- **查询**：`[Pure] PeekTop()`（栈顶）/ `GetStackDepth()`
- `[ImplementableEvent]`：`OnWidgetPushed` / `OnWidgetPopped`——**业务钩子在这里写（BP_UIManager 内）**
- 属性：`MenuMap`（`EHexContentType → WidgetClass`）、`DetailMap`（同，详情面板用）

> 取本管理器：`GetGameInstance()->GetSubsystem<UUIManagerSubsystem>()`（蓝图用 GameInstance 上的 Get Subsystem 节点）。
> 基类标了 `Abstract`，引擎只会实例化你的 BP 子类 `BP_UIManager`。

## 依赖的其它模块
- `HexMapSubsystem`：`EHexContentType`（只读枚举，用于 MenuMap/DetailMap 建键）
- `HexEntity`：`AHexEntity`（`ShowDetailFor` 读其 EntityType）

## 禁区（我绝不碰）
- **不在 C++ 里写界面业务逻辑**——一律 `BlueprintImplementableEvent`，由 `BP_UIManager` 实现。
- 不绕过 `PushWidget` 自行 `CreateWidget` 加视口（否则栈会失去追踪，PopToBase/ClearAllUI 失效）。
- 不读写别的子系统状态；本模块只认识 Widget 栈。
- 不把 `WidgetStack` / `DetailWidget` 私有成员暴露到蓝图。

## 待办 / 依赖
- [ ] 暂无。（位置已于 2026-09-09 统一：本类搬至 `SubSystem/`）

## 变更记录
- 2026-09-08 新建契约。此前无契约、未登记 `MODULE_INDEX`、未进所有权表，本次补齐。
- 2026-09-09 本类从 `UI/` 搬至 `SubSystem/`（统一"子系统放 SubSystem/"）；`FunctionLibrary/GameGlobalLibrary.*` 的 include 同步改为 `SubSystem/UIManagerSubsystem.h`。
