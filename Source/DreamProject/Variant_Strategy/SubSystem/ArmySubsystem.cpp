// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArmySubsystem.h"
#include "HexMapSubsystem.h"   // GetEntityAt / IsCellFree
#include "HexCity.h"           // AHexCity（FindNearestOwnCity 遍历城池）
#include "Kismet/GameplayStatics.h" // GetAllActorsOfClass（遍历全场城池）
#include "HexMathLibrary.h"    // GetHexNeighbors / HexDistance
#include "HexBuilding.h"       // AHexBuilding（ResolveCombat 攻击建筑分支）
#include "BuildingSubsystem.h" // GetBuildRangeFor（Construct 就位半径与建造范围同源）
#include "DiplomacySubsystem.h"  // IsHostileFaction（交战判定兜底，杜绝友军自相残杀）
#include "TurnSubsystem.h"       // 折算攻城伤害用：取一个大回合内的小回合数

EHexMoveResolution UArmySubsystem::ResolveMoveDestination(
	AHexSoldier* Mover,
	FHexCoord& OutActualGoal, AHexEntity*& OutDestEntity) const
{
	OutActualGoal = FHexCoord{};
	OutDestEntity = nullptr;

	if (!Mover) return EHexMoveResolution::Enter;

	UWorld* World = Mover->GetWorld();
	UHexMapSubsystem* MapSys = World ? World->GetSubsystem<UHexMapSubsystem>() : nullptr;
	if (!MapSys)
	{
		// 取不到地图子系统：保守按可进处理，终点取 mission 落点
		OutActualGoal = Mover->GetMissionDestinationCoord();
		return EHexMoveResolution::Enter;
	}

	// 终点格由 mission 提供（不再由调用方手传 DestCoord），与 GetStandGoal / IsAtMissionDestination 同源
	const FHexCoord DestCoord = Mover->GetMissionDestinationCoord();
	OutActualGoal = DestCoord;

	// 按 mission 类型决定"被占时怎么处理"
	const EHexMissionType MT = Mover->CurrentMission.Type;
	AHexEntity* Dest = MapSys->GetEntityAt(DestCoord);

	// 就位候选搜索：在以 Center 为心、半径 Range 内挑离移动者最近、且空闲（或即自身当前格）的格就位；
	// 排除中心本身（Center 不可站）。范围全占满返回 BlockedAbort。
	// Attack / Capture / Construct 三种就位共用本 lambda，落点真相始终唯一（GetStandGoal 派生），不碰 Waypoints。
	auto FindStandoff = [&](const FHexCoord& Center, int32 Range) -> EHexMoveResolution
	{
		const FHexCoord Cur = Mover->GetHexCoord();
		FHexCoord Best;
		float BestDist = TNumericLimits<float>::Max();
		bool bFound = false;
		for (const FHexCoord& C : UHexMathLibrary::GetTilesInRange(Center, Range))
		{
			if (C == Center) continue; // 中心本身不可站
			const bool bIsCur = (C == Cur);
			const AHexEntity* Occ = MapSys->GetEntityAt(C);
			if (bIsCur || (MapSys->IsCellFree(C) && !Occ))
			{
				const float D = static_cast<float>(UHexMathLibrary::HexDistance(Cur, C));
				if (D < BestDist) { BestDist = D; Best = C; bFound = true; }
			}
		}
		if (bFound) { OutActualGoal = Best; return EHexMoveResolution::StopAdjacent; }
		return EHexMoveResolution::BlockedAbort; // 范围内无空位可就位
	};

	// MoveTo：目标格应进入（命令下达时已保证可站）；被占即取消。
	if (MT == EHexMissionType::MoveTo)
	{
		if (!Dest) return EHexMoveResolution::Enter;   // 空地：正常进入
		OutDestEntity = Dest;
		return EHexMoveResolution::BlockedAbort;
	}

	// Construct：建造格必须保持空闲（房子要盖在 DestCoord），兵绝不踏入终点格；
	//   改为在以建造格为心、半径取建造者 BuildRange 内就位"最近空闲格"。
	//   BuildRange 与 BuildingSubsystem::GetBuildRangeFor(BuilderType) 同源，保证就位后兵仍在建造范围内
	//   （DoAction 的范围校验以兵当前格为圆心、半径 BuildRange，必然命中 DestCoord）。建造格被占则命令前提破坏，取消。
	if (MT == EHexMissionType::Construct)
	{
		if (Dest) { OutDestEntity = Dest; return EHexMoveResolution::BlockedAbort; } // 建造格被占：取消
		const int32 StandoffRange = [](AHexSoldier* S) -> int32
		{
			UWorld* W = S->GetWorld();
			UBuildingSubsystem* BuildSys = W ? W->GetSubsystem<UBuildingSubsystem>() : nullptr;
			const int32 R = BuildSys ? BuildSys->GetBuildRangeFor(S->Info.EntityType) : 2; // 取不到建造子系统：回退默认 BuildRange
			return FMath::Max(1, R); // 至少邻格，避免 BuildRange=0 时无处可站
		}(Mover);
		return FindStandoff(DestCoord, StandoffRange);
	}

	// EnterCity（进军进城）：开进己方城池，把守军并入。落点取城外空闲邻格（StopAdjacent，与
	//   Capture 就位同源），兵停城门外、逻辑坐标正常落位 → IsAtMissionDestination 生效，不再因
	//   城本格被占而坐标判等失败。并入 + 销毁仍由 ResolveEnterCity 在 Ready 分支收口
	//   （非友军城会拒绝并 ClearMission）。视觉上兵停在城门外而非滑进城本格。
	if (MT == EHexMissionType::EnterCity)
	{
		if (Dest && Cast<AHexCity>(Dest))
		{
			OutDestEntity = Dest;
			return FindStandoff(DestCoord, 1); // 城外空闲邻格就位，不踏入城本格
		}
		// 终点无城实体（城被摧毁移出 / 误下命令到空地）→ 按被占取消，结算时 ResolveEnterCity 再裁决
		if (Dest) OutDestEntity = Dest;
		return EHexMoveResolution::BlockedAbort;
	}

	// Attack / Capture：终点是被占实体（敌方/中立），就位而不踏入中心。
	if (!Dest) return EHexMoveResolution::Enter;   // 保险：理论上 Attack/Capture 必有 Dest
	OutDestEntity = Dest;

	// 就位策略由 mission 决定：
	//   Attack  → 终点是"相对己方为敌"的实体（敌方/中立）才就位；就位格取"以敌格为心、半径
	//             AttackRange 内最近空闲格"（AttackRange=1 等同原敌邻格；AttackRange>1 远程兵在
	//             射程内最近格就位）——与 IsInAttackRange 同源，中转终点即射程边缘，兵一进射程就停火。
	//   Capture → 目标是结构物（城池/建筑，必被占）；注：回自己城池走 MoveTo mission，
	//             故 Capture 在此必为敌占结构。一律就位城外/结构外空闲邻格（FindStandoff，攻城时
	//             兵停城边开火/入驻，不踏入中心格）——不分城破与否（破城入驻由蓝图在 Ready 分支按
	//             CanBeCaptured 调 CaptureCity 处理）。与 EnterCity 同走"空闲邻格落点"，中心格被占也
	//             不会导致坐标判等失败。
	const bool bEnemyTarget =
		(MT == EHexMissionType::Attack    && Dest->Info.OwnerFaction != Mover->Info.OwnerFaction)
	 || (MT == EHexMissionType::Capture);
	if (!bEnemyTarget) return EHexMoveResolution::BlockedAbort;

	// Capture 城池：一律就位城外空闲邻格（不分城破与否），落入下方统一的 FindStandoff 收口，
	//   破城入驻由蓝图在 Ready 分支按 CanBeCaptured 调 CaptureCity 处理。

	// Attack 就位半径取射程（含远程）
	const int32 StandoffRange = (MT == EHexMissionType::Attack)
		? FMath::Max(1, Mover->AttackRange)
		: 1;

	return FindStandoff(DestCoord, StandoffRange);
}

