// EnvoyNotice.h - 使者通知：右侧常驻图标 → 点开大卡做决策。
//
// 分层（重要，改之前先读）：
//   FEnvoyNotice       —— UI 层的中立输入结构。图标/大卡只认它，不认识外交。
//   UEnvoyIconWidget   —— 一个圆块图标。纯显示 + 广播点击，不做任何业务判断。
//   UEnvoyCardWidget   —— 点开的大卡。纯显示 + 广播"应允/婉拒"，不直接调任何子系统。
//   UEnvoyNoticeLayer  —— 图标栏：管增删/去重/弹卡。**唯一认识外交的地方**，
//                         集中在本文件底部两个函数（OnDiplomacyMessageAdded / ExecuteDiplomacyDecision）。
//
// 以后要让战报、建筑完工、任务提示也走这套界面：不要抄外交那段，直接调
//   Layer->AddNotice(自己组装的 FEnvoyNotice)
// 即可复用同一套图标与大卡。

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "DiplomacySubsystem.h"   // FDiplomacyMessage / FHexEnvoy / EHexFaction
#include "EnvoyNotice.generated.h"

class UEnvoyNoticeLayer;
class UEnvoyIconWidget;
class UEnvoyCardWidget;
class UButton;
class UTextBlock;
class UImage;
class UBorder;
class UVerticalBox;

/** 一条"使者通知"。UI 层中立输入：谁在说话、说什么、能不能拍板。 */
USTRUCT(BlueprintType)
struct FEnvoyNotice
{
	GENERATED_BODY()

	// 唯一 id（同一个 Layer 内递增），供移除 / 找卡用。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	int32 NoticeId = 0;

	// 说话人（使者名）。图标取它的第一个字当头像。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	FText Speaker;

	// 开场白（"我家主公愿与将军共谋大事。"）。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	FText Line;

	// 正文（外交消息的 Summary，如"曹魏 提议与你结盟"）。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	FText Body;

	// 强调色（阵营色）。图标底色 / 卡上的阵营徽记用。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	FLinearColor Accent = FLinearColor(0.20f, 0.60f, 1.00f);

	// 来源阵营。决策回调时据此找对谁做响应（仅外交链路会用到）。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	EHexFaction Faction = EHexFaction::None;

	// 是否显示 应允 / 婉拒。纯通知类为 false，只显示关闭。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	bool bCanDecide = false;

	// 图标上要显示的短标签（如聚合图标的"3"）。为空则取 Speaker 首字。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	FText AvatarLabel;

	// 头像字：Speaker 的第一个字符（空则 "?"）。
	// 注意：USTRUCT 里不能放 UFUNCTION（UHT 限制），蓝图要用请调 UEnvoyIconWidget::GetAvatarLetter。
	FText GetAvatarLetter() const;
};

/**
 *  单条图标（WBP_EnvoyIcon 的 C++ 基类）。
 *  - 蓝图摆了名为 BtnIcon / AvatarText / UnreadDot 的控件就自动绑定（可选，不摆则 C++ 自建）。
 *  - 点击只调 HandleClicked 通知 Layer，不自己决定任何事。
 */
UCLASS(Blueprintable)
class UEnvoyIconWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// 蓝图刷新外观（改颜色/文字/角标）。C++ 已在 SetupNotice 里填好兜底值，蓝图可覆盖。
	UFUNCTION(BlueprintImplementableEvent, Category = "Envoy")
	void SetupIcon(const FEnvoyNotice& Notice);

	// 由 Layer 调用：塞数据 + 兜底刷新。
	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void SetupNotice(const FEnvoyNotice& Notice);

	// 图标被点：通知 Layer 弹卡。
	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void HandleClicked();

	// 当前通知的头像首字（蓝图摆控件时可直接取这个，省得自己截字符串）。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Envoy")
	FText GetAvatarLetter() const { return CurrentNotice.GetAvatarLetter(); }

	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	FEnvoyNotice CurrentNotice;

	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	UEnvoyNoticeLayer* OwningLayer = nullptr;

	// C++ 兜底样式的尺寸（由 Layer 在生成图标时设置；蓝图自建时忽略）。
	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	FVector2D FallbackSize = FVector2D(64.f, 64.f);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

	// 蓝图没摆控件时用 C++ 建一个方块图标（保证不建蓝图也能跑起来看效果）。
	void BuildFallbackLayout();

	UPROPERTY(meta = (BindWidgetOptional))
	UButton* BtnIcon = nullptr;

	UPROPERTY(meta = (BindWidgetOptional))
	UTextBlock* AvatarText = nullptr;

	UPROPERTY(meta = (BindWidgetOptional))
	UImage* UnreadDot = nullptr;

	UPROPERTY()
	UBorder* AvatarBorder = nullptr;

	bool bLayoutReady = false;
	bool bButtonBound = false;
};

/**
 *  详情大卡（WBP_EnvoyCard 的 C++ 基类）。
 *  - 只负责显示 + 把"应允/婉拒/关闭"回传给 Layer，不直接调外交子系统。
 *  - 蓝图摆了 BtnAccept / BtnReject / BtnClose / SpeakerText / LineText / BodyText 就自动绑定。
 */
