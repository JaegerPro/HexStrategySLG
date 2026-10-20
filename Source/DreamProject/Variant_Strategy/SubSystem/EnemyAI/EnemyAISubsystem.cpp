// EnemyAISubsystem.cpp - 敌方 AI 总指挥（调度，不含行为逻辑）

#include "EnemyAISubsystem.h"
#include "ConfigInject.h"       // 启动即按配置表（Config/GameConfig.ini）注入同名字段
#include "HexMathLibrary.h"     // UHexMathLibrary::HexDistance（峰值校准用不到，保头文件一致）
#include "HAL/PlatformTime.h"   // FPlatformTime::Seconds（帧预算 + 单 action 耗时诊断）
#include "BuildingSubsystem.h"  // GetBuild() 返回 UBuildingSubsystem
#include "EnemyAIAction_CaptureCity.h" // 默认行动：攻城
#include "EnemyAIAction_HuntArmy.h"     // 默认行动：攻军
#include "EnemyAIAction_Reinforce.h"    // 默认行动：支援/防守
#include "EnemyAIAction_Develop.h"      // 默认行动：发展
#include "EnemyAIAction_Diplomacy.h"    // 默认行动：外交（结盟 / 宣战）
#include "EnemyAIInfluence.h"           // 影响力场（只读观察）
#include "DiplomacySubsystem.h"         // GetDip() 返回 UDiplomacySubsystem
#include "HexActionLogSubsystem.h"      // 军队行动谱：驱动标注（AI 动作指到具体 action 类）
#include "HexOperationLog.h"   // 操作谱（纯 debug）：记录 AI 的每一步决策

void UEnemyAISubsystem::SetWorldSeed(int32 InSeed)
{
	// 回放注入点：必须在第一个敌人阶段之前调用 —— 阵营个性与建造选址都是从这个种子派生的，
	// 晚了（本回合已经派生完）注入就只影响后续回合，重演不出来。
	WorldSeed = static_cast<uint32>(InSeed);
	bSeedInjected = true;   // 记一笔：OnWorldBeginPlay 不许再摇随机把它冲掉
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] AI 随机种已注入 = %u（回放模式：本局应与记录逐回合一致）"), WorldSeed);
}

void UEnemyAISubsystem::OnWorldBeginPlay(UWorld& World)
{
	// 注入配置（[EnemyAISubsystem] 段，键带 . 会往下钻）；⚠ 配置表进程内只读一次 ⇒ 改完 ini 要重启编辑器
	ConfigInject::ApplyTo(this);

	LogOrRollWorldSeed();

	Super::OnWorldBeginPlay(World);
	if (bBound)
	{
		return;
	}
	if (UTurnSubsystem* TurnSys = World.GetSubsystem<UTurnSubsystem>())
	{
		TurnSys->OnEnemyPhaseStart.AddDynamic(this, &UEnemyAISubsystem::HandleEnemyPhase);
		bBound = true;
		InitActions();
	}
}

void UEnemyAISubsystem::LogOrRollWorldSeed()
{
	// 本局随机种；外部注入过就沿用它（否则再摇一次会冲掉回放种子，回放跑不出记录那一局）
	if (bSeedInjected)
	{
		UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 本局 AI 随机种 = %u（外部注入，回放模式）"), WorldSeed);
		return;
	}
	// 优先级：DefaultGame.ini 的 FixedWorldSeed（要复现某局时用）> 随机；取到就打印（"这局有意思，抄下来复现"）。
	WorldSeed = (FixedWorldSeed != 0)
		? static_cast<uint32>(FixedWorldSeed)
		: static_cast<uint32>(FMath::Rand());
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 本局 AI 随机种 = %u（%s）"), WorldSeed,
		FixedWorldSeed != 0
			? TEXT("来自 DefaultGame.ini 的 FixedWorldSeed：固定复现")
			: TEXT("随机；复现时把 SetWorldSeed / FixedWorldSeed 设成这个值"));
}

