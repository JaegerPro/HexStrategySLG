// MessageSubsystem.cpp - 全局消息中心实现

#include "MessageSubsystem.h"

#include "TurnSubsystem.h"
#include "VariantStrategyLog.h"
#include "GameFramework/PlayerController.h"
#include "Blueprint/UserWidget.h"

void UMessageSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Messages.Reset();
	NextId = 1;
	CurrentTurn = 0;
}

void UMessageSubsystem::Deinitialize()
{
	Messages.Reset();
	LogWidget = nullptr;
	Super::Deinitialize();
}

void UMessageSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	BindSources();
	SpawnLogWidget();
}

// —— 投递 / 归档 ——

int32 UMessageSubsystem::PostMessage(FText Text, EHexMessageChannel Channel,
                                     EHexMessageSeverity Severity, EHexFaction Faction, bool bNeedsDecision)
{
	if (Text.IsEmpty() || !IsChannelEnabled(Channel))
	{
		return INDEX_NONE;
	}

	// 去重：同一回合内频道+级别+文本完全相同只留一条。高频调用点重复触发时靠它止血；
	// 队列按时间追加、回合号单调不减，故从尾部往前扫到"上一条不是本回合"即可停。
	if (bDedupeSameTurn)
	{
		for (int32 i = Messages.Num() - 1; i >= 0; --i)
		{
			const FHexMessage& Existing = Messages[i];
			if (Existing.Turn < CurrentTurn)
			{
				break;
			}
			if (Existing.Channel == Channel && Existing.Severity == Severity && Existing.Text.EqualTo(Text))
			{
				return INDEX_NONE;
			}
		}
	}

	FHexMessage Msg;
	Msg.Id = NextId++;
	Msg.Channel = Channel;
	Msg.Severity = Severity;
	Msg.Text = MoveTemp(Text);
	Msg.Faction = Faction;
	Msg.Turn = CurrentTurn;
	Msg.bNeedsDecision = bNeedsDecision;

	return Enqueue(MoveTemp(Msg));
}

void UMessageSubsystem::BuildDisplayText(FHexMessage& Msg) const
{
	FString Line;
	if (Msg.Turn > 0)
	{
		Line += FString::Printf(TEXT("[T%d] "), Msg.Turn);
	}
	if (Msg.Channel != EHexMessageChannel::System)
	{
		Line += FString::Printf(TEXT("[%s] "), *HexEnumToText(Msg.Channel).ToString());
	}
	Line += Msg.Text.ToString();
	Msg.DisplayText = FText::FromString(MoveTemp(Line));
}

int32 UMessageSubsystem::Enqueue(FHexMessage&& Msg)
{
	const int32 NewId = Msg.Id;
	BuildDisplayText(Msg);
	Messages.Add(MoveTemp(Msg));
	TrimOversize();

	// 消息的出口只有 UI（OnMessageAdded），不写 log——写了就是双份噪音（本仓库日志级别开着 Verbose，降级也拦不住）。
	OnMessageAdded.Broadcast(Messages.Last());
	OnMessagesChanged.Broadcast();
	return NewId;
}

void UMessageSubsystem::TrimOversize()
{
	if (MaxMessages <= 0)
	{
		return;
	}
	// 需拍板的消息不参与"挤掉最旧"，避免玩家的待办被普通播报顶掉。
	for (int32 i = 0; i < Messages.Num() && Messages.Num() > MaxMessages; ++i)
	{
		if (!Messages[i].bNeedsDecision)
		{
			Messages.RemoveAt(i);
			--i;
		}
	}
}

void UMessageSubsystem::ExpireByTurn()
{
	if (MessageExpireTurns <= 0)
	{
		return;
	}
	bool bRemoved = false;
	for (int32 i = Messages.Num() - 1; i >= 0; --i)
	{
		const FHexMessage& M = Messages[i];
		if (!M.bNeedsDecision && M.Turn > 0 && CurrentTurn - M.Turn >= MessageExpireTurns)
		{
			Messages.RemoveAt(i);
			bRemoved = true;
		}
	}
	if (bRemoved)
	{
		OnMessagesChanged.Broadcast();
	}
}

