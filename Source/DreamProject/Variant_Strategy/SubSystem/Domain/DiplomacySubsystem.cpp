// DiplomacySubsystem.cpp - 外交状态子系统的实现

#include "DiplomacySubsystem.h"
#include "TurnSubsystem.h"   // UTurnSubsystem（GetTurnCount / OnTurnAdvanced：提议有效期自动作废）
#include "HexMapSubsystem.h" // UHexMapSubsystem（GetAllEntities：概览只列实际存在的阵营）
#include "HexEntity.h"       // AHexEntity（Info.OwnerFaction：判断某阵营是否真的在场上）
#include "HexCommandCall.h"  // 回放记录：一行 HEX_REPLAY_CALL
#include "ConfigInject.h"    // [DiplomacySubsystem] 段：态度/信誉记账旋钮（数值只住一处）
#include "VariantStrategyLog.h" // LogVariantStrategy 统一日志类别（使者配置缺省时提示）


void UDiplomacySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ConfigInject::ApplyTo(this);   // 先注入配置，再按它复位/建表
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

	// 使者默认表（仅当 Class Defaults 没配时填，可直接在编辑器里覆盖）。
	// 不填的话使者名会回退到阵营名，而阵营名缺省是 "AI阵营N" —— 图标首字全是 "A"，一排分不清。
	if (FactionEnvoys.Num() == 0)
	{
		auto AddEnvoy = [this](EHexFaction F, const TCHAR* Name, const TCHAR* Line)
		{
			FHexEnvoy Envoy;
			Envoy.Name = FText::FromString(Name);
			Envoy.Line = FText::FromString(Line);
			Envoy.Faction = F;
			FactionEnvoys.Add(F, Envoy);
		};

		AddEnvoy(EHexFaction::Faction2,  TEXT("蒋干"),   TEXT("丞相久慕将军之名，愿结盟好，共图大业。"));
		AddEnvoy(EHexFaction::Faction3,  TEXT("鲁肃"),   TEXT("江东愿与将军携手，共抗强敌。"));
		AddEnvoy(EHexFaction::Faction4,  TEXT("邓芝"),   TEXT("吾主欲与将军结为唇齿，永不相负。"));
		AddEnvoy(EHexFaction::Faction5,  TEXT("郭图"),   TEXT("河北兵多将广，愿与将军共分天下。"));
		AddEnvoy(EHexFaction::Faction6,  TEXT("李肃"),   TEXT("太师有令，愿与将军修好，各安其境。"));
		AddEnvoy(EHexFaction::Faction7,  TEXT("陈宫"),   TEXT("温侯愿与将军罢兵，共御外敌。"));
		AddEnvoy(EHexFaction::Faction8,  TEXT("蒯越"),   TEXT("荆州地广民富，愿与将军互通有无。"));
		AddEnvoy(EHexFaction::Faction9,  TEXT("阎行"),   TEXT("西凉铁骑愿为将军之援，请结盟约。"));
		AddEnvoy(EHexFaction::Faction10, TEXT("关靖"),   TEXT("白马义从愿与将军并肩，扫清寰宇。"));
		AddEnvoy(EHexFaction::Faction11, TEXT("阎象"),   TEXT("吾主承天受命，愿与将军共襄盛举。"));
		AddEnvoy(EHexFaction::Faction12, TEXT("阎圃"),   TEXT("汉中险固，愿与将军结好，互不相犯。"));
		AddEnvoy(EHexFaction::Faction13, TEXT("张松"),   TEXT("益州富庶，吾主愿与将军结为同盟。"));
		AddEnvoy(EHexFaction::Faction14, TEXT("成公英"), TEXT("西凉诸部愿与将军罢兵言和。"));
		AddEnvoy(EHexFaction::Faction15, TEXT("陈登"),   TEXT("徐州百姓久苦兵戈，愿与将军共保一方。"));
		AddEnvoy(EHexFaction::Faction16, TEXT("王修"),   TEXT("孔北海素以信义闻于天下，愿与将军结好。"));
		AddEnvoy(EHexFaction::Faction17, TEXT("桓邻"),   TEXT("交州僻远，愿与将军通好，永为藩篱。"));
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
	UpdateAttitudesPerTurn();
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
	// 宣战 / 断交清掉的残留提议视为作废（bAccepted=false），通知 UI 收掉弹窗。
	// 事件类型跟着提议本身的种类走：结盟作废与停战作废在回放里是两条不同的指令。
	for (const FDiplomacyProposal& P : Purged)
	{
		AppendDiplomacyLog(P.Type == EDiplomacyProposalType::Ceasefire
				? EDiplomacyMessageType::CeasefireFailed : EDiplomacyMessageType::ProposalFailed,
			P.From, P.To, GetRelation(P.From, P.To), false,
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
	Lines.Add(FString::Printf(TEXT("%s 的外交关系（信誉 %d）："),
		*GetFactionDisplayName(SelfFaction).ToString(), GetReliability(SelfFaction)));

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
		if (IsInCeasefire(SelfFaction, Pair.Key))
		{
			Line += FString::Printf(TEXT("  (休战 %d)"), GetCeasefireRemaining(SelfFaction, Pair.Key));
		}
		// 态度是"为什么"：关系只说明现在，态度说明这个阵营心里怎么想他。
		Line += FString::Printf(TEXT("  态度 %+d"), GetAttitude(SelfFaction, Pair.Key));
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

FHexEnvoy UDiplomacySubsystem::GetEnvoyForFaction(EHexFaction F) const
{
	FHexEnvoy Result;
	Result.Faction = F;

	if (const FHexEnvoy* Configured = FactionEnvoys.Find(F))
	{
		Result = *Configured;
		// 阵营以查表键为准：配置时漏填 Faction 也不会染成别的阵营。
		Result.Faction = F;
	}

	// 名字为空一律回退阵营显示名，UI 端不必再判空。
	if (Result.Name.IsEmpty())
	{
		Result.Name = GetFactionDisplayName(F);
	}

	return Result;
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
	// 一枚玩家/AI 的"阵营主体"指令：没有实体，所以 Target 传 this（子系统本身），From/To 进参数。
	HEX_REPLAY_CALL(this, this, From, ApplyRecordedEvent, Type, Relation, From, To);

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
	case EDiplomacyMessageType::CeasefireProposed:
		// 一条类型覆盖收发两个方向，靠 From 是否玩家区分措辞。
		Msg.Summary = (From == EHexFaction::Player)
			? FText::Format(NSLOCTEXT("Diplomacy", "MsgCeasefireSent", "你向 {0} 提议停战"), ToName)
			: FText::Format(NSLOCTEXT("Diplomacy", "MsgCeasefireRecv", "{0} 提议与你停战"), FromName);
		break;
	case EDiplomacyMessageType::CeasefireAccepted:
		Msg.Summary = (To == EHexFaction::Player)
			? FText::Format(NSLOCTEXT("Diplomacy", "MsgCeasefireAccByYou", "你接受了 {0} 的停战提议"), FromName)
			: FText::Format(NSLOCTEXT("Diplomacy", "MsgCeasefireAccYou", "{0} 接受了你的停战提议"), FromName);
		break;
	case EDiplomacyMessageType::CeasefireFailed:
		Msg.Summary = (To == EHexFaction::Player)
			? FText::Format(NSLOCTEXT("Diplomacy", "MsgCeasefireFailByYou", "你拒绝了 {0} 的停战提议"), FromName)
			: FText::Format(NSLOCTEXT("Diplomacy", "MsgCeasefireFailYou", "{0} 拒绝了你的停战提议（或已超时）"), FromName);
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

	// 使者只挂在"对方来找玩家"的消息上：我方主动发出的提议不需要传话人。
	// 没在 Class Defaults 配使者时，GetEnvoyForFaction 会回退成阵营名，UI 端不必判空。
	if (From != EHexFaction::Player && To == EHexFaction::Player)
	{
		Msg.Envoy = GetEnvoyForFaction(From);

		// 台词：使者自己配了 Line 就用，否则按提议类型取默认台词（ProposalDefaultLines）。
		if (Msg.Envoy.Line.IsEmpty())
		{
			EDiplomacyProposalType ProposalType = EDiplomacyProposalType::Ally;
			bool bHasProposalType = true;
			switch (Type)
			{
			case EDiplomacyMessageType::ProposalReceived:
			case EDiplomacyMessageType::ProposalSent:
			case EDiplomacyMessageType::ProposalAccepted:
			case EDiplomacyMessageType::ProposalFailed:
				ProposalType = EDiplomacyProposalType::Ally;
				break;
			case EDiplomacyMessageType::CeasefireProposed:
			case EDiplomacyMessageType::CeasefireAccepted:
			case EDiplomacyMessageType::CeasefireFailed:
				ProposalType = EDiplomacyProposalType::Ceasefire;
				break;
			default:
				bHasProposalType = false;
				break;
			}
			if (bHasProposalType)
			{
				if (const FText* DefaultLine = ProposalDefaultLines.Find(ProposalType))
				{
					Msg.Envoy.Line = *DefaultLine;
				}
			}
		}

		UE_LOG(LogVariantStrategy, Log, TEXT("[外交使者] %s（%s）来传话：%s"),
			*Msg.Envoy.Name.ToString(), *GetFactionDisplayName(From).ToString(), *Msg.Summary.ToString());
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
		AddPlayerMessage(Type == EDiplomacyProposalType::Ceasefire
			? EDiplomacyMessageType::CeasefireProposed : EDiplomacyMessageType::ProposalSent, From, To);
	}
	else if (To == EHexFaction::Player)
	{
		AddPlayerMessage(Type == EDiplomacyProposalType::Ceasefire
			? EDiplomacyMessageType::CeasefireProposed : EDiplomacyMessageType::ProposalReceived, From, To);
	}
	// 双方都非玩家（AI 互提）不记
}

void UDiplomacySubsystem::HandleProposalResolved(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type, bool bAccepted)
{
	if (From != EHexFaction::Player && To != EHexFaction::Player)
	{
		return;
	}
	if (Type == EDiplomacyProposalType::Ceasefire)
	{
		AddPlayerMessage(bAccepted ? EDiplomacyMessageType::CeasefireAccepted
		                           : EDiplomacyMessageType::CeasefireFailed, From, To);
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
	WarStartTurn.Remove(PairKey(A, B));   // 结盟即休战：这场仗到此为止
	AddAttitude(A, B, AttitudeAlly);
	AddAttitude(B, A, AttitudeAlly);
	OnDiplomacyRelationChanged.Broadcast(A, B, EHexRelation::Allied);
	SetRelationCooldown(A, B);   // 任意关系变化后进入冷却
	AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::Allied, true, FText::GetEmpty());
}

void UDiplomacySubsystem::SetWar(EHexFaction A, EHexFaction B)
{
	if (A == B) return;
	if (IsInCeasefire(A, B))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::War, false,
			FText::FromString(FString::Printf(TEXT("休战期内(剩%d)"), GetCeasefireRemaining(A, B))));
		return;   // 休战期内禁止宣战（停战协议是硬的）
	}
	if (IsInRelationCooldown(A, B))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::War, false,
			FText::FromString(FString::Printf(TEXT("关系冷却(剩%d)"), GetRelationCooldownRemaining(A, B))));
		return;   // 关系变更冷却中（宣战/断交后的一段时间），抑制反复横跳
	}
	const bool bWasAlly = AreAllied(A, B);   // 宣战前是盟友 = 背刺（态度与信誉都要记这一笔）
	Enemies.FindOrAdd(A).Add(B);
	Enemies.FindOrAdd(B).Add(A);
	Allies.FindOrAdd(A).Remove(B);
	Allies.FindOrAdd(B).Remove(A);
	WarStartTurn.FindOrAdd(PairKey(A, B)) = GetCurrentTurn();  // 记开战回合，供 AI 判断"这仗打了多久"
	AddAttitude(A, B, AttitudeWarDeclared);
	AddAttitude(B, A, AttitudeWarReceived);
	ShiftReliability(A, ReliabilityDeclareWar);
	if (bWasAlly)
	{
		AddAttitude(A, B, AttitudeBetrayer);
		AddAttitude(B, A, AttitudeBetrayed);
		ShiftReliability(A, ReliabilityBetrayAlly);
	}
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
	const bool bWasAlly = AreAllied(A, B);   // 撕毁同盟 = 背刺，同样要记账
	ApplyNeutralRelation(A, B);
	if (bWasAlly)
	{
		AddAttitude(A, B, AttitudeBetrayer);
		AddAttitude(B, A, AttitudeBetrayed);
		ShiftReliability(A, ReliabilityBetrayAlly);
	}
	SetAllyCooldown(A, B);       // 断交 → 进入"不能再结盟"冷却
	SetRelationCooldown(A, B);   // 任意关系变化后进入冷却
	AppendDiplomacyLog(EDiplomacyMessageType::RelationChanged, A, B, EHexRelation::Neutral, true, FText::GetEmpty());
}

