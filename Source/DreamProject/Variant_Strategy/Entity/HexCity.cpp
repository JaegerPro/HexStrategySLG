// HexCity.cpp - 城池：资源产出（土地与人口）/ 建造 / 守军 / 出兵 / 易主

#include "HexCity.h"
#include "HexMapSubsystem.h"
#include "HexBuilding.h"   // AHexBuilding（建筑 spawn / 注册）
#include "BuildingSubsystem.h" // UBuildingSubsystem（取 FBuildableInfo）
#include "TurnSubsystem.h"     // 玩家命令书：TrySpendPlayerCommand / RefundPlayerCommand
#include "Components/MeshComponent.h" // GetComponents<UMeshComponent>（易主时遍历重涂建筑，取 Mesh 与 HexBuilding 一致）
#include "VariantStrategyLog.h"
#include "HexActionLogSubsystem.h" // 军队行动谱：造兵进谱
#include "HexOperationLog.h" // 操作谱（纯 debug）：出兵/征兵/易主
#include "HexCommand.h" // 指令谱（回放用）：指令基类 + 谱入口 HexCommandLog
#include "HexCommandIssueUnit.h" // 出兵这一种指令
#include "HexCommandConscript.h" // 征兵这一种指令
#include "MessageSubsystem.h" // 易主播报（玩家可见，事件发生处一行）
#include "FunctionLibrary/HexMathLibrary.h" // UHexMathLibrary::GetTilesInRange（破城扩散取范围格）

	AHexCity::AHexCity()
{
	// 注意：下面这几项经济数值只是**代码默认值**（配置表丢了也能跑）。
	// 实际生效值以 `Config/GameConfig.ini` 的 [AHexCity] 段为准（那里写了就覆盖这里）—— 改数值去改那张表。
	//
	// 守军初始为 0：编辑期蓝图在 Class Defaults 填 MaxTroops（守军上限）与初始 Troops，
	// 或由玩家下令 Conscript(花粮征兵) 填充。这里给城池一个默认守军上限，Troops 归零起步。
	MaxTroops = 2000;
	Troops = 0;

	// 城心保底（对齐文明6"城市中心自带产出"）：不占人口、不依赖建筑，保证新城能起步。
	// 粮 20：Civ6 城心给 2 粮（约 1 个公民的口粮）；本项目人口是它的十倍量级，故取 20
	// —— 够撑住早期，但养不活全城 ⇒ 必须种地（这正是要的玩法）。
	YieldPerTurn.FindOrAdd(EResourceType::Food) = 20;

	// 城心金 200：可每回合征兵 200（GoldPerTroop=1），也能攒钱建首座农田/市场。AI 经济与玩家征兵都依赖它。
	YieldPerTurn.FindOrAdd(EResourceType::Gold) = 200;

	// 初始库存：够立刻开建首座市场(500)与农田(200)，让 AI/经济开箱即用，不必等蓝图配置。
	// 蓝图若在 Class Defaults 里设了库存，会覆盖这里（CDO 优先级低于 BP 配置）。
	Stockpile.FindOrAdd(EResourceType::Gold) = 1000;
	Stockpile.FindOrAdd(EResourceType::Food) = 500;
	// 人口与钱粮共用同一容器（资源化）：初始人口 = 可上工的"人"。
	Stockpile.FindOrAdd(EResourceType::Population) = 100;

	// 城防耐久(Health)默认只有 100，相对攻城伤害太小，一两个大回合就被打空。
	// 调大到 1000，让破墙有拉锯空间（破墙约 40/大回合 → 约 25 回合破满墙，配合守军加固更耐打）。
	Runtime.MaxHealth = 1000.f;
	Runtime.Health = 1000.f;
}

void AHexCity::BeginPlay()
{
	Super::BeginPlay();
	// 注意：城池不再订阅 OnTurnAdvanced 做出兵 spawn。出兵改由蓝图在玩家下令时直接调 IssueUnit，
	// 兵 spawn 后由自身引擎（HexSoldier::OnTacticalStep）驱动，城池不干预。
	// 周边染色不在 BeginPlay 做——此时坐标还没被 MapSubsystem 回填（见 OnGridRegistered）。

	// 没手填显示名时给个可读默认名（配合 GetShortName 得到"城池(3,5)"）。
	// 否则显示名会回退到带 UAID 的实例名，日志/战报/头顶牌里城池名变成一长串乱码。
	// 手填了（如"洛阳"）则尊重不改。
	if (Info.DisplayName.IsEmpty())
	{
		Info.DisplayName = FText::FromString(TEXT("城池"));
	}
}

void AHexCity::SpreadTerritory()
{
	// 建城/init 与破城易主共用：把**本城地盘**染成本城阵营（数据层 Tile->OwnerFaction 与底色一起更新）。
	// 【2026-09-22 变更】地盘 = 本城**区域**（ClaimRegion 划的那一块）+ 额外的 CaptureSpreadRadius 圈（默认 0）。
	//   以前是"城周围半径 2"——那是区域诞生之前的做法，后果是"线画在区域边上、色只涂了 2 格"（域与色不对齐）。
	//   现在域与色同源：破城易主 = 整个区域换色，这也正是"区域给占领当单元"的意思。
	if (UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>())
	{
		// RegionId == 0（还没划区）时 GetTilesOfRegion 返回空，只剩额外半径 —— 不会误涂全图。
		TArray<FHexCoord> Raw = MapSys->GetTilesOfRegion(RegionId);
		if (CaptureSpreadRadius > 0)
		{
			Raw.Append(UHexMathLibrary::GetTilesInRange(GetHexCoord(), CaptureSpreadRadius));
		}

		// 【地块一致性 · 2026-09-24】先接管地上的别阵营设施（连同脚下格）—— 规则：**地的归属 = 地上的设施归属**。
		// 为什么必须做：地块易主（建城认领 / 破城易主）时如果只换色、把别人的房留下，
		//   就是"我的地块里站着别人的农田"（用户实测看到的那一幕）。原归属城会被立刻摘出名单（停产出）。
		// 破城易主时本城自己的建筑在上面那个循环里已经易帜过了，这里只会命中"别人的房 / 无主的前线塔"。
		const int32 TakenOver = MapSys->TakeOverStructuresInTiles(Raw, Info.OwnerFaction, this);
		if (TakenOver > 0)
		{
			UE_LOG(LogVariantStrategy, Log, TEXT("[领地] %s 接管地块内别阵营设施 %d 座（连脚下格一起归本城）"),
				*GetShortName(), TakenOver);
		}

		// 扩散前剔除"站着别阵营建筑/城池"的格 —— 判据**只有一个家**：
		// UHexMapSubsystem::FilterPaintableTiles（区域占领 OccupyRegionTiles 与行军涂色走同一个）。
		// 走到这里别阵营设施已经接管完了，所以本判据基本只是个兜底。
		const TArray<FHexCoord> Area = MapSys->FilterPaintableTiles(Raw, Info.OwnerFaction);

		// 走唯一改归属入口 SetTilesFaction（持久生效，无全图重算）。
		// 注：不为涂色单独写谱——颜色是显示，不属于"要演的动作"（见 HexAction.h 的语义约定）。
		MapSys->SetTilesFaction(Area, Info.OwnerFaction);

		// 打格数：领地范围整个换了一套算法，出问题时要能一眼看出"这次涂了多少格"（少了 = 区域没划上）。
		UE_LOG(LogVariantStrategy, Log, TEXT("[领地] %s 涂色：区域 %d + 额外半径 %d → %d 格"),
			*GetShortName(), RegionId, CaptureSpreadRadius, Area.Num());
	}
	else
	{
		UE_LOG(LogVariantStrategy, Error, TEXT("[City] SpreadTerritory: 找不到 HexMapSubsystem！"));
	}
}

