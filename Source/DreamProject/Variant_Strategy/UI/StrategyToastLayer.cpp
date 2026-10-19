// Copyright Epic Games, Inc. All Rights Reserved.

#include "StrategyToastLayer.h"
#include "DiplomacySubsystem.h"   // UDiplomacySubsystem / FOnDiplomacyMessageAdded
#include "HexCommandPlayerSubsystem.h"   // 回放中判定（回放时不弹需决策的 UI）
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"

namespace
{
	/** 是否正在指令回放。回放是"放映"：
	 *  ① 回放不注入 AI 指令（默认 bInjectAIFactions=false），AI 按同种子自己重跑 → 外交事件会重演一遍，
	 *     不过滤就会把"历史里那次的结盟请求"当成新请求再弹给玩家；
	 *  ② 回放中玩家也不该做任何决策（画面是历史，点了也改不了当下）。
	 *  所以回放期间一律不弹需操作的 UI。 */
	bool IsReplayPlaying(const UWorld* World)
	{
		if (!World)
		{
			return false;
		}
		if (const UHexCommandPlayerSubsystem* Player = World->GetSubsystem<UHexCommandPlayerSubsystem>())
		{
			return Player->IsPlaying();
		}
		return false;
	}
}

// —— UStrategyToastLayer：外交消息 Toast 层 ——

void UStrategyToastLayer::NativeConstruct()
{
	Super::NativeConstruct();

	if (!ToastWidgetClass)
	{
		return;   // 没配 ToastWidgetClass 则禁用
	}

	// 在 C++ 里自建 VerticalBox 容器；锚定到右下角由下方挂到 CanvasPanel 根完成。
	ToastContainer = NewObject<UVerticalBox>(this, TEXT("ToastContainer"));
	ToastContainer->SetVisibility(ESlateVisibility::SelfHitTestInvisible); // 空白区不挡鼠标，按钮仍可点

	bool bAdded = false;
	if (UCanvasPanel* Root = Cast<UCanvasPanel>(GetRootWidget()))
	{
		// 默认 Widget Blueprint 根就是 CanvasPanel，直接挂上去并锚定右下角
		UCanvasPanelSlot* CanvasSlot = Root->AddChildToCanvas(ToastContainer);
		if (CanvasSlot)
		{
			CanvasSlot->SetAnchors(FAnchors(1.f, 1.f, 1.f, 1.f)); // 右下角
			CanvasSlot->SetAlignment(FVector2D(1.f, 1.f));
			CanvasSlot->SetAutoSize(true);
			CanvasSlot->SetPosition(FVector2D(-16.f, -16.f));      // 右下留 16px 边距
			bAdded = true;
		}
	}
	else if (UPanelWidget* RootPanel = Cast<UPanelWidget>(GetRootWidget()))
	{
		RootPanel->AddChild(ToastContainer);
		bAdded = true;
	}

	if (!bAdded)
	{
		UE_LOG(LogTemp, Warning, TEXT("[StrategyToastLayer] 无法为 ToastContainer 找到可用根节点，Toast 系统已禁用"));
		return;
	}

	if (UDiplomacySubsystem* Dip = GetWorld()->GetSubsystem<UDiplomacySubsystem>())
	{
		Dip->OnDiplomacyMessageAdded.AddDynamic(this, &UStrategyToastLayer::OnDiplomacyMessageAdded);
	}
}

void UStrategyToastLayer::NativeDestruct()
{
	if (UWorld* W = GetWorld())
	{
		if (UDiplomacySubsystem* Dip = W->GetSubsystem<UDiplomacySubsystem>())
		{
			Dip->OnDiplomacyMessageAdded.RemoveDynamic(this, &UStrategyToastLayer::OnDiplomacyMessageAdded);
		}
	}
	Super::NativeDestruct();
}

void UStrategyToastLayer::OnDiplomacyMessageAdded(FDiplomacyMessage Msg)
{
	// 回放中一律不弹（AI 会把历史外交重演一遍，且回放画面不该要玩家决策）
	if (IsReplayPlaying(GetWorld()))
	{
		return;
	}

	// 只留"发给玩家、需要玩家拍板"的结盟请求（这类带接受/拒绝按钮，必须弹给玩家看）。
	// 其余（我方发出、被接受、未达成、关系变化，以及 AI 之间的互相宣战/结盟）一律不进 Toast：
	// 那些是"情报"而非"待决策"，播报交给消息中心，否则右下角被外交消息刷屏。
	if (bOnlyShowIncomingProposals)
	{
		const bool bIncomingProposalToPlayer =
			(Msg.Type == EDiplomacyMessageType::ProposalReceived) && (Msg.To == EHexFaction::Player);
		if (!bIncomingProposalToPlayer)
		{
			return;
		}
	}

	// 同窗口内的消息先缓冲，延迟一拍统一合并，避免"一堆一起弹到脸上"
	BufferedNew.Add(Msg);
	if (!FlushTimerHandle.IsValid())
	{
		GetWorld()->GetTimerManager().SetTimer(
			FlushTimerHandle, this, &UStrategyToastLayer::FlushBufferedToasts, ToastMergeWindow, false);
	}
}