void UDiplomacySubsystem::ApplyNeutralRelation(EHexFaction A, EHexFaction B)
{
	Allies.FindOrAdd(A).Remove(B);
	Allies.FindOrAdd(B).Remove(A);
	Enemies.FindOrAdd(A).Remove(B);
	Enemies.FindOrAdd(B).Remove(A);
	WarStartTurn.Remove(PairKey(A, B));
	PurgeProposalsBetween(A, B); // 关系一变，双方间残留的提议一律作废（内部按"作废"广播）
	OnDiplomacyRelationChanged.Broadcast(A, B, EHexRelation::Neutral);
}

// —— 停战 ——

void UDiplomacySubsystem::SetCeasefire(EHexFaction A, EHexFaction B)
{
	if (A == B) return;
	const int64 Key = PairKey(A, B);
	const int32 Until = GetCurrentTurn() + FMath::Max(0, CeasefireTurns);
	int32& UntilRef = CeasefireUntil.FindOrAdd(Key);
	UntilRef = FMath::Max(UntilRef, Until);   // 取较晚截止，避免重复停战把休战期刷短
}

bool UDiplomacySubsystem::IsInCeasefire(EHexFaction A, EHexFaction B) const
{
	if (A == B) return false;
	if (const int32* Until = CeasefireUntil.Find(PairKey(A, B)))
	{
		return GetCurrentTurn() < *Until;
	}
	return false;
}

