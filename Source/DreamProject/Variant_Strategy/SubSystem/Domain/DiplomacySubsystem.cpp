// DiplomacySubsystem.cpp - 外交状态子系统的实现

#include "DiplomacySubsystem.h"
#include "TurnSubsystem.h"   // UTurnSubsystem（GetTurnCount / OnTurnAdvanced：提议有效期自动作废）
#include "HexMapSubsystem.h" // UHexMapSubsystem（GetAllEntities：概览只列实际存在的阵营）
#include "HexEntity.h"       // AHexEntity（Info.OwnerFaction：判断某阵营是否真的在场上）
#include "HexCommand.h"      // 指令谱（回放用）：指令基类 + 谱入口 HexCommandLog
#include "HexCommandDiplomacy.h" // 外交这一种指令（字段 + 它自己的"喂回"）


void UDiplomacySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// 每局（含 PIE 重开）自动清空：外交状态随 World 生命周期走，不再靠头文件里的全局静态单例。
	ResetDiplomacy();
	// 按编辑器默认配置初始化开局关系（DefaultRelation + InitialRelations），不再默认全员混战。
	ApplyDefaultConfig();

	// 调色板默认对齐地板材质 Palette[10]（仅当编辑器没配时填，便于在 Class Defaults 覆写）。
	// 顺序务必与材质一致：0 Off / 1 绿 / 2 红 / 3 白 / 4 蓝 / 5 黄 / 6 橙 / 7 紫 / 8 青 / 9 品红。
	if (FactionPalette.Num() == 0)
	{
		FactionPalette = {
			FLinearColor(0.00f, 0.00f, 0.00f), // 0 Off（中立/未占据）
			FLinearColor(0.10f, 0.80f, 0.20f), // 1 绿
			FLinearColor(1.00f, 0.20f, 0.20f), // 2 红
			FLinearColor(1.00f, 1.00f, 1.00f), // 3 白
			FLinearColor(0.30f, 0.50f, 1.00f), // 4 蓝
			FLinearColor(1.00f, 0.90f, 0.20f), // 5 黄
			FLinearColor(1.00f, 0.50f, 0.10f), // 6 橙
			FLinearColor(0.70f, 0.30f, 1.00f), // 7 紫
			FLinearColor(0.20f, 1.00f, 1.00f), // 8 青
			FLinearColor(1.00f, 0.20f, 0.90f), // 9 品红
		};
	}

	// 订阅过回合事件：每过一回合自动作废过期结盟提议（视为婉拒）。
	// 注意 OnTurnAdvanced 是 DYNAMIC 多播委托（蓝图用），不能用 AddUObject，
	// 必须用 FScriptDelegate::BindUFunction 绑定一个 UFUNCTION。
	if (UTurnSubsystem* TS = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr)
	{
		FScriptDelegate Delegate;
		Delegate.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UDiplomacySubsystem, HandleTurnAdvanced));
		TS->OnTurnAdvanced.AddUnique(Delegate);
	}

	// 把外交事件自动转成消息入队（仅玩家相关）。动态委托用 BindUFunction + AddUnique。
	{
		FScriptDelegate D;
		D.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UDiplomacySubsystem, HandleProposalSent));
		OnDiplomacyProposalSent.AddUnique(D);
	}
	{
		FScriptDelegate D;
		D.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UDiplomacySubsystem, HandleProposalResolved));
		OnDiplomacyProposalResolved.AddUnique(D);
	}
	{
		FScriptDelegate D;
		D.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UDiplomacySubsystem, HandleRelationChanged));
		OnDiplomacyRelationChanged.AddUnique(D);
	}
}

void UDiplomacySubsystem::Deinitialize()
{
	// 解绑，避免 World 重建后旧 Subsystem 的回调残留（AddUObject 已按对象弱引用，这里再保险清一次）。
	if (UTurnSubsystem* TS = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr)
	{
		TS->OnTurnAdvanced.RemoveAll(this);
	}
	OnDiplomacyProposalSent.RemoveAll(this);
	OnDiplomacyProposalResolved.RemoveAll(this);
	OnDiplomacyRelationChanged.RemoveAll(this);
	Super::Deinitialize();
}

int32 UDiplomacySubsystem::GetCurrentTurn() const
{
	if (const UWorld* W = GetWorld())
	{
		if (const UTurnSubsystem* TS = W->GetSubsystem<UTurnSubsystem>())
		{
			return TS->GetTurnCount();
		}
	}
	return 0;
}