// —— 已读 / 移除 ——

void UMessageSubsystem::MarkRead(int32 Id)
{
	for (FHexMessage& M : Messages)
	{
		if (M.Id == Id && !M.bRead)
		{
			M.bRead = true;
			OnMessagesChanged.Broadcast();
			return;
		}
	}
}

void UMessageSubsystem::MarkAllRead()
{
	bool bChanged = false;
	for (FHexMessage& M : Messages)
	{
		bChanged |= !M.bRead;
		M.bRead = true;
	}
	if (bChanged)
	{
		OnMessagesChanged.Broadcast();
	}
}

void UMessageSubsystem::DismissMessage(int32 Id)
{
	const int32 Num = Messages.Num();
	Messages.RemoveAll([Id](const FHexMessage& M) { return M.Id == Id; });
	if (Messages.Num() != Num)
	{
		OnMessagesChanged.Broadcast();
	}
}

void UMessageSubsystem::ClearMessages()
{
	if (Messages.Num() == 0)
	{
		return;
	}
	Messages.Reset();
	OnMessagesChanged.Broadcast();
}

// —— 查询 ——

TArray<FHexMessage> UMessageSubsystem::GetRecentMessages(int32 N) const
{
	if (N <= 0 || N >= Messages.Num())
	{
		return Messages;
	}
	return TArray<FHexMessage>(Messages.GetData() + (Messages.Num() - N), N);
}

TArray<FHexMessage> UMessageSubsystem::GetMessagesByChannel(EHexMessageChannel Channel) const
{
	TArray<FHexMessage> Out;
	for (const FHexMessage& M : Messages)
	{
		if (M.Channel == Channel)
		{
			Out.Add(M);
		}
	}
	return Out;
}

int32 UMessageSubsystem::GetUnreadCount() const
{
	int32 Count = 0;
	for (const FHexMessage& M : Messages)
	{
		if (!M.bRead)
		{
			++Count;
		}
	}
	return Count;
}

bool UMessageSubsystem::IsChannelEnabled(EHexMessageChannel Channel) const
{
	if (const bool* Found = ChannelEnabled.Find(Channel))
	{
		return *Found;
	}
	return true;
}

void UMessageSubsystem::SetChannelEnabled(EHexMessageChannel Channel, bool bEnabled)
{
	ChannelEnabled.Add(Channel, bEnabled);
}

// —— 外部事件桥接 ——

void UMessageSubsystem::BindSources()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	// 先解绑再绑，保证幂等：否则 World 复用 / 重复进 BeginPlay 时回调叠加，一条事件会报多次。
	if (UTurnSubsystem* Turn = World->GetSubsystem<UTurnSubsystem>())
	{
		CurrentTurn = Turn->GetTurnCount();
		Turn->OnTurnAdvanced.RemoveDynamic(this, &UMessageSubsystem::HandleTurnAdvanced);
		Turn->OnEnemyPhaseStart.RemoveDynamic(this, &UMessageSubsystem::HandleEnemyPhaseStart);
		Turn->OnTurnAdvanced.AddDynamic(this, &UMessageSubsystem::HandleTurnAdvanced);
		Turn->OnEnemyPhaseStart.AddDynamic(this, &UMessageSubsystem::HandleEnemyPhaseStart);
	}

	if (UDiplomacySubsystem* Diplomacy = World->GetSubsystem<UDiplomacySubsystem>())
	{
		Diplomacy->OnDiplomacyMessageAdded.RemoveDynamic(this, &UMessageSubsystem::HandleDiplomacyMessageAdded);
		Diplomacy->OnDiplomacyMessageAdded.AddDynamic(this, &UMessageSubsystem::HandleDiplomacyMessageAdded);
	}
}

void UMessageSubsystem::SpawnLogWidget()
{
	// 播报条自己会在构造时绑本中心，这里只负责创建并挂到视口。
	CreateLogWidget(MessageLogWidgetClass);
}