void AHexCity::OnGridRegistered()
{
	// 顺序不能反：**先划区域，再涂色** —— 涂色现在是"按区域涂"，区域还没划就等于没地盘可涂。
	ClaimRegion();

	// 城登记完成、坐标已就位：把本城地盘（= 本城区域）染成自己阵营（建城/init 占周边，与破城一致）
	SpreadTerritory();
}

void AHexCity::ClaimRegion()
{
	UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
	if (!MapSys)
	{
		UE_LOG(LogVariantStrategy, Error, TEXT("[City] ClaimRegion: 找不到 HexMapSubsystem！"));
		return;
	}

	if (RegionId == 0)
	{
		RegionId = MapSys->AllocateRegionId();   // 区域 id 独立于城：申请一个，从此这块区域的编号与城无关
	}

	const TArray<FHexCoord> Raw = UHexMathLibrary::GetTilesInRange(GetHexCoord(), RegionRadius);
	const int32 Claimed = MapSys->ClaimRegionTiles(Raw, RegionId, /*AnchorCoord=*/GetHexCoord());

	// 为什么把结果打出来：区域靠"先到先得"，后建的城可能只圈到几个格甚至 0 格。
	// 这是**设计如此**（不是失败），但不打日志的话，看到的只会是"某块区域奇形怪状"。
	UE_LOG(LogVariantStrategy, Log, TEXT("[区域] %s 认领区域 %d：半径 %d 内圈到 %d 格（先到先得，水面与别人的区域跳过）"),
		*GetShortName(), RegionId, RegionRadius, Claimed);
}

void AHexCity::HandleDefeated(AHexEntity* Attacker)
{
	// 城池不死亡。参考三国志14：城防耐久(Health)与守军兵力(Troops)【任一归零即破城易主】。
	//   · 守军清空(Troops<=0)            → 兵尽城破，易主。
	//   · 城防归零(Runtime.Health<=0)     → 城墙破，亦算破城，城门洞开，易主（守军转为新主守军）。
	// 任一成立都走 CaptureCity 易主；bBreached 仅作表现标记（墙破但兵还在时供蓝图区分）。
	bBreached = (Runtime.Health <= 0.f);

	// 双保险：必须任一归零才易主（与覆写 IsDefeated / CanBeCaptured 一致）。
	if (Troops > 0 && Runtime.Health > 0.f)
	{
		return; // 城防守军都还在，尚未破城
	}

	// 破城：易主给攻击方。仅"士兵攻下"才易主——非士兵攻击无阵营来源，不触发。
	AHexSoldier* CapturingUnit = Cast<AHexSoldier>(Attacker);
	if (CapturingUnit)
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] HandleDefeated: 破城! 守军=%d 城防=%.0f/%.0f, 攻击方=%s(%d兵)"),
			*GetShortName(), GetTroops(), Runtime.Health, Runtime.MaxHealth,
			*CapturingUnit->GetShortName(), CapturingUnit->GetTroops());
		CaptureCity(CapturingUnit);
	}
}