void UDiplomacySubsystem::HandleTurnAdvanced(int32 NewTurn)
{
	ExpireProposals(NewTurn);
}

void UDiplomacySubsystem::ExpireProposals(int32 CurrentTurn)
{
	// 从每个阵营的收件箱里移除已过期的提议（ExpireTurn<=CurrentTurn 视为婉拒）。
	// 先摘出待删项、删除完再统一广播，避免在 RemoveAll 的谓词里发通知。
	TArray<FDiplomacyProposal> Expired;
	for (auto& Pair : Inbox)
	{
		Pair.Value.RemoveAll([&](const FDiplomacyProposal& P)
		{
			const bool bExpired = P.ExpireTurn > 0 && P.ExpireTurn <= CurrentTurn;
			if (bExpired)
			{
				Expired.Add(P);
			}
			return bExpired;
		});
	}
	// 顺手清掉空数组，保持收件箱整洁。
	for (auto It = Inbox.CreateIterator(); It; ++It)
	{
		if (It->Value.Num() == 0) It.RemoveCurrent();
	}
	// 超期 = 婉拒：通知 UI 收掉对应弹窗
	for (const FDiplomacyProposal& P : Expired)
	{
		OnDiplomacyProposalResolved.Broadcast(P.From, P.To, P.Type, false);
	}
}

bool UDiplomacySubsystem::IsProposalExpired(const FDiplomacyProposal& P, int32 CurrentTurn) const
{
	return P.ExpireTurn > 0 && P.ExpireTurn <= CurrentTurn;
}

int64 UDiplomacySubsystem::PairKey(EHexFaction A, EHexFaction B)
{
	const int32 a = static_cast<int32>(A);
	const int32 b = static_cast<int32>(B);
	// Min/Max 组合成无序键：A-B 与 B-A 得到同一键。
	return (static_cast<int64>(FMath::Min(a, b)) << 32) | static_cast<int64>(FMath::Max(a, b));
}

void UDiplomacySubsystem::SetAllyCooldown(EHexFaction A, EHexFaction B)
{
	if (A == B) return;
	const int64 Key = PairKey(A, B);
	const int32 Until = GetCurrentTurn() + AllyCooldownTurns;
	int32& UntilRef = AllyCooldownUntil.FindOrAdd(Key);
	UntilRef = FMath::Max(UntilRef, Until); // 取较晚截止，避免反复宣战把冷却刷短
}

bool UDiplomacySubsystem::IsInAllyCooldown(EHexFaction A, EHexFaction B) const
{
	if (A == B) return false;
	if (const int32* Until = AllyCooldownUntil.Find(PairKey(A, B)))
	{
		return GetCurrentTurn() < *Until;
	}
	return false;
}

bool UDiplomacySubsystem::IsInRelationCooldown(EHexFaction A, EHexFaction B) const
{
	if (A == B) return false;
	if (const int32* Until = RelationCooldownUntil.Find(PairKey(A, B)))
	{
		return GetCurrentTurn() < *Until;
	}
	return false;
}

bool UDiplomacySubsystem::IsFactionAlive(EHexFaction F) const
{
	if (F == EHexFaction::None || F == EHexFaction::Neutral) return false; // 中立/无效不算在场阵营
	if (UHexMapSubsystem* Map = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr)
	{
		if (Map->GetCitiesOfFaction(F).Num() > 0) return true;   // 还有城
		if (Map->GetSoldiersOfFaction(F).Num() > 0) return true; // 还有散兵
	}
	return false; // 无任何实体 = 团灭
}

int32 UDiplomacySubsystem::GetRelationCooldownRemaining(EHexFaction A, EHexFaction B) const
{
	if (A == B) return 0;
	if (const int32* Until = RelationCooldownUntil.Find(PairKey(A, B)))
	{
		return FMath::Max(0, *Until - GetCurrentTurn());
	}
	return 0;
}

void UDiplomacySubsystem::SetRelationCooldown(EHexFaction A, EHexFaction B)
{
	if (A == B) return;
	if (RelationCooldownTurns <= 0) return;   // 0 = 关闭冷却
	const int64 Key = PairKey(A, B);
	const int32 Until = GetCurrentTurn() + RelationCooldownTurns;
	int32& UntilRef = RelationCooldownUntil.FindOrAdd(Key);
	UntilRef = FMath::Max(UntilRef, Until);   // 取较晚截止，避免反复操作把冷却刷短
}