namespace
{
	// 建一个 action 并**当场办入职**：焊 Owner（无参 Score/Execute 的前提）+ 注入它自己的旋钮
	//（ini 段名 = 类名，如 [EnemyAIActionDevelop]）。于是"装配行动集"里不再有第二遍遍历。
	template <typename T>
	T* MakeAction(UEnemyAISubsystem* Owner)
	{
		T* A = NewObject<T>(Owner);
		A->Owner = Owner;
		ConfigInject::ApplyTo(A);
		return A;
	}
}

void UEnemyAISubsystem::InitActions()
{
	// 行动集为空才装配（C++ 子类可在构造里预填）。优先级由各自 Score 决定，数组顺序无关。
	if (Actions.Num() == 0)
	{
		Actions.Add(MakeAction<UEnemyAIActionReinforce>(this));   // 支援/防守（老家告急优先）
		Actions.Add(MakeAction<UEnemyAIActionCaptureCity>(this)); // 攻城
		Actions.Add(MakeAction<UEnemyAIActionHuntArmy>(this));    // 攻军（猎杀边境敌兵）
		Actions.Add(MakeAction<UEnemyAIActionDevelop>(this));     // 发展
		Actions.Add(MakeAction<UEnemyAIActionAlly>(this));        // 外交：发起结盟请求
		Actions.Add(MakeAction<UEnemyAIActionConsiderAlliance>(this)); // 外交：应答结盟请求
		Actions.Add(MakeAction<UEnemyAIActionDeclareWar>(this));  // 外交：宣战（背刺）
		Actions.Add(MakeAction<UEnemyAIActionCeasefire>(this));        // 外交：战争疲劳 → 求和
		Actions.Add(MakeAction<UEnemyAIActionConsiderCeasefire>(this)); // 外交：应答停战
	}
}

void UEnemyAISubsystem::Deinitialize()
{
	// 复位分帧状态（Tick 由 FTickableGameObject 在 Super::Deinitialize 自动停，无需手动清定时器）
	bRunningAI = false;
	PendingFactions.Reset();
	FactionIndex = 0;
	LastResetIndex = -1;
	if (UWorld* World = GetWorld())
	{
		if (UTurnSubsystem* TurnSys = World->GetSubsystem<UTurnSubsystem>())
		{
			TurnSys->OnEnemyPhaseStart.RemoveDynamic(this, &UEnemyAISubsystem::HandleEnemyPhase);
		}
	}
	Super::Deinitialize();
}

namespace
{
	// 整数哈希（确定性）：从 阵营 + 本局随机种 派生稳定但各异的个性，避免两阵营雷同、且每局略有变化。
	static uint32 HashU32(uint32 x)
	{
		x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
		return x;
	}
	static float Rand01(uint32 Seed, uint32 Salt)
	{
		return static_cast<float>(HashU32(Seed ^ Salt)) / static_cast<float>(0xFFFFFFFFu);
	}

	// 按 阵营枚举值 + 本局随机种 派生一份"开箱即用"的差异化默认个性：
	// 各阵营的"评估标准"(W_*)与"执行上下文"(Agg/Def/Exp)天然不同，同一局面下做出不同选择，不再机械。
	FEnemyAIPersonality DeriveDefaultPersonality(EHexFaction F, uint32 Seed)
	{
		FEnemyAIPersonality P;
		const uint32 S = static_cast<uint32>(F) * 2654435761u + Seed * 40503u;
		P.Aggression    = 0.15f + 0.75f * Rand01(S, 1);
		P.Defensiveness = 0.15f + 0.75f * Rand01(S, 2);
		P.Expansionism  = 0.15f + 0.75f * Rand01(S, 3);
		P.EconomyBias   = Rand01(S, 4);
		// 评估权重与底层倾向正相关：激进→重进攻、敢背刺；保守→重防守；扩张→重发展；不激进→偏外交
		P.W_Attack    = 0.5f + 1.0f * P.Aggression;
		P.W_Defend    = 0.5f + 1.0f * P.Defensiveness;
		P.W_Develop   = 0.5f + 1.0f * P.Expansionism;
		P.W_Diplomacy = 0.5f + 1.0f * (1.f - P.Aggression) * 0.8f;
		return P;
	}
}

