// MessageSubsystem.h - 全局消息中心（World 级子系统）
//
// 全游戏唯一的"播报台"：任何模块 / 蓝图只管 PostMessage 丢一句话进来，
// 本子系统负责编号、打回合戳、限长归档、按频道过滤，并广播给 UI（右下角播报条 / 消息面板）。
// 只做消息的收 / 存 / 发——不判定事件该不该发生，不实现任何玩法规则，也不替别的模块决定"要不要说"。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexGridManager.h"        // EHexFaction
#include "DiplomacySubsystem.h"    // FDiplomacyMessage：外交桥接回调的参数，UHT 需在头文件里可见
#include "MessageSubsystem.generated.h"

class UUserWidget;

// 消息频道：UI 分色 / 过滤用；可在 Class Defaults 里整条关掉，用来屏蔽刷屏的频道。
UENUM(BlueprintType)
enum class EHexMessageChannel : uint8
{
	System    UMETA(DisplayName = "系统"),
	Diplomacy UMETA(DisplayName = "外交"),
	Battle    UMETA(DisplayName = "战斗"),
	Build     UMETA(DisplayName = "建造"),
	Turn      UMETA(DisplayName = "回合"),
};

// 严重程度：只影响 UI 观感（颜色 / 停留时长），不影响归档与过滤。
UENUM(BlueprintType)
enum class EHexMessageSeverity : uint8
{
	Info     UMETA(DisplayName = "普通"),
	Warning  UMETA(DisplayName = "警告"),
	Critical UMETA(DisplayName = "紧急"),
};

// 一条消息。DisplayText 在入队时拼好（回合戳 + 频道前缀），UI 直接显示、不必自己拼字符串。
USTRUCT(BlueprintType)
struct FHexMessage
{
	GENERATED_BODY()

	// 消息唯一 Id（MarkRead / DismissMessage 用它定位；从 1 递增）。
	UPROPERTY(BlueprintReadOnly, Category = "Message")
	int32 Id = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Message")
	EHexMessageChannel Channel = EHexMessageChannel::System;

	UPROPERTY(BlueprintReadOnly, Category = "Message")
	EHexMessageSeverity Severity = EHexMessageSeverity::Info;

	// 正文：调用方给的一句话（如"曹魏 向 玩家 宣战"）。
	UPROPERTY(BlueprintReadOnly, Category = "Message")
	FText Text;

	// 相关阵营（None = 与阵营无关，UI 可据此染阵营色）。
	UPROPERTY(BlueprintReadOnly, Category = "Message")
	EHexFaction Faction = EHexFaction::None;

	// 产生时的回合数（取不到回合系统时为 0，UI 不显示回合戳）。
	UPROPERTY(BlueprintReadOnly, Category = "Message")
	int32 Turn = 0;

	// 是否已读（纯 UI 标记，不影响归档与过期清理）。
	UPROPERTY(BlueprintReadOnly, Category = "Message")
	bool bRead = false;

	// 需要玩家拍板（如收到结盟提议）：UI 应常驻显示，且回合过期清理会跳过它。
	UPROPERTY(BlueprintReadOnly, Category = "Message")
	bool bNeedsDecision = false;

	// 整行显示文本（如 "[T12] [外交] 曹魏 提议结盟"），UI 直接塞 TextBlock。
	UPROPERTY(BlueprintReadOnly, Category = "Message")
	FText DisplayText;
};

// 新消息入队时广播（携带消息本体），UI 据此即时加一行，不必比对队列长度。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnHexMessageAdded, FHexMessage, Message);

// 消息集合变化（已读 / 移除 / 清空）时广播，UI 据此刷新未读角标与列表。
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnHexMessagesChanged);