void UDiplomacySubsystem::PurgeProposalsBetween(EHexFaction A, EHexFaction B)
{
	const auto Match = [&](const FDiplomacyProposal& P)
	{
		return (P.From == A && P.To == B) || (P.From == B && P.To == A);
	};
	// 提议只存在 To 的收件箱里，两个盒子各查一次即可覆盖双向，且不会重复。
	TArray<FDiplomacyProposal> Purged;
	if (TArray<FDiplomacyProposal>* Box = Inbox.Find(A))
	{
		Box->RemoveAll([&](const FDiplomacyProposal& P)
		{
			if (Match(P)) { Purged.Add(P); return true; }
			return false;
		});
	}
	if (TArray<FDiplomacyProposal>* Box = Inbox.Find(B))
	{
		Box->RemoveAll([&](const FDiplomacyProposal& P)
		{
			if (Match(P)) { Purged.Add(P); return true; }
			return false;
		});
	}
	// 宣战 / 断交清掉的残留提议视为作废（bAccepted=false），通知 UI 收掉弹窗
	for (const FDiplomacyProposal& P : Purged)
	{
		AppendDiplomacyLog(EDiplomacyMessageType::ProposalFailed, P.From, P.To, GetRelation(P.From, P.To), false,
			NSLOCTEXT("Diplomacy", "LogVoidedByRelation", "提议作废(宣战/断交)"));
		OnDiplomacyProposalResolved.Broadcast(P.From, P.To, P.Type, false);
	}
}

TMap<EHexFaction, EHexRelation> UDiplomacySubsystem::GetRelations(EHexFaction SelfFaction) const
{
	TMap<EHexFaction, EHexRelation> Out;
	if (SelfFaction == EHexFaction::None) return Out;

	// 收集"实际存在的阵营"——统一规则，玩家 / 中立 / AI 一视同仁：
	// 地图上只要还有该阵营的任一实体（城 / 兵 / 建筑 / 资源）就算在场，列入关系表；
	// 一个实体都没有的阵营（没摆上场，或已被灭）一律不显示，绝不凭空多出一行。
	// 实现上单次遍历登记表收集在场阵营，避免"每阵营查一次城+兵"造成 N×2 次全表扫描。
	TSet<EHexFaction> Present;
	if (const UWorld* W = GetWorld())
	{
		if (const UHexMapSubsystem* Map = W->GetSubsystem<UHexMapSubsystem>())
		{
			for (AHexEntity* Ent : Map->GetAllEntities())
			{
				if (Ent)
				{
					Present.Add(Ent->Info.OwnerFaction);
				}
			}
		}
	}

	// 按阵营枚举顺序输出（0=中立, 1=玩家, 2..=AI），保证 UI 每次刷新顺序稳定。
	for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction F = static_cast<EHexFaction>(i);
		if (F == SelfFaction || F == EHexFaction::None) continue;
		if (!Present.Contains(F)) continue;
		Out.Add(F, GetRelation(SelfFaction, F));
	}
	return Out;
}

FText UDiplomacySubsystem::GetFactionRelationsSummary(EHexFaction SelfFaction) const
{
	if (SelfFaction == EHexFaction::None) return FText::GetEmpty();

	const TMap<EHexFaction, EHexRelation> Relations = GetRelations(SelfFaction);
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("%s 的外交关系："), *GetFactionDisplayName(SelfFaction).ToString()));

	for (const TPair<EHexFaction, EHexRelation>& Pair : Relations)
	{
		// 每行 = 阵营显示名：关系；再按需追加"已团灭"与"关系变更冷却剩余回合"，
		// 供 UI/调试直接取文本展示（原 HUD 调试角标的内容已并入此，不再单独画在屏幕上）。
		FString Line = FString::Printf(TEXT("· %s：%s"),
			*GetFactionDisplayName(Pair.Key).ToString(),
			*HexEnumToText(Pair.Value).ToString());

		if (!IsFactionAlive(Pair.Key))
		{
			Line += TEXT("  (已团灭)");
		}
		if (IsInRelationCooldown(SelfFaction, Pair.Key))
		{
			Line += FString::Printf(TEXT("  (CD %d)"), GetRelationCooldownRemaining(SelfFaction, Pair.Key));
		}
		Lines.Add(Line);
	}

	return FText::FromString(FString::Join(Lines, TEXT("\n")));
}