FEnemyAIPersonality UEnemyAISubsystem::GetPersonality(EHexFaction F) const
{
	// 蓝图 FactionPersonalities 有覆盖则用覆盖，否则按 枚举值 + 本局随机种 派生（天然错峰）
	if (const FEnemyAIPersonality* Found = FactionPersonalities.Find(F))
	{
		return *Found;
	}
	return DeriveDefaultPersonality(F, WorldSeed);
}

int32 UEnemyAISubsystem::GetPeakGarrison(EHexFaction F) const
{
	const int32* P = PeakGarrisonByFaction.Find(F);
	return P ? *P : 0;
}

UHexMapSubsystem* UEnemyAISubsystem::GetMap() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
}

UBuildingSubsystem* UEnemyAISubsystem::GetBuild() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UBuildingSubsystem>() : nullptr;
}

UDiplomacySubsystem* UEnemyAISubsystem::GetDip() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UDiplomacySubsystem>() : nullptr;
}

// 下面 7 个：公式与原 BuildTurn 的调制段逐字一致，只是改成"读的时候算"。
int32 UEnemyAISubsystem::GetSupplyRange(EHexFaction F) const
{
	return FMath::RoundToInt(BaseParams.SupplyRange * (0.6f + 0.8f * GetPersonality(F).Aggression));
}

int32 UEnemyAISubsystem::GetEngageRange(EHexFaction F) const
{
	return FMath::RoundToInt(BaseParams.EngageRange * (0.5f + 1.0f * GetPersonality(F).Aggression));
}

int32 UEnemyAISubsystem::GetDefendRange(EHexFaction F) const
{
	return FMath::RoundToInt(BaseParams.DefendRange * (0.5f + 1.0f * GetPersonality(F).Defensiveness));
}

int32 UEnemyAISubsystem::GetMinReserve(EHexFaction F) const
{
	return FMath::RoundToInt(BaseParams.MinReserve * (1.2f - 0.5f * GetPersonality(F).Aggression));
}

float UEnemyAISubsystem::GetReserveFraction(EHexFaction F) const
{
	const FEnemyAIPersonality P = GetPersonality(F);
	const float Base = FMath::Clamp(
		BaseParams.ReserveFraction - 0.25f * P.Aggression + 0.20f * P.Defensiveness, 0.2f, 0.9f);

	// 恐惧的唯一兵力侧影响：被打怕了就多留兵在家（别的行为不再读 Fear）
	const FEnemyAIBrainState* State = GetBrain(F);
	const float Fear = State ? State->World.Fear : 0.f;
	return FMath::Clamp(Base * (1.f + Fear * BrainParams.FearReserveBoost), 0.2f, 0.9f);
}

float UEnemyAISubsystem::GetDefenseReserveFraction(EHexFaction F) const
{
	const FEnemyAIPersonality P = GetPersonality(F);
	return FMath::Clamp(BaseParams.DefenseReserveFraction + 0.25f * P.Defensiveness - 0.15f * P.Aggression, 0.2f, 0.9f);
}

float UEnemyAISubsystem::GetEmergencyReserveFraction(EHexFaction F) const
{
	return FMath::Clamp(BaseParams.EmergencyReserveFraction + 0.15f * GetPersonality(F).Defensiveness, 0.1f, 0.9f);
}

