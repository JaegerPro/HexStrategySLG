// HexCommandDiplomacy.cpp - 外交的"喂回"：交还给 UDiplomacySubsystem

#include "HexCommandDiplomacy.h"

#include "DiplomacySubsystem.h"

bool UHexCommandDiplomacy::Execute(UWorld* World)
{
	UDiplomacySubsystem* Dip = World ? World->GetSubsystem<UDiplomacySubsystem>() : nullptr;
	if (!Dip)
	{
		return FailFeed(TEXT("拿不到外交子系统"));
	}

	FString EventType = ActionName;
	FString Relation;
	ActionName.Split(TEXT(":"), &EventType, &Relation);

	const EHexFaction From = Faction;          // 发起方（外交主体是阵营，信封里的坐标留空）
	const EHexFaction To = Counterpart;
	if (From == EHexFaction::None || To == EHexFaction::None)
	{
		return FailFeed(TEXT("外交的阵营字段认不出来"));
	}

	if (EventType == TEXT("ProposalSent"))
	{
		Dip->ProposeAlly(From, To);
	}
	else if (EventType == TEXT("ProposalAccepted"))
	{
		Dip->AcceptAlly(From, To);
	}
	else if (EventType == TEXT("ProposalFailed"))
	{
		Dip->RejectAlly(From, To);   // 拒绝 / 提议作废，都是"把待决项去掉"
	}
	else if (EventType == TEXT("RelationChanged"))
	{
		if (Relation == TEXT("Allied"))
		{
			Dip->SetAlly(From, To);
		}
		else if (Relation == TEXT("War"))
		{
			Dip->SetWar(From, To);
		}
		else
		{
			Dip->BreakRelation(From, To);
		}
	}
	else
	{
		return FailFeed(TEXT("外交事件类型认不出来"));
	}
	return true;
}
