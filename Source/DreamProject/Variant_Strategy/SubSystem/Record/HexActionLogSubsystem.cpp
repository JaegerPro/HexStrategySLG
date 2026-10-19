#include "HexActionLogSubsystem.h"

#include "TurnSubsystem.h"      // 订阅 OnTurnAdvanced 以"每大回合清空一副棋谱"
#include "HexMapSubsystem.h"    // 自动留证时顺带打一份占位快照
#include "HexEntity.h"          // AHexEntity 完整定义：DumpToLog 要读 Actor->GetName()
#include "HexGarrisonEntity.h"  // 状态指纹要读兵力（GetTroops 在城/兵共用的中间基类上）
#include "HexSoldier.h"         // 状态指纹要读士兵的任务/落点/状态机/移动余额/路点
#include "HexBuilding.h"        // 【临时探针】设施-地块错位扫描要 Cast<AHexBuilding>
#include "DiplomacySubsystem.h" // 状态指纹要读外交关系矩阵（IsHostileFaction，只读）
#include "VariantStrategyLog.h" // LogVariantStrategy 统一日志类别
#include "GameFramework/Actor.h"
#include "HAL/PlatformStackWalk.h" // CaptureStackBackTrace / ProgramCounterToSymbolInfo（调用栈快照）
#include "EnemyAISubsystem.h"   // 回放驱动器：IsAIRunning（等 AI 分帧跑完）/ SetWorldSeed（注入种子）
#include "HAL/PlatformMisc.h"   // FGenericPlatformMisc::RequestExit（跑完自动退出进程）
#include "Misc/FileHelper.h"    // 期望/结果指纹文件读写
#include "Misc/Paths.h"         // 拼 Saved 目录路径

namespace
{
	// -ExecCmds 里的命令**可能在 World 还没就绪时就执行**（拿不到子系统）→ 先把请求存下来，
	// 等 OnWorldBeginPlay 再消费。没有这个兜底，命令行拉起的跑会"静默什么都没做"，很费时间。
	bool    GPendingReplayRequest = false;
	int32   GPendingReplaySeed = 0;
	int32   GPendingReplayTurns = 0;
	FString GPendingReplayFile;

	// 抓一份符号化调用栈（栈顶在前）。
	// 用的是引擎公开 API，签名已对照 UE 5.7 头文件确认（GenericPlatformStackWalk.h），不是猜的：
	//   uint32 CaptureStackBackTrace(uint64* BackTrace, uint32 MaxDepth, void* Context = nullptr)
	//   void   ProgramCounterToSymbolInfo(uint64 ProgramCounter, FProgramCounterSymbolInfo& out_SymbolInfo)
	void CaptureCallstack(TArray<FString>& Out, int32 MaxDepth)
	{
		Out.Reset();

		const int32 Depth = FMath::Clamp(MaxDepth, 1, 64);
		uint64 Frames[64];
		const uint32 Num = FPlatformStackWalk::CaptureStackBackTrace(Frames, static_cast<uint32>(Depth));

		// 跳过前几帧：它们是本函数与 Append 自身，不属于"驱动方"，
		// 留着只会把真正产生这条谱的调用点淹没掉。
		const uint32 Skip = 3;
		for (uint32 i = Skip; i < Num; ++i)
		{
			FProgramCounterSymbolInfo Sym;
			FPlatformStackWalk::ProgramCounterToSymbolInfo(Frames[i], Sym);
			Out.Add(FString::Printf(TEXT("%s  (%s:%d)"),
				ANSI_TO_TCHAR(Sym.FunctionName), ANSI_TO_TCHAR(Sym.Filename), Sym.LineNumber));
		}
	}
}

void UHexActionLogSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// 棋谱是"每个大回合一副"：回合开始清空，回合内只追加。
	if (UTurnSubsystem* TurnSys = InWorld.GetSubsystem<UTurnSubsystem>())
	{
		TurnSys->OnTurnAdvanced.AddDynamic(this, &UHexActionLogSubsystem::OnTurnAdvanced);
		// 状态指纹：小回合粒度打点（回放 debug 用，默认关）
		TurnSys->OnSubTurn.AddDynamic(this, &UHexActionLogSubsystem::OnSubTurn);
	}

	// 命令行（-ExecCmds）提前下达的回放请求，到这里才消费 —— 必须放在订阅之后，
	// 否则驱动器推进小回合时打法还没接上，指纹一条都不会记。
	if (GPendingReplayRequest)
	{
		GPendingReplayRequest = false;
		BeginReplay(GPendingReplaySeed, GPendingReplayTurns, GPendingReplayFile);
		GPendingReplayFile.Reset();
	}
}

void UHexActionLogSubsystem::OnTurnAdvanced(int32 NewTurn)
{
	// 大回合推进：先把【刚结束那一回合】的棋谱 + 占位快照打出来留证，再清空开新的一副。
	// 自动留证是关键——手动调容易忘，而 bug 恰恰是"事后想复现却复现不出来"。
	if (bAutoDumpAtTurnEnd && Actions.Num() > 0)
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[谱] ===== 大回合 %d 结束，以下为该回合行为谱 ====="), NewTurn - 1);
		DumpToLog();

		if (UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr)
		{
			MapSys->DumpEntityOccupancy();
		}
	}

	Actions.Reset();

	// 回放：新大回合的"起点状态"也打一次指纹 —— 与各小回合的指纹连起来，逐步覆盖不缺口。
	if (bLogStateHashPerSubTurn)
	{
		LogStateHash(TEXT("回合始"));
	}
}

void UHexActionLogSubsystem::Append(const FHexAction& InAction)
{
	// 统一在这一个入口补"驱动源 + 调用栈"：所有写谱路径（士兵 AppendAction / 通用 AppendEvent）
	// 最终都汇到这里，保证不会漏标。调用方已显式填了 Driver 就尊重它。
	FHexAction Rec = InAction;
	if (Rec.Driver.IsEmpty())
	{
		Rec.Driver = GetDriverChain();
	}
	if (bCaptureCallstack && Rec.Callstack.Num() == 0)
	{
		CaptureCallstack(Rec.Callstack, CallstackDepth);
	}

	// 只追加、不修改、不通知——表现层自己会来读。
	Actions.Add(MoveTemp(Rec));
}

void UHexActionLogSubsystem::PushDriver(const FString& Driver)
{
	if (!Driver.IsEmpty())
	{
		DriverStack.Add(Driver);
	}
}

void UHexActionLogSubsystem::PopDriver()
{
	if (DriverStack.Num() > 0)
	{
		DriverStack.Pop();
	}
}

void UHexActionLogSubsystem::SetDriver(const FString& Driver)
{
	DriverStack.Reset();
	PushDriver(Driver);
}

void UHexActionLogSubsystem::ClearDriver()
{
	DriverStack.Reset();
}

FString UHexActionLogSubsystem::GetDriverChain() const
{
	if (DriverStack.Num() == 0)
	{
		return TEXT("-");
	}
	return FString::Join(DriverStack, TEXT(" > "));
}

void UHexActionLogSubsystem::AppendEvent(EHexActionType Type, AHexEntity* Actor, const FHexCoord& From,
                                         AHexEntity* Target, const FString& Note)
{
	// 无主体的事件无法归属（表现层靠 Actor 筛条目），丢弃而不是写一条查不出是谁的谱。
	if (!Actor)
	{
		return;
	}

	const UTurnSubsystem* TurnSys = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr;

	FHexAction Rec;
	Rec.Turn = TurnSys ? TurnSys->GetTurnCount() : 0;
	Rec.SubTurn = TurnSys ? TurnSys->GetSubTurnIndex() : 0;
	Rec.Type = Type;
	Rec.Actor = Actor;
	Rec.FromCoord = From;
	Rec.TargetEntity = Target;
	Rec.Note = Note;

	Append(Rec);
}

void UHexActionLogSubsystem::ClearActions()
{
	Actions.Reset();
}