int32 UDiplomacySubsystem::GetCeasefireRemaining(EHexFaction A, EHexFaction B) const
{
	if (A == B) return 0;
	if (const int32* Until = CeasefireUntil.Find(PairKey(A, B)))
	{
		return FMath::Max(0, *Until - GetCurrentTurn());
	}
	return 0;
}

int32 UDiplomacySubsystem::GetWarDuration(EHexFaction A, EHexFaction B) const
{
	if (A == B || !AreAtWar(A, B)) return 0;
	if (const int32* Start = WarStartTurn.Find(PairKey(A, B)))
	{
		return FMath::Max(0, GetCurrentTurn() - *Start);
	}
	return 0;
}

// —— 态度 / 信誉 ——

int64 UDiplomacySubsystem::DirKey(EHexFaction From, EHexFaction To)
{
	// 有序：A 对 B 与 B 对 A 是两个不同的键（态度有方向）。
	return (static_cast<int64>(static_cast<int32>(From)) << 32) | static_cast<int64>(static_cast<int32>(To));
}

int32 UDiplomacySubsystem::GetAttitude(EHexFaction From, EHexFaction To) const
{
	if (From == To) return 100;
	if (const int32* V = AttitudeByPair.Find(DirKey(From, To)))
	{
		return *V;
	}
	// 没记过账 → 按当前关系给基准。好处：开局配置的同盟/交战不用预先填 N² 张表。
	if (AreAllied(From, To)) return AttitudeAlly;
	if (IsHostileFaction(From, To)) return AttitudeWarReceived;
	return 0;
}

