// DiplomacySubsystem.h - 外交状态（模型2：两两外交，非传递）
// 每阵营维护"盟友集合"与"交战集合"，由本 WorldSubsystem 持有，蓝图可直接调用。
// 不再挂在网格管理器里——外交是全局游戏状态，与六边形网格无关。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexGridManager.h"   // EHexFaction
#include "DiplomacySubsystem.generated.h"

// 外交关系（每对阵营之间，GetRelation 按"实际是否敌对"判定）：
//  · 同盟(Allied)：双向免战——AI 不猎、士兵不攻击、进攻任务失效；
//  · 交战(War)：实际处于敌对（含"显式宣战"与"默认群雄混战"两种，玩家观感一致：正在互打）；
//  · 中立(Neutral)：真正互不侵犯（IsHostileFaction 为 false），如与被动的中立阵营的关系。
// 注意：与 EHexFaction::Neutral（中立方，一个阵营）撞名，二者无关——后者是阵营，前者是关系。
UENUM(BlueprintType)
enum class EHexRelation : uint8
{
	Neutral UMETA(DisplayName = "中立"),
	Allied  UMETA(DisplayName = "同盟"),
	War     UMETA(DisplayName = "交战"),
};

// 开局默认关系配置里一条"阵营对 -> 关系"的规则（编辑器里逐个填）。
UENUM(BlueprintType)
enum class EHexInitialRelation : uint8
{
	Neutral UMETA(DisplayName = "中立(互不侵犯)"),
	Allied  UMETA(DisplayName = "同盟"),
	War     UMETA(DisplayName = "交战"),
};

// 一条开局关系规则（A、B 顺序无关，内部按无序对处理）。
USTRUCT(BlueprintType)
struct FHexRelationRule
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy")
	EHexFaction A = EHexFaction::None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy")
	EHexFaction B = EHexFaction::None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy")
	EHexInitialRelation Relation = EHexInitialRelation::War;
};

// 外交提议类型（请求/应答模型：发起方提议，接收方在自己的回合 Accept/Reject）。
UENUM(BlueprintType)
enum class EDiplomacyProposalType : uint8
{
	Ally     UMETA(DisplayName = "结盟提议"),
	Ceasefire UMETA(DisplayName = "停战提议"),
	// 未来可扩展：NonAggression / Vassal...
};

// 一条待决外交提议（由 From 发给 To）。真正生效需 To 接受。
USTRUCT(BlueprintType)
struct FDiplomacyProposal
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	EHexFaction From = EHexFaction::None;

	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	EHexFaction To = EHexFaction::None;

	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	EDiplomacyProposalType Type = EDiplomacyProposalType::Ally;

	// 答复期限：绝对回合数（ExpireTurn <= 当前回合 视为超时作废 / 婉拒）。
	// 0 表示"未设期限"（理论上不会发生，ProposeAlly 必填）。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	int32 ExpireTurn = 0;
};

// 态度档位（由 Attitude 数值派生，只用于显示与 AI 粗判；要精确值用 GetAttitude）。
UENUM(BlueprintType)
enum class EHexAttitudeLevel : uint8
{
	Hostile  UMETA(DisplayName = "敌视"),
	Cold     UMETA(DisplayName = "冷淡"),
	Neutral  UMETA(DisplayName = "中立"),
	Warm     UMETA(DisplayName = "友好"),
	Friendly UMETA(DisplayName = "亲密"),
};

// 外交消息类型（消息队列 / 通知中心用）。只记录与玩家相关的事件。
UENUM(BlueprintType)
enum class EDiplomacyMessageType : uint8
{
	ProposalReceived UMETA(DisplayName = "收到结盟提议"),
	ProposalSent     UMETA(DisplayName = "发出结盟提议"),
	ProposalAccepted UMETA(DisplayName = "结盟被接受"),
	ProposalFailed   UMETA(DisplayName = "结盟未达成"),   // 拒绝 / 超时作废
	CeasefireProposed UMETA(DisplayName = "发出停战提议"),
	CeasefireAccepted UMETA(DisplayName = "停战达成"),
	CeasefireFailed   UMETA(DisplayName = "停战未达成"),  // 拒绝 / 超时作废
	RelationChanged  UMETA(DisplayName = "关系变化"),
};