void UArmySubsystem::OnWorldBeginPlay(UWorld& World)
{
	Super::OnWorldBeginPlay(World);

	// 军队行动 / 交互管理器的初始化钩子（需求驱动）。
	// 当前无具体军队需求：单位 / 军队登记表、下令与结算入口均延后到具体需求到来时再填。
	// 注意：回合内阵营行动顺序不归本类，由专门的阵营阶段子系统负责（见契约 §9 Step3.1）。
}

void UArmySubsystem::ResolveCombat(AHexSoldier* Attacker, AHexEntity* Defender)
{
	// 基本有效性：双方必须存在且都还活着（死者不参与交战）。
	// 士兵"活着"以兵力为准：IsDead() 内部 = Troops<=0，与城池的血量判定体系解耦。
	if (!Attacker || !Defender) return;
	if (Attacker->IsDead()) return;
	if (Defender->IsDefeated()) return; // 士兵=兵力<=0；城池=血量<=0（本函数只接士兵，等价于兵力<=0）

	// 敌对判定兜底（防友军自相残杀）：只有"实际交战(IsHostileFaction 为真)"的阵营之间才结算伤害。
	// 蓝图自动接敌可能把同阵营/盟友/和平方选作目标，这里统一拦截，与全局规则一致（HexGridManager.h:54：
	// 是否敌对一律走 IsHostileFaction）。中立沿用旧意"中立军队也算敌"予以放行；外交子系统缺失时不拦截，
	// 保留旧的全阵营交战行为。
	{
		const EHexFaction AtkF = Attacker->Info.OwnerFaction;
		const EHexFaction DefF = Defender->Info.OwnerFaction;
		if (DefF != EHexFaction::Neutral)
		{
			if (UDiplomacySubsystem* Dip = GetWorld()->GetSubsystem<UDiplomacySubsystem>())
			{
				if (!Dip->IsHostileFaction(AtkF, DefF))
				{
					return;
				}
			}
		}
	}

	// 目标类型分派：士兵→兵兵互殴；建筑→破甲削耐久(不反击)；其余(城池/资源)由专用函数处理，这里无效。
	// 城池用 ResolveSiege（攻城有守军反击/城防减伤配合），不在本函数内处理。
	if (AHexBuilding* Building = Cast<AHexBuilding>(Defender))
	{
		// 射程外直接无效（与交战同规则）
		if (!Attacker->IsInAttackRange(Building)) return;

		// 建筑是死物：不反击、不享城防减伤。但伤害需做 SubTurnCount 折算——
		// 蓝图把 ResolveCombat 挂在【小回合】反复结算，不折算则一回合被小回合频率秒杀。
		// 与 ResolveSiege 攻城折算同源：单次效果 = 账面值 / SubTurnCount。
		const int32 SubTurnCount = [this]() -> int32
		{
			const UTurnSubsystem* TurnSys = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr;
			if (!TurnSys || TurnSys->SubTurnInterval <= 0.f || TurnSys->TurnInterval <= 0.f) return 1;
			return FMath::Max(1, FMath::FloorToInt(TurnSys->TurnInterval / TurnSys->SubTurnInterval));
		}();
		const float SiegeDmg = Attacker->GetBreakPower() / static_cast<float>(SubTurnCount);
		Building->TakeDamageAmount(SiegeDmg, Attacker);
		return;
	}

	// 以下为"士兵 vs 士兵"交战；非士兵且非建筑（如误传城池/资源）直接无效
	AHexSoldier* DefenderSoldier = Cast<AHexSoldier>(Defender);
	if (!DefenderSoldier) return;

	// 射程外直接无效（近战需相邻，远程由 AttackRange 控制；IsInAttackRange 已算 HexDistance）
	if (!Attacker->IsInAttackRange(Defender)) return;

	// 兵 vs 兵：有攻有守、双向互殴，不是单方面掉血。
	//   攻方打守方：伤害 = max(1, 攻方攻击力 - 守方防御)。
	//   守方反击攻方：伤害 = max(1, 守方攻击力 - 攻方防御)。双方都掉兵，战斗有攻防计算感。
	const float AtkDmg = FMath::Max(1.f, Attacker->GetAttackPower() - DefenderSoldier->GetDefense());
	DefenderSoldier->TakeDamageAmount(AtkDmg, Attacker);

	if (!DefenderSoldier->IsDead())
	{
		const float DefDmg = FMath::Max(1.f, DefenderSoldier->GetAttackPower() - Attacker->GetDefense());
		Attacker->TakeDamageAmount(DefDmg, DefenderSoldier);
	}
}