EHexAttitudeLevel UDiplomacySubsystem::GetAttitudeLevel(EHexFaction From, EHexFaction To) const
{
	const int32 V = GetAttitude(From, To);
	if (V <= -40) return EHexAttitudeLevel::Hostile;
	if (V < -10)  return EHexAttitudeLevel::Cold;
	if (V <= 10)  return EHexAttitudeLevel::Neutral;
	if (V <= 40)  return EHexAttitudeLevel::Warm;
	return EHexAttitudeLevel::Friendly;
}

int32 UDiplomacySubsystem::GetReliability(EHexFaction F) const
{
	if (const int32* V = Reliability.Find(F)) return *V;
	return ReliabilityInitial;
}

void UDiplomacySubsystem::AddAttitude(EHexFaction From, EHexFaction To, int32 Delta)
{
	if (From == To || From == EHexFaction::None || To == EHexFaction::None) return;
	// 从"当前值"起步（含关系基准），否则第一次记账会把基准丢掉。
	AttitudeByPair.Add(DirKey(From, To), FMath::Clamp(GetAttitude(From, To) + Delta, -100, 100));
}

void UDiplomacySubsystem::ShiftReliability(EHexFaction F, int32 Delta)
{
	if (F == EHexFaction::None || F == EHexFaction::Neutral) return;
	Reliability.Add(F, FMath::Clamp(GetReliability(F) + Delta, 0, 100));
}