void AHexCity::CaptureCity(AHexSoldier* CapturingUnit)
{
	if (!CapturingUnit)
	{
		return; // 守卫：无攻城士兵则无阵营来源，不臆造易主
	}

	// 双保险闸门：城防耐久(Health)或守军兵力(Troops)【任一归零】即破城，可占领易主（见 CanBeCaptured）。
	// 对齐三国志14"两条进度条消耗一个到0就算破城"。
	if (!CanBeCaptured())
	{
		CapturingUnit->ClearMission();
		return;
	}

	// 易主：新阵营直接从攻城士兵取（唯一真相来源），改 Info.OwnerFaction
	const EHexFaction OldFaction = Info.OwnerFaction;
	Info.OwnerFaction = CapturingUnit->Info.OwnerFaction;

	// 【操作谱】纯 debug：城池易主。
	// 这是排查"一大片格子突然变色"的关键锚点 —— 一城易主会让整片半径一次性翻色。
	HexOperationLog::RecordFrom(this, this, TEXT("城池易主"),
		FString::Printf(TEXT("%s 被 %s 攻占"), *GetShortName(), *CapturingUnit->GetShortName()));

	// 易主播报：就在"攻占发生"这一刻发一条（不靠事后扫世界猜）。玩家丢城比得城更要紧，单独措辞。
	if (UMessageSubsystem* Messages = GetWorld() ? GetWorld()->GetSubsystem<UMessageSubsystem>() : nullptr)
	{
		if (OldFaction == EHexFaction::Player)
		{
			Messages->PostMessage(FText::FromString(FString::Printf(TEXT("我方 %s 被 %s 攻占"),
					*GetDisplayName().ToString(), *Messages->GetFactionName(Info.OwnerFaction).ToString())),
				EHexMessageChannel::Battle, EHexMessageSeverity::Critical, Info.OwnerFaction);
		}
		else
		{
			Messages->PostMessage(FText::FromString(FString::Printf(TEXT("%s 占领了 %s"),
					*Messages->GetFactionName(Info.OwnerFaction).ToString(), *GetDisplayName().ToString())),
				EHexMessageChannel::Battle, EHexMessageSeverity::Warning, Info.OwnerFaction);
		}
	}

	// [易主同步-建筑] 城旗下建筑一并易帜（对齐三国志11：设施随城易主）。
	// 建筑自身持有 OwnerFaction（建造时继承建造者），不会随城自动变，这里逐个改阵营并重涂。
	// 军队造的无主建筑（OwnerCity == nullptr）不在 OwnedBuildings 里，天然不受影响。
	// 在建未完工的建筑同样接管，继续建到完工由新主人收割产出。
	for (AHexBuilding* B : OwnedBuildings)
	{
		if (!IsValid(B))
		{
			continue;
		}
		B->Info.OwnerFaction = Info.OwnerFaction;

		// 【2026-09-24 · 修错位】建筑易帜，**脚下格必须跟着易帜**：这格可能不在本城区域里
		//（城可以在别的城的区域里盖房 —— 能不能建看涂色、划地看区域，两者独立；实测农田#14：
		//  房在别人的区域 18 里，城易主后只重涂了区域 19 ⇒ 那格没人涂 ⇒ "建筑是8、格是7"）。
		// 先易帜再涂 ⇒ 涂色守门（FilterPaintableTiles 那条）不会误报。
		if (UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>())
		{
			MapSys->SetTileFaction(B->GetHexCoord(), Info.OwnerFaction);
		}
		// 重涂显示：一个家 = AHexBuilding::RefreshFactionTint（遍历自身所有 Mesh）。
		B->RefreshFactionTint();
	}

	// [占领扩散] 破城后**整个区域**的地块归属同步染成新阵营（与建城/init 共用 SpreadTerritory）。
	// 2026-09-22 改：以前是"城周围半径 2"，现在区域就是城的直辖地盘 —— 破城 = 整块地盘易主。
	SpreadTerritory();

	// 易主后城防**只回一部分**（见 CaptureHealthRestoreFraction 的说明）：
	// 旧规则"接手即满墙"+ "攻城兵整队并入"= 谁也推不动第二座城 ⇒ 拉锯（实测 T95~T150+ 仍 4~5 方混战）。
	// 残墙接手：赢的一方乘势再推，同时仍留墙（不放"墙破永久"那个漏洞）。
	Runtime.Health = Runtime.MaxHealth * FMath::Clamp(CaptureHealthRestoreFraction, 0.f, 1.f);

	// 攻下后进驻：**一部分**士兵兵力并入守军（走 AddGarrison→SetTroops，守军 UI 即时刷新），
	// 其余留在野战部队手里继续推进（见 CaptureGarrisonKeepFraction 的说明）。
	// OnCityCaptured 在"部队去向"之前触发，蓝图仍可拿到 CapturingUnit 引用播放入城/易帜表现。
	const int32 BeforeCapture = GetTroops();
	const int32 CapturerTroops = CapturingUnit->GetTroops();
	const float KeepFraction = FMath::Clamp(CaptureGarrisonKeepFraction, 0.f, 1.f);
	const int32 GarrisonContribution = FMath::Clamp(FMath::RoundToInt(CapturerTroops * KeepFraction), 0, CapturerTroops);
	const int32 TroopsLeftInField = CapturerTroops - GarrisonContribution;

	// 多势力下用枚举真实显示名（不再把非玩家一律叫"敌方"）
	const UEnum* FactionEnum = StaticEnum<EHexFaction>();
	const FString FactionName = FactionEnum
		? FactionEnum->GetDisplayValueAsText(Info.OwnerFaction).ToString()
		: TEXT("?");

	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] CaptureCity: 易主=%s, 守军变更 %d → %d (攻城兵=%d: 并入%d / 留野%d), 城防=%.0f/%.0f"),
		*GetShortName(),
		*FactionName,
		BeforeCapture,
		BeforeCapture + GarrisonContribution,
		CapturerTroops, GarrisonContribution, TroopsLeftInField,
		Runtime.Health, Runtime.MaxHealth);

	AddGarrison(GarrisonContribution);

	OnCityCaptured(CapturingUnit);

	if (TroopsLeftInField > 0)
	{
		// 【称霸感】主力留在场上：削到剩下的兵、清掉已完成的攻城任务，**不销毁** —— 它可以立刻去打下一座城。
		// 这条是"能不能乘胜追击"的唯一开关；关掉（CaptureGarrisonKeepFraction=1.0）就回到旧行为（整队入城消失）。
		CapturingUnit->SetTroops(TroopsLeftInField);
		CapturingUnit->ClearMission();   // 攻城任务已完成：清掉，免得它以为还要继续围这座城（下面交给 AI / 玩家重新下令）
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] 破城后 %s 留在野战继续推进：%d 兵（并入守军 %d）"),
			*GetShortName(), *CapturingUnit->GetShortName(), TroopsLeftInField, GarrisonContribution);
	}
	else
	{
		// 并入比例 1.0（旧行为）或兵力本来就少 ⇒ 整队入城，部队消失（与 EnterCity 一致，不留幽灵兵）。
		CapturingUnit->Destroy();
	}
}

// ========== 人口与土地 ==========
// 读（GetFarmlandCount/GetFoodPerTurn/GetGoldPerTurn/GetTurnsToGrow）；写收口在 ProduceResources → SettlePopulationFood。

int32 AHexCity::GetRegionTileCount() const
{
	// 本城区域格数：区域是划地时定的，不随归属翻色变（归属天天变，人口上限不能跟着抖）。
	// RegionId==0（还没划区）→ 按 1 格兜底：圈地失败 ≠ 人口归零，城还得能起步。
	if (RegionId <= 0)
	{
		return 1;
	}
	const UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
	return MapSys ? MapSys->GetTilesOfRegion(RegionId).Num() : 1;
}

int32 AHexCity::GetPopulationCap() const
{
	// 人口上限 = 土地（区域格数 × 每格容纳人口）。岗位不够的人就是"无业游民"：只吃粮、不产出。
	return GetRegionTileCount() * FMath::Max(0, Pop.PopPerTile);
}

int32 AHexCity::GetFarmlandCount() const
{
	// 可耕地 = 本城区域内【已完工】农田建筑数：按格查登记表，越境/在建的农田不算地。
	// RegionId==0（还没划区）→ 无地可耕，返回 0。
	if (RegionId <= 0)
	{
		return 0;
	}
	const UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
	if (!MapSys)
	{
		return 0;
	}

	int32 Count = 0;
	for (const FHexCoord& Coord : MapSys->GetTilesOfRegion(RegionId))
	{
		const AHexBuilding* B = Cast<AHexBuilding>(MapSys->GetEntityAt(Coord));
		if (B && B->BuildingType == EBuildingType::Farm && B->bCompleted)
		{
			++Count;
		}
	}
	return Count;
}

void AHexCity::AssignWorkersToBuildings()
{
	// 全局重排：先清空所有岗位，再按"农田优先"把人口塞进去 —— 不留上回合的残留分配。
	for (AHexBuilding* B : OwnedBuildings)
	{
		if (IsValid(B))
		{
			B->SetAssignedWorkers(0);
		}
	}

	int32 Remaining = FMath::Max(0, GetPopulation());
	// 两遍：先喂产粮建筑（先吃饱），再喂其余。遍历顺序 = OwnedBuildings 顺序（稳定、可复现）。
	for (int32 Pass = 0; Pass < 2 && Remaining > 0; ++Pass)
	{
		const bool bFoodPass = (Pass == 0);
		for (AHexBuilding* B : OwnedBuildings)
		{
			// 不产任何东西的建筑（箭塔/塔）不占人。
			if (!IsValid(B) || (B->FoodPerWorker == 0 && B->GoldPerWorker == 0))
			{
				continue;
			}
			if ((B->FoodPerWorker > 0) != bFoodPass)
			{
				continue;
			}
			const int32 Fill = FMath::Min(Remaining, B->GetFreeWorkSlots());
			if (Fill > 0)
			{
				B->SetAssignedWorkers(B->GetAssignedWorkers() + Fill);
				Remaining -= Fill;
			}
			if (Remaining <= 0)
			{
				break;
			}
		}
	}
}