void UEnemyAISubsystem::HandleEnemyPhase(int32 NewTurn)
{
	UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>();
	if (!MapSys)
	{
		UE_LOG(LogEnemyAI, Warning, TEXT("[EnemyAI] T%d: HexMapSubsystem 缺失，跳过本回合。"), NewTurn);
		return;
	}

	// 防重入：上一回合 AI 仍在分帧执行（仅当玩家手动恢复时钟导致重叠时可能发生），
	// 跳过本次以免两套 plan 互相污染。下一回合 AdvanceTurn 会再触发，不影响大局。
	if (bRunningAI)
	{
		UE_LOG(LogEnemyAI, Warning, TEXT("[EnemyAI] T%d: 上一回合 AI 仍在分帧执行，跳过本次。"), NewTurn);
		return;
	}

	// 本回合要跑的阵营名单（顺序执行）。这里只**排队**：不建计划、不 spawn、不校准 ——
	// 每个阵营的准备（账 / 书 / 峰值 / 日志）留到 TickAI 轮到它时做（见 BeginFactionTurn）。
	QueueFactions(MapSys);
	if (PendingFactions.Num() == 0)
	{
		return;
	}

	AICurrentTurn = NewTurn;   // 回合号整个敌人阶段不变，故在此设一次（阵营游标在轮到时设）
	FactionIndex = 0;
	LastResetIndex = -1;       // 让 TickAI 首帧给第一个阵营做入场准备
	bRunningAI = true;

	// 战略观察（只读）：每 N 回合一次、在任何 action 执行之前。
	// 它不参与决策，放在这里只是为了"任何行动之前先看一眼地形与计划"。
	ObserveStrategy();
	// 此后每帧由 Tick() 调 TickAI 推进一步（执行一个 action），spawn 分散到多帧，
	// 消除回合开始尖峰。无需定时器：随 World 每帧自然驱动，也不会有“间隔 0 不循环”的坑。
}

void UEnemyAISubsystem::QueueFactions(UHexMapSubsystem* MapSys)
{
	PendingFactions = MapSys->GetAIFactions();

	// 【演示/测试用 · 2026-09-24】玩家阵营也交给 AI（默认关）。插在队头：Player = 1，比任何 FactionN 都小
	// —— 保持"按枚举值排序"这条既有约定（决策顺序仍然可复现）。没有城就不加：玩家被灭了还跑一遍 = 白跑。
	if (bAlsoDrivePlayerFaction && !PendingFactions.Contains(EHexFaction::Player)
		&& MapSys->GetCitiesOfFaction(EHexFaction::Player).Num() > 0)
	{
		PendingFactions.Insert(EHexFaction::Player, 0);
	}
}

void UEnemyAISubsystem::BeginFactionTurn(EHexFaction F)
{
	// 1) 换游标 —— 从这一刻起，"当前阵营"才真的是它
	AICurrentFaction = F;

	// 2) 整体重建本回合的账：加字段不用回来补清空（这是把它聚成结构的目的）
	TurnState = FEnemyAITurnState{};

	const TArray<AHexCity*> Cities = GetMap() ? GetMap()->GetCitiesOfFaction(F) : TArray<AHexCity*>();

	// 3) 命令书 = 基数 + 每多一城加成（【称霸感】见 CommandBudgetPerExtraCity；默认 0 = 与城数无关）
	TurnState.Books = CommandBudget + FMath::Max(0, Cities.Num() - 1) * CommandBudgetPerExtraCity;

	// 4) 各 action 清自己的"本回合盒子"，并撤掉上一家留下的 exhausted 标记
	for (UEnemyAIAction* A : Actions)
	{
		if (A)
		{
			A->bExhausted = false;
			A->ResetTurnState();
		}
	}

	// 5) 校准自适应峰值（跨回合持久，只增不减）
	CalibratePeak(F, Cities);

	// 6) 开始日志（须在游标已指向 F 之后：它按"当前阵营"取值）
	LogFactionStart(F, Cities.Num());
}

void UEnemyAISubsystem::CalibratePeak(EHexFaction F, const TArray<AHexCity*>& Cities)
{
	// 取该阵营当前最高守军，单调抬升 —— 帝国体量增长 → 自适应阈值随之上抬。
	// ⚠ 这是**跨回合持久**状态（只增不减、从不归零）：它埋在这里很容易被忽略，故单独成函数。
	int32 CurMaxTroops = 0;
	for (AHexCity* C : Cities)
	{
		if (C)
		{
			CurMaxTroops = FMath::Max(CurMaxTroops, C->GetTroops());
		}
	}
	int32& Peak = PeakGarrisonByFaction.FindOrAdd(F);
	Peak = FMath::Max(Peak, CurMaxTroops);
}

