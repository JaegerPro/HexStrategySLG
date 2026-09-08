// EnemyAISubsystem.cpp - 敌方 AI 总指挥（调度，不含行为逻辑）

#include "EnemyAISubsystem.h"
#include "HexMathLibrary.h"     // UHexMathLibrary::HexDistance（峰值校准用不到，保头文件一致）
#include "HAL/PlatformTime.h"   // FPlatformTime::Seconds（帧预算 + 单 action 耗时诊断）
#include "BuildingSubsystem.h"  // BuildTurn 取 UBuildingSubsystem
#include "EnemyAIAction_CaptureCity.h" // 默认行动：攻城
#include "EnemyAIAction_HuntArmy.h"     // 默认行动：攻军
#include "EnemyAIAction_Reinforce.h"    // 默认行动：支援/防守
#include "EnemyAIAction_Develop.h"      // 默认行动：发展
#include "EnemyAIAction_Diplomacy.h"    // 默认行动：外交（结盟 / 宣战）
#include "DiplomacySubsystem.h"         // BuildTurn 取 UDiplomacySubsystem

void UEnemyAISubsystem::OnWorldBeginPlay(UWorld& World)
{
	WorldSeed = static_cast<uint32>(FMath::Rand()); // 本局随机种：让各阵营随机每局各异，避免每局 AI 一模一样
	Super::OnWorldBeginPlay(World);
	if (bBound)
	{
		return;
	}
	if (UTurnSubsystem* TurnSys = World.GetSubsystem<UTurnSubsystem>())
	{
		TurnSys->OnEnemyPhaseStart.AddDynamic(this, &UEnemyAISubsystem::HandleEnemyPhase);
		bBound = true;

		// 行动集为空时填入默认行动（优先级由各自 Score 决定，蓝图可覆盖/重排/增删）
		if (Actions.Num() == 0)
		{
			Actions.Add(NewObject<UEnemyAIActionReinforce>(this));   // 支援/防守（老家告急优先）
			Actions.Add(NewObject<UEnemyAIActionCaptureCity>(this)); // 攻城
			Actions.Add(NewObject<UEnemyAIActionHuntArmy>(this));    // 攻军（猎杀边境敌兵）
			Actions.Add(NewObject<UEnemyAIActionDevelop>(this));     // 发展
			Actions.Add(NewObject<UEnemyAIActionAlly>(this));        // 外交：发起结盟请求
			Actions.Add(NewObject<UEnemyAIActionConsiderAlliance>(this)); // 外交：应答结盟请求
			Actions.Add(NewObject<UEnemyAIActionDeclareWar>(this));  // 外交：宣战（背刺）
		}
	}
}