// 外交使者：替某个阵营来传话的人。纯数据，不是 AI 实体，也不参与任何规则判定。
// 只用于 UI 显示（图标首字 / 阵营底色 / 开场白）；未配置时回退为阵营名。
USTRUCT(BlueprintType)
struct FHexEnvoy
{
	GENERATED_BODY()

	// 使者姓名（如"张松"）。为空则回退为阵营显示名。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
	FText Name;

	// 所属阵营（图标/头像底色用）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
	EHexFaction Faction = EHexFaction::None;

	// 开场白（"我家主公愿与将军共谋大事。"）。为空则由 UI 按消息类型取默认台词。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
	FText Line;
};

// 一条外交消息（通知中心 / 消息队列元素）。
USTRUCT(BlueprintType)
struct FDiplomacyMessage
{
	GENERATED_BODY()

	// 消息类型
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	EDiplomacyMessageType Type = EDiplomacyMessageType::ProposalReceived;

	// 相关阵营（提议：From=发起方 / To=接收方；关系变化：A / B 两方）
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	EHexFaction From = EHexFaction::None;

	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	EHexFaction To = EHexFaction::None;

	// 关系变化类消息携带的新关系（Allied/War/Neutral），其余类型忽略。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	EHexRelation Relation = EHexRelation::Neutral;

	// 产生时的回合数（排序 / 显示用）。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	int32 Turn = 0;

	// 是否已读（仅 UI 标记，不影响队列本身）。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	bool bRead = false;

	// 预生成的显示文本（构造时填好，UI 直接显示）。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	FText Summary;

	// 传话的使者（"对方来找玩家"的消息才有值；我方主动发出的为空）。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy")
	FHexEnvoy Envoy;
};

// 一条外交事件流条目（调试用的**全量**日志）。
// 与 FDiplomacyMessage 的区别：后者是"通知中心"，只记与玩家相关、供 toast 弹窗；
// 本结构是"事件流"：记录所有阵营（含 AI 之间）的每一个外交动作，且**被拦截的也记**，
// 带"是否生效"与"被拒原因"，用于排查"AI 为什么这么做 / 为什么没做成"。
USTRUCT(BlueprintType)
struct FDiplomacyLogEntry
{
	GENERATED_BODY()

	// 发生时的回合数
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	int32 Turn = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	EDiplomacyMessageType Type = EDiplomacyMessageType::RelationChanged;

	// 发起方 / 目标方（关系变化时为 A / B）
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	EHexFaction From = EHexFaction::None;

	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	EHexFaction To = EHexFaction::None;

	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	EHexRelation Relation = EHexRelation::Neutral;

	// 是否真的生效（被冷却 / 团灭 / 重复等拦截则为 false）
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	bool bSuccess = false;

	// 未生效的原因（如"目标已团灭" / "关系冷却(剩2)"）；生效时为空。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	FText Reason;

	// 整行显示文本（如 "T5  曹魏 → 孙吴  宣战  ✓"），UI 直接显示无需自己拼。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	FText Summary;
};

// 枚举 -> 可本地化显示文本（读 UMETA(DisplayName)）。所有外交 / 阵营枚举通用。
// 注意 UE5.7 的 GetDisplayValueAsText 是模板函数，需直接传枚举值让其推导类型，不要强转 int64。
template <typename EnumType>
FText HexEnumToText(EnumType Value)
{
	if (const UEnum* E = StaticEnum<EnumType>())
	{
		return E->GetDisplayValueAsText(Value);
	}
	return FText::GetEmpty();
}

// —— 外交事件通知（BlueprintAssignable：蓝图绑它收通知，不要每回合轮询 GetProposalsTo）——

// ① 结盟提议发出时（进 To 的收件箱那一刻）。
//    To 方据此弹"X 提议结盟，接受 / 拒绝？"——结盟必须对方点同意，本委托只是通知。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnDiplomacyProposalSent,
	EHexFaction, From, EHexFaction, To, EDiplomacyProposalType, Type);

