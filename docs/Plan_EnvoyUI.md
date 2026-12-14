# 外交交互改造提案：从「弹窗」到「使者」

> 状态：待拍板　｜　提出：2026-11-12　｜　执行：待指派
> 目标：让外交事件从「一段文本 + 接受/拒绝」变成「一个人来找你」。

---

## 一、要解决的问题

现在玩家收到结盟提议，看到的是：

```
曹魏 提议结盟          [接受] [拒绝]
```

问题不在信息量，在**没有人的味道**。玩家面对的是"一个阵营"，不是一个"人"。

想要的是：

```
┌─────┐
│ 张  │   张松 · 曹魏使者
│ 松  │   "我家主公愿与将军共谋大事。"
└─────┘   [ 应允 ]  [ 婉拒 ]
```

区别是：前者是系统通知，后者是**有人来跟你说话**。

---

## 二、现状核对（基于代码，非推测）

同一件事目前有三套 UI 在处理：

| 类 | 位置 | 职责 | 问题 |
|---|---|---|---|
| `UDiplomacyMessagePopup` | `UI/DiplomacyMessagePopup.*` | 中央弹窗，文本+接受/拒绝 | 与 Toast 重复 |
| `UStrategyToastLayer` | `UI/StrategyToastLayer.*` | 右下角竖排 toast，8 秒自动消失 | **需要决策的事会自己消失** |
| `UMessageSubsystem` | `SubSystem/Record/` | 消息中心 | 结盟请求默认不桥接（`bBridgeDiplomacyProposal=false`） |

**关键问题：待决策的事不该自动消失。** 现在 `ToastLifeProposal = 8.0f`，八秒没点就没了，玩家可能根本没看见。

**结论：改 `StrategyToastLayer`，不新建第四套。**

---

## 三、数据层缺的东西

`FDiplomacyMessage` 现在只有 `From / To / Type / Relation / Turn / Summary`，**没有任何"人"的位置**。

所以第一步不是改 UI，是给消息挂一个使者。

### 3.1 新增结构（`DiplomacySubsystem.h`）

```cpp
// 外交使者：替某个阵营来传话的人。纯数据，不是 AI 实体。
USTRUCT(BlueprintType)
struct FHexEnvoy
{
    GENERATED_BODY()

    // 使者姓名（如"张松"）。空则回退为阵营名。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
    FText Name;

    // 所属阵营（用于染色与头像底色）。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
    EHexFaction Faction = EHexFaction::None;

    // 开场白。空则按消息类型取默认台词。
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
    FText Line;
};
```

### 3.2 挂到消息上

`FDiplomacyMessage` 加一个字段：

```cpp
// 传话的使者（结盟/停战提议时有值；结果类消息可为空）。
UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
FHexEnvoy Envoy;
```

### 3.3 配置入口（`UDiplomacySubsystem`）

```cpp
// 阵营 -> 使者。蓝图 Class Defaults 里手填，18 个阵营各一个。
UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
TMap<EHexFaction, FHexEnvoy> FactionEnvoys;

// 按消息类型取默认台词（使者未填 Line 时用）。
UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
TMap<EDiplomacyProposalType, FText> ProposalDefaultLines;

// 取某阵营的使者（未配置则返回只带阵营名的临时值）。
UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Envoy")
FHexEnvoy GetEnvoyForFaction(EHexFaction F) const;
```

**注意**：`FDiplomacyMessage` 是在 `AddPlayerMessage()` 里构造的，使者在那里填入即可。**不改任何外交规则逻辑**，只加显示信息。

---

## 四、UI 层改动

### 4.1 核心行为变更：toast → 常驻图标

| 现在 | 改成 |
|---|---|
| 右下角竖排，8 秒自动消失 | 右侧图标栏，**处理完才消失** |
| 一次最多 3 条 | 可堆叠，不设上限（一般不会超过 5） |
| 纯文字 | 圆形色块 + 名字首字 + 未读角标 |

**只对"待决策"类（`bNeedsDecision` / `ProposalReceived`）改常驻**；纯情报类仍走 3.5 秒自动消失。这个区分已经有现成字段，不用新加。

### 4.2 点开 → 详情卡

`UStrategyToast` 改造为两种形态，同一个控件类、两个蓝图子类：