void UHexActionLogSubsystem::DumpToLog() const
{
	UE_LOG(LogVariantStrategy, Log, TEXT("[谱] ===== 行为谱共 %d 条 ====="), Actions.Num());

	// 名字统一走 AHexEntity::GetLogName()（短名 + [Actor 实例名]，实例名带 UAID 长串的只给短名）。
	// 单一口径，避免"这处打短名、那处打裸实例名"导致按名字过滤时漏行。

	for (int32 i = 0; i < Actions.Num(); ++i)
	{
		const FHexAction& A = Actions[i];

		// 起点/落点都打成【格子坐标】：排查"两个兵停在同一格"时，一眼看出谁从哪走到哪。
		const FString EndInfo = (A.WayCoords.Num() > 0)
			? FString::Printf(TEXT("止于格(%d,%d)"), A.WayCoords.Last().Q, A.WayCoords.Last().R)
			: FString::Printf(TEXT("位置=%s"), *A.FocusLocation.ToString());

		// 执行者名提到最前，并且【每一行】都带上 [序号] + 执行者名。
		// 为什么：排查时习惯按单位名过滤日志（grep BP_Army_C_26），
		// 附属行若不含单位名就会被一起滤掉——驱动信息当场丢失（真实踩过的坑）。
		const FString Who = A.Actor ? A.Actor->GetLogName() : FString(TEXT("(null)"));
		const FString TargetName = A.TargetEntity ? A.TargetEntity->GetLogName() : FString(TEXT("-"));

		// 驱动源并进主行：这样"按单位名过滤"时它一定跟着走。
		UE_LOG(LogVariantStrategy, Log,
			TEXT("[谱] [%02d] %s T%d/S%d %s 起于(%d,%d) 路点=%d 目标=%s %s | %s | 驱动=%s"),
			i,
			*Who,
			A.Turn,
			A.SubTurn,
			*UEnum::GetValueAsString(A.Type),
			A.FromCoord.Q, A.FromCoord.R,
			A.WayCoords.Num(),
			*TargetName,
			*EndInfo,
			A.Note.IsEmpty() ? TEXT("-") : *A.Note,
			A.Driver.IsEmpty() ? TEXT("-") : *A.Driver);

		// 调用栈（仅 bCaptureCallstack 打开时才有）：逐帧打印，直接指向产生这条谱的代码路径。
		// 同样带上 [序号] + 执行者名，保证按单位名过滤时不被滤掉。
		for (const FString& Frame : A.Callstack)
		{
			UE_LOG(LogVariantStrategy, Log, TEXT("[谱] [%02d] %s   @ %s"), i, *Who, *Frame);
		}
	}
}

void UHexActionLogSubsystem::OnSubTurn(int32 SubTurnIndex)
{
	if (bLogStateHashPerSubTurn)
	{
		LogStateHash(FString());   // 小回合打点不带标注：T/S 本身已经定位得住了
	}
}