int32 UDiplomacySubsystem::GetFactionPaletteIndex(EHexFaction F) const
{
	if (const int32* Idx = FactionPaletteIndex.Find(F))
	{
		return *Idx;
	}
	const int32 N = FactionPalette.Num();
	if (N <= 0)
	{
		return 0;
	}
	// 没显式配置则按枚举原始值取模：Faction10+ 回退到模值（可能撞色，属预期）。
	return static_cast<int32>(F) % N;
}

FLinearColor UDiplomacySubsystem::GetFactionColor(EHexFaction F) const
{
	const int32 N = FactionPalette.Num();
	if (N <= 0)
	{
		return FLinearColor::Gray;
	}
	const int32 Idx = GetFactionPaletteIndex(F);
	return FactionPalette[Idx % N];
}

FText UDiplomacySubsystem::GetFactionDisplayName(EHexFaction F) const
{
	if (const FText* T = FactionDisplayNames.Find(F))
	{
		return *T;
	}
	return HexEnumToText(F);
}

// —— 外交事件流（全量记录，含 AI 之间；供排查"AI 为什么这么做"）——

void UDiplomacySubsystem::AppendDiplomacyLog(EDiplomacyMessageType Type, EHexFaction From, EHexFaction To,
	EHexRelation Relation, bool bSuccess, const FText& Reason)
{
	// 【指令谱】外交也是"改变局面的决策"：宣战/结盟/接受/拒绝一发生，后续所有 AI 决策都跟着变，
	// 回放必须重演它，否则从这一步起全歪。
	// 为什么挂在这里而不是在 AcceptAlly / SetWar / ProposeAlly 等六处分别埋：
	//   本函数**就是外交的唯一漏斗**（每个分支都调它，连被冷却拦下的失败尝试也调），
	//   一处覆盖全部，以后新增外交动作也不用再补埋点。
	// ActionName 记成 "<事件类型>:<关系>"（如 RelationChanged:War）—— 回放据此决定重演哪个动作，
	// 只有事件类型是不够的：同一个 RelationChanged 可能是结盟(Allied)/宣战(War)/断交(Neutral)。
	{
		// Actor 传 nullptr：外交的主体是**阵营**不是实体（所以坐标留空，身份全靠 faction 栏）
		UHexCommandDiplomacy* Cmd = HexCommandLog::Make<UHexCommandDiplomacy>(nullptr);
		Cmd->Faction = From;                 // 发起方（外交主体是阵营，不是实体，故坐标留空）
		Cmd->Counterpart = To;               // 对手阵营
		Cmd->ActionName = FString::Printf(TEXT("%s:%s"),
			*HexCommandLog::EnumName(Type), *HexCommandLog::EnumName(Relation));
		Cmd->Detail = FString::Printf(TEXT("%s → %s  %s%s"),
			*HexCommandLog::EnumName(From), *HexCommandLog::EnumName(To), *Cmd->ActionName,
			bSuccess ? TEXT(" ✓") : TEXT(" ✗"));
		HexCommandLog::Record(this, Cmd);
	}

	FDiplomacyLogEntry E;
	E.Turn     = GetCurrentTurn();
	E.Type     = Type;
	E.From     = From;
	E.To       = To;
	E.Relation = Relation;
	E.bSuccess = bSuccess;
	E.Reason   = Reason;

	// 整行文本：T5  曹魏 → 孙吴  宣战  ✓ / ✗ 原因
	FString Line = FString::Printf(TEXT("T%d  %s → %s  %s"),
		E.Turn,
		*GetFactionDisplayName(From).ToString(),
		*GetFactionDisplayName(To).ToString(),
		*HexEnumToText(Type).ToString());
	if (bSuccess)
	{
		Line += TEXT("  ✓");
	}
	else if (!Reason.IsEmpty())
	{
		Line += FString::Printf(TEXT("  ✗ %s"), *Reason.ToString());
	}
	else
	{
		Line += TEXT("  ✗");
	}
	E.Summary = FText::FromString(Line);

	DiplomacyLog.Add(E);
	if (MaxDiplomacyLog > 0 && DiplomacyLog.Num() > MaxDiplomacyLog)
	{
		DiplomacyLog.RemoveAt(0, DiplomacyLog.Num() - MaxDiplomacyLog);
	}
	OnDiplomacyLogChanged.Broadcast();
}