// ② 某条提议出结果时：接受 / 拒绝 / 超期作废（bAccepted=false 即拒绝与作废）。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FOnDiplomacyProposalResolved,
	EHexFaction, From, EHexFaction, To, EDiplomacyProposalType, Type, bool, bAccepted);

// ③ 两阵营关系变化时（结盟 / 宣战 / 断交）。
//    宣战是单方面立即生效的，没有"对方同意"环节——要提示"我被宣战了"就绑这个，
//    回调里判断 A / B 是否含 EHexFaction::Player 即可。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnDiplomacyRelationChanged,
	EHexFaction, A, EHexFaction, B, EHexRelation, NewRelation);

// ④ 消息队列变化（新增 / 已读 / 移除 / 清空）。UI 据此刷新未读角标与消息列表。
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnDiplomacyMessagesChanged);

// 单条消息"新增"时广播（携带该消息本体）。比 OnDiplomacyMessagesChanged 更精确——
// 只在新消息入队那一刻触发、且直接给出消息，UI 据此即时弹 toast 时无需再靠队列长度差值判断新增。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnDiplomacyMessageAdded,
    FDiplomacyMessage, Message);

// ⑤ 外交事件流变化（新增 / 清空）。调试 UI 据此刷新事件流列表。
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnDiplomacyLogChanged);