FString UHexActionLogSubsystem::BuildStateHashLine(const FString& Tag) const
{
	const UWorld* World = GetWorld();
	const UHexMapSubsystem* MapSys = World ? World->GetSubsystem<UHexMapSubsystem>() : nullptr;
	const UTurnSubsystem* TurnSys = World ? World->GetSubsystem<UTurnSubsystem>() : nullptr;
	if (!MapSys)
	{
		return FString();
	}

	// 【分通道指纹】一行一实体、字段固定，**全部排序**后再揉成数。
	// 为什么分通道：旧的单一 hash 只覆盖 坐标|类名|阵营|兵力。实测（"颜色统一"那次改动）出现
	// "数值等价却改变走向"时，单一 hash 只能说"这里开始不一样了"，**说不出是哪类状态先变**
	// —— 只能靠猜（我为此连猜错 5 次）。现在按状态族各出一个数，首差 token 直接点名：
	//   all  = 全部（向后兼容的总值）        fac = 阵营
	//   trp  = 兵力/耐久                     mis = 任务/落点/状态机/移动余额/路点数
	//   dip  = 外交关系矩阵（出现过的阵营两两"是否敌对"）
	//   own  = 格子归属（领地）。fac 只覆盖"实体所在格"，**空格的归属**此前完全隐身 ——
	//          做"占领/涂色"类改动时，领地变了指纹纹丝不动（2026-09-21 补上）。
	//   reg  = 格子所属区域。区域是**玩法概念**（后面做占领要读它），而它的划分靠
	//          "城的注册顺序 + 半径 + 先到先得"—— 全是容易悄悄变的东西（换掉 actor 遍历顺序
	//          就会整体重划）。不进指纹的话，划分漂了没人看得见，等占领玩法上马时才发现
	//          "基线里的区域和现在不一样"，那时已经查不出是哪次改动弄的（2026-09-22 补上）。
	// 注意：`实体=` 计数本身就是"登记表成员数"信号（池中兵不在登记表里），池成员差异会体现在它上面。
	// 为什么必须排序：TMap/TSet 的迭代顺序随插入历史变化，不排序的话同一个局面两次跑
	// 可能得出不同指纹 —— 那种"假报警"比没有指纹更糟（时间全花在不存在的不一致上）。
	TArray<AHexEntity*> Entities = MapSys->GetAllEntities();
	TArray<FString> AllRows, FacRows, TrpRows, MisRows, ResRows, SupRows, HpRows;
	AllRows.Reserve(Entities.Num());
	FacRows.Reserve(Entities.Num());
	TrpRows.Reserve(Entities.Num());
	TSet<EHexFaction> FactionsSeen;
	for (AHexEntity* E : Entities)
	{
		if (!E)
		{
			continue;
		}
		const FHexCoord C = E->GetHexCoord();
		// 兵力只在"城/兵"这类驻防实体上有意义；建筑/资源记 0（它们的输入是耐久，不参与本指纹）。
		const int32 Troops = E->IsA<AHexGarrisonEntity>()
			? static_cast<AHexGarrisonEntity*>(E)->GetTroops()
			: 0;
		const FString Key = FString::Printf(TEXT("%d,%d|%s"), C.Q, C.R, *E->GetClass()->GetName());

		AllRows.Add(FString::Printf(TEXT("%s|%d|%d"), *Key,
			static_cast<int32>(E->Info.OwnerFaction), Troops));
		FacRows.Add(FString::Printf(TEXT("%s|%d"), *Key, static_cast<int32>(E->Info.OwnerFaction)));
		// 兵力行带上"战斗扣兵的小数余数"（%.3f）：它每实例一份、且参与取整判定，此前完全隐身 ——
		// 实测代价：两局整数兵力一致、余数一个 ≈0.99 一个是 0，一笔相同伤害一个扣 1 兵一个扣 2 兵，
		// 首差要到 ±1 兵才显形。写进指纹后，这类"小数余数不同"会在同一小回合里立刻暴露。
		TrpRows.Add(FString::Printf(TEXT("%s|%d|%.3f"), *Key, Troops,
			E->IsA<AHexGarrisonEntity>() ? static_cast<AHexGarrisonEntity*>(E)->GetTroopsFraction() : 0.f));
		FactionsSeen.Add(E->Info.OwnerFaction);

		// 资源族：每个驻防实体**自带**的粮草 / 资金库存（出兵带走、进城按比例交回、每回合按维持费扣）。
		// 为什么必须进来（2026-09-18 实测踩坑）：粮草直接决定 ConsumeUpkeep 的"按比例饿死"，
		// 而它此前**不在指纹里** —— 于是"粮第一次不同"的那一刻完全看不见，一直到触发一次
		// 断粮饥荒（实测 455→245 = 455×6/13）才第一次显形。结果首差被误读成"兵力/次序"问题，
		// 白花了很久。教训与当年缺"外交关系/任务"通道完全同类：**缺通道 = 推理必然跑偏**。
		AHexGarrisonEntity* G = Cast<AHexGarrisonEntity>(E);
		ResRows.Add(FString::Printf(TEXT("%s|f%d|g%d"), *Key,
			G ? G->GetResource(EResourceType::Food) : 0,
			G ? G->GetResource(EResourceType::Gold) : 0));

		// 供给族：该驻防实体此刻"补给线是否连通"（IsUnitSupplied：沿己方领地 BFS 连回己方城）。
		// 为什么必须进来（2026-09-18 第二轮缺通道）：补给状态会驱动蓝图 debuff（士气/减速/减攻），
		// 直接影响战斗结果 —— 而它此前**不在指纹里**。实测症状：两边"同一支部队、同样 111 兵"，
		// 一个掉 1 兵、一个掉 2 兵（取整差异），根因就在某个看不到的输入上。
		SupRows.Add(FString::Printf(TEXT("%s|%d"), *Key,
			(G && MapSys->IsUnitSupplied(C, E->Info.OwnerFaction)) ? 1 : 0));

		// 耐久族：城 / 建筑的运行期血量（战斗结算的输入之一），同样不在旧指纹里。
		HpRows.Add(FString::Printf(TEXT("%s|%d"), *Key, FMath::RoundToInt(E->Runtime.Health)));

		// 任务族：只有士兵有。落点用 GetMissionDestinationCoord()（实体目标取其实体所在格）——
		// 这能把"任务目标变了但位置还没动"这种差异提前暴露出来（旧的单一 hash 看不见）。
		if (const AHexSoldier* S = Cast<AHexSoldier>(E))
		{
			const FHexCoord Goal = S->GetMissionDestinationCoord();
			MisRows.Add(FString::Printf(TEXT("%s|m%d|g%d,%d|s%d|bal%.2f|wp%d"),
				*Key,
				static_cast<int32>(S->CurrentMission.Type),
				Goal.Q, Goal.R,
				static_cast<int32>(S->State),
				S->MovePointsRemaining,
				S->Waypoints.Num()));
		}
	}
	AllRows.Sort();
	FacRows.Sort();
	TrpRows.Sort();
	MisRows.Sort();
	ResRows.Sort();
	SupRows.Sort();
	HpRows.Sort();

	// 外交关系矩阵：把"出现过的阵营"两两问一遍敌对判定（走公开 API，不动外交内部状态）。
	// 关系表不在旧指纹里，而它直接决定自动索敌的候选表 —— 这正是上一次分叉最可能的藏身处。
	TArray<EHexFaction> FacList = FactionsSeen.Array();
	FacList.Sort([](EHexFaction A, EHexFaction B) { return static_cast<int32>(A) < static_cast<int32>(B); });
	FString DipStr;
	if (const UDiplomacySubsystem* Dip = World->GetSubsystem<UDiplomacySubsystem>())
	{
		for (int32 i = 0; i < FacList.Num(); ++i)
		{
			for (int32 j = i + 1; j < FacList.Num(); ++j)
			{
				DipStr.AppendChar(Dip->IsHostileFaction(FacList[i], FacList[j]) ? TEXT('H') : TEXT('.'));
			}
		}
	}

	// 归属族：逐格累积。用**加法**累积（加法可交换 = 与遍历顺序无关），所以这条通道不需要排序 ——
	// 一格归属变了，这个数就变，且与"从哪一格开始遍历"无关。只走公开只读接口，不碰 Core 的内部表。
	uint32 HOwn = 0;
	uint32 HReg = 0;
	if (const AHexGridManager* Grid = MapSys->GetGridManager())
	{
		for (const FHexCoord& Coord : Grid->GetAllTileCoords())
		{
			FHexTile Tile;
			if (MapSys->FindTile(Coord, Tile))
			{
				HOwn += HashCombine(GetTypeHash(Coord), GetTypeHash(static_cast<int32>(Tile.OwnerFaction)));
				// 区域族与归属族同一趟遍历、同一种加法累积（可交换 = 与遍历顺序无关）。
				HReg += HashCombine(GetTypeHash(Coord), GetTypeHash(Tile.RegionId));
			}
		}
	}

	const uint32 HAll  = GetTypeHash(FString::Join(AllRows, TEXT(";")));
	const uint32 HFac  = GetTypeHash(FString::Join(FacRows, TEXT(";")));
	const uint32 HTrp  = GetTypeHash(FString::Join(TrpRows, TEXT(";")));
	const uint32 HMis  = GetTypeHash(FString::Join(MisRows, TEXT(";")));
	const uint32 HDip  = GetTypeHash(DipStr);
	const uint32 HRes  = GetTypeHash(FString::Join(ResRows, TEXT(";")));
	const uint32 HSup  = GetTypeHash(FString::Join(SupRows, TEXT(";")));
	const uint32 HHp   = GetTypeHash(FString::Join(HpRows, TEXT(";")));

	// （曾在此处按需打印单个通道的明细行做"具名"，现已撤除。需要时照这个形状临时加回来：
	//   条件锁定 TurnSys->GetTurnCount()/GetSubTurnIndex()，打 FString::Join(某通道 Rows, ";")，
	//   两份日志 diff 即可从哈希落到"哪个坐标、差多少"。）

	// 输出格式固定：T/S 在最前，方便同种子跑两遍后直接 diff 两串 [Replay] 行。
	// ！！两条血泪约定，改这一行前务必看：
	// ① `hash=` 必须紧跟 `T%d/S%d`：所有比对脚本（verify.ps1 / cmp_*.ps1）都按
	//    'T<turn>/S<sub> hash=' 提取指纹；一旦把别的 token 插到中间，提取会变成 0 条，
	//    于是"0 vs 0 ==> IDENTICAL"——**假绿灯**（比红灯危险得多）。
	// ② 占位符顺序必须与下面实参顺序逐个对齐：错位不会报错，只会让每个数整体串一位
	//    （上次 hash= 打出来是实体数 154，就是这么来的）。
	return FString::Printf(TEXT("[Replay]%s T%d/S%d hash=%08X 实体=%d fac=%08X trp=%08X mis=%08X dip=%08X res=%08X sup=%08X hp=%08X own=%08X reg=%08X rel=%s"),
		Tag.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" [%s]"), *Tag),
		TurnSys ? TurnSys->GetTurnCount() : 0,
		TurnSys ? TurnSys->GetSubTurnIndex() : 0,
		HAll, Entities.Num(), HFac, HTrp, HMis, HDip, HRes, HSup, HHp, HOwn, HReg, *DipStr);

}