int32 AHexCity::ComputeFoodYield() const
{
	// 粮 = Σ 建筑(在岗 × 每人产粮) + 城心保底（YieldPerTurn 里的粮）。
	int32 Yield = YieldPerTurn.FindRef(EResourceType::Food);
	for (const AHexBuilding* B : OwnedBuildings)
	{
		if (IsValid(B))
		{
			Yield += B->FoodPerWorker * B->GetAssignedWorkers();
		}
	}
	// 围城断粮（沿用旧规则）：被围则粮产减半，粮尽之后走饿死（人口/守军各自按比例减员）。
	if (Yield != 0 && IsBesieged())
	{
		Yield /= 2;
	}
	return Yield;
}

TArray<EHexSoldierType> AHexCity::GetRecruitableSoldierTypes() const
{
	// 纯转发：兵种知识的唯一家是 AHexSoldier（枚举 + [SoldierTypes] 表），城不复制一份。
	return AHexSoldier::GetRecruitableTypes();
}

int32 AHexCity::GetFoodPerTurn() const
{
	const int32 Eaten = GetPopulation() * Pop.FoodPerPop;
	// 军队维持费与 AHexGarrisonEntity::ConsumeUpkeep 同公式（Troops * FoodUpkeepPerTroop / 100），保证预览=实扣。
	const int32 Upkeep = (FMath::Max(0, GetTroops()) * FMath::Max(0, FoodUpkeepPerTroop)) / 100;
	return ComputeFoodYield() - Eaten - Upkeep;
}

int32 AHexCity::GetGoldPerTurn() const
{
	// 金 = 城心保底 + Σ 建筑(在岗 × 每人产金)。
	int32 Gold = YieldPerTurn.FindRef(EResourceType::Gold);
	for (const AHexBuilding* B : OwnedBuildings)
	{
		if (IsValid(B))
		{
			Gold += B->GoldPerWorker * B->GetAssignedWorkers();
		}
	}
	return Gold;
}

int32 AHexCity::GetTurnsToGrow() const
{
	if (GetPopulation() >= GetPopulationCap())
	{
		return 0; // 已到土地承载力，无需增长
	}
	const int32 NetFood = GetFoodPerTurn();
	if (NetFood <= 0)
	{
		return -1; // 净粮非正：当前产能下永远攒不够，不增长
	}
	// 还差多少净粮攒满一级；已攒够则由下次结算即刻 +1（返回 1）。
	const int32 Remaining = Pop.FoodToGrowPerPop - FoodGrowthProgress;
	if (Remaining <= 0)
	{
		return 1;
	}
	return FMath::CeilToInt(static_cast<float>(Remaining) / static_cast<float>(NetFood));
}

int32 AHexCity::SettlePopulationFood(int32 GrossFoodYield)
{
	// 土地是硬上限：超编人口留不住（没地住的人迁走）—— 直接收敛到承载力，不引入"外流速率"这种多余旋钮。
	// 先收敛再算吃粮/涨人，后面的口粮与增长都在"土地养得起的人数"之内，不会被超编人口拖垮。
	const int32 Cap = GetPopulationCap();
	if (const int32 Over = GetPopulation() - Cap; Over > 0)
	{
		AddResource(EResourceType::Population, -Over);
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] 超编人口迁出 %d → %d（土地承载力 %d）"),
			*GetShortName(), Over, GetPopulation(), Cap);
	}

	// 人口吃粮：军队维持费已在 ConsumeUpkeep 先扣，这里从剩粮里吃（吃不满即缺粮）。
	const int32 Need = FMath::Max(0, GetPopulation() * Pop.FoodPerPop);
	const int32 Paid = FMath::Min(Need, GetResource(EResourceType::Food));
	if (Paid > 0)
	{
		SpendResource(EResourceType::Food, Paid);
	}
	// 净粮（账面）：产粮 − 人口吃 − 军队维持费。军队那笔已由 ConsumeUpkeep 代扣，这里只用于决定成长。
	const int32 ArmUpkeep = (FMath::Max(0, GetTroops()) * FMath::Max(0, FoodUpkeepPerTroop)) / 100;
	const int32 Net = GrossFoodYield - Need - ArmUpkeep;

	const int32 Shortfall = Need - Paid;
	if (Shortfall > 0)
	{
		// 无粮 → 按比例饿死人口：部分缺粮按"缺口/应吃"比例，完全断粮按 FamineStarveRate（与守军同一套口径）。
		const int32 Before = GetPopulation();
		const int32 Starve = (Paid > 0)
			? FMath::RoundToInt(static_cast<float>(Before) * static_cast<float>(Shortfall) / static_cast<float>(FMath::Max(1, Need)))
			: FMath::RoundToInt(static_cast<float>(Before) * FamineStarveRate);
		const int32 Actual = FMath::Clamp(Starve, 0, Before);
		if (Actual > 0)
		{
			AddResource(EResourceType::Population, -Actual);   // 人口是资源：与扣金/扣粮同一套接口
			FoodGrowthProgress = 0;   // 饿死即清零成长进度（饥荒不白攒）
			UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] 粮荒饿死人口 %d：%d → %d（缺粮 %d/%d）"),
				*GetShortName(), Actual, Before, GetPopulation(), Shortfall, Need);
		}
		return Net;
	}

	// 吃饱：净粮累积 → 够一级则人口 +1（封顶 = 土地承载力）。
	if (GetPopulation() >= Cap)
	{
		FoodGrowthProgress = 0;   // 到土地上限后进度无意义
		return Net;
	}
	if (Net <= 0)
	{
		return Net;   // 净粮非正：不增长（本回合吃得饱，故也不饿死）
	}

	FoodGrowthProgress += Net;
	int32 NewPop = GetPopulation();
	while (FoodGrowthProgress >= Pop.FoodToGrowPerPop && NewPop < Cap)
	{
		++NewPop;
		FoodGrowthProgress -= Pop.FoodToGrowPerPop;
	}
	const int32 Grown = NewPop - GetPopulation();
	if (Grown > 0)
	{
		AddResource(EResourceType::Population, Grown);   // 人口是资源：与加金/加粮同一套接口
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] 人口增长 +%d → %d（净粮 %+d/回合，土地承载力 %d）"),
			*GetShortName(), Grown, GetPopulation(), Net, Cap);
	}
	if (GetPopulation() >= Cap)
	{
		FoodGrowthProgress = 0;
	}
	return Net;
}

// ========== 资源 ==========