// 攻城伤害折算：蓝图把 ResolveSiege 挂在【小回合】反复调，但设计上希望"每大回合结算一次"。
// 这里把单次伤害除以本大回合的小回合总数，使总效果等效于每大回合一次，避免城防被频率瞬间清空。
void UArmySubsystem::ResolveSiege(AHexSoldier* Attacker, AHexCity* City)
{
	// 基本有效性：攻击者存在且未死；城池存在。
	// 注意：城池不用 IsDefeated()（按血量）当闸门——城防血空只破防(bBreached)，守军仍在则城仍可攻，
	// 否则会出现"血空即被当死物锁攻→守军永远打不到→城无敌"的 bug。占领看守军(Troops<=0)。
	if (!Attacker || !City) return;
	if (Attacker->IsDead()) return;

	// 敌对判定兜底（防误轰己方/盟方城）：只有实际交战阵营才允许攻城，与 ResolveCombat 同规则。
	{
		const EHexFaction AtkF = Attacker->Info.OwnerFaction;
		const EHexFaction CityF = City->Info.OwnerFaction;
		if (CityF != EHexFaction::Neutral)
		{
			if (UDiplomacySubsystem* Dip = GetWorld()->GetSubsystem<UDiplomacySubsystem>())
			{
				if (!Dip->IsHostileFaction(AtkF, CityF))
				{
					return;
				}
			}
		}
	}

	// 射程外直接无效（与交战同规则：近战需相邻，远程由 AttackRange 控制）
	if (!Attacker->IsInAttackRange(City)) return;

	// 攻城结算（参考三国志14：城市有【城防耐久 Health】与【守军兵力 Troops】两条并行，
	// 任一归零即破城；守军每回合反击攻城部队）。用"攻防差值 + 城防保护守军"做出配合感：
	//
	//   1) 破城：攻方 BreakPower 削城防(Health)。城防头顶血条绑的就是它，必须实时掉、看着像被攻打。
	//   2) 攻城：攻方 AttackPower 削守军兵(Troops)，伤害被城防减伤系数打折——
	//      城防满→守军只掉少量；城防空→守军全额掉（城墙破后守军加速掉）。城墙在扛伤害，与守军有配合。
	//   3) 守军反击：守军用自身兵力反削攻方（攻方 Defense 减伤）。城市反击兵，不是单方面挨打。
	//   4) 城防或守军任一归零 → HandleDefeated 易主（见 AHexCity::CanBeCaptured）。

	// 1) 破城：打城防耐久。破墙速度跟守军挂钩——守军越多城墙越扛破
	//    （满守军→破墙只掉 40%，无守军→全额破）。与下方"城防保护守军"对称：互相扛。
	//    攻城被蓝图挂在【小回合】上反复结算，但这里要把伤害折算成【每大回合一次】的量，
	//    否则小回合数一乘，城防一回合就被清空。SubTurnCount = 一个大回合内的小回合数。
	const int32 SubTurnCount = [this]() -> int32
	{
		const UTurnSubsystem* TurnSys = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr;
		if (!TurnSys || TurnSys->SubTurnInterval <= 0.f || TurnSys->TurnInterval <= 0.f) return 1;
		return FMath::Max(1, FMath::FloorToInt(TurnSys->TurnInterval / TurnSys->SubTurnInterval));
	}();
	const float GarrisonRatio = FMath::Clamp(City->GetTroopsPercent(), 0.f, 1.f);
	const float BreakResist = FMath::Lerp(1.f, 0.4f, GarrisonRatio);
	const float BreakDmg = Attacker->GetBreakPower() * BreakResist / static_cast<float>(SubTurnCount);
	City->TakeDamageAmount(BreakDmg, Attacker);

	// 城防完整度 ∈ [0,1]：满则守军减伤高，空则守军裸奔。
	const float Integrity = FMath::Clamp(City->GetHealthPercent(), 0.f, 1.f);
	// 守军减伤系数：城防满→0.3（守军只掉 30%），城防空→1.0（守军掉满）。
	const float TroopDmgScale = FMath::Lerp(1.f, 0.3f, Integrity);

	// 2) 攻城：削守军用【比例伤害】(现成战棋做法)，受城防减伤保护。
	//    比例削 → 强者不秒弱者、双方按比例消耗有拉锯；不依赖攻方兵力线性放大。
	//    攻方软上限攻击力再归一化成一个削兵速率：攻方越强削得越快，但封顶不至于碾压。
	constexpr float SiegeRate = 0.18f; // 每大回合最多削守军 18%（城防空时）
	const float AtkNorm = FMath::Clamp(Attacker->GetAttackPower() / 200.f, 0.2f, 1.f); // 攻方攻击力归一化到 [0.2,1]
	const float SiegeDmg = static_cast<float>(City->GetTroops()) * SiegeRate * TroopDmgScale * AtkNorm / static_cast<float>(SubTurnCount);
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] ResolveSiege 攻城: 守军=%d 城防%%=%.2f AtkNorm=%.2f SubTurn=%d SiegeDmg=%.3f 守军现=%d"),
		*City->GetName(), City->GetTroops(), Integrity, AtkNorm, SubTurnCount, SiegeDmg, City->GetTroops());
	City->ModifyTroops(-SiegeDmg); // 浮点扣兵，小数累计；不再 RoundToInt 蒸发

	// 3) 守军反击攻方：守军也用比例反击(受自身兵力规模饱和)，攻方 Defense 按比例减伤。
	//    比例制 + 软上限，避免"守军多就秒攻方"的陡峭曲线。
	constexpr float CounterRate = 0.12f; // 每大回合最多反削攻方 12%
	if (!City->IsDead())
	{
		const float GarrisonNorm = FMath::Clamp(static_cast<float>(City->GetTroops()) / 2000.f, 0.2f, 1.f); // 守军规模饱和归一化
		const float DefReduce = FMath::Clamp(Attacker->GetDefense() / 100.f, 0.f, 0.8f); // 防御最多减 80% 反击
		const float Counter = static_cast<float>(Attacker->GetTroops()) * CounterRate * GarrisonNorm * (1.f - DefReduce) / static_cast<float>(SubTurnCount);
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] ResolveSiege 守军反击: 攻方=%s(兵%d) 守军%%=%.2f DefReduce=%.2f Counter=%.3f 攻方现=%d"),
			*City->GetName(), *Attacker->GetName(), Attacker->GetTroops(), GarrisonNorm, DefReduce, Counter, Attacker->GetTroops());
		Attacker->TakeDamageAmount(Counter, City); // Counter 浮点，TakeDamageAmount 内部 ModifyTroops 保留小数
	}
}