void UEnemyAISubsystem::LogFactionStart(EHexFaction F, int32 CityCount)
{
	// 纯日志：阈值 / 城数 / 本阵营个性。不参与任何决策。
	// ⚠ 须在 AICurrentFaction 已指向 F 之后调用 —— GetEffectiveAttackLine 按"当前阵营"取值。
	const FEnemyAIPersonality Pr = GetPersonality(F);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] === T%d 阵营%d 开始：命令书=%d，城=%d，SupplyRange=%d，DefendRange=%d，阈值=%d（峰值=%d），攻%.2f/守%.2f/扩%.2f，W攻%.2f/发%.2f/守%.2f/交%.2f ==="),
		AICurrentTurn, static_cast<int32>(F), CommandBudget, CityCount,
		GetSupplyRange(F), GetDefendRange(F),
		EnemyAI::GetEffectiveAttackLine(this), GetPeakGarrison(F),
		Pr.Aggression, Pr.Defensiveness, Pr.Expansionism, Pr.W_Attack, Pr.W_Develop, Pr.W_Defend, Pr.W_Diplomacy);
}

void UEnemyAISubsystem::ObserveStrategy()
{
	// 【战略观察 · 2026-10-19】每回合重算"世界快照 + 战役计划"；日志仍按 InfluenceLogInterval 打。
	// 两步有严格先后：**先建场，再用场**（战役的第①②③步都要读影响力）。
	//
	// ⚠ 它**不是**决策的一部分 —— 没有任何 action 读 Influence / Campaigns。
	//   2026-10-13 试过一次接线（CaptureCity 改读战役目标），结果不好，已回退：
	//     接线后 path-fail 11 → 909 → 1946、captures 12 → 7。
	//     根因：战役目标"黏"住 → 全军反复往同一座城塞 → 城边落点被占满
	//     （`取执行位置失败` 就是 GetStandGoal 失败 = 落点被别人占了）。
	//     ⇒ "往一个方向使劲"不能实现成"所有人都盯同一座城"，缺的是**兵力分配**。
	//     详见 Saved/Replay/playtest_wired_*.log 与那一轮的对照数字。
	// 2026-10-19：从"每 N 回合算一次"改成"**每回合重算**" —— 战役层要接进决策，就必须是
	// 本回合的意图，不能拿着 20 回合前的旧目标。日志仍按 InfluenceLogInterval 打
	// （整张文本地图很贵，别每回合刷）。
	const bool bLog = (AICurrentTurn <= 1)
		|| (InfluenceLogInterval > 0 && (AICurrentTurn % InfluenceLogInterval) == 0);

	// —— 1) 世界快照：影响力场（每回合重建；计时只在打日志时输出）——
	const double FieldStart = FPlatformTime::Seconds();
	EnemyAIInfluence::Rebuild(this, Influence);
	const double FieldMs = (FPlatformTime::Seconds() - FieldStart) * 1000.0;
	if (!Influence.IsValid())
	{
		return;
	}

	// —— 2) 主脑：采样世界 → 修订战略（Campaign / Direction 是它内部的引擎）——
	Brain.Observe(this, Influence, AICurrentTurn, BrainParams);

	// 每回合一行：主脑的决定 = "看见什么 + 决定什么"，这是可读性的唯一验收面。
	{
		TArray<EHexFaction> Keys;
		Influence.Total.GetKeys(Keys);
		Keys.Sort([](EHexFaction A, EHexFaction B) { return static_cast<int32>(A) < static_cast<int32>(B); });
		for (EHexFaction F : Keys)
		{
			if (const FEnemyAIBrainState* S = Brain.Find(F))
			{
				UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 主脑 T%d 阵营%d：%s ｜ %s"),
					AICurrentTurn, static_cast<int32>(F), *S->World.ToLine(), *S->Strategy.ToLine());
			}
		}
		if (DirectionMode > 0)
		{
			for (EHexFaction F : Keys)
			{
				if (const FEnemyAIDirection* D = Brain.FindDirection(F))
				{
					UE_LOG(LogEnemyAI, Log, TEXT("%s"), *EnemyAIDirection::FormatOne(AICurrentTurn, F, *D));
				}
			}
		}
	}

	if (!bLog)
	{
		return;   // 决策要数据，日志不要
	}

	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 影响力场构建 %.2fms（覆盖 %d 格 × %d 阵营，实际源=城+兵 %d 个）"),
		FieldMs, Influence.Dim * Influence.Dim, Influence.Total.Num(), Influence.SourceCount);
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 影响力总量（各阵营城+兵辐射求和）：%s"),
		*EnemyAIInfluence::FormatTotals(Influence));
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 威胁图 T%d（每格=该格最强阵营；.=无 1-9=阵营1-9 A-H=阵营10-17）：\n%s"),
		AICurrentTurn, *EnemyAIInfluence::FormatThreatMap(Influence));
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 价值图 T%d（每格=该地价值，对数刻度 1-9；.=无）：\n%s"),
		AICurrentTurn, *EnemyAIInfluence::FormatValueMap(Influence));

	// 战役：每阵营一行（按阵营号排序 —— 顺序稳定，才能逐行对照）
	TArray<EHexFaction> Keys;
	Influence.Total.GetKeys(Keys);
	Keys.Sort([](EHexFaction A, EHexFaction B)
	{
		return static_cast<int32>(A) < static_cast<int32>(B);
	});
	for (EHexFaction F : Keys)
	{
		if (const FEnemyAICampaign* C = Brain.FindCampaign(F))
		{
			UE_LOG(LogEnemyAI, Log, TEXT("%s"), *EnemyAICampaign::FormatOne(AICurrentTurn, F, *C));
		}
	}
}