void UHexActionLogSubsystem::LogStateHash(const FString& Tag)
{
	const FString Line = BuildStateHashLine(Tag);
	if (Line.IsEmpty())
	{
		return;
	}

	UE_LOG(LogVariantStrategy, Log, TEXT("%s"), *Line);

	if (!bReplayRunning)
	{
		return;
	}

	// 回放中：录制模式攒起来写文件；校验模式逐条比、第一处不一致当场点名。
	if (bReplayRecording)
	{
		ReplayRecorded.Add(Line);
		return;
	}

	if (ReplayExpected.IsValidIndex(ReplayStepIndex))
	{
		const FString& Want = ReplayExpected[ReplayStepIndex];
		if (Want != Line)
		{
			ReplayFirstMismatch = FString::Printf(TEXT("第 %d 条不一致：期望 [%s] 实际 [%s]"),
				ReplayStepIndex, *Want, *Line);
			UE_LOG(LogVariantStrategy, Error, TEXT("[Replay] %s"), *ReplayFirstMismatch);
		}
		++ReplayStepIndex;
	}
}

// ================= 回放驱动器 =================

TStatId UHexActionLogSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UHexActionLogSubsystem, STATGROUP_Tickables);
}

void UHexActionLogSubsystem::BeginReplay(int32 Seed, int32 TargetTurns, const FString& ExpectedHashFile)
{
	UWorld* World = GetWorld();
	UTurnSubsystem* TurnSys = World ? World->GetSubsystem<UTurnSubsystem>() : nullptr;
	if (!TurnSys)
	{
		ReplaySummary = TEXT("失败：拿不到 TurnSubsystem");
		UE_LOG(LogVariantStrategy, Error, TEXT("[Replay] %s"), *ReplaySummary);
		return;
	}

	// 前置检查：小回合关着的话 SkipSubTurn 是空操作（静默什么都不做）→ 驱动器会无限空转。
	// 无人值守跑的时候"什么都没发生"最难查，所以这里直接报错退出。
	if (!TurnSys->bEnableSubTurns || TurnSys->SubTurnInterval <= 0.f)
	{
		ReplaySummary = TEXT("失败：小回合未启用（bEnableSubTurns=false 或 SubTurnInterval<=0），无法手动步进");
		UE_LOG(LogVariantStrategy, Error, TEXT("[Replay] %s"), *ReplaySummary);
		return;
	}

	// 种子必须在第一个敌人阶段之前注入（AI 的阵营个性与建造选址都从它派生）。
	if (UEnemyAISubsystem* AI = World->GetSubsystem<UEnemyAISubsystem>())
	{
		AI->SetWorldSeed(Seed);
	}

	// 关钟：小回合全部由本驱动器手动推进。
	// SkipSubTurn 不依赖时钟在跑（它自己会累加大回合进度），所以停钟不影响推进；
	// 不关的话自动路径也会推进 → 每帧双倍步进，指纹必然错位。
	TurnSys->StopClock();

	ReplayTargetTurns = FMath::Max(1, TargetTurns);
	ReplayStepIndex = 0;
	ReplayFirstMismatch.Reset();
	ReplayExpected.Reset();
	ReplayRecorded.Reset();

	bReplayRecording = ExpectedHashFile.IsEmpty();
	if (!bReplayRecording)
	{
		if (!FFileHelper::LoadFileToStringArray(ReplayExpected, *ExpectedHashFile))
		{
			// 读不到就干脆不跑：绝不能把"没比"当成"一致"（那是这个工具最危险的失败模式）。
			ReplaySummary = FString::Printf(TEXT("失败：读不到期望指纹文件 %s"), *ExpectedHashFile);
			UE_LOG(LogVariantStrategy, Error, TEXT("[Replay] %s"), *ReplaySummary);
			return;
		}
	}

	ReplaySummary.Reset();
	bReplayRunning = true;

	UE_LOG(LogVariantStrategy, Log,
		TEXT("[Replay] === 开始：种子=%d 目标=%d 大回合 模式=%s 期望条数=%d ==="),
		Seed, ReplayTargetTurns,
		bReplayRecording ? TEXT("录制") : TEXT("校验"), ReplayExpected.Num());
}