void UArmySubsystem::ResolveEnterCity(AHexSoldier* Unit, AHexCity* City)
{
	if (!Unit || !City) return;

	// 友军城池校验：仅己方阵营才能并入守军；否（敌城/中立）取消任务，不结算。
	// 注意：不能用 City->IsDefeated() 当闸门——它把"守军 Troops<=0 或城防 Health<=0"也判为败，
	// 导致空城/墙破的己方城无法补兵（EnterCity 反被拒）。进自己城补兵本就该允许（哪怕城空或墙破）。
	if (City->Info.OwnerFaction != Unit->Info.OwnerFaction)
	{
		Unit->ClearMission();
		return;
	}

	// 直接并入全军兵力（Amount 已移除，兵力一律从 Unit 取全部）
	const int32 Troops = Unit->GetTroops();
	if (Troops <= 0)
	{
		// 无兵可并：仅清任务即可
		Unit->ClearMission();
		return;
	}

	// 与城池守军系统对接：把部队兵力并入城池 Garrison。
	// ★ 重算容量：兵从下达任务到走到城门口要跨多个小回合，期间别的兵可能已并入，
	//   城池兵力（军队数量）是动态变化的——绝不能照旧"全并→溢出销毁"。
	//   只并入城池当前还能装下的部分，余下兵力保留为"城外驻军"继续存活，不蒸发、不销毁。
	const int32 Room = (City->MaxTroops > 0)
		? FMath::Max(0, City->MaxTroops - City->GetTroops())
		: Troops;
	if (Room <= 0)
	{
		// 城已满：不并入，兵留在城外当驻军协防。清掉任务，避免每小回合反复试图进城又失败。
		Unit->ClearMission();
		return;
	}
	const int32 Merge = FMath::Min(Troops, Room);
	City->Reinforce(Unit, Merge); // 仅并入装得下的部分，余兵留在 Unit

	// 任务完成：清任务。若已无余兵（全并进城）才"进入城池逻辑上消失"并销毁；
	// 若仍有余兵，则兵作为城外驻军存活（由玩家/AI 后续重新调度）。
	Unit->ClearMission();
	if (Unit->GetTroops() <= 0)
	{
		// 销毁前先通知蓝图单位即将消失（主动进城无 OnCityCaptured，故在此统一触发，便于动画起点关 UI）。
		Unit->OnUnitRemoved();
		Unit->ReleaseToPool();
	}
}

AHexCity* UArmySubsystem::FindNearestOwnCity(EHexFaction Faction, const FHexCoord& FromCoord) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}

	// 遍历全场 AHexCity，按阵营过滤后取 HexDistance 最小者（方案 B：单路径、不缓存）
	TArray<AActor*> CityActors;
	UGameplayStatics::GetAllActorsOfClass(World, AHexCity::StaticClass(), CityActors);

	AHexCity* Best = nullptr;
	float BestDist = TNumericLimits<float>::Max();
	for (AActor* Actor : CityActors)
	{
		if (AHexCity* City = Cast<AHexCity>(Actor))
		{
			if (City->Info.OwnerFaction != Faction)
			{
				continue; // 非本阵营城，跳过
			}
			const float D = static_cast<float>(UHexMathLibrary::HexDistance(FromCoord, City->GetHexCoord()));
			if (D < BestDist)
			{
				BestDist = D;
				Best = City;
			}
		}
	}
	return Best;
}