void UEnemyAISubsystem::Tick(float DeltaTime)
{
	if (bRunningAI)
	{
		TickAI();
	}
}

TStatId UEnemyAISubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UEnemyAISubsystem, STATGROUP_Tickables);
}

void UEnemyAISubsystem::TickAI()
{
	// 时间预算：本帧最多花 AIFrameBudgetMs 毫秒，用完即让出剩余帧给游戏/渲染。
	const double BudgetEnd = FPlatformTime::Seconds() + FMath::Max(0.05f, AIFrameBudgetMs) * 0.001;
	UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr;

	while (TickOneStep(BudgetEnd, LogSys))
	{
	}
}

bool UEnemyAISubsystem::TickOneStep(double BudgetEnd, UHexActionLogSubsystem* LogSys)
{
	// 名单跑完 → 收工
	if (FactionIndex >= PendingFactions.Num())
	{
		FinishAI();
		return false;
	}

	// 轮到新阵营 → 入场准备
	if (FactionIndex != LastResetIndex)
	{
		BeginFactionTurn(PendingFactions[FactionIndex]);
		LastResetIndex = FactionIndex;
	}

	// 本阵营收工条件：没书了 / 没有可行 action（换下一阵营，不受预算判断影响）
	if (TurnState.Books <= 0)
	{
		FinishPlan();
		return true;
	}
	UEnemyAIAction* Best = PickBestAction();
	if (!Best)
	{
		FinishPlan();
		return true;
	}

	ExecuteOneStep(*Best, LogSys);
	return FPlatformTime::Seconds() < BudgetEnd;   // 预算用完 → 本帧到此为止，下帧继续
}

UEnemyAIAction* UEnemyAISubsystem::PickBestAction() const
{
	UEnemyAIAction* Best = nullptr;
	float BestScore = 0.f;
	for (UEnemyAIAction* A : Actions)
	{
		if (!A || A->bExhausted)
		{
			continue;
		}
		const float S = A->Score();
		if (S > BestScore)
		{
			BestScore = S;
			Best = A;
		}
	}
	return Best;   // 分数 <= 0 视为"不可行"，同样返回 nullptr
}