TArray<FDiplomacyLogEntry> UDiplomacySubsystem::GetDiplomacyLogLast(int32 N) const
{
	if (N <= 0 || N >= DiplomacyLog.Num())
	{
		return DiplomacyLog;
	}
	return TArray<FDiplomacyLogEntry>(DiplomacyLog.GetData() + (DiplomacyLog.Num() - N), N);
}

FText UDiplomacySubsystem::GetDiplomacyLogText(int32 N) const
{
	const TArray<FDiplomacyLogEntry> Entries = GetDiplomacyLogLast(N);
	TArray<FString> Lines;
	Lines.Reserve(Entries.Num());
	for (const FDiplomacyLogEntry& E : Entries)
	{
		Lines.Add(E.Summary.ToString());
	}
	return FText::FromString(FString::Join(Lines, TEXT("\n")));
}

void UDiplomacySubsystem::ClearDiplomacyLog()
{
	if (DiplomacyLog.Num() == 0) return;
	DiplomacyLog.Empty();
	OnDiplomacyLogChanged.Broadcast();
}

// —— 外交消息队列 ——

void UDiplomacySubsystem::AddPlayerMessage(EDiplomacyMessageType Type, EHexFaction From, EHexFaction To, EHexRelation Relation)
{
	// 只记录与玩家相关的事件
	if (From != EHexFaction::Player && To != EHexFaction::Player)
	{
		return;
	}

	FDiplomacyMessage Msg;
	Msg.Type = Type;
	Msg.From = From;
	Msg.To = To;
	Msg.Relation = Relation;
	Msg.Turn = GetCurrentTurn();

	const FText FromName = GetFactionDisplayName(From);
	const FText ToName = GetFactionDisplayName(To);

	switch (Type)
	{
	case EDiplomacyMessageType::ProposalReceived:
		Msg.Summary = FText::Format(
			NSLOCTEXT("Diplomacy", "MsgProposalRecv", "{0} 提议与你结盟"), FromName);
		break;
	case EDiplomacyMessageType::ProposalSent:
		Msg.Summary = FText::Format(
			NSLOCTEXT("Diplomacy", "MsgProposalSent", "你向 {0} 发出结盟提议"), ToName);
		break;
	case EDiplomacyMessageType::ProposalAccepted:
		// To==Player 表示玩家接受了对方的提议；否则对方接受了玩家的提议。
		Msg.Summary = (To == EHexFaction::Player)
			? FText::Format(NSLOCTEXT("Diplomacy", "MsgAccByYou", "你接受了 {0} 的结盟提议"), FromName)
			: FText::Format(NSLOCTEXT("Diplomacy", "MsgAccYou", "{0} 接受了你的结盟提议"), FromName);
		break;
	case EDiplomacyMessageType::ProposalFailed:
		Msg.Summary = (To == EHexFaction::Player)
			? FText::Format(NSLOCTEXT("Diplomacy", "MsgFailByYou", "你拒绝了 {0} 的结盟提议"), FromName)
			: FText::Format(NSLOCTEXT("Diplomacy", "MsgFailYou", "{0} 拒绝了你的结盟提议（或已超时）"), FromName);
		break;
	case EDiplomacyMessageType::RelationChanged:
	{
		// From/To 在此即 A/B，二者之一必为玩家
		const EHexFaction Other = (From == EHexFaction::Player) ? To : From;
		const FText OtherName = GetFactionDisplayName(Other);
		Msg.Summary = FText::Format(
			NSLOCTEXT("Diplomacy", "MsgRelation", "你与 {0} 的关系变为 {1}"),
			OtherName, HexEnumToText(Relation));
		break;
	}
	default:
		Msg.Summary = NSLOCTEXT("Diplomacy", "MsgUnknown", "外交消息");
		break;
	}

	MessageQueue.Add(Msg);

	// 限制队列长度，保留最近若干条，避免无界增长
	constexpr int32 MaxMessageQueue = 50;
	if (MessageQueue.Num() > MaxMessageQueue)
	{
		MessageQueue.RemoveAt(0, MessageQueue.Num() - MaxMessageQueue);
	}

	OnDiplomacyMessagesChanged.Broadcast();
	OnDiplomacyMessageAdded.Broadcast(Msg);
}