void AHexCity::ProduceResources()
{
	// 人口上限 = 土地承载力（区域格数 × 每格容纳人口）：先刷新只读镜像，让"直接读字段"的 UI 与本城同源。
	Pop.MaxPopulation = GetPopulationCap();

	// 【建筑与人口 · 产出】先把人口分配到建筑岗位（农田优先），产出以"在岗人数"为准：
	//   建筑给"岗位 + 每岗位产出"，没人上工就空转；没建筑就只有城心保底。
	AssignWorkersToBuildings();

	// 粮：Σ 建筑在岗产粮 + 城心保底（含围城减半）。
	const int32 GrossFood = ComputeFoodYield();
	if (GrossFood != 0)
	{
		AddResource(EResourceType::Food, GrossFood);
	}

	// 城心保底裸产出（YieldPerTurn；粮已在上面算过，跳过避免重复）——不占人口、不受围城影响。
	for (const TPair<EResourceType, int32>& Pair : YieldPerTurn)
	{
		if (Pair.Value != 0 && Pair.Key != EResourceType::Food)
		{
			AddResource(Pair.Key, Pair.Value);
		}
	}

	// 建筑在岗产金（在建 / 无人上工为 0）。
	for (AHexBuilding* B : OwnedBuildings)
	{
		if (!IsValid(B))
		{
			continue;
		}
		const int32 Gold = B->GoldPerWorker * B->GetAssignedWorkers();
		if (Gold != 0)
		{
			AddResource(EResourceType::Gold, Gold);
		}
	}

	// 城池每回合结算：守军吃粮（ConsumeUpkeep）→ 人口吃粮/增长或饿死（SettlePopulationFood）。
	// 次序即"断粮时军队先吃、人口后吃"。蓝图只需调 ProduceResources 即可完整结算，不必再单独调 ConsumeUpkeep。
	ConsumeUpkeep();
	const int32 NetFood = SettlePopulationFood(GrossFood);

	// 【经济总账】每城每回合一行，可 grep：粮从哪来、还剩多少，一眼对出来（没有这行，调经济就是盲调）。
	UE_LOG(LogVariantStrategy, Log, TEXT("[经济] %s 产粮 %d 人口 %d/%d（区域 %d 格） 净粮 %+d 成长 %d/%d 结算后库存 粮 %d 金 %d"),
		*GetShortName(), GrossFood, GetPopulation(), GetPopulationCap(), GetRegionTileCount(),
		NetFood, FoodGrowthProgress, Pop.FoodToGrowPerPop,
		GetResource(EResourceType::Food), GetResource(EResourceType::Gold));
}

// ========== 建筑 ==========

void AHexCity::RegisterBuilding(AHexBuilding* Building)
{
	if (Building && !OwnedBuildings.Contains(Building))
	{
		OwnedBuildings.Add(Building);
	}
}

void AHexCity::UnregisterBuilding(AHexBuilding* Building)
{
	// 只摘出名单：不停产出之外什么都不做（不销毁、不碰阵营）。
	// 与 RemoveBuilding（拆除=销毁）分开，因为"设施随地块易主"要的是"换主人"，不是"拆掉"。
	OwnedBuildings.Remove(Building);
}

AHexBuilding* AHexCity::BuildBuilding(EBuildingType Type, const FHexCoord& AtCoord)
{
	// 建造动作已收口到 UBuildingSubsystem::ExecuteBuild（城与士兵共用同一入口）。
	// 此处保留薄壳仅为了兼容现有蓝图调用位置；后续清理蓝图时可直接改为调 BuildingSubsystem->ExecuteBuild。
	UBuildingSubsystem* BuildingSys = GetWorld()->GetSubsystem<UBuildingSubsystem>();
	if (!BuildingSys)
	{
		return nullptr;
	}

	// 玩家命令书闸门：玩家建造扣 1 本；先扣，若 ExecuteBuild 失败(钱粮不足/落点非法)再退回，避免浪费指令。
	bool bSpentBook = false;
	if (Info.OwnerFaction == EHexFaction::Player)
	{
		if (UTurnSubsystem* TS = GetWorld()->GetSubsystem<UTurnSubsystem>())
		{
			if (!TS->TryChargePlayerCommand(TEXT("BuildBuilding")))
			{
				return nullptr; // 命令书耗尽，拒绝建造
			}
			bSpentBook = true;
		}
	}

	AHexBuilding* Result = BuildingSys->ExecuteBuild(Type, AtCoord, this, this);
	if (bSpentBook && Result == nullptr)
	{
		// 建造未成功，退回刚才扣的书（玩家指令不浪费）
		if (UTurnSubsystem* TS = GetWorld()->GetSubsystem<UTurnSubsystem>())
		{
			TS->RefundPlayerCommand(TEXT("BuildBuilding:失败回滚"));
		}
	}
	return Result;
	}

void AHexCity::ProcessBuildings()
{
	// 建造进度推进已统一收口到 TurnSubsystem::AdvanceTurn -> HexMapSubsystem::AdvanceAllBuildings，
	// 对登记表内【所有】建筑（含本城名下与军队造的无主建筑）统一 AdvanceBuild()。
	// 此处不再遍历 OwnedBuildings 重复推进，否则会与统一调度双扣（每回合 -2）。
	// 本函数保留壳仅为了兼容蓝图调用位置；如需在蓝图里对建筑做额外每回合处理可在此扩展。
}

void AHexCity::RemoveBuilding(AHexBuilding* Building)
{
	if (!Building)
	{
		return;
	}
	const int32 Idx = OwnedBuildings.IndexOfByKey(Building);
	if (Idx == INDEX_NONE)
	{
		return; // 不归本城，忽略
	}
	OwnedBuildings.RemoveAt(Idx);   // 【2026-09-18】原此处的 OnBuildingDemolished() 钩子已删（0 命中）
	Building->Destroy(); // 真 entity，直接销毁即清除（产出自动停止）
}

// ========== 守军 ==========
// 增/减守军走基类 AddGarrison / SpendGarrison；写入统一收口到基类 SetTroops。