| 子类 | 用途 | 蓝图控件命名 |
|---|---|---|
| `WBP_EnvoyIcon` | 图标栏里的小圆块 | `EnvoyName`（TextBlock）、`UnreadDot`（Image） |
| `WBP_EnvoyCard` | 点开的详情卡 | `EnvoyName`、`EnvoyLine`、`FactionBadge`、`BtnAccept`、`BtnReject`、`BtnClose` |

头像不用美术：一个圆形 `Image` 填阵营色（`GetFactionColor`），上面压 `EnvoyName` 的第一个字。

### 4.3 交互链路

```
OnDiplomacyMessageAdded
   → 待决策？ 是 → 常驻图标（不自动关）
              否 → 普通 toast（3.5 秒消失）
图标点击
   → spawn 详情卡，塞 Envoy + Summary
   → 接受/拒绝 → 调外交子系统 → 图标移除
```

---

## 五、分步实施（每步可单独编译、单独验收）

| 步 | 改什么 | 验收 |
|---|---|---|
| 1 | 加 `FHexEnvoy` + 消息字段 + `GetEnvoyForFaction` | 编译过；日志能打出"张松" |
| 2 | `AddPlayerMessage` 填使者 | 结盟提议的消息里带使者名 |
| 3 | toast 改常驻（仅待决策类不自动关） | 提议弹出来不消失，必须点 |
| 4 | 图标样式（圆块 + 首字 + 角标） | 蓝图里能看到图标 |
| 5 | 点开详情卡 | 点图标弹人，接受/拒绝对 |

**第 1-2 步是纯数据，不动 UI，风险最低。建议先做完这两步再说。**

---

## 六、不做什么（防止越界）

- ❌ 不改 `SetAlly / SetWar / ProposeAlly` 等外交规则函数
- ❌ 不改 `MessageSubsystem`（它是播报台，不参与决策）
- ❌ 不新建第三套 UI 类；`DiplomacyMessagePopup` 暂留不动，等图标栏跑通后再决定是否删除
- ❌ 不做随机名字生成（18 个手填就够了）
- ❌ 不碰 `HexGridManager` / `Core/*`

---

## 七、给 CodeBuddy 的提示词（可直接复制）

```
你是 Variant_Strategy 的「外交 + UI」负责 agent。

任务：给外交消息挂"使者"，并把待决策的提议从"自动消失的 toast"改成"常驻图标 + 点开详情卡"。

只改：
  - SubSystem/Domain/DiplomacySubsystem.h/.cpp
  - UI/StrategyToastLayer.h/.cpp
若需要改其它文件（含蓝图），先停下报告，不要自己动。

铁律：不改任何外交规则函数（SetAlly/SetWar/ProposeAlly/AcceptAlly/RejectAlly 等），
只在消息构造处补显示信息。不改 MessageSubsystem。

分 5 步，一次一步，每步停下汇报「改了哪/为什么/怎么验证」，等确认再下一步：

第 1 步（纯数据，不动 UI）：
  · 新增 FHexEnvoy { FText Name; EHexFaction Faction; FText Line; }
  · FDiplomacyMessage 加 FHexEnvoy Envoy;
  · UDiplomacySubsystem 加 TMap<EHexFaction,FHexEnvoy> FactionEnvoys、
    TMap<EDiplomacyProposalType,FText> ProposalDefaultLines、
    GetEnvoyForFaction(EHexFaction) const（BlueprintPure）
  · 全部字段带一句话中文注释 + Category="Diplomacy|Envoy"

第 2 步：
  · AddPlayerMessage 构造消息时填 Envoy（取 FactionEnvoys，缺省回退阵营名）
  · 不改任何规则判定

第 3 步：
  · StrategyToastLayer：仅"待决策"类（ProposalReceived && To==Player）不启动自动关闭计时，
    其余仍按 ToastLifeInfo 自动消失
  · 验证：提议弹出后 8 秒不消失

第 4-5 步（等前三步确认后再给细节）：
  · 图标圆块（阵营色 + 名字首字 + 未读角标）
  · 点击 spawn 详情卡（使者名 + 台词 + 接受/拒绝）

开工前先读：AGENTS.md → MODULE_INDEX.md → contracts/DiplomacySubsystem.contract.md
→ contracts/MessageSubsystem.contract.md
```

---

## 八、需要拍板的两件事

1. **使者名字手填，还是先留空回退阵营名？**
   建议手填 18 个——"张松"和"曹魏"是两个世界的词。

2. **`DiplomacyMessagePopup` 要不要保留？**
   建议先留，等图标栏跑通再删。删之前要确认没有蓝图资产引用它。