UCLASS(Blueprintable, Abstract)
class UDiplomacySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// 结盟：A、B 互入盟友集合，并移出交战集合（双向）。通常由 AcceptAlly 内部调用。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void SetAlly(EHexFaction A, EHexFaction B);

	// 宣战：A、B 互入交战集合，并移出盟友集合（双向）。可单方面宣布（宣战本就是单方面的）。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void SetWar(EHexFaction A, EHexFaction B);

	// 断交：双向移出盟友与交战集合，回到默认中立（互不侵犯）态。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void BreakRelation(EHexFaction A, EHexFaction B);

	// —— 停战（结束战争 + 休战期）——
	// 战争必须有出口：没有停战，AI 只能一路打到团灭（滚雪球）。停战只用于"交战 → 中立"，
	// 并附带 N 回合休战期；与 BreakRelation 的区别是它不走关系冷却（求和永远允许）且不设结盟冷却。
	// From 请求与 To 停止战争（需 To 调 AcceptCeasefire 才生效）。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void ProposeCeasefire(EHexFaction From, EHexFaction To);

	// To 接受停战提议：结束交战、双方进入休战期。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void AcceptCeasefire(EHexFaction From, EHexFaction To);

	// To 拒绝停战提议：只摘掉待决项，战争继续。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void RejectCeasefire(EHexFaction From, EHexFaction To);

	// 休战期长度（回合）：期内双方强制非敌对，且禁止宣战。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy")
	int32 CeasefireTurns = 5;

	// 该对阵营是否处于休战期（AI 决策 / UI 倒计时用）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool IsInCeasefire(EHexFaction A, EHexFaction B) const;

	// 休战期剩余回合数（不在休战期返回 0）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	int32 GetCeasefireRemaining(EHexFaction A, EHexFaction B) const;

	// 是否已有 From→To 的待决停战提议（避免重复提交）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool HasPendingCeasefireProposal(EHexFaction From, EHexFaction To) const;

	// 这场仗已经打了多少回合（未交战返回 0）。AI 判断"该不该求和"的主要输入。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	int32 GetWarDuration(EHexFaction A, EHexFaction B) const;

	// —— 态度 / 信誉（"关系为什么是这样"的记忆层）——
	// 关系(Allied/War/Neutral)是**状态**；态度是**有方向的记忆**（From 怎么看 To），信誉是**别人对你的信任**。
	// 两者都不是 AI 直接改的：由宣战 / 结盟 / 背刺 / 停战等事件自动记账，AI 只读（这样 AI 不必自己维护一致性）。

	// From 对 To 的态度，-100..100。未记过账时按当前关系给基准值（交战 -55 / 同盟 +50 / 中立 0）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Attitude")
	int32 GetAttitude(EHexFaction From, EHexFaction To) const;

	// 态度档位（敌视 / 冷淡 / 中立 / 友好 / 亲密），UI 与 AI 粗判用。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Attitude")
	EHexAttitudeLevel GetAttitudeLevel(EHexFaction From, EHexFaction To) const;

	// 阵营信誉 0..100（默认 ReliabilityInitial）：撕约 / 背刺扣、守约慢慢回。
	// 用途：别人与你签约的意愿系数（AI 侧自行乘），也用于 UI 显示"这个阵营靠不靠得住"。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Attitude")
	int32 GetReliability(EHexFaction F) const;

	// 手动加减态度（剧情事件 / 赠礼 / 测试用）；常规记账由外交事件自动完成。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy|Attitude")
	void AddAttitude(EHexFaction From, EHexFaction To, int32 Delta);

	// —— 态度记账旋钮（数值只住一处：Config/GameConfig.ini 的 [DiplomacySubsystem] 段）——
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeWarDeclared = -35;      // 我方对"被我宣战者"的态度
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeWarReceived = -55;      // 被宣战后，我方对宣战者的态度（记仇更重）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeAlly = 50;              // 结盟互加
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeBetrayed = -60;         // 被盟友背刺（受害方对背叛方）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeBetrayer = -15;         // 背叛方对受害方（心虚+嫌隙）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeCeasefire = 15;         // 停战达成，双方互加
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeCeasefireRefused = -10; // 提议方对"拒绝求和"的一方
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeSharedEnemy = 2;        // 每回合：有共同敌人的阵营互加（合纵连横的数值来源）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 AttitudeDriftPerTurn = 1;       // 每回合态度朝 0 回落（避免永久极值/记仇记到世界末日）

	// —— 信誉旋钮 ——
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 ReliabilityInitial = 60;        // 新阵营的初始信誉
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 ReliabilityBetrayAlly = -30;    // 撕毁同盟/背刺
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 ReliabilityDeclareWar = -10;    // 主动宣战
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 ReliabilityHonorCeasefire = 5;  // 接受停战（守信）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Attitude")
	int32 ReliabilityRecoverPerTurn = 1;  // 每回合自然回升

	/**
	 * 回放入口：把记录下来的外交事件按原语义再执行一次（事件类型 + 关系决定调哪个函数）。
	 * 为什么不直接记 SetAlly/SetWar：外交的唯一收口在事件流（AppendDiplomacyLog），
	 * 那里只知道"发生了什么事件"，由本函数负责把它翻译回对应的动作 —— 翻译逻辑留在业务侧。
	 */
	UFUNCTION()
	void ApplyRecordedEvent(EDiplomacyMessageType Type, EHexRelation Relation, EHexFaction From, EHexFaction To);

	// —— 结盟提议（请求 / 应答）——
	// 结盟不是单方面宣布：From 发 ProposeAlly，真正结盟要等 To 在自己的回合 AcceptAlly 拍板。
	// 发起结盟请求：From 请求与 To 结盟。已结盟 / 已有待决则忽略。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void ProposeAlly(EHexFaction From, EHexFaction To);

	// 结盟提议有效期（从发出当回合起算，N 回合内必须答复，否则自动作废 / 视为婉拒）。
	// 可在蓝图 / 编辑器配置；调小=逼迫快速决策，调大=更宽容。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy")
	int32 ProposalValidTurns = 2;

	// 清理过期提议：移除所有 ExpireTurn <= CurrentTurn 的条目（视为婉拒）。
	// 由回合系统 OnTurnAdvanced 自动调用；蓝图 / 测试也可手动调用。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void ExpireProposals(int32 CurrentTurn);

	// 某条提议是否已过期（供 UI 显示倒计时 / 提示用）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool IsProposalExpired(const FDiplomacyProposal& P, int32 CurrentTurn) const;

	// —— 断交 / 宣战冷却 ——
	// 撕毁同盟或宣战后，双方进入"不能再结盟"冷却期（避免两阵营反复横跳：刚背刺又求盟）。
	// 冷却期内 ProposeAlly / AcceptAlly 对该对阵营一律拒绝；SetWar / BreakRelation 会自动设冷却并清残留提议。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy")
	int32 AllyCooldownTurns = 3;

	// 关系变更冷却：任意两阵营关系变化后，N 回合内不能再改变这对的关系（抑制结盟/宣战反复横跳）。
	// 设为 0 即关闭。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy")
	int32 RelationCooldownTurns = 5;

	// 该对阵营是否仍处于"不能再结盟"冷却期（供 UI 提示 / AI 决策参考）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool IsInAllyCooldown(EHexFaction A, EHexFaction B) const;

	// 该对阵营是否处于"关系变更冷却"（任意关系变化后的一段时间内不能再改关系，防止反复横跳）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool IsInRelationCooldown(EHexFaction A, EHexFaction B) const;

	// 该对阵营关系变更冷却剩余回合数（不在冷却返回 0），供 UI 显示倒计时。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	int32 GetRelationCooldownRemaining(EHexFaction A, EHexFaction B) const;

	// 关系一览：以 SelfFaction 视角，返回 阵营 -> 与该阵营关系(Allied/War/Neutral) 的映射。
	// 只列"地图上实际存在的阵营"——玩家 / 中立 / AI 一视同仁，只要该阵营在场上还有任一实体
	// （城 / 兵 / 建筑 / 资源）就列出；没摆上场或已被灭的阵营不显示。
	// 玩家传 EHexFaction::Player 即可（自己会被跳过）。
	// 若要显示"待决提议 / 冷却"，再分别调 HasPendingAllyProposal / IsInAllyCooldown（均按 From/To 查询）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	TMap<EHexFaction, EHexRelation> GetRelations(EHexFaction SelfFaction) const;

	// 输入一个阵营，输出一段文本：列出它与所有其他阵营的关系（玩家外交面板直接用）。
	// 例如传 EHexFaction::Player 得到：
	//   玩家 的外交关系：
	//   · 敌方：交战
	//   · AI阵营3：中立
	//   · 中立：中立
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	FText GetFactionRelationsSummary(EHexFaction SelfFaction) const;

	// 列出发给 To 的所有待决提议（蓝图弹窗 / AI 决策用）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	TArray<FDiplomacyProposal> GetProposalsTo(EHexFaction To) const;

	// —— 阵营视觉（名称 / 配色，UI 与染色统一来源）——
	// 调色板须与地板材质 Palette[10] 完全对齐：
	//   0 Off(黑) / 1 绿 / 2 红 / 3 白 / 4 蓝 / 5 黄 / 6 橙 / 7 紫 / 8 青 / 9 品红。
	// 注意：真实阵营有 18 个（0..17），但调色板只有 10 格——超过 10 个阵营必然复用颜色。
	// 要更多可区分色，要么扩展材质 Palette，要么把多个阵营指到同一槽位（接受撞色）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Visual")
	TArray<FLinearColor> FactionPalette;

	// 阵营 -> 调色板槽位(0..9)。不填则按枚举原始值对调色板长度取模（Faction10+ 会回退到模值，可能撞色）。
	// 蓝图 Class Defaults 里把场上真实出现的阵营逐个指到互不相同的槽位即可。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Visual")
	TMap<EHexFaction, int32> FactionPaletteIndex;

	// 阵营显示名（UI 用）。不填则回退到枚举 DisplayName。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Visual")
	TMap<EHexFaction, FText> FactionDisplayNames;

	// 阵营对应的调色板槽位（与地板材质 Palette[10] 对齐；地形材质按此取色）。查不到时回退 (int)Faction % 调色板长度。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Visual")
	int32 GetFactionPaletteIndex(EHexFaction F) const;

	// 阵营对应的颜色（实体 ApplyFactionTint 用）。= FactionPalette[GetFactionPaletteIndex(F)]；空表回退灰。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Visual")
	FLinearColor GetFactionColor(EHexFaction F) const;

	// 阵营显示名文本（UI 用）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Visual")
	FText GetFactionDisplayName(EHexFaction F) const;

	// —— 外交使者（纯显示配置，不参与任何规则判定）——
	// 阵营 -> 使者。蓝图 Class Defaults 里手填；没填的阵营回退为"阵营名"。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
	TMap<EHexFaction, FHexEnvoy> FactionEnvoys;

	// 按提议类型取默认开场白（使者未填 Line 时用）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Envoy")
	TMap<EDiplomacyProposalType, FText> ProposalDefaultLines;

	// 取某阵营的使者：未配置则返回只带阵营名的占位值（Faction 一定填，Name 一定非空）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Envoy")
	FHexEnvoy GetEnvoyForFaction(EHexFaction F) const;

	// —— 外交消息队列（通知中心；只记录与玩家相关的事件）——
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Messages")
	TArray<FDiplomacyMessage> MessageQueue;

	// 消息队列变化（新增 / 已读 / 移除 / 清空）时广播，UI 据此刷新未读角标与列表。
	UPROPERTY(BlueprintAssignable, Category = "Diplomacy|Messages")
	FOnDiplomacyMessagesChanged OnDiplomacyMessagesChanged;

	// 新增单条消息时广播（携带消息本体），供 UI 即时弹 toast 用，无需再算队列长度差值。
	UPROPERTY(BlueprintAssignable, Category = "Diplomacy|Messages")
	FOnDiplomacyMessageAdded OnDiplomacyMessageAdded;

	// 消息总数。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Messages")
	int32 GetMessageCount() const { return MessageQueue.Num(); }

	// 未读消息数（bRead == false 的条数）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Messages")
	int32 GetUnreadMessageCount() const;

	// 消息队列（只读引用，UI 直接遍历显示）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Messages")
	const TArray<FDiplomacyMessage>& GetMessages() const { return MessageQueue; }

	// 标记单条已读（Index 越界忽略）。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy|Messages")
	void MarkMessageRead(int32 Index);

	// 从队列移除单条（Index 越界忽略）。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy|Messages")
	void DismissMessage(int32 Index);

	// 清空全部消息。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy|Messages")
	void ClearMessages();

	// —— 外交事件流（调试：全量记录，含 AI 之间）——
	// 与上方"消息队列"不同：消息队列只记与玩家相关、供 toast 通知（AI 互殴弹给玩家会刷屏）；
	// 事件流记录所有阵营的外交动作（含被拦截的），带结果与被拒原因，用于排查 AI 行为。
	UPROPERTY(BlueprintReadOnly, Category = "Diplomacy|Log")
	TArray<FDiplomacyLogEntry> DiplomacyLog;

	UPROPERTY(BlueprintAssignable, Category = "Diplomacy|Log")
	FOnDiplomacyLogChanged OnDiplomacyLogChanged;

	// 事件流最大保留条数（超出丢弃最旧的；0=不限制）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Log")
	int32 MaxDiplomacyLog = 200;

	// 取最近 N 条事件流（N<=0 返回全部）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Log")
	TArray<FDiplomacyLogEntry> GetDiplomacyLogLast(int32 N) const;

	// 事件流整段文本（每行一条），UI 直接塞 TextBlock 显示，无需自己拼。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy|Log")
	FText GetDiplomacyLogText(int32 N) const;

	// 清空事件流。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy|Log")
	void ClearDiplomacyLog();

	// 记录一条外交事件（各外交入口内部调用；蓝图一般不需要直接调）。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy|Log")
	void AppendDiplomacyLog(EDiplomacyMessageType Type, EHexFaction From, EHexFaction To,
		EHexRelation Relation, bool bSuccess, const FText& Reason);

	// To 接受 From 的结盟提议 → 真正结盟（双向）。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void AcceptAlly(EHexFaction From, EHexFaction To);

	// To 拒绝 From 的结盟提议（移除待决项）。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void RejectAlly(EHexFaction From, EHexFaction To);

	// 是否已有 From→To 的待决结盟提议（避免重复提交）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool HasPendingAllyProposal(EHexFaction From, EHexFaction To) const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool AreAllied(EHexFaction A, EHexFaction B) const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool AreAtWar(EHexFaction A, EHexFaction B) const;

	// 某阵营是否仍在场上（拥有至少一座城或一支散兵）。团灭（无任何实体）返回 false。
	// 供 AI 外交选目标时跳过已灭阵营，也供 UI/测试判断"该阵营是否还存活"。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool IsFactionAlive(EHexFaction F) const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	EHexRelation GetRelation(EHexFaction A, EHexFaction B) const;

	// —— 开局默认关系配置（编辑器 Class Defaults 里填）——
	// 不再"上来就全员混战"：初始化时按这份配置把 Allies/Enemies 表填好，
	// 没明确列出来的阵营对，一律按 DefaultRelation 处理（默认中立=互不侵犯）。
	// 例：想让玩家只和"敌方"开打，就把 DefaultRelation 设中立，
	// 再在 InitialRelations 里加一条 {Player, 敌方, War}。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Initial")
	EHexInitialRelation DefaultRelation = EHexInitialRelation::Neutral;

	// 明确列出的开局关系（覆盖 DefaultRelation）。A、B 顺序无关。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|Initial")
	TArray<FHexRelationRule> InitialRelations;

	// 两阵营是否互相敌对（战斗 / 选敌用）：
	//  · 同阵营 → false；
	//  · 中立为被动阵营，不与任何阵营自动敌对；
	//  · 已结盟(Allied) → false（外交：盟友不互打）；
	//  · 已交战(War，含开局配置或动态 SetWar) → true；
	//  · 其余（无明示关系）→ 由 DefaultRelation 决定（默认 Neutral=互不侵犯，不再默认群雄混战）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Diplomacy")
	bool IsHostileFaction(EHexFaction A, EHexFaction B) const;

	// 清空全部外交关系与待决提议。Initialize 时先调它，再按默认配置重新初始化，
	// 故 PIE 重开即干净（默认互不侵犯，不再默认群雄混战）。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy")
	void ResetDiplomacy();

	// —— 外交事件通知（声明见文件顶部三个 DECLARE_；绑定后无需轮询）——

	// 有阵营向 To 发出结盟提议（需 To 调用 AcceptAlly 才真正结盟）。
	UPROPERTY(BlueprintAssignable, Category = "Diplomacy|Events")
	FOnDiplomacyProposalSent OnDiplomacyProposalSent;

	// 某条提议出结果：接受(bAccepted=true) / 拒绝 / 超期作废(false)。
	UPROPERTY(BlueprintAssignable, Category = "Diplomacy|Events")
	FOnDiplomacyProposalResolved OnDiplomacyProposalResolved;

	// 两阵营关系变化：Allied=结盟、War=宣战（立即生效）、Neutral=断交。
	UPROPERTY(BlueprintAssignable, Category = "Diplomacy|Events")
	FOnDiplomacyRelationChanged OnDiplomacyRelationChanged;