UUserWidget* UMessageSubsystem::MountLogWidget(TSubclassOf<UUserWidget> WidgetClass)
{
	if (LogWidget)
	{
		return LogWidget;
	}
	return CreateLogWidget(WidgetClass);
}

UUserWidget* UMessageSubsystem::CreateLogWidget(TSubclassOf<UUserWidget> WidgetClass)
{
	if (!WidgetClass)
	{
		return nullptr;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	APlayerController* PC = World->GetFirstPlayerController();
	if (!PC)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[消息] 播报条挂载失败：World 里还没有本地玩家控制器"));
		return nullptr;
	}

	UUserWidget* Widget = CreateWidget<UUserWidget>(PC, WidgetClass);
	if (!Widget)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[消息] 播报条创建失败：%s"), *WidgetClass->GetName());
		return nullptr;
	}
	Widget->AddToViewport(MessageLogZOrder);
	LogWidget = Widget;
	UE_LOG(LogVariantStrategy, Log, TEXT("[消息] 播报条已挂载：%s (ZOrder=%d)"), *Widget->GetName(), MessageLogZOrder);
	return Widget;
}

void UMessageSubsystem::HandleTurnAdvanced(int32 NewTurn)
{
	CurrentTurn = NewTurn;
	ExpireByTurn();

	if (bAnnounceTurn)
	{
		PostMessage(FText::FromString(FString::Printf(TEXT("第 %d 回合开始"), NewTurn)),
		            EHexMessageChannel::Turn, EHexMessageSeverity::Info);
	}
}

FText UMessageSubsystem::GetFactionName(EHexFaction Faction) const
{
	if (UWorld* World = GetWorld())
	{
		if (UDiplomacySubsystem* Diplomacy = World->GetSubsystem<UDiplomacySubsystem>())
		{
			return Diplomacy->GetFactionDisplayName(Faction);
		}
	}
	return HexEnumToText(Faction);
}

void UMessageSubsystem::HandleEnemyPhaseStart(int32 NewTurn)
{
	if (bAnnounceEnemyPhase)
	{
		PostMessage(FText::FromString(TEXT("敌方行动中…")),
		            EHexMessageChannel::Turn, EHexMessageSeverity::Info);
	}
}

void UMessageSubsystem::HandleDiplomacyMessageAdded(FDiplomacyMessage Msg)
{
	if (!bBridgeDiplomacy)
	{
		return;
	}
	// 只收与玩家有关的：AI 之间互相宣战/结盟一律不进播报台，否则刷屏到看不清局势。
	const bool bInvolvesPlayer = (Msg.From == EHexFaction::Player) || (Msg.To == EHexFaction::Player);
	if (!bInvolvesPlayer)
	{
		return;
	}

	const bool bNeedsDecision = (Msg.Type == EDiplomacyMessageType::ProposalReceived) && (Msg.To == EHexFaction::Player);
	// 结盟请求已由 StrategyToastLayer / DiplomacyMessagePopup 负责弹窗（带接受/拒绝按钮），
	// 消息中心再播一遍是重复且不能操作——默认不桥接，只留"结果类"情报。
	if (bNeedsDecision ? !bBridgeDiplomacyProposal : !bBridgeDiplomacyRelation)
	{
		return;
	}

	EHexMessageSeverity Severity = EHexMessageSeverity::Info;
	if (bNeedsDecision)
	{
		Severity = EHexMessageSeverity::Critical;
	}
	else if (Msg.Relation == EHexRelation::War)
	{
		Severity = EHexMessageSeverity::Warning;
	}

	const EHexFaction Faction = (Msg.To == EHexFaction::Player) ? Msg.From : Msg.To;
	FHexMessage Out;
	Out.Id = NextId++;
	Out.Channel = EHexMessageChannel::Diplomacy;
	Out.Severity = Severity;
	Out.Text = Msg.Summary;
	Out.Faction = Faction;
	Out.Turn = (Msg.Turn > 0) ? Msg.Turn : CurrentTurn;
	Out.bNeedsDecision = bNeedsDecision;

	Enqueue(MoveTemp(Out));
}
