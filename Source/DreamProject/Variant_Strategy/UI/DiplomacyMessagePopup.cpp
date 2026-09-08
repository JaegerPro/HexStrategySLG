// DiplomacyMessagePopup.cpp - 外交消息弹窗基类实现。
// 类型→UI 的映射全部在此，蓝图只负责布局。

#include "DiplomacyMessagePopup.h"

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