bool UDiplomacySubsystem::HasSharedEnemy(EHexFaction A, EHexFaction B) const
{
	for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
	{
		const EHexFaction C = static_cast<EHexFaction>(i);
		if (C == A || C == B || C == EHexFaction::Neutral) continue;
		if (IsHostileFaction(A, C) && IsHostileFaction(B, C)) return true;
	}
	return false;
}

void UDiplomacySubsystem::UpdateAttitudesPerTurn()
{
	// ① 自然回落：态度朝 0 走一步（只动记过账的对，基准值不落库）。
	if (AttitudeDriftPerTurn > 0)
	{
		for (TPair<int64, int32>& Pair : AttitudeByPair)
		{
			int32& V = Pair.Value;
			V = (V > 0) ? FMath::Max(0, V - AttitudeDriftPerTurn)
			            : FMath::Min(0, V + AttitudeDriftPerTurn);
		}
	}

	// ② 共同敌人互加好感：这是"合纵"唯一的数值来源——打同一个人的自然越走越近。
	//    先收集再改表：Add 可能新增键，边遍历边插会踩迭代器。
	if (AttitudeSharedEnemy != 0)
	{
		TArray<TPair<EHexFaction, EHexFaction>> Pairs;
		for (int32 i = 0; i < static_cast<int32>(EHexFaction::MAX); ++i)
		{
			for (int32 j = i + 1; j < static_cast<int32>(EHexFaction::MAX); ++j)
			{
				const EHexFaction A = static_cast<EHexFaction>(i);
				const EHexFaction B = static_cast<EHexFaction>(j);
				if (A == EHexFaction::Neutral || B == EHexFaction::Neutral) continue; // 中立方不参与外交
				if (IsHostileFaction(A, B) || AreAllied(A, B)) continue;               // 已在打 / 已结盟，不用加
				if (HasSharedEnemy(A, B)) Pairs.Emplace(A, B);
			}
		}
		for (const TPair<EHexFaction, EHexFaction>& P : Pairs)
		{
			AddAttitude(P.Key, P.Value, AttitudeSharedEnemy);
			AddAttitude(P.Value, P.Key, AttitudeSharedEnemy);
		}
	}

	// ③ 信誉回升（守约的长期回报）。
	if (ReliabilityRecoverPerTurn > 0)
	{
		for (TPair<EHexFaction, int32>& Pair : Reliability)
		{
			Pair.Value = FMath::Min(100, Pair.Value + ReliabilityRecoverPerTurn);
		}
	}
}

void UDiplomacySubsystem::ProposeCeasefire(EHexFaction From, EHexFaction To)
{
	if (From == To || From == EHexFaction::None || To == EHexFaction::None) return;
	// 每个"发不出去"的分支都记原因，便于排查"AI 为什么没求成和"。
	if (!IsFactionAlive(To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::CeasefireProposed, From, To, GetRelation(From, To), false,
			NSLOCTEXT("Diplomacy", "LogCeaseTargetWiped", "目标已团灭"));
		return;
	}
	if (!AreAtWar(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::CeasefireProposed, From, To, GetRelation(From, To), false,
			NSLOCTEXT("Diplomacy", "LogCeaseNotAtWar", "并未交战"));
		return;
	}
	if (HasPendingCeasefireProposal(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::CeasefireProposed, From, To, EHexRelation::War, false,
			NSLOCTEXT("Diplomacy", "LogPendingExists", "已有待决提议"));
		return;
	}
	if (IsInCeasefire(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::CeasefireProposed, From, To, EHexRelation::War, false,
			FText::FromString(FString::Printf(TEXT("休战期内(剩%d)"), GetCeasefireRemaining(From, To))));
		return;
	}
	AddProposal(From, To, EDiplomacyProposalType::Ceasefire);
	AppendDiplomacyLog(EDiplomacyMessageType::CeasefireProposed, From, To, EHexRelation::War, true, FText::GetEmpty());
	OnDiplomacyProposalSent.Broadcast(From, To, EDiplomacyProposalType::Ceasefire);
}