private:
	// 按编辑器里的默认配置（DefaultRelation + InitialRelations）初始化 Allies/Enemies 表。
	// 直接填表、不广播关系变化，避免开局刷一堆"关系变为 War"的消息。
	void ApplyDefaultConfig();

	// 盟友注册表：Faction -> 其盟友集合
	TMap<EHexFaction, TSet<EHexFaction>> Allies;
	// 交战注册表：Faction -> 其交战集合
	TMap<EHexFaction, TSet<EHexFaction>> Enemies;
	// 每阵营一个"请求收件箱"：Faction -> 发给它的待决结盟提议数组。
	// 发起方用 ProposeAlly 把提议写进 To 的收件箱；To 在下回合读自己的收件箱(GetProposalsTo)决定接受/拒绝。
	TMap<EHexFaction, TArray<FDiplomacyProposal>> Inbox;

	// 当前回合（从 TurnSubsystem 取；取不到返回 0）。
	int32 GetCurrentTurn() const;

	// OnTurnAdvanced 回调：过回合时自动作废过期提议。
	UFUNCTION()
	void HandleTurnAdvanced(int32 NewTurn);

	// 断交/宣战冷却：无序阵营对 -> 冷却截止回合（当前回合 < 截止 即处于冷却）。
	TMap<int64, int32> AllyCooldownUntil;

	// 关系变更冷却：无序阵营对 -> 冷却截止回合（任意关系变化后的一段时间）。
	TMap<int64, int32> RelationCooldownUntil;

	// 休战期：无序阵营对 -> 截止回合（当前回合 < 截止 即处于休战期）。
	TMap<int64, int32> CeasefireUntil;

	// 交战起始回合：无序阵营对 -> 回合（GetWarDuration 用；未交战即无此键）。
	TMap<int64, int32> WarStartTurn;

	// 态度：**有序**阵营对(A 对 B) -> -100..100。只有被事件改过的对才在这里，
	// 没记过账的按 GetAttitude 的关系基准值给 —— 省掉 N² 的初始化，也不会出现"初始态度表"两处真相。
	TMap<int64, int32> AttitudeByPair;

	// 信誉：阵营 -> 0..100（不在表里 = ReliabilityInitial）。
	TMap<EHexFaction, int32> Reliability;

	// 有序对键（A 对 B ≠ B 对 A，态度是有方向的）。
	static int64 DirKey(EHexFaction From, EHexFaction To);

	// 加减信誉（钳在 0..100）。
	void ShiftReliability(EHexFaction F, int32 Delta);

	// 过回合：态度朝 0 回落 + 共同敌人互加好感 + 信誉回升。纯整数运算，无随机，回放可复现。
	void UpdateAttitudesPerTurn();

	// A、B 是否有共同的交战对象（合纵的判据）。
	bool HasSharedEnemy(EHexFaction A, EHexFaction B) const;

	// 无序阵营对的标准键（Min/Max 组合，A-B 与 B-A 同一键）。
	static int64 PairKey(EHexFaction A, EHexFaction B);

	// 设置/刷新一对阵营的"不能再结盟"冷却截止回合。
	void SetAllyCooldown(EHexFaction A, EHexFaction B);

	// 设置/刷新一对阵营的"关系变更冷却"截止回合。
	void SetRelationCooldown(EHexFaction A, EHexFaction B);

	// 清除两阵营之间残留的提议（宣战/断交时调用，避免旧提议被冷却外接受）。
	void PurgeProposalsBetween(EHexFaction A, EHexFaction B);

	// 把一条提议写进 To 的收件箱（期限 = 当前回合 + ProposalValidTurns）。
	void AddProposal(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type);

	// 从 To 的收件箱摘掉一条 (From→To, Type) 提议（按类型匹配，别误删另一种提议）。
	void RemoveProposal(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type);

	// 是否已有 From→To 的某类待决提议（Ally / Ceasefire 共用）。
	bool HasPendingProposal(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type) const;

	// 把一对阵营落成中立（清盟友/交战表、作废旧提议、广播关系变化）。停战与断交共用。
	// 不在这里设冷却：两条路径对冷却的处理不同，由调用方各自决定。
	void ApplyNeutralRelation(EHexFaction A, EHexFaction B);

	// 设置/刷新一对阵营的休战期（取较晚截止，避免被重复停战刷短）。
	void SetCeasefire(EHexFaction A, EHexFaction B);

	// 内部：把一条"与玩家相关"的消息入队、限制长度并广播变化。非玩家相关直接忽略。
	void AddPlayerMessage(EDiplomacyMessageType Type, EHexFaction From, EHexFaction To,
	                     EHexRelation Relation = EHexRelation::Neutral);

	// 绑到本系统三个外交事件委托，自动把玩家相关事件转成消息入队。
	UFUNCTION()
	void HandleProposalSent(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type);
	UFUNCTION()
	void HandleProposalResolved(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type, bool bAccepted);
	UFUNCTION()
	void HandleRelationChanged(EHexFaction A, EHexFaction B, EHexRelation NewRelation);
};
