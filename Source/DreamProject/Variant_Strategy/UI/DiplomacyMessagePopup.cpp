// DiplomacyMessagePopup.cpp - 外交消息弹窗基类实现。
// 类型→UI 的映射全部在此，蓝图只负责布局。

#include "DiplomacyMessagePopup.h"

#include "HexCommandPlayerSubsystem.h"   // 回放中判定（回放时不弹需决策的 UI）
#include "Components/TextBlock.h"
#include "Components/Button.h"

void UDiplomacyMessagePopup::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	// 按钮点击只绑一次；具体显示哪些按钮由 ConfigureForType 按消息类型决定。
	if (AcceptButton)
	{
		AcceptButton->OnClicked.AddDynamic(this, &UDiplomacyMessagePopup::HandleAcceptClicked);
	}
	if (RejectButton)
	{
		RejectButton->OnClicked.AddDynamic(this, &UDiplomacyMessagePopup::HandleRejectClicked);
	}
	if (CloseButton)
	{
		CloseButton->OnClicked.AddDynamic(this, &UDiplomacyMessagePopup::HandleCloseClicked);
	}
}

void UDiplomacyMessagePopup::InitMessage(const FDiplomacyMessage& InMessage)
{
	CurrentMessage = InMessage;

	// 回放中不弹：回放按同种子重跑 AI，外交事件会重演一遍（历史里的结盟请求会被再广播一次）；
	// 且回放画面是历史，玩家此时做决策也改不了当下。直接自我关闭。
	if (const UWorld* W = GetWorld())
	{
		if (const UHexCommandPlayerSubsystem* Player = W->GetSubsystem<UHexCommandPlayerSubsystem>())
		{
			if (Player->IsPlaying())
			{
				RemoveFromParent();
				return;
			}
		}
	}

	// 默认只处理"发给玩家、需决策"的结盟提议（带接受/拒绝按钮）。
	// 其余类型直接自我关闭：蓝图若对所有外交消息都 spawn 本控件，也不必逐个改蓝图，
	// 这里统一兜底，避免结果类消息挨个弹到屏幕中央。
	if (bOnlyShowIncomingProposals)
	{
		const bool bIncomingProposalToPlayer =
			(InMessage.Type == EDiplomacyMessageType::ProposalReceived) && (InMessage.To == EHexFaction::Player);
		if (!bIncomingProposalToPlayer)
		{
			RemoveFromParent();
			return;
		}
	}

	ConfigureForType();
}

void UDiplomacyMessagePopup::ConfigureForType()
{
	if (MessageText)
	{
		MessageText->SetText(CurrentMessage.Summary);
	}

	// 仅"收到结盟提议"需要接受/拒绝；其余（发出/接受/未达成/关系变化）只给关闭。
	const bool bIsIncomingProposal = (CurrentMessage.Type == EDiplomacyMessageType::ProposalReceived);

	if (AcceptButton)
	{
		AcceptButton->SetVisibility(bIsIncomingProposal ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (RejectButton)
	{
		RejectButton->SetVisibility(bIsIncomingProposal ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (CloseButton)
	{
		CloseButton->SetVisibility(ESlateVisibility::Visible);
	}
}

void UDiplomacyMessagePopup::HandleAcceptClicked()
{
	if (UDiplomacySubsystem* Dip = GetDiplomacy())
	{
		// 收到提议：From=提议方，接受方是玩家。
		Dip->AcceptAlly(CurrentMessage.From, EHexFaction::Player);
	}
	ClosePopup();
}

void UDiplomacyMessagePopup::HandleRejectClicked()
{
	if (UDiplomacySubsystem* Dip = GetDiplomacy())
	{
		Dip->RejectAlly(CurrentMessage.From, EHexFaction::Player);
	}
	ClosePopup();
}

void UDiplomacyMessagePopup::HandleCloseClicked()
{
	ClosePopup();
}

UDiplomacySubsystem* UDiplomacyMessagePopup::GetDiplomacy() const
{
	if (GetWorld())
	{
		return GetWorld()->GetSubsystem<UDiplomacySubsystem>();
	}
	return nullptr;
}

void UDiplomacyMessagePopup::ClosePopup()
{
	RemoveFromParent();
}