void UDiplomacySubsystem::AcceptCeasefire(EHexFaction From, EHexFaction To)
{
	RemoveProposal(From, To, EDiplomacyProposalType::Ceasefire);
	if (!AreAtWar(From, To))
	{
		AppendDiplomacyLog(EDiplomacyMessageType::CeasefireAccepted, From, To, GetRelation(From, To), false,
			NSLOCTEXT("Diplomacy", "LogCeaseNotAtWar", "并未交战"));
		OnDiplomacyProposalResolved.Broadcast(From, To, EDiplomacyProposalType::Ceasefire, false);
		return;
	}
	// 求和永远允许：这里刻意不走 RelationCooldown（刚开战也要能谈），
	// 也不设结盟冷却 —— 停战期内本来就谈得成同盟，那是对玩家/ AI 都更有意思的一条路。
	ApplyNeutralRelation(From, To);
	SetCeasefire(From, To);
	AddAttitude(From, To, AttitudeCeasefire);      // 谈成过 = 底子变好，之后更容易结盟
	AddAttitude(To, From, AttitudeCeasefire);
	ShiftReliability(From, ReliabilityHonorCeasefire);
	ShiftReliability(To, ReliabilityHonorCeasefire);
	AppendDiplomacyLog(EDiplomacyMessageType::CeasefireAccepted, From, To, EHexRelation::Neutral, true, FText::GetEmpty());
	OnDiplomacyProposalResolved.Broadcast(From, To, EDiplomacyProposalType::Ceasefire, true);
}

void UDiplomacySubsystem::RejectCeasefire(EHexFaction From, EHexFaction To)
{
	RemoveProposal(From, To, EDiplomacyProposalType::Ceasefire);
	AddAttitude(From, To, AttitudeCeasefireRefused);   // 求和被拒 = 记一笔
	AppendDiplomacyLog(EDiplomacyMessageType::CeasefireFailed, From, To, GetRelation(From, To), false,
		NSLOCTEXT("Diplomacy", "LogRejected", "被对方拒绝"));
	OnDiplomacyProposalResolved.Broadcast(From, To, EDiplomacyProposalType::Ceasefire, false);
}

bool UDiplomacySubsystem::HasPendingCeasefireProposal(EHexFaction From, EHexFaction To) const
{
	return HasPendingProposal(From, To, EDiplomacyProposalType::Ceasefire);
}

void UDiplomacySubsystem::ApplyRecordedEvent(EDiplomacyMessageType Type, EHexRelation Relation,
                                             EHexFaction From, EHexFaction To)
{
	if (From == EHexFaction::None || To == EHexFaction::None)
	{
		return;
	}

	switch (Type)
	{
	case EDiplomacyMessageType::ProposalSent:
		ProposeAlly(From, To);
		break;
	case EDiplomacyMessageType::ProposalAccepted:
		AcceptAlly(From, To);
		break;
	case EDiplomacyMessageType::ProposalFailed:
		RejectAlly(From, To);   // 拒绝 / 超时作废，都是"把待决项去掉"
		break;
	case EDiplomacyMessageType::RelationChanged:
		if (Relation == EHexRelation::Allied)   { SetAlly(From, To); }
		else if (Relation == EHexRelation::War) { SetWar(From, To); }
		else                                    { BreakRelation(From, To); }
		break;
	case EDiplomacyMessageType::CeasefireProposed:
		ProposeCeasefire(From, To);
		break;
	case EDiplomacyMessageType::CeasefireAccepted:
		AcceptCeasefire(From, To);
		break;
	case EDiplomacyMessageType::CeasefireFailed:
		RejectCeasefire(From, To);
		break;
	default:
		break;   // ProposalReceived 等只是播报，不是要重演的动作
	}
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
	AddProposal(From, To, EDiplomacyProposalType::Ally);
	AppendDiplomacyLog(EDiplomacyMessageType::ProposalSent, From, To, GetRelation(From, To), true, FText::GetEmpty());
	// 通知 To 方弹窗：结盟必须 To 调 AcceptAlly 才生效，这里只是"有人来提了"。
	OnDiplomacyProposalSent.Broadcast(From, To, EDiplomacyProposalType::Ally);
}