int32 AHexCity::OrderConscript(int32 Amount)
{
	if (Amount <= 0)
	{
		return 0;
	}

	// 本回合剩余可下单额度（ConscriptPerTurn<=0 不限制；PendingConscript 已占用的额度不重复扣）
	const int32 QuotaLeft = (ConscriptPerTurn > 0)
		? FMath::Max(0, ConscriptPerTurn - PendingConscript)
		: Amount;
	if (QuotaLeft <= 0)
	{
		return 0; // 本回合征兵额度已用尽
	}

	// 容量约束：剩余可补量（封顶 MaxTroops）
	const int32 Room = (MaxTroops > 0) ? FMath::Max(0, MaxTroops - GetTroops()) : Amount;
	if (Room <= 0)
	{
		return 0; // 守军已满
	}

	// 资金约束：对标三国志14——征兵花资金（粮只做养兵维持费）。本城资金最多能撑多少兵。
	const int32 Gold = GetResource(EResourceType::Gold);
	const int32 ByGold = (GoldPerTroop > 0) ? Gold / GoldPerTroop : Amount;
	if (ByGold <= 0)
	{
		return 0; // 金尽不征
	}

	// 兵源约束：兵来自人口 —— 抽丁抽到"只剩 1 人"为止（抽空 = 城死，所以留 1）。
	const int32 TroopRatio = FMath::Max(0, TroopsPerCitizen);
	const int32 ByPopulation = FMath::Max(0, GetPopulation() - 1) * TroopRatio;
	if (ByPopulation <= 0)
	{
		// 玩家要能知道"为什么征不了"（AI 不刷屏）——这里以前静默返回 0，只能靠猜。
		if (Info.OwnerFaction == EHexFaction::Player)
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] 征兵接不了单：无人可抽（人口 %d × 每人口 %d 兵）"),
				*GetShortName(), GetPopulation(), TroopRatio);
		}
		return 0; // 无人可抽
	}

	// 玩家命令书闸门：玩家征兵也是一次下令，扣 1 本；无书拒绝（不扣金、不入队）。
	if (Info.OwnerFaction == EHexFaction::Player)
	{
		if (UTurnSubsystem* TS = GetWorld()->GetSubsystem<UTurnSubsystem>())
		{
			if (!TS->TryChargePlayerCommand(TEXT("OrderConscript")))
			{
				return 0;
			}
		}
	}

	// 实际接单量 = 玩家意愿 ∩ 本回合额度 ∩ 容量 ∩ 资金 ∩ 人口，五者取最小
	const int32 Accept = FMath::Min(Amount, FMath::Min(QuotaLeft, FMath::Min(Room, FMath::Min(ByGold, ByPopulation))));
	const int32 Cost = Accept * GoldPerTroop;
	const int32 PopCost = (TroopRatio > 0) ? FMath::DivideAndRoundUp(Accept, TroopRatio) : 0;

	// 两笔一起扣：金（征兵花金）+ 人口（抽丁）。任一失败就整体放弃，已扣的退回去。
	if (!SpendResource(EResourceType::Gold, Cost))
	{
		return 0;
	}
	if (PopCost > 0 && !SpendResource(EResourceType::Population, PopCost))
	{
		AddResource(EResourceType::Gold, Cost);   // 退回金，不入队
		return 0;
	}

	PendingConscript += Accept;

	// 【操作谱】纯 debug：征兵下单（兵力下个大回合才落进守军池，见 ProcessPendingConscript）。
	// 这个入口原来【完全不写任何谱】—— 排查"守军怎么突然涨了"时是盲区。
	HexOperationLog::RecordFrom(this, this, TEXT("征兵"),
		FString::Printf(TEXT("%s 征兵%d（扣金%d 抽丁%d）"), *GetShortName(), Accept, Cost, PopCost));

	// 【指令谱】征兵是玩家/AI 的指令：回放要重演"哪座城、征多少"。
	// 记的是【实际接单量 Accept】（玩家要 100 但额度只给 30 时，重放要的是 30 —— 记意愿会重演出没发生的事）。
	{
		UHexCommandConscript* Cmd = HexCommandLog::Make<UHexCommandConscript>(this);
		Cmd->Amount = Accept;
		Cmd->CostGold = Cost;   // 只记金：抽丁人口由 Accept × TroopsPerCitizen 推得，回放会自动重算，不必另记
		Cmd->Detail = FString::Printf(TEXT("征兵%d（扣金%d 抽丁%d）"), Accept, Cost, PopCost);
		HexCommandLog::Record(this, Cmd);
	}

	return Accept;
}

bool AHexCity::IsBesieged() const
{
	// 总开关关着 = 原行为：不做任何封锁（查询也直接返回 false，调用方无需各自判断）。
	if (!bEnableSiegeBlockade)
	{
		return false;
	}

	// 唯一判据：城心 BesiegeRadius 格内有没有"与我实际交战"的敌军 —— 判定走 HexMapSubsystem 注入的敌对函数，
	// 所以结盟/中立不算（与自动索敌同一口径，不另立一套"敌人"定义）。
	const UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
	return MapSys && MapSys->FindHostileSoldiersInRange(GetHexCoord(), Info.OwnerFaction, BesiegeRadius).Num() > 0;
}

int32 AHexCity::ProcessPendingConscript()
{
	if (PendingConscript <= 0)
	{
		return 0;
	}

	// 【称霸感 · 2026-09-24】被围 ⇒ **补兵停摆**（下单的兵先扣着，等解围再落进守军）。
	// 这一条是"能不能破城"的关键：不封，守军每回合补的比攻城削的还多（见 BesiegeRadius 的算术说明）。
	// 保留 Pending 而不清空：围城只是"暂时补不进来"，解围后照常到账（不做"围一下白扣"的恶政）。
	if (IsBesieged())
	{
		if (!bWasBesiegedLastTurn)
		{
			bWasBesiegedLastTurn = true;
			UE_LOG(LogVariantStrategy, Log, TEXT("[%s] 遭围：补兵停摆（%d 兵滞留在征兵队列，解围后到账）"),
				*GetShortName(), PendingConscript);
		}
		return 0;
	}
	if (bWasBesiegedLastTurn)
	{
		bWasBesiegedLastTurn = false;
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] 解围：补兵恢复"), *GetShortName());
	}

	// 落进守军池时再受 MaxTroops 封顶（下单时的 Room 到下回合可能被出兵/易主改变，故这里重算）
	const int32 Room = (MaxTroops > 0) ? FMath::Max(0, MaxTroops - GetTroops()) : PendingConscript;
	const int32 Actual = FMath::Min(PendingConscript, Room);

	PendingConscript -= Actual;
	if (Actual > 0)
	{
		const int32 Before = GetTroops();
		AddGarrison(Actual);
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] 征兵到账 +%d: %d → %d"),
			*GetShortName(), Actual, Before, GetTroops());
	}
	return Actual;
}

bool AHexCity::CanConscript(int32 Amount) const
{
	// 守军未满 且 金够 且 人口够（兵源） 且 本回合还有可下单额度（Amount<=0 时按"至少能补1个"估算）
	const int32 Room = (MaxTroops > 0) ? FMath::Max(0, MaxTroops - GetTroops()) : MAX_int32;
	if (Room <= 0)
	{
		return false;
	}
	const int32 QuotaLeft = (ConscriptPerTurn > 0)
		? FMath::Max(0, ConscriptPerTurn - PendingConscript)
		: MAX_int32;
	if (QuotaLeft <= 0)
	{
		return false;
	}
	const int32 Want = (Amount > 0) ? Amount : 1;
	const int32 Gold = GetResource(EResourceType::Gold);
	const int32 ByGold = (GoldPerTroop > 0) ? Gold / GoldPerTroop : 0;
	// 兵源：抽丁要留 1 人（人口 - 1 个脑袋能换多少兵）
	const int32 ByPopulation = FMath::Max(0, GetPopulation() - 1) * FMath::Max(0, TroopsPerCitizen);
	const int32 Wanted = FMath::Min3(Room, QuotaLeft, Want);
	return Wanted <= ByGold && Wanted <= ByPopulation;
}