void UEnemyAISubsystem::ExecuteOneStep(UEnemyAIAction& Action, UHexActionLogSubsystem* LogSys)
{
	// 驱动标注 + 操作谱（纯 debug）：把"这一步是哪个 action 干的"记进谱。
	// 谱的记录必须在 Scope 内 —— 出了作用域驱动链就弹掉了，谱里会变成 "-"。
	const double StepStart = FPlatformTime::Seconds();
	bool bExecuted = false;
	{
		FScopedActionDriver Scope(LogSys, FString::Printf(TEXT("EnemyAI:%s"), *Action.GetName()));
		bExecuted = Action.Execute();
		HexOperationLog::Record(this, AICurrentFaction, TEXT("AI决策"),
			FString::Printf(TEXT("%s -> %s"), *Action.GetName(), bExecuted ? TEXT("执行成功") : TEXT("执行失败")));
	}

	// 超 1ms 点名：长期霸榜者 = 阻塞帧的元凶，优化它内部
	const double CostMs = (FPlatformTime::Seconds() - StepStart) * 1000.0;
	if (CostMs > 1.0)
	{
		UE_LOG(LogEnemyAI, Warning, TEXT("[EnemyAI] T%d 阵营%d action %s 耗时 %.2fms（阻塞帧元凶，需优化其内部）"),
			AICurrentTurn, static_cast<int32>(AICurrentFaction), *Action.GetName(), CostMs);
	}

	if (!bExecuted)
	{
		Action.bExhausted = true;   // 本轮失败：预算内继续挑其它 action
		return;
	}
	CountActionForLog(Action);
}

void UEnemyAISubsystem::CountActionForLog(UEnemyAIAction& Action)
{
	// 计数（仅用于结束日志）
	if (Cast<UEnemyAIActionCaptureCity>(&Action) || Cast<UEnemyAIActionHuntArmy>(&Action))
	{
		TurnState.AttackCount++;
	}
	else if (Cast<UEnemyAIActionDevelop>(&Action))
	{
		TurnState.DevelopCount++;
	}
	else if (Cast<UEnemyAIActionReinforce>(&Action))
	{
		TurnState.DefendCount++;
	}
}

void UEnemyAISubsystem::FinishPlan()
{
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] === T%d 阵营%d 结束：剩余书=%d，攻城/攻军=%d 次，支援=%d 次，发展=%d 次 ==="),
		AICurrentTurn, static_cast<int32>(AICurrentFaction), TurnState.Books,
		TurnState.AttackCount, TurnState.DefendCount, TurnState.DevelopCount);
	++FactionIndex;
}

void UEnemyAISubsystem::FinishAI()
{
	bRunningAI = false;
	PendingFactions.Reset();
	FactionIndex = 0;
	LastResetIndex = -1;
}

// 控制台命令 Hex.AI.Budget：只改内存里的每回合命令书（对照实验用，不动默认、不写盘）
static FAutoConsoleCommandWithWorldAndArgs GHexAIBudgetCmd(
	TEXT("Hex.AI.Budget"),
	TEXT("改 AI 每回合命令书：Hex.AI.Budget <基数> [每多一城额外书]（对照实验用；默认 10 / 0 不变）。"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			UEnemyAISubsystem* AI = World ? World->GetSubsystem<UEnemyAISubsystem>() : nullptr;
			if (!AI)
			{
				return;
			}
			if (Args.IsValidIndex(0))
			{
				AI->CommandBudget = FCString::Atoi(*Args[0]);
			}
			if (Args.IsValidIndex(1))
			{
				AI->CommandBudgetPerExtraCity = FCString::Atoi(*Args[1]);
			}
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 命令书 = %d（每多一城 +%d）"),
				AI->CommandBudget, AI->CommandBudgetPerExtraCity);
		}));

// 控制台命令 Hex.AI.TargetWeight：改选目标的距离权重（只改内存值，默认 100）
static FAutoConsoleCommandWithWorldAndArgs GHexAITargetWeightCmd(
	TEXT("Hex.AI.TargetWeight"),
	TEXT("改攻城选目标距离权重：打分=守军+格数×本值（默认 100；调大=更就近，调小=更哪弱打哪）。"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			UEnemyAISubsystem* AI = World ? World->GetSubsystem<UEnemyAISubsystem>() : nullptr;
			if (AI && Args.IsValidIndex(0))
			{
				AI->BaseParams.TargetDistanceWeight = FCString::Atoi(*Args[0]);
				UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 选目标距离权重 = %d（下一回合生效）"), AI->BaseParams.TargetDistanceWeight);
			}
		}));