UCLASS(Blueprintable)
class UMessageSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	// —— 投递 ——
	// 投一条消息，返回它的 Id（MarkRead / DismissMessage 用）；文本为空或该频道被关闭时返回 INDEX_NONE。
	// bNeedsDecision=true 表示"等玩家拍板"（如结盟请求）：UI 常驻、过期清理跳过。
	UFUNCTION(BlueprintCallable, Category = "Message")
	int32 PostMessage(FText Text, EHexMessageChannel Channel = EHexMessageChannel::System,
	                  EHexMessageSeverity Severity = EHexMessageSeverity::Info,
	                  EHexFaction Faction = EHexFaction::None, bool bNeedsDecision = false);

	// —— 查询 ——
	// 全部归档消息（按投递顺序，最旧在前）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Message")
	const TArray<FHexMessage>& GetMessages() const { return Messages; }

	// 最近 N 条（N<=0 返回全部），UI 播报条用它做"进入时补显示历史"。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Message")
	TArray<FHexMessage> GetRecentMessages(int32 N) const;

	// 某个频道的全部消息（频道被关闭也照常返回，过滤只发生在投递时）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Message")
	TArray<FHexMessage> GetMessagesByChannel(EHexMessageChannel Channel) const;

	// 未读条数（bRead == false）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Message")
	int32 GetUnreadCount() const;

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Message")
	int32 GetMessageCount() const { return Messages.Num(); }

	// 该频道是否放行（关掉的频道 PostMessage 直接丢弃）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Message")
	bool IsChannelEnabled(EHexMessageChannel Channel) const;

	// 阵营显示名（统一走外交子系统，取不到回退枚举 DisplayName）。
	// 各模块拼播报文本统一用它，省得各自去 include 外交子系统、各自拼法还不一致。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Message")
	FText GetFactionName(EHexFaction Faction) const;

	// —— 已读 / 移除 ——
	// 按 Id 标记已读（找不到忽略）。
	UFUNCTION(BlueprintCallable, Category = "Message")
	void MarkRead(int32 Id);

	UFUNCTION(BlueprintCallable, Category = "Message")
	void MarkAllRead();

	// 按 Id 移除单条（找不到忽略）。
	UFUNCTION(BlueprintCallable, Category = "Message")
	void DismissMessage(int32 Id);

	// 清空全部归档。
	UFUNCTION(BlueprintCallable, Category = "Message")
	void ClearMessages();

	// 开关某个频道（关掉后该频道的 PostMessage 一律丢弃，供玩家屏蔽刷屏）。
	UFUNCTION(BlueprintCallable, Category = "Message")
	void SetChannelEnabled(EHexMessageChannel Channel, bool bEnabled);

	// —— 配置 ——
	// 归档上限：超出丢弃最旧的（0 = 不限制）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message")
	int32 MaxMessages = 100;

	// 同一回合内"频道 + 级别 + 文本"完全相同的消息只入队一次。
	// 高频调用点（小回合里反复结算的战斗）重复触发时靠它止血；真实重复事件会被合并。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message")
	bool bDedupeSameTurn = true;

	// 普通消息保留回合数：超过 N 回合自动清理（0 = 只按条数上限清理）；需拍板的消息永不过期。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message")
	int32 MessageExpireTurns = 0;

	// 是否把外交事件自动转成消息（只收"与玩家有关"的，AI 互殴不进播报台）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|Bridge")
	bool bBridgeDiplomacy = true;

	// 是否把"发给玩家的结盟请求"也播报进来。默认关：结盟请求已由 StrategyToastLayer /
	// DiplomacyMessagePopup 弹窗（带接受 / 拒绝按钮），消息中心再播一遍是重复且不能操作。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|Bridge")
	bool bBridgeDiplomacyProposal = false;

	// 是否放行涉及玩家的关系变化（我被宣战 / 结盟达成 / 断交等）。这才是消息中心该干的活。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|Bridge")
	bool bBridgeDiplomacyRelation = true;

	// 每回合开始播报"第 N 回合"（Turn 频道），给局势一个时间锚点。嫌吵关掉或直接屏蔽 Turn 频道。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|Bridge")
	bool bAnnounceTurn = true;

	// 敌方阶段开始时播报一条（Turn 频道）。关掉则只保留"第 N 回合"。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|Bridge")
	bool bAnnounceEnemyPhase = true;


	// 在蓝图里显式挂载右下角播报条（不想建 BP 子类时用这条：GameMode 的 BeginPlay 调一次即可）。
	// 已挂载过则直接返回现有实例（幂等）；传空类返回 nullptr。
	UFUNCTION(BlueprintCallable, Category = "Message|UI")
	UUserWidget* MountLogWidget(TSubclassOf<UUserWidget> WidgetClass);

	// 右下角播报条 Widget 类（建了 BP 子类就在 Class Defaults 里填它，开局自动挂载）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	TSubclassOf<UUserWidget> MessageLogWidgetClass;

	// 自动创建播报条时用的 ZOrder。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	int32 MessageLogZOrder = 100;

	// 频道放行开关（不填 = 全部放行）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message")
	TMap<EHexMessageChannel, bool> ChannelEnabled;

	// —— 通知 ——
	UPROPERTY(BlueprintAssignable, Category = "Message")
	FOnHexMessageAdded OnMessageAdded;

	UPROPERTY(BlueprintAssignable, Category = "Message")
	FOnHexMessagesChanged OnMessagesChanged;

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

private:
	// 归档（最旧在前）
	UPROPERTY()
	TArray<FHexMessage> Messages;

	UPROPERTY()
	TObjectPtr<UUserWidget> LogWidget;

	int32 NextId = 1;
	int32 CurrentTurn = 0;

	// 内部：拼显示文本 → 入队 → 限长 → 广播。
	int32 Enqueue(FHexMessage&& Msg);

	// 拼 "[T12] [外交] xxx" 整行文本（PostMessage 与外交桥接共用，避免两处走样）。
	void BuildDisplayText(FHexMessage& Msg) const;



	// 按 MaxMessages 丢弃最旧的（需拍板的消息不会被条数上限挤掉）。
	void TrimOversize();

	// 按 MessageExpireTurns 清掉过期消息（回合回调里调用）。
	void ExpireByTurn();

	// 回合推进时记录当前回合戳（供打戳与过期清理），并按开关播报新回合。
	UFUNCTION()
	void HandleTurnAdvanced(int32 NewTurn);

	// 敌方阶段开始：播报一条，让玩家知道"现在轮到敌方了"。
	UFUNCTION()
	void HandleEnemyPhaseStart(int32 NewTurn);

	// 外交消息桥接：只放行"发给玩家的结盟请求"与（可选）涉及玩家的关系变化。
	UFUNCTION()
	void HandleDiplomacyMessageAdded(FDiplomacyMessage Msg);

	// 开局绑回合 / 外交委托，并按需创建右下角播报条。
	void BindSources();
	void SpawnLogWidget();
	UUserWidget* CreateLogWidget(TSubclassOf<UUserWidget> WidgetClass);
};