void UDiplomacySubsystem::HandleProposalSent(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type)
{
	if (From == EHexFaction::Player)
	{
		AddPlayerMessage(EDiplomacyMessageType::ProposalSent, From, To);
	}
	else if (To == EHexFaction::Player)
	{
		AddPlayerMessage(EDiplomacyMessageType::ProposalReceived, From, To);
	}
	// 双方都非玩家（AI 互提）不记
}

void UDiplomacySubsystem::HandleProposalResolved(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type, bool bAccepted)
{
	if (From != EHexFaction::Player && To != EHexFaction::Player)
	{
		return;
	}
	AddPlayerMessage(bAccepted ? EDiplomacyMessageType::ProposalAccepted
	                           : EDiplomacyMessageType::ProposalFailed, From, To);
}

void UDiplomacySubsystem::HandleRelationChanged(EHexFaction A, EHexFaction B, EHexRelation NewRelation)
{
	if (A != EHexFaction::Player && B != EHexFaction::Player)
	{
		return;
	}
	AddPlayerMessage(EDiplomacyMessageType::RelationChanged, A, B, NewRelation);
}

int32 UDiplomacySubsystem::GetUnreadMessageCount() const
{
	int32 N = 0;
	for (const FDiplomacyMessage& M : MessageQueue)
	{
		if (!M.bRead)
		{
			++N;
		}
	}
	return N;
}

void UDiplomacySubsystem::MarkMessageRead(int32 Index)
{
	if (MessageQueue.IsValidIndex(Index))
	{
		MessageQueue[Index].bRead = true;
		OnDiplomacyMessagesChanged.Broadcast();
	}
}

void UDiplomacySubsystem::DismissMessage(int32 Index)
{
	if (MessageQueue.IsValidIndex(Index))
	{
		MessageQueue.RemoveAt(Index);
		OnDiplomacyMessagesChanged.Broadcast();
	}
}

void UDiplomacySubsystem::ClearMessages()
{
	if (MessageQueue.Num() == 0)
	{
		return;
	}
	MessageQueue.Empty();
	OnDiplomacyMessagesChanged.Broadcast();
}

void UDiplomacySubsystem::SetAlly(EHexFaction A, EHexFaction B)
{
	if (A == B) return;
	if (IsInRelationCooldown(A, B))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::Allied, false,
			FText::FromString(FString::Printf(TEXT("关系冷却(剩%d)"), GetRelationCooldownRemaining(A, B))));
		return;   // 关系变更冷却中，抑制反复横跳
	}
	Allies.FindOrAdd(A).Add(B);
	Allies.FindOrAdd(B).Add(A);
	Enemies.FindOrAdd(A).Remove(B);
	Enemies.FindOrAdd(B).Remove(A);
	OnDiplomacyRelationChanged.Broadcast(A, B, EHexRelation::Allied);
	SetRelationCooldown(A, B);   // 任意关系变化后进入冷却
	AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::Allied, true, FText::GetEmpty());
}

void UDiplomacySubsystem::SetWar(EHexFaction A, EHexFaction B)
{
	if (A == B) return;
	if (IsInRelationCooldown(A, B))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::War, false,
			FText::FromString(FString::Printf(TEXT("关系冷却(剩%d)"), GetRelationCooldownRemaining(A, B))));
		return;   // 关系变更冷却中（宣战/断交后的一段时间），抑制反复横跳
	}
	Enemies.FindOrAdd(A).Add(B);
	Enemies.FindOrAdd(B).Add(A);
	Allies.FindOrAdd(A).Remove(B);
	Allies.FindOrAdd(B).Remove(A);
	SetAllyCooldown(A, B);       // 宣战 → 进入"不能再结盟"冷却
	PurgeProposalsBetween(A, B); // 清掉双方间残留的结盟提议（内部按"作废"广播）
	// 宣战单方面立即生效，不需要对方同意——这里只发通知，UI 据此提示"被宣战"。
	OnDiplomacyRelationChanged.Broadcast(A, B, EHexRelation::War);
	SetRelationCooldown(A, B);   // 任意关系变化后进入冷却
	AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::War, true, FText::GetEmpty());
}