void UDiplomacySubsystem::AddProposal(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type)
{
	FDiplomacyProposal P;
	P.From = From;
	P.To = To;
	P.Type = Type;
	// 答复期限：发出当回合 + 有效期（取不到回合系统时设为"永不过期"，避免误删）
	P.ExpireTurn = (GetWorld() && GetWorld()->GetSubsystem<UTurnSubsystem>())
		? (GetCurrentTurn() + ProposalValidTurns)
		: TNumericLimits<int32>::Max();
	Inbox.FindOrAdd(To).Add(P);
}

void UDiplomacySubsystem::RemoveProposal(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type)
{
	TArray<FDiplomacyProposal>* Box = Inbox.Find(To);
	if (!Box) return;
	// 必须按 Type 匹配：同一对阵营可能同时挂着结盟与停战两条提议，别一删全删。
	Box->RemoveAll([&](const FDiplomacyProposal& P)
	{
		return P.From == From && P.To == To && P.Type == Type;
	});
	if (Box->Num() == 0) Inbox.Remove(To);
}

TArray<FDiplomacyProposal> UDiplomacySubsystem::GetProposalsTo(EHexFaction To) const
{
	// 返回该阵营的请求数组（收件箱副本）；无则空数组。
	if (const TArray<FDiplomacyProposal>* Box = Inbox.Find(To)) return *Box;
	return TArray<FDiplomacyProposal>();
}

void UDiplomacySubsystem::AcceptAlly(EHexFaction From, EHexFaction To)
{
	// 先从 To 的收件箱移除这条提议（只摘结盟那条，停战提议不能顺带吃掉）
	RemoveProposal(From, To, EDiplomacyProposalType::Ally);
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
	// 从 To 的收件箱移除这条提议（拒绝 = 丢弃；只摘结盟那条）
	RemoveProposal(From, To, EDiplomacyProposalType::Ally);
	// 拒绝 = 提议作废（bAccepted=false），通知 UI 收掉弹窗
	AppendDiplomacyLog(EDiplomacyMessageType::ProposalFailed, From, To, GetRelation(From, To), false,
		NSLOCTEXT("Diplomacy", "LogRejected", "被对方拒绝"));
	OnDiplomacyProposalResolved.Broadcast(From, To, EDiplomacyProposalType::Ally, false);
}

bool UDiplomacySubsystem::HasPendingAllyProposal(EHexFaction From, EHexFaction To) const
{
	return HasPendingProposal(From, To, EDiplomacyProposalType::Ally);
}

bool UDiplomacySubsystem::HasPendingProposal(EHexFaction From, EHexFaction To, EDiplomacyProposalType Type) const
{
	if (const TArray<FDiplomacyProposal>* Box = Inbox.Find(To))
	{
		for (const FDiplomacyProposal& P : *Box)
		{
			if (P.Type == Type && P.From == From && P.To == To)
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
	// 休战期内强制非敌对：即便 DefaultRelation 是 War（群雄混战配置）也不能打，
	// 否则"停战"在混战配置下等于没停。
	if (IsInCeasefire(A, B)) return false;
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
			// 开局就打的仗，起始回合记 0：GetWarDuration 才不会把"开战已久"读成 0。
			WarStartTurn.FindOrAdd(PairKey(R.A, R.B)) = 0;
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
	CeasefireUntil.Empty();
	WarStartTurn.Empty();
	AttitudeByPair.Empty();
	Reliability.Empty();
	DiplomacyLog.Empty();        // 事件流随整局清空，避免 PIE 重开后残留上一局日志
}