void UEnemyAISubsystem::Deinitialize()
{
	// 复位分帧状态（Tick 由 FTickableGameObject 在 Super::Deinitialize 自动停，无需手动清定时器）
	bRunningAI = false;
	PendingPlans.Reset();
	PlanIndex = 0;
	LastPlanResetIndex = -1;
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

FEnemyAITurn UEnemyAISubsystem::BuildTurn(EHexFaction SelfFaction, int32 PeakGarrison) const
{
	FEnemyAITurn T;
	if (UWorld* W = GetWorld())
	{
		T.World.Map = W->GetSubsystem<UHexMapSubsystem>();
		T.World.Build = W->GetSubsystem<UBuildingSubsystem>();
		T.World.Dip = W->GetSubsystem<UDiplomacySubsystem>();
	}
	T.World.SelfFaction = SelfFaction;
	T.World.PeakGarrison = PeakGarrison;

	// 注入本阵营个性：蓝图 FactionPersonalities 有覆盖则用覆盖，否则用枚举值派生的默认（天然错峰）
	if (const FEnemyAIPersonality* Found = FactionPersonalities.Find(SelfFaction))
	{
		T.World.Personality = *Found;
	}
	else
	{
		T.World.Personality = DeriveDefaultPersonality(SelfFaction, WorldSeed);
	}

	T.Cfg.SupplyRange = SupplyRange;
	T.Cfg.EngageRange = EngageRange;
	T.Cfg.DevelopCap = DevelopCap;
	T.Cfg.AttackLine = AttackLine;
	T.Cfg.ReserveFraction = ReserveFraction;
	T.Cfg.MinReserve = MinReserve;
	T.Cfg.bAttackNeutral = bAttackNeutral;
	T.Cfg.DevelopBuildingType = DevelopBuildingType;
	T.Cfg.MaxDevelopBuildings = MaxDevelopBuildings;
	T.Cfg.HuntRange = HuntRange;
	T.Cfg.DefendRange = DefendRange;
	T.Cfg.DefenseReserveFraction = DefenseReserveFraction;
	T.Cfg.MinLaunchForce = MinLaunchForce;
	T.Cfg.EmergencyReserveFraction = EmergencyReserveFraction;
	T.Cfg.EmergencyMinKeep = EmergencyMinKeep;

	// 用本阵营个性调制"执行上下文"：每个阵营感知世界/阈值的尺度不同（这就是"不同上下文"的来源，
	// 而非所有阵营共享同一套 Cfg）。底层倾向驱动感知半径、留守比例、发展封顶等 → 同一局面下行为各异。
	const FEnemyAIPersonality& P = T.World.Personality;
	const float Agg = P.Aggression, Def = P.Defensiveness, Exp = P.Expansionism;
	T.Cfg.SupplyRange = FMath::RoundToInt(SupplyRange * (0.6f + 0.8f * Agg));
	T.Cfg.EngageRange = FMath::RoundToInt(EngageRange * (0.5f + 1.0f * Agg));
	T.Cfg.HuntRange   = FMath::RoundToInt(HuntRange   * (0.5f + 1.0f * Agg));
	T.Cfg.DefendRange = FMath::RoundToInt(DefendRange * (0.5f + 1.0f * Def));
	T.Cfg.ReserveFraction = FMath::Clamp(ReserveFraction - 0.25f * Agg + 0.20f * Def, 0.2f, 0.9f);
	T.Cfg.DefenseReserveFraction = FMath::Clamp(DefenseReserveFraction + 0.25f * Def - 0.15f * Agg, 0.2f, 0.9f);
	T.Cfg.EmergencyReserveFraction = FMath::Clamp(EmergencyReserveFraction + 0.15f * Def, 0.1f, 0.9f);
	T.Cfg.MinReserve = FMath::RoundToInt(MinReserve * (1.2f - 0.5f * Agg));
	T.Cfg.DevelopCap = FMath::RoundToInt(DevelopCap * (0.5f + 1.0f * Exp));

	T.Ledger.Books = CommandBudget;
	return T;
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

	// 本回合所有 AI 阵营并行排队（顺序执行）。这里只做轻量的"校准峰值 + 建情境"，
	// 不 spawn 任何实体；真正的 spawn 在 TickAI 每帧推进时分散发生，避免单帧卡死/崩溃。
	const TArray<EHexFaction> AIFactions = MapSys->GetAIFactions();
	PendingPlans.Reset();
	for (const EHexFaction SelfFaction : AIFactions)
	{
		const TArray<AHexCity*> FactionCities = MapSys->GetCitiesOfFaction(SelfFaction);

		// 校准该阵营自适应峰值：取当前最高守军，单调抬升（帝国体量增长 → 阈值随之抬高）
		int32 CurMaxTroops = 0;
		for (AHexCity* C : FactionCities)
		{
			if (C)
			{
				CurMaxTroops = FMath::Max(CurMaxTroops, C->GetTroops());
			}
		}
		int32& Peak = PeakGarrisonByFaction.FindOrAdd(SelfFaction);
		Peak = FMath::Max(Peak, CurMaxTroops);

		FEnemyAIFactionPlan& Plan = PendingPlans.Emplace_GetRef();
		Plan.Faction = SelfFaction;
		Plan.Turn = NewTurn;
		Plan.TurnCtx = BuildTurn(SelfFaction, Peak);
		Plan.TurnCtx.World.Turn = NewTurn;       // 决策情境携带回合号（建造选址去重用）
		Plan.TurnCtx.World.WorldSeed = WorldSeed; // 本局随机种：让选址每局不同（确定性、可复现）

		const int32 EffectiveLine = EnemyAI::GetEffectiveAttackLine(Plan.TurnCtx);
		const FEnemyAIPersonality& Pr = Plan.TurnCtx.World.Personality;
		UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] === T%d 阵营%d 开始：命令书=%d，发展封顶=%d，城=%d，SupplyRange=%d，DefendRange=%d，阈值=%d（峰值=%d），攻%.2f/守%.2f/扩%.2f，W攻%.2f/发%.2f/守%.2f/交%.2f ==="),
			NewTurn, static_cast<int32>(SelfFaction), CommandBudget, Plan.TurnCtx.Cfg.DevelopCap, FactionCities.Num(),
			Plan.TurnCtx.Cfg.SupplyRange, Plan.TurnCtx.Cfg.DefendRange, EffectiveLine, Peak,
			Pr.Aggression, Pr.Defensiveness, Pr.Expansionism, Pr.W_Attack, Pr.W_Develop, Pr.W_Defend, Pr.W_Diplomacy);
	}

	if (PendingPlans.Num() == 0)
	{
		return;
	}

	PlanIndex = 0;
	LastPlanResetIndex = -1; // 让 TickAI 首帧重置 exhausted
	bRunningAI = true;
	// 此后每帧由 Tick() 调 TickAI 推进一步（执行一个 action），spawn 分散到多帧，
	// 消除回合开始尖峰。无需定时器：随 World 每帧自然驱动，也不会有“间隔 0 不循环”的坑。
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
	// 时间预算驱动：本帧最多花 AIFrameBudgetMs 毫秒推进 AI，用完即让出剩余帧给游戏/渲染。
	// 解决"每帧固定一个 action"的吞吐瓶颈：action 便宜时一帧连跑多个（AI 阶段大幅缩短），
	// action 贵时也保证至少跑一个（绝无零进度帧）。单个 action 内部的耗时问题由下方诊断点名，另行优化。
	const double BudgetEnd = FPlatformTime::Seconds() + FMath::Max(0.05f, AIFrameBudgetMs) * 0.001;

	for (;;)
	{
		if (PlanIndex >= PendingPlans.Num())
		{
			FinishAI();
			return;
		}

		FEnemyAIFactionPlan& Plan = PendingPlans[PlanIndex];

		// 进入新阵营时重置 action 的 exhausted 标记（对标原 RunFactionTurn 每阵营重置一次）
		if (PlanIndex != LastPlanResetIndex)
		{
			for (UEnemyAIAction* A : Actions)
			{
				if (A)
				{
					A->bExhausted = false;
				}
			}
			LastPlanResetIndex = PlanIndex;
		}

		// 本阵营决策完成条件：命令书耗尽 或 无可行 action（与原 while 循环出口一致）
		if (Plan.TurnCtx.Ledger.Books <= 0)
		{
			FinishPlan(Plan);   // ++PlanIndex，预算内继续下一阵营
			continue;
		}

		// 每轮挑评分最高的可行 action（与原 while 每轮一致）
		UEnemyAIAction* Best = nullptr;
		float BestScore = 0.f;
		for (UEnemyAIAction* A : Actions)
		{
			if (!A || A->bExhausted)
			{
				continue;
			}
			const float S = A->Score(Plan.TurnCtx);
			if (S > BestScore)
			{
				BestScore = S;
				Best = A;
			}
		}
		if (!Best || BestScore <= 0.f)
		{
			FinishPlan(Plan);
			continue;
		}

		// —— 单 action 耗时诊断：超过 1ms 直接点名（含 Score 挑选 + Execute）——
		// 哪个 action 在"阻塞"帧，日志一眼可见；长期霸榜者优化其内部（限搜索半径/缓存寻路等）。
		const double StepStart = FPlatformTime::Seconds();
		const bool bExecuted = Best->Execute(Plan.TurnCtx);
		const double CostMs = (FPlatformTime::Seconds() - StepStart) * 1000.0;
		if (CostMs > 1.0)
		{
			UE_LOG(LogEnemyAI, Warning, TEXT("[EnemyAI] T%d 阵营%d action %s 耗时 %.2fms（阻塞帧元凶，需优化其内部）"),
				Plan.Turn, static_cast<int32>(Plan.Faction), *Best->GetName(), CostMs);
		}

		if (bExecuted)
		{
			if (Cast<UEnemyAIActionCaptureCity>(Best) || Cast<UEnemyAIActionHuntArmy>(Best))
			{
				Plan.AttackActions++;
			}
			else if (Cast<UEnemyAIActionDevelop>(Best))
			{
				Plan.DevelopActions++;
			}
			else if (Cast<UEnemyAIActionReinforce>(Best))
			{
				Plan.DefendActions++;
			}
		}
		else
		{
			Best->bExhausted = true;   // 本轮失败：预算内继续挑其它 action
		}

		// 预算用完：本帧到此为止，下帧继续
		if (FPlatformTime::Seconds() >= BudgetEnd)
		{
			return;
		}
	}
}

void UEnemyAISubsystem::FinishPlan(FEnemyAIFactionPlan& Plan)
{
	UE_LOG(LogEnemyAI, Log, TEXT("[EnemyAI] === T%d 阵营%d 结束：剩余书=%d，攻城/攻军=%d 次，支援=%d 次，发展=%d 次 ==="),
		Plan.Turn, static_cast<int32>(Plan.Faction), Plan.TurnCtx.Ledger.Books, Plan.AttackActions, Plan.DefendActions, Plan.DevelopActions);
	++PlanIndex;
}

void UEnemyAISubsystem::FinishAI()
{
	bRunningAI = false;
	PendingPlans.Reset();
	PlanIndex = 0;
	LastPlanResetIndex = -1;
}