int32 AHexCity::GetMaxConscript() const
{
	// 与 OrderConscript 内部算法一致：本回合剩余额度 ∩ 剩余容量 ∩ 资金 ∩ 人口（兵源），四者取最小
	const int32 Room = (MaxTroops > 0) ? FMath::Max(0, MaxTroops - GetTroops()) : MAX_int32;
	if (Room <= 0)
	{
		return 0; // 守军已满
	}
	const int32 QuotaLeft = (ConscriptPerTurn > 0)
		? FMath::Max(0, ConscriptPerTurn - PendingConscript)
		: MAX_int32;
	if (QuotaLeft <= 0)
	{
		return 0; // 本回合额度已用尽
	}
	const int32 Gold = GetResource(EResourceType::Gold);
	const int32 ByGold = (GoldPerTroop > 0) ? Gold / GoldPerTroop : 0;
	// 兵源：抽丁要留 1 人
	const int32 ByPopulation = FMath::Max(0, GetPopulation() - 1) * FMath::Max(0, TroopsPerCitizen);
	return FMath::Max(0, FMath::Min(Room, FMath::Min(QuotaLeft, FMath::Min(ByGold, ByPopulation))));
}

// ========== 出兵 ==========

bool AHexCity::CanRecruit(int32 Amount, int32 FoodToSpend, int32 GoldToSpend) const
{
	if (Amount <= 0)
	{
		return false;
	}
	// 兵力从守军池划拨，故看守军够不够
	if (GetTroops() < Amount)
	{
		return false;
	}
	// 出兵消耗由调用方显式传入的粮/金支付：库存必须付得起
	if (FoodToSpend > GetResource(EResourceType::Food))
	{
		return false;
	}
	if (GoldToSpend > GetResource(EResourceType::Gold))
	{
		return false;
	}
	return true;
}

AHexSoldier* AHexCity::IssueUnit(int32 Amount, int32 FoodToSpend, int32 GoldToSpend, EHexSoldierType Type)
{
	// 校验：数量合法 + 守军够拨 + 粮/金库存付得起传入消耗（CanRecruit 已含全部校验）
	if (!CanRecruit(Amount, FoodToSpend, GoldToSpend))
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] IssueUnit 被拒：Amount=%d 守军=%d 粮=%d需%d 金=%d需%d"),
			*GetShortName(), Amount, GetTroops(),
			GetResource(EResourceType::Food), FoodToSpend,
			GetResource(EResourceType::Gold), GoldToSpend);
		return nullptr;
		}

		// 注：玩家出兵不再单独扣命令书——出兵 + 随后首次“下移动/攻击令”合并为一次部署(共 1 本)，
		// 由 SetMission(从 Idle 首次下达真实指令) 扣这 1 本，避免“一个动作扣两本”。
		// 敌方(HexAI)出兵走同一函数，不受玩家命令书约束。

		// 预扣守军（失败不 spawn，不扣兵力）
		const int32 BeforeIssue = GetTroops();
	if (!SpendGarrison(Amount))
	{
		return nullptr;
	}

	// 扣出兵钱粮（从城池库存扣除，库存不足时退回守军）
	const int32 FoodNeed = FMath::Max(0, FoodToSpend);
	const int32 GoldNeed = FMath::Max(0, GoldToSpend);
	if ((FoodNeed > 0 && !SpendResource(EResourceType::Food, FoodNeed)) ||
		(GoldNeed > 0 && !SpendResource(EResourceType::Gold, GoldNeed)))
	{
		AddGarrison(Amount); // 钱粮不足（并发下被抢先）：退回守军，返空
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] IssueUnit 扣钱粮失败，已退回守军 %d"), *GetShortName(), Amount);
		return nullptr;
	}

	// 找城外相邻空格落点（一格一 entity 规则：不能在城本格再 spawn 一支军队）
	UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>();
	if (!MapSys)
	{
		// 地图缺失：退回预扣兵力与钱粮，返空
		if (FoodNeed > 0) AddResource(EResourceType::Food, FoodNeed);
		if (GoldNeed > 0) AddResource(EResourceType::Gold, GoldNeed);
		AddGarrison(Amount);
		return nullptr;
	}

	FHexCoord SpawnAt;
	if (!MapSys->GetFreeAdjacentCoord(GetHexCoord(), SpawnAt))
	{
		// 城外无空格（被挤满）：退回预扣兵力与钱粮，返空
		if (FoodNeed > 0) AddResource(EResourceType::Food, FoodNeed);
		if (GoldNeed > 0) AddResource(EResourceType::Gold, GoldNeed);
		AddGarrison(Amount);
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] IssueUnit 失败：城外无相邻空格"), *GetShortName());
		return nullptr;
	}

	// 出兵兵种解析（优先级）：[SoldierTypes] 表配了该兵种 → 用它；
	// 表里没配 → 本城 DefaultSoldierClass；再没有 → C++ 基类 AHexSoldier。
	// 后两档合起来就是"以前的行为"，所以旧调用点（不传 Type）语义不变。
	TSubclassOf<AHexSoldier> SoldierClass = AHexSoldier::ClassOfType(Type);
	if (!SoldierClass)
	{
		SoldierClass = DefaultSoldierClass;
	}
	if (!SoldierClass)
	{
		SoldierClass = AHexSoldier::StaticClass();
	}

	// spawn 一支普通兵，填兵力，Idle 待命
	FHexEntityInfo SpawnInfo;
	SpawnInfo.EntityType = EHexContentType::Soldier;
	SpawnInfo.OwnerFaction = Info.OwnerFaction;
	// 真实出兵量经 InitialTroops 传入：AHexGarrisonEntity::Init 会在 BeginPlay 前落地，
	// 视觉组件由此按"初始人数"建小兵，而不是先用类默认 Troops(1000) 拉满。
	SpawnInfo.InitialTroops = Amount;

	AHexEntity* Spawned = MapSys->SpawnEntity(SoldierClass, SpawnAt, SpawnInfo);
	if (AHexSoldier* Soldier = Cast<AHexSoldier>(Spawned))
	{
		// 兵的兵力上限 = 本次出兵量（强制覆盖兵种 Class Defaults 里的 MaxTroops）。
		// 士兵在战场上不会增员（增员是进城并入城池，见 ArmySubsystem::ResolveEnterCity），
		// 故"上限"应等于实际出兵兵力，而非兵种默认硬上限：否则 GetTroopsPercent()（兵条 /
		// ShouldRetreat 撤退百分比都读它）会以硬上限为分母，导致未满编出兵时兵条偏低、
		// 甚至一出生就跌破 RetreatTroopRatio 阈值而立刻回撤。
		Soldier->MaxTroops = Amount;
		// 统一走基类 SetTroops（封顶 + 广播 OnTroopsChanged，兵条即时刷新）
		Soldier->SetTroops(Amount);
		// 兵随军携带本次出兵扣下的粮/金（行军期间自带，进城时由 Reinforce 按比例交回城池）。
		// 形成闭环：出兵扣城池 → 兵携带 → 进城交回城池。
		if (FoodNeed > 0) Soldier->AddResource(EResourceType::Food, FoodNeed);
		if (GoldNeed > 0) Soldier->AddResource(EResourceType::Gold, GoldNeed);
		// 不 SetMission：兵 Idle 停在城外，等玩家选中它下令（复用现有军队点击/SetMission 流程）
		// 造兵进谱：主体=新兵（表现层据此演"我从城里出来"），起于出兵城所在格、目标=出兵城，
		// Note 记兵力与来源。这样"某支兵哪来的、哪个阵营、哪座城、哪一格出的"全在一条谱上，
		// 不用去别处翻 log——这正是之前"兵凭空出现在我家却查不到源头"的根因（谱里没有造兵记录）。
		if (UHexActionLogSubsystem* LogSys = GetWorld()->GetSubsystem<UHexActionLogSubsystem>())
		{
			LogSys->AppendEvent(EHexActionType::Spawn, Soldier, GetHexCoord(), this,
				FString::Printf(TEXT("由 %s 出兵, 兵力=%d"), *GetShortName(), Amount));
		}

		// 【操作谱】纯 debug：出兵。IssueUnit 是唯一收口（玩家点出兵 / AI 决策都走它）。
		HexOperationLog::RecordFrom(this, this, TEXT("出兵"),
			FString::Printf(TEXT("%s 出%d兵 -> (%d,%d)"), *GetShortName(), Amount, SpawnAt.Q, SpawnAt.R));

		// 【指令谱】出兵：回放要重演"哪座城、出多少兵、落在哪一格"。
		// 主体记【城】（它才是执行这条指令的人，IssueUnit 是城的方法）；新兵与落点分别进 TargetName / TargetCoord。
		{
			UHexCommandIssueUnit* Cmd = HexCommandLog::Make<UHexCommandIssueUnit>(this);
			Cmd->Amount = Amount;
			// 粮、金**都要记**：它们是调用方传入的出征消耗（城市照章扣），回放要原样喂回去。
			Cmd->CostFood = FoodNeed;
			Cmd->CostGold = GoldNeed;
			Cmd->SpawnAt = SpawnAt;
			Cmd->SoldierName = Soldier ? Soldier->GetShortName() : FString();
			// 【2026-10-15】兵种也要记：只喂回"数量 + 钱粮"的话，回放会按**城的默认兵种**重演，
			// 一旦调用方按次指定了兵种（远程兵），重演出的就是另一局 —— 回放保真没了。
			// 记**类型短名**而不是类路径：改名 / 挪目录不作废旧谱。
			Cmd->SoldierType = HexCommandLog::EnumName(Type);
			Cmd->Detail = FString::Printf(TEXT("%s 出%d兵 -> (%d,%d) 粮%d金%d"),
				*GetShortName(), Amount, SpawnAt.Q, SpawnAt.R, FoodNeed, GoldNeed);
			HexCommandLog::Record(this, Cmd);
		}

		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] IssueUnit 成功：出%d兵, 守军 %d→%d, 扣粮%d金%d"),
			*GetShortName(), Amount, BeforeIssue, GetTroops(), FoodNeed, GoldNeed);
		return Soldier;
	}

	// spawn 失败兜底退回（兵力 + 钱粮）
	if (FoodNeed > 0) AddResource(EResourceType::Food, FoodNeed);
	if (GoldNeed > 0) AddResource(EResourceType::Gold, GoldNeed);
	AddGarrison(Amount);
	return nullptr;
}