void UDiplomacySubsystem::BreakRelation(EHexFaction A, EHexFaction B)
{
	if (A == B) return;
	if (IsInRelationCooldown(A, B))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::Neutral, false,
			FText::FromString(FString::Printf(TEXT("关系冷却(剩%d)"), GetRelationCooldownRemaining(A, B))));
		return;   // 关系变更冷却中，抑制反复横跳
	}
	Allies.FindOrAdd(A).Remove(B);
	Allies.FindOrAdd(B).Remove(A);
	Enemies.FindOrAdd(A).Remove(B);
	Enemies.FindOrAdd(B).Remove(A);
	SetAllyCooldown(A, B);       // 断交 → 进入"不能再结盟"冷却
	PurgeProposalsBetween(A, B); // 清掉双方间残留的结盟提议（内部按"作废"广播）
	OnDiplomacyRelationChanged.Broadcast(A, B, EHexRelation::Neutral);
	SetRelationCooldown(A, B);   // 任意关系变化后进入冷却
	AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::Neutral, true, FText::GetEmpty());
}

void UDiplomacySubsystem::ProposeAlly(EHexFaction From, EHexFaction To)
{
	if (From == To || From == EHexFaction::None || To == EHexFaction::None) return;
	// 下面每个"发不出去"的分支都记一条事件流（含原因），便于排查"AI 为什么没结成盟"。
	if (!IsFactionAlive(To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::ProposalSent, From, To, GetRelation(From, To), false,
			NSLOCTEXT("Diplomacy", "LogTargetWiped", "目标已团灭"));
		return;
	}
	if (AreAllied(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::ProposalSent, From, To, EHexRelation::Allied, false,
			NSLOCTEXT("Diplomacy", "LogAlreadyAllied", "已是盟友"));
		return;
	}
	if (HasPendingAllyProposal(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::ProposalSent, From, To, GetRelation(From, To), false,
			NSLOCTEXT("Diplomacy", "LogPendingExists", "已有待决提议"));
		return;
	}
	if (IsInAllyCooldown(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::ProposalSent, From, To, GetRelation(From, To), false,
			NSLOCTEXT("Diplomacy", "LogAllyCooldown", "结盟冷却中"));
		return;
	}
	if (IsInRelationCooldown(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::ProposalSent, From, To, GetRelation(From, To), false,
			FText::FromString(FString::Printf(TEXT("关系冷却(剩%d)"), GetRelationCooldownRemaining(From, To))));
		return;
	}
	FDiplomacyProposal P;
	P.From = From;
	P.To = To;
	P.Type = EDiplomacyProposalType::Ally;
	// 答复期限：发出当回合 + 有效期（取不到回合系统时设为"永不过期"，避免误删）
	P.ExpireTurn = (GetWorld() && GetWorld()->GetSubsystem<UTurnSubsystem>())
		? (GetCurrentTurn() + ProposalValidTurns)
		: TNumericLimits<int32>::Max();
	// 写入目标阵营的收件箱（每阵营一份请求数组）
	Inbox.FindOrAdd(To).Add(P);
	AppendDiplomacyLog(EDiplomacyMessageType::ProposalSent, From, To, GetRelation(From, To), true, FText::GetEmpty());
	// 通知 To 方弹窗：结盟必须 To 调 AcceptAlly 才生效，这里只是"有人来提了"。
	OnDiplomacyProposalSent.Broadcast(From, To, P.Type);
}

TArray<FDiplomacyProposal> UDiplomacySubsystem::GetProposalsTo(EHexFaction To) const
{
	// 返回该阵营的请求数组（收件箱副本）；无则空数组。
	if (const TArray<FDiplomacyProposal>* Box = Inbox.Find(To)) return *Box;
	return TArray<FDiplomacyProposal>();
}

void UDiplomacySubsystem::AcceptAlly(EHexFaction From, EHexFaction To)
{
	// 先从 To 的收件箱移除这条提议
	if (TArray<FDiplomacyProposal>* Box = Inbox.Find(To))
	{
		Box->RemoveAll([&](const FDiplomacyProposal& P)
		{
			return P.From == From && P.To == To;
		});
	}
	// 断交/宣战冷却期内（含关系变更冷却）：只移除不结盟（拒绝重修旧好）
	if (IsInAllyCooldown(From, To) || IsInRelationCooldown(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::ProposalAccepted, From, To, GetRelation(From, To), false,
			FText::FromString(FString::Printf(TEXT("冷却中(剩%d)"), GetRelationCooldownRemaining(From, To))));
		OnDiplomacyProposalResolved.Broadcast(From, To, EDiplomacyProposalType::Ally, false);
		return;
	}
	AppendDiplomacyLog(EDiplomacyMessageType::ProposalAccepted, From, To, EHexRelation::Allied, true, FText::GetEmpty());
	OnDiplomacyProposalResolved.Broadcast(From, To, EDiplomacyProposalType::Ally, true);
	SetAlly(From, To);
}