void UHexActionLogSubsystem::Tick(float /*DeltaTime*/)
{
	if (!bReplayRunning)
	{
		return;
	}

	UWorld* World = GetWorld();
	UTurnSubsystem* TurnSys = World ? World->GetSubsystem<UTurnSubsystem>() : nullptr;
	if (!TurnSys)
	{
		FinishReplay(false);
		return;
	}

	// AI 是分帧执行的：它还在跑就先等 —— 否则会在"AI 跑一半"的状态上取指纹，必然假报警。
	if (UEnemyAISubsystem* AI = World->GetSubsystem<UEnemyAISubsystem>())
	{
		if (AI->IsAIRunning())
		{
			return;
		}
	}

	// 第一处不一致就立刻停：后面的差异多半是它的连锁反应，没有参考价值。
	if (!ReplayFirstMismatch.IsEmpty())
	{
		FinishReplay(false);
		return;
	}

	// 【对局结束 · 2026-09-24】分出胜负了就不必等回合数：一局打完了。
	// 为什么需要这条：以前"跑到结束"在无人值守跑里没法表达（只能猜一个回合数，猜小了没打完、猜大了空转）。
	// 判据在 TurnSubsystem（玩家出局 / 只剩一方），这里只负责"看到就收工"。
	if (TurnSys->IsGameEnded())
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[Replay] 提前收工：%s"), *TurnSys->GetGameEndReason());
		FinishReplay(true);
		return;
	}

	// 跑够回合数 → 收工
	if (TurnSys->GetTurnCount() >= ReplayTargetTurns)
	{
		FinishReplay(true);
		return;
	}

	// 推进一步。SkipSubTurn 内部按 SubTurnInterval 累加大回合进度，
	// 累计满 TurnInterval 时自然推进大回合 —— 与录制时时间流的节拍一致。
	TurnSys->SkipSubTurn();

	// 硬上限（安全阀）：正常 30 回合 × 5 小回合 = 150 步；给足余量后仍超 = 卡住了，
	// 主动停下并报错，绝不无限转（无人值守时"静默卡住"最费时间）。
	if (++ReplayTotalSteps > 100000)
	{
		ReplaySummary = TEXT("失败：步数超过上限 100000，判定为卡住");
		FinishReplay(false);
	}
}