void UStrategyToastLayer::FlushBufferedToasts()
{
	FlushTimerHandle.Invalidate();

	// 每条消息单独入队，直接显示其真实 Summary（不再合并成"有 N 条消息"那种看不懂的弹窗）。
	for (const FDiplomacyMessage& M : BufferedNew)
	{
		PendingToasts.Add(M);
	}
	BufferedNew.Empty();

	TryShowNextToast();
}

void UStrategyToastLayer::TryShowNextToast()
{
	if (ActiveToasts.Num() >= MaxVisibleToasts)
	{
		return;   // 满了，等前面的关了再补
	}
	if (PendingToasts.Num() == 0)
	{
		return;
	}

	const FDiplomacyMessage Msg = PendingToasts[0];
	PendingToasts.RemoveAt(0);

	UStrategyToast* Toast = CreateWidget<UStrategyToast>(this, ToastWidgetClass);
	if (!Toast)
	{
		return;
	}

	Toast->OwningToastSystem = this;
	Toast->CurrentMessage = Msg;
	Toast->SetupToast(Msg);
	ToastContainer->AddChild(Toast);

	// 自动绑定名为 BtnAccept / BtnReject 的按钮 → 同意 / 拒绝。BP 无需手绑 OnClicked，
	// 只需在设计器里把对应按钮的"名称(Name)"改成 BtnAccept / BtnReject 即可。
	if (UButton* BtnAccept = Cast<UButton>(Toast->GetWidgetFromName(TEXT("BtnAccept"))))
	{
		BtnAccept->OnClicked.AddDynamic(Toast, &UStrategyToast::HandleAcceptClicked);
	}
	if (UButton* BtnReject = Cast<UButton>(Toast->GetWidgetFromName(TEXT("BtnReject"))))
	{
		BtnReject->OnClicked.AddDynamic(Toast, &UStrategyToast::HandleRejectClicked);
	}

	// 每条 toast 之间留 6px 间隔
	if (UVerticalBoxSlot* VSlot = Cast<UVerticalBoxSlot>(Toast->Slot))
	{
		VSlot->SetPadding(FMargin(0.f, 0.f, 0.f, 6.f));
	}

	ActiveToasts.Add(Toast);

	// 结盟请求（需玩家决策）不自动消失，等玩家点了才关；其余通知类按 ToastLifeInfo 自动消失。
	const bool bProposalToPlayer = (Msg.Type == EDiplomacyMessageType::ProposalReceived) && (Msg.To == EHexFaction::Player);
	if (!bProposalToPlayer)
	{
		GetWorld()->GetTimerManager().SetTimer(
			Toast->LifeTimerHandle,
			FTimerDelegate::CreateUObject(this, &UStrategyToastLayer::CloseToast, Toast),
			ToastLifeInfo, false);
	}
}

void UStrategyToastLayer::CloseToast(UStrategyToast* Toast)
{
	if (!Toast)
	{
		return;
	}
	GetWorld()->GetTimerManager().ClearTimer(Toast->LifeTimerHandle);
	if (ActiveToasts.Contains(Toast))
	{
		ActiveToasts.Remove(Toast);
		Toast->RemoveFromParent();
	}
	TryShowNextToast();   // 接力下一条
}

// —— UStrategyToast ——

void UStrategyToast::RequestClose()
{
	if (OwningToastSystem)
	{
		OwningToastSystem->CloseToast(this);
	}
	else
	{
		RemoveFromParent();
	}
}

void UStrategyToast::AcceptCurrentProposal()
{
	// 仅对"发给玩家的结盟请求"生效；其它消息点了也不乱改外交状态。
	const bool bValid = (CurrentMessage.Type == EDiplomacyMessageType::ProposalReceived)
	                 && (CurrentMessage.To == EHexFaction::Player);
	if (bValid)
	{
		if (UWorld* W = GetWorld())
		{
			if (UDiplomacySubsystem* Dip = W->GetSubsystem<UDiplomacySubsystem>())
			{
				Dip->AcceptAlly(CurrentMessage.From, CurrentMessage.To);
			}
		}
	}
	RequestClose();
}

void UStrategyToast::RejectCurrentProposal()
{
	const bool bValid = (CurrentMessage.Type == EDiplomacyMessageType::ProposalReceived)
	                 && (CurrentMessage.To == EHexFaction::Player);
	if (bValid)
	{
		if (UWorld* W = GetWorld())
		{
			if (UDiplomacySubsystem* Dip = W->GetSubsystem<UDiplomacySubsystem>())
			{
				Dip->RejectAlly(CurrentMessage.From, CurrentMessage.To);
			}
		}
	}
	RequestClose();
}

void UStrategyToast::HandleAcceptClicked()
{
	AcceptCurrentProposal();
}

void UStrategyToast::HandleRejectClicked()
{
	RejectCurrentProposal();
}