void UDiplomacySubsystem::RejectAlly(EHexFaction From, EHexFaction To)
{
	// 从 To 的收件箱移除这条提议（拒绝 = 丢弃）
	if (TArray<FDiplomacyProposal>* Box = Inbox.Find(To))
	{
		Box->RemoveAll([&](const FDiplomacyProposal& P)
		{
			return P.From == From && P.To == To;
		});
	}
	// 拒绝 = 提议作废（bAccepted=false），通知 UI 收掉弹窗
	AppendDiplomacyLog(EDiplomacyMessageType::ProposalFailed, From, To, GetRelation(From, To), false,
		NSLOCTEXT("Diplomacy", "LogRejected", "被对方拒绝"));
	OnDiplomacyProposalResolved.Broadcast(From, To, EDiplomacyProposalType::Ally, false);
}

bool UDiplomacySubsystem::HasPendingAllyProposal(EHexFaction From, EHexFaction To) const
{
	if (const TArray<FDiplomacyProposal>* Box = Inbox.Find(To))
	{
		for (const FDiplomacyProposal& P : *Box)
		{
			if (P.Type == EDiplomacyProposalType::Ally && P.From == From && P.To == To)
			{
				return true;
			}
		}
	}
	return false;
}

bool UDiplomacySubsystem::AreAllied(EHexFaction A, EHexFaction B) const
{
	if (A == B) return true;
	if (const TSet<EHexFaction>* Set = Allies.Find(A)) return Set->Contains(B);
	return false;
}

bool UDiplomacySubsystem::AreAtWar(EHexFaction A, EHexFaction B) const
{
	if (A == B) return false;
	if (const TSet<EHexFaction>* Set = Enemies.Find(A)) return Set->Contains(B);
	return false;
}

EHexRelation UDiplomacySubsystem::GetRelation(EHexFaction A, EHexFaction B) const
{
	if (AreAllied(A, B)) return EHexRelation::Allied;
	// 按"实际是否敌对"判定，而非只看是否显式 SetWar：
	// 默认群雄混战下 Enemies 表是空的，若只看 SetWar 会把正处于交战的关系误报成"中立"。
	if (IsHostileFaction(A, B)) return EHexRelation::War;
	return EHexRelation::Neutral;   // 真正互不侵犯（如与中立阵营）
}

bool UDiplomacySubsystem::IsHostileFaction(EHexFaction A, EHexFaction B) const
{
	if (A == B) return false;
	if (A == EHexFaction::Neutral || B == EHexFaction::Neutral) return false;
	if (AreAllied(A, B)) return false;
	if (AreAtWar(A, B))  return true;
	// 没明示关系的阵营对，按开局默认配置处理（默认 Neutral=互不侵犯，不再默认群雄混战）。
	return DefaultRelation == EHexInitialRelation::War;
}

void UDiplomacySubsystem::ApplyDefaultConfig()
{
	for (const FHexRelationRule& R : InitialRelations)
	{
		if (R.A == R.B || R.A == EHexFaction::None || R.B == EHexFaction::None) continue;
		switch (R.Relation)
		{
		case EHexInitialRelation::Allied:
			// 双向入盟友表（直接填表，不广播、不设冷却，开局即生效且可被立即改写）。
			Allies.FindOrAdd(R.A).Add(R.B);
			Allies.FindOrAdd(R.B).Add(R.A);
			break;
		case EHexInitialRelation::War:
			// 双向入交战表。
			Enemies.FindOrAdd(R.A).Add(R.B);
			Enemies.FindOrAdd(R.B).Add(R.A);
			break;
		case EHexInitialRelation::Neutral:
		default:
			// 明确中立：确保不在任何一方表里（默认本就为空，无需额外操作）。
			break;
		}
	}
}

void UDiplomacySubsystem::ResetDiplomacy()
{
	Allies.Empty();
	Enemies.Empty();
	Inbox.Empty();
	MessageQueue.Empty();        // 消息队列随整局清空
	AllyCooldownUntil.Empty();   // 一并清空冷却，避免 PIE 重开后残留旧冷却
	RelationCooldownUntil.Empty();
	DiplomacyLog.Empty();        // 事件流随整局清空，避免 PIE 重开后残留上一局日志
}