void UHexActionLogSubsystem::FinishReplay(bool bSucceeded)
{
	bReplayRunning = false;

	const UTurnSubsystem* TurnSys = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr;
	const int32 FinalTurn = TurnSys ? TurnSys->GetTurnCount() : 0;

	if (bReplayRecording)
	{
		// 录制：把指纹写成文件，供后续校验用。
		const FString OutPath = FPaths::ProjectSavedDir() / TEXT("Replay") / TEXT("auto_hashes.txt");
		if (FFileHelper::SaveStringArrayToFile(ReplayRecorded, *OutPath))
		{
			ReplaySummary = FString::Printf(TEXT("录制完成：回合=%d 条数=%d → %s"),
				FinalTurn, ReplayRecorded.Num(), *OutPath);
		}
		else
		{
			ReplaySummary = FString::Printf(TEXT("录制跑完了，但写文件失败：%s"), *OutPath);
		}
	}
	else if (!ReplayFirstMismatch.IsEmpty())
	{
		ReplaySummary = ReplayFirstMismatch;
	}
	else if (ReplayStepIndex < ReplayExpected.Num())
	{
		// 回合跑完了、也没发现不一致，但没比完 —— 说明步数对不上，同样是问题。
		ReplaySummary = FString::Printf(TEXT("不一致：只比到 %d 条（期望 %d 条），回合=%d"),
			ReplayStepIndex, ReplayExpected.Num(), FinalTurn);
	}
	else
	{
		ReplaySummary = FString::Printf(TEXT("一致：%d 条全同（回合=%d）"), ReplayStepIndex, FinalTurn);
	}

	UE_LOG(LogVariantStrategy, Log, TEXT("[Replay] === 结束：%s ==="), *ReplaySummary);

	// 只有真正的 -game（headless / 打包）才自动退进程；
	// 编辑器里跑不退 —— 免得谁在编辑器控制台敲一下就误关掉编辑器。
	if (GetWorld() && GetWorld()->WorldType == EWorldType::Game)
	{
		FGenericPlatformMisc::RequestExit(false);
	}
	else
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[Replay] （编辑器内运行，不自动退出）"));
	}
}