UCLASS(Blueprintable)
class UEnvoyCardWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintImplementableEvent, Category = "Envoy")
	void SetupCard(const FEnvoyNotice& Notice);

	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void SetupNotice(const FEnvoyNotice& Notice);

	// 供蓝图按钮直接调（C++ 已自动绑 BtnAccept / BtnReject / BtnClose，一般不用手动调）。
	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void Accept();

	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void Reject();

	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void CloseCard();

	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	FEnvoyNotice CurrentNotice;

	UPROPERTY(BlueprintReadOnly, Category = "Envoy")
	UEnvoyNoticeLayer* OwningLayer = nullptr;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

	void BuildFallbackLayout();

	UPROPERTY(meta = (BindWidgetOptional))
	UBorder* CardBorder = nullptr;

	UPROPERTY(meta = (BindWidgetOptional))
	UTextBlock* SpeakerText = nullptr;

	UPROPERTY(meta = (BindWidgetOptional))
	UTextBlock* LineText = nullptr;

	UPROPERTY(meta = (BindWidgetOptional))
	UTextBlock* BodyText = nullptr;

	UPROPERTY(meta = (BindWidgetOptional))
	UButton* BtnAccept = nullptr;

	UPROPERTY(meta = (BindWidgetOptional))
	UButton* BtnReject = nullptr;

	UPROPERTY(meta = (BindWidgetOptional))
	UButton* BtnClose = nullptr;

	UFUNCTION()
	void HandleAcceptClicked();

	UFUNCTION()
	void HandleRejectClicked();

	UFUNCTION()
	void HandleCloseClicked();

	bool bLayoutReady = false;
	bool bButtonsBound = false;
};

// 玩家对一条通知做了决定（bAccepted=false 表示婉拒/关闭）。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnEnvoyNoticeDecided, FEnvoyNotice, Notice, bool, bAccepted);

/**
 *  使者图标栏（WBP_EnvoyNoticeLayer 的 C++ 基类）。
 *  - 右侧竖排图标，不自动消失；处理完才移除。
 *  - C++ 自建容器（贴屏幕右侧），蓝图里不必摆任何控件。
 *  - 由 HUD 在 BeginPlay 创建并 AddToViewport(高 Z)。
 */
UCLASS(Blueprintable)
class UEnvoyNoticeLayer : public UUserWidget
{
	GENERATED_BODY()

public:
	// 图标 / 大卡的蓝图类。留空则用 C++ 自建的兜底样式（方便先看效果，再换美术）。
	UPROPERTY(EditAnywhere, Category = "Envoy|UI")
	TSubclassOf<UEnvoyIconWidget> IconWidgetClass;

	UPROPERTY(EditAnywhere, Category = "Envoy|UI")
	TSubclassOf<UEnvoyCardWidget> CardWidgetClass;

	// 是否自动订阅外交消息（默认开）。关掉则只能通过 AddNotice 手动塞。
	UPROPERTY(EditAnywhere, Category = "Envoy|UI")
	bool bAutoListenDiplomacy = true;

	// 图标栏相对右上角的偏移（X 往左为负，Y 往下为正）。
	UPROPERTY(EditAnywhere, Category = "Envoy|UI")
	FVector2D IconBarOffset = FVector2D(-24.f, 96.f);

	// 图标直径（C++ 兜底样式用；蓝图自建时忽略）。
	UPROPERTY(EditAnywhere, Category = "Envoy|UI")
	FVector2D IconSize = FVector2D(52.f, 52.f);

	/** 通用入口：任何系统都能塞一条通知（以后接战报/任务就调这个，不要抄外交适配段）。 */
	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void AddNotice(const FEnvoyNotice& Notice);

	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void RemoveNotice(int32 NoticeId);

	UFUNCTION(BlueprintCallable, Category = "Envoy")
	void ClearAllNotices();

	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Envoy")
	int32 GetNoticeCount() const { return Notices.Num(); }

	// 玩家做了决定后广播（外交链路已处理完外交状态，监听者只做事后刷新）。
	UPROPERTY(BlueprintAssignable, Category = "Envoy")
	FOnEnvoyNoticeDecided OnNoticeDecided;

	// —— 内部回调（图标/卡调用）——
	void NotifyIconClicked(int32 NoticeId);
	void NotifyCardDecided(int32 NoticeId, bool bAccepted);
	void NotifyCardClosed(UEnvoyCardWidget* Card);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UFUNCTION()
	void OnDiplomacyMessageAdded(FDiplomacyMessage Msg);

	// C++ 自建图标栏容器（贴右侧，不挡鼠标）。
	void BuildLayout();

	UEnvoyIconWidget* SpawnIcon(const FEnvoyNotice& Notice);
	UEnvoyCardWidget* SpawnCard(const FEnvoyNotice& Notice);
	void CloseActiveCard();

	// 刷新那个"唯一的聚合图标"：有通知就显示条数，没了就整个收起来。
	void RefreshAggregateIcon();
	// 弹出当前最早一条待处理的使者。
	void ShowCardForFirstNotice();

	// —— 唯一认识外交的两处 ——
	// ① 把外交消息翻成 FEnvoyNotice（别处要复用请调 AddNotice，不要复制这段）。
	void TranslateDiplomacyMessage(const FDiplomacyMessage& Msg, FEnvoyNotice& OutNotice) const;
	// ② 把玩家的决定落到外交子系统。
	void ExecuteDiplomacyDecision(const FEnvoyNotice& Notice, bool bAccepted);

	UPROPERTY()
	UVerticalBox* IconBar = nullptr;

	UPROPERTY()
	TArray<FEnvoyNotice> Notices;

	// 全场唯一的那个图标（显示未处理条数）。不要按条生成——那会变成一排方块。
	UPROPERTY()
	UEnvoyIconWidget* AggregateIcon = nullptr;

	UPROPERTY()
	UEnvoyCardWidget* ActiveCard = nullptr;

	int32 NextNoticeId = 1;
};