void AHexCity::CancelUnit(AHexSoldier* Unit)
{
	if (!Unit)
	{
		return;
	}
	// 只处理本城阵营的预备队，避免误撤敌方/友方其他部队
	if (Unit->Info.OwnerFaction != Info.OwnerFaction)
	{
		return;
	}

	// 退回兵力到守军池（兵从没真正"造出来"前只是预拨，退回更合理）
	const int32 BeforeCancel = GetTroops();
	AddGarrison(Unit->GetTroops());
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] CancelUnit: +%d, 守军 %d→%d"),
		*GetShortName(), Unit->GetTroops(), BeforeCancel, GetTroops());

	// 兵携带的钱粮一并回收入库（销毁前把 Stockpile 交回城池，避免撤兵丢钱粮）
	for (const TPair<EResourceType, int32>& Pair : Unit->GetStockpile())
	{
		if (Pair.Value > 0)
		{
			AddResource(Pair.Key, Pair.Value);
		}
	}

	// 真 entity，直接销毁即清除（无地图残留占用）
	Unit->Destroy();
}

void AHexCity::Reinforce(AHexSoldier* Unit, int32 Amount)
{
	if (!Unit)
	{
		return;
	}
	// 该部队归属本城才收（阵营一致），避免把敌兵补进自家城
	if (Unit->Info.OwnerFaction != Info.OwnerFaction)
	{
		return;
	}

	// 全还（解散）或还 Amount 个
	const int32 ReturnAmount = (Amount <= 0) ? Unit->GetTroops() : FMath::Min(Amount, Unit->GetTroops());
	if (ReturnAmount <= 0)
	{
		return;
	}

	// 进城随军钱粮入库：按"还回兵力占士兵总兵力"的比例，把士兵携带的粮/金转移给城池。
	// （士兵=行军部队，自带的钱粮进城即上交入库；部分补员则按比例交，剩余留部队继续携带）
	const int32 TotalTroops = FMath::Max(1, Unit->GetTroops());
	const float Ratio = static_cast<float>(ReturnAmount) / static_cast<float>(TotalTroops);
	for (const TPair<EResourceType, int32>& Pair : Unit->GetStockpile())
	{
		const int32 Carry = Pair.Value;
		if (Carry <= 0)
		{
			continue;
		}
		const int32 Deposit = static_cast<int32>(FMath::RoundToFloat(Carry * Ratio));
		if (Deposit > 0)
		{
			// 从士兵扣、加给城池（GetResource/AddResource 均已封底 0，不会出负数）
			Unit->SpendResource(Pair.Key, Deposit);
			AddResource(Pair.Key, Deposit);
			// 【2026-09-18】原 OnResourceProduced(Pair.Key, Deposit) 钩子已删（0 命中）
		}
	}

	Unit->SetTroops(Unit->GetTroops() - ReturnAmount);
	const int32 BeforeReinf = GetTroops();
	AddGarrison(ReturnAmount);
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] Reinforce +%d (来自%s): 守军 %d→%d"),
		*GetShortName(), ReturnAmount, *Unit->GetShortName(), BeforeReinf, GetTroops());
}