// 控制台命令：Replay.Auto <种子> <回合数> [期望指纹文件]
// 命令行用法（无人值守回归跑）：
//   -ExecCmds="Replay.Auto 18627 30"                      → 录制
//   -ExecCmds="Replay.Auto 18627 30 Saved/Replay/xxx.txt" → 校验
static FAutoConsoleCommandWithWorldAndArgs GReplayAutoCommand(
	TEXT("Replay.Auto"),
	TEXT("自动跑一局并比对指纹：Replay.Auto <种子> <回合数> [期望指纹文件]（省略文件=录制）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			const int32 Seed = Args.IsValidIndex(0) ? FCString::Atoi(*Args[0]) : 18627;
			const int32 Turns = Args.IsValidIndex(1) ? FCString::Atoi(*Args[1]) : 30;
			const FString ExpectedFile = Args.IsValidIndex(2) ? Args[2] : FString();

			if (UHexActionLogSubsystem* Self = World ? World->GetSubsystem<UHexActionLogSubsystem>() : nullptr)
			{
				Self->BeginReplay(Seed, Turns, ExpectedFile);
			}
			else
			{
				// 世界还没就绪（-ExecCmds 常见）：先存着，OnWorldBeginPlay 再消费。
				GPendingReplayRequest = true;
				GPendingReplaySeed = Seed;
				GPendingReplayTurns = Turns;
				GPendingReplayFile = ExpectedFile;
			}
		}));