// 控制台命令 Hex.AI.Field：势场决策开关（0=旧行为 1=读影响力场；只改内存值）
static FAutoConsoleCommandWithWorldAndArgs GHexAIFieldCmd(
	TEXT("Hex.AI.Field"),
	TEXT("势场决策开关：0=旧行为（半径内有没有敌兵） 1=读影响力场（敌对威胁）。默认 0。"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			UEnemyAISubsystem* AI = World ? World->GetSubsystem<UEnemyAISubsystem>() : nullptr;
			if (!AI)
			{
				return;
			}
			if (Args.IsValidIndex(0))
			{
				AI->FieldMode = FCString::Atoi(*Args[0]);
			}
			if (Args.IsValidIndex(1))
			{
				AI->FieldThreatRatio = FCString::Atof(*Args[1]);
			}
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 势场模式 = %d（受压门槛 %.2f；下一回合生效）"),
				AI->FieldMode, AI->FieldThreatRatio);
		}));

// 控制台命令 Hex.AI.Direction：方向压力表开关（0=旧行为 1=按方向表；只改内存值）
static FAutoConsoleCommandWithWorldAndArgs GHexAIDirectionCmd(
	TEXT("Hex.AI.Direction"),
	TEXT("方向压力表：0=每回合挑最弱的城 1=投票选一条方向并锁定 N 回合。用法 Hex.AI.Direction <0|1> [锁定回合数]"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			UEnemyAISubsystem* AI = World ? World->GetSubsystem<UEnemyAISubsystem>() : nullptr;
			if (!AI)
			{
				return;
			}
			if (Args.IsValidIndex(0))
			{
				AI->DirectionMode = FCString::Atoi(*Args[0]);
			}
			if (Args.IsValidIndex(1))
			{
				AI->DirectionHoldTurns = FCString::Atoi(*Args[1]);
			}
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 方向表 = %d（锁定 %d 回合；下一回合生效）"),
				AI->DirectionMode, AI->DirectionHoldTurns);
		}));

// 控制台命令 Hex.AI.ConscriptRatio：改从军率上限（只改内存值，默认 0.3）
static FAutoConsoleCommandWithWorldAndArgs GHexAIConscriptRatioCmd(
	TEXT("Hex.AI.ConscriptRatio"),
	TEXT("改从军率上限：总人力(在民人口+在役兵)×此值 = 允许的在役兵；0=关闭该约束退回旧行为。默认 0.3。"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			UEnemyAISubsystem* AI = World ? World->GetSubsystem<UEnemyAISubsystem>() : nullptr;
			if (AI && Args.IsValidIndex(0))
			{
				AI->BaseParams.MaxConscriptionRatio = FMath::Clamp(FCString::Atof(*Args[0]), 0.f, 1.f);
				UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 从军率上限 = %.2f（下一回合生效）"), AI->BaseParams.MaxConscriptionRatio);
			}
		}));

// 控制台命令 Hex.PlayerAI：玩家阵营也交给 AI（无人值守长跑用；默认关）
static FAutoConsoleCommandWithWorldAndArgs GHexPlayerAICmd(
	TEXT("Hex.PlayerAI"),
	TEXT("玩家阵营是否也交给 AI 接管（1=是；做展示/无人长跑用，默认 0）"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			UEnemyAISubsystem* AI = World ? World->GetSubsystem<UEnemyAISubsystem>() : nullptr;
			if (!AI)
			{
				return;
			}
			const bool bOn = Args.IsValidIndex(0) ? (FCString::Atoi(*Args[0]) != 0) : true;
			AI->bAlsoDrivePlayerFaction = bOn;
			UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] 玩家阵营交由 AI 接管 = %s"), bOn ? TEXT("开") : TEXT("关"));
		}));
