// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "DiplomacySubsystem.h"
#include "StrategyToastLayer.generated.h"

class UVerticalBox;
class UStrategyToastLayer;

/**
 *  单条外交 Toast（WBP_Toast 的 C++ 基类）。
 *  - 管理器创建后调用 SetupToast 把消息交给蓝图填充（文本 / 按钮显隐）。
 *  - 蓝图在关闭时（用户点击 / 自动消失）调用 RequestClose 通知管理器移除并接力下一条。
 */
UCLASS(Blueprintable)
class UStrategyToast : public UUserWidget
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintImplementableEvent, Category="Toast")
	void SetupToast(const FDiplomacyMessage& Msg);

	UFUNCTION(BlueprintCallable, Category="Toast")
	void RequestClose();

	// 同意 / 拒绝"发给玩家的结盟提议"：直接调外交子系统并关掉本 toast。
	// 仅当本消息为 ProposalReceived 且 To==Player 时才有意义（BP 端据 Msg 显隐按钮）。
	UFUNCTION(BlueprintCallable, Category="Toast")
	void AcceptCurrentProposal();

	UFUNCTION(BlueprintCallable, Category="Toast")
	void RejectCurrentProposal();

	// C++ 自动把名为 BtnAccept / BtnReject 的按钮绑到上面两个函数（BP 无需手绑 OnClicked）
	UFUNCTION()
	void HandleAcceptClicked();

	UFUNCTION()
	void HandleRejectClicked();

	// SetupToast 时由 C++ 填入，BP 据其显隐按钮 / 显示文本。
	UPROPERTY(BlueprintReadOnly, Category="Toast")
	FDiplomacyMessage CurrentMessage;

	UPROPERTY(BlueprintReadOnly, Category="Toast")
	UStrategyToastLayer* OwningToastSystem = nullptr;

	FTimerHandle LifeTimerHandle;
};

/**
 *  外交消息 Toast 层：一个独立、叠在主 UI 之上的 Widget（不继承 StrategyUI，不污染任何游戏界面）。
 *  - 容器 VerticalBox 由 C++ 在 NativeConstruct 里自建并锚定到右下角，无需在蓝图里手摆，避免"摆错就不垂直排列"。
 *  - 由 HUD 在 BeginPlay 创建并 AddToViewport(较高 Z)。
 *  - 蓝图里只需建一个 WBP_ToastLayer（父类选本类），在 Class Defaults 设 Toast Widget Class = WBP_Toast 即可，无需设计任何控件。
 */
UCLASS(Blueprintable)
class UStrategyToastLayer : public UUserWidget
{
	GENERATED_BODY()

protected:

	UPROPERTY(EditAnywhere, Category="UI|Toasts")
	TSubclassOf<UStrategyToast> ToastWidgetClass;

	/** 只弹"发给玩家、需要玩家决策"的结盟请求（带接受/拒绝按钮）。
	 *  默认开：其余外交消息（我方发出 / 被接受 / 未达成 / 关系变化，以及 AI 之间的互相宣战结盟）
	 *  交给消息中心按频道播报即可，否则每个外交动作都在右下角飘一条，刷屏且大多不可操作。 */
	UPROPERTY(EditAnywhere, Category="UI|Toasts")
	bool bOnlyShowIncomingProposals = true;

	UPROPERTY(EditAnywhere, Category="UI|Toasts")
	int32 MaxVisibleToasts = 3;            // 同屏最多显示的 toast 数

	UPROPERTY(EditAnywhere, Category="UI|Toasts")
	float ToastMergeWindow = 0.15f;        // 此窗口内的多条消息合并为一条

	UPROPERTY(EditAnywhere, Category="UI|Toasts")
	float ToastLifeInfo = 3.5f;            // 通知类自动消失时间（秒）
	UPROPERTY(EditAnywhere, Category="UI|Toasts")
	float ToastLifeProposal = 8.0f;        // 结盟请求类（需决策）停留更久

	UVerticalBox* ToastContainer = nullptr;        // C++ 自建，锚定右下角
	TArray<FDiplomacyMessage> PendingToasts;       // 排队等待显示的
	TArray<UStrategyToast*>   ActiveToasts;        // 正在显示的（<= MaxVisibleToasts）
	TArray<FDiplomacyMessage> BufferedNew;         // 同窗口内缓冲、待合并的
	FTimerHandle FlushTimerHandle;

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

	UFUNCTION()
	void OnDiplomacyMessageAdded(FDiplomacyMessage Msg);

	void FlushBufferedToasts();
	void TryShowNextToast();

public:

	// 由 UStrategyToast::RequestClose 调用：移除该 toast 并接力下一条。
	UFUNCTION()
	void CloseToast(UStrategyToast* Toast);
};
