// HexCity.cpp

#include "HexCity.h"
#include "HexMapSubsystem.h"
#include "HexBuilding.h"   // AHexBuilding（建筑 spawn / 注册）
#include "BuildingSubsystem.h" // UBuildingSubsystem（取 FBuildableInfo）
#include "TurnSubsystem.h"     // 玩家命令书：TrySpendPlayerCommand / RefundPlayerCommand
#include "Components/MeshComponent.h" // GetComponents<UMeshComponent>（易主时遍历重涂建筑，取 Mesh 与 HexBuilding 一致）
#include "VariantStrategyLog.h"
#include "FunctionLibrary/HexMathLibrary.h" // UHexMathLibrary::GetTilesInRange（破城扩散取范围格）

	AHexCity::AHexCity()
{
	// 守军初始为 0：编辑期蓝图在 Class Defaults 填 MaxTroops（守军上限）与初始 Troops，
	// 或由玩家下令 Conscript(花粮征兵) 填充。这里给城池一个默认守军上限，Troops 归零起步。
	MaxTroops = 2000;
	Troops = 0;

	// 城池基础产粮打底（裸城也有正向现金流，对标三国志14农业产出；建筑再叠加）。
	// 默认每回合裸产 10 粮，可覆盖约 333 守军的维持费(0.03/兵)，避免无建筑即饿死。
	YieldPerTurn.FindOrAdd(EResourceType::Food) = 10;

	// 城池基础产金打底：默认每回合 200 金，可每回合征兵 200（GoldPerTroop=1），
	// 配合市场(+150/座)滚雪球。AI 经济与服务玩家征兵都依赖这个裸产出。
	YieldPerTurn.FindOrAdd(EResourceType::Gold) = 200;

	// 初始库存：够立刻开建首座市场(500)与农田(200)，让 AI/经济开箱即用，不必等蓝图配置。
	// 蓝图若在 Class Defaults 里设了库存，会覆盖这里（CDO 优先级低于 BP 配置）。
	Stockpile.FindOrAdd(EResourceType::Gold) = 1000;
	Stockpile.FindOrAdd(EResourceType::Food) = 500;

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
}

void AHexCity::SpreadTerritory()
{
	// 建城/init 与破城易主共用的"领土扩散"：把城周围半径 CaptureSpreadRadius 内的地块
	// 归属同步染成城阵营。数据层 Tile->OwnerFaction 与 HISM 底色一起更新（见 AHexGridManager::SetTileFaction）。
	// 范围取格走 UHexMathLibrary::GetTilesInRange（含中心格），批量走 SetTilesFaction（只改归属+底色，不占格）。
	if (UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>())
	{
		const TArray<FHexCoord> Area = UHexMathLibrary::GetTilesInRange(GetHexCoord(), CaptureSpreadRadius);
		UE_LOG(LogVariantStrategy, Warning,
			TEXT("[City] SpreadTerritory: coord=(%d,%d) radius=%d area=%d faction=%d —— 新代码已加载!"),
			GetHexCoord().Q, GetHexCoord().R, CaptureSpreadRadius, Area.Num(), (int32)Info.OwnerFaction);
		// 把城周围半径写进势力圈底层（SphereFaction）；占领线/占用的归属稍后由 RecomputeTerritory 统一推导。
		MapSys->SetTilesSphere(Area, Info.OwnerFaction);
		MapSys->RecomputeTerritory();
	}
	else
	{
		UE_LOG(LogVariantStrategy, Error, TEXT("[City] SpreadTerritory: 找不到 HexMapSubsystem！"));
	}
}

void AHexCity::OnGridRegistered()
{
	// 城登记完成、坐标已就位：把周围 CaptureSpreadRadius 格染成自己阵营（建城/init 占周边，与破城一致）
	SpreadTerritory();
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
			*GetName(), GetTroops(), Runtime.Health, Runtime.MaxHealth,
			*CapturingUnit->GetName(), CapturingUnit->GetTroops());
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
	Info.OwnerFaction = CapturingUnit->Info.OwnerFaction;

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
		// 与 AHexBuilding::BeginPlay 一致：遍历自身所有 Mesh 重涂
		// （建筑可能是多网格/子组件，只取第一个会漏染看不见的部分）
		TArray<UMeshComponent*> BuildingMeshes;
		B->GetComponents<UMeshComponent>(BuildingMeshes);
		for (UMeshComponent* Mesh : BuildingMeshes)
		{
			B->ApplyFactionTint(Mesh);
		}
	}

	// [占领扩散] 破城后把城周围半径 CaptureSpreadRadius 内的地块归属同步染成新阵营（与建城/init 共用 SpreadTerritory）
	SpreadTerritory();
	// 易主后势力圈底层重算（该城及与邻城重叠归属），再按连通性重算全部有效领地（含占领线/占用）。
	if (UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>())
	{
		MapSys->RecomputeSphere();
		MapSys->RecomputeTerritory();
	}

	// 易主后城防回满：新主接手即满墙，避免"墙破永久=随便一个兵再易主"的漏洞（对齐三国志14易主表现）
	Runtime.Health = Runtime.MaxHealth;

	// 攻下后进驻：士兵兵力并入守军（走 AddGarrison→SetTroops，守军 UI 即时刷新）。
	// 入驻后攻城兵即"进入城池"逻辑上消失，直接销毁（与 EnterCity 一致，不保留幽灵兵停在城本格）。
	// OnCityCaptured 在 Destroy 之前触发，蓝图仍可拿到 CapturingUnit 引用播放入城/易帜表现。
	const int32 BeforeCapture = GetTroops();
	const int32 CapturerTroops = CapturingUnit->GetTroops();

	// 多势力下用枚举真实显示名（不再把非玩家一律叫"敌方"）
	const UEnum* FactionEnum = StaticEnum<EHexFaction>();
	const FString FactionName = FactionEnum
		? FactionEnum->GetDisplayValueAsText(Info.OwnerFaction).ToString()
		: TEXT("?");

	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] CaptureCity: 易主=%s, 守军变更 %d → %d (攻城兵=%d)"),
		*GetName(),
		*FactionName,
		BeforeCapture,
		BeforeCapture + CapturerTroops,
		CapturerTroops);

	AddGarrison(CapturerTroops);

	OnCityCaptured(CapturingUnit);

	CapturingUnit->Destroy();
}

// ========== 资源 ==========

void AHexCity::ProduceResources()
{
	// 先调基类累加裸 YieldPerTurn（基础产出）
	Super::ProduceResources();

	// 已完工建筑的产出加成（建筑资源真相仍在城，这里只汇总累加）
	// 仅计 bCompleted 的建筑；在建建筑尚未投产。
	for (AHexBuilding* B : OwnedBuildings)
	{
		if (!B || !B->bCompleted)
		{
			continue;
		}
		for (const TPair<EResourceType, int32>& Bonus : B->YieldBonus)
		{
			if (Bonus.Value == 0)
			{
				continue;
			}
			AddResource(Bonus.Key, Bonus.Value);
			OnResourceProduced(Bonus.Key, Bonus.Value);
		}
	}

	// 城池每回合资源结算 = 产粮 + 守军吃粮。蓝图只需调 ProduceResources 即可完整结算，
	// 不必再单独调 ConsumeUpkeep（避免双重扣）。
	ConsumeUpkeep();
}

// ========== 建筑 ==========

void AHexCity::RegisterBuilding(AHexBuilding* Building)
{
	if (Building && !OwnedBuildings.Contains(Building))
	{
		OwnedBuildings.Add(Building);
	}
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
			if (!TS->TrySpendPlayerCommand())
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
			TS->RefundPlayerCommand();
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
	Building->OnBuildingDemolished();
	OwnedBuildings.RemoveAt(Idx);
	Building->Destroy(); // 真 entity，直接销毁即清除（产出自动停止）
}

TMap<EResourceType, int32> AHexCity::GetBuildingBonusYield() const
{
	TMap<EResourceType, int32> Total;
	for (const AHexBuilding* B : OwnedBuildings)
	{
		if (!B || !B->bCompleted)
		{
			continue;
		}
		for (const TPair<EResourceType, int32>& Bonus : B->YieldBonus)
		{
			if (Bonus.Value == 0)
			{
				continue;
			}
			Total.FindOrAdd(Bonus.Key) += Bonus.Value;
		}
	}
	return Total;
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

	// 玩家命令书闸门：玩家征兵也是一次下令，扣 1 本；无书拒绝（不扣金、不入队）。
	if (Info.OwnerFaction == EHexFaction::Player)
	{
		if (UTurnSubsystem* TS = GetWorld()->GetSubsystem<UTurnSubsystem>())
		{
			if (!TS->TrySpendPlayerCommand())
			{
				return 0;
			}
		}
	}

	// 实际接单量 = 玩家意愿 ∩ 本回合额度 ∩ 容量 ∩ 资金，四者取最小
	const int32 Accept = FMath::Min(Amount, FMath::Min(QuotaLeft, FMath::Min(Room, ByGold)));
	const int32 Cost = Accept * GoldPerTroop;

	// 先扣金，成功才入队（SpendResource 失败则整体放弃，不白涨、不入账）
	if (!SpendResource(EResourceType::Gold, Cost))
	{
		return 0;
	}

	PendingConscript += Accept;
	return Accept;
}

int32 AHexCity::ProcessPendingConscript()
{
	if (PendingConscript <= 0)
	{
		return 0;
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
			*GetName(), Actual, Before, GetTroops());
		OnGarrisonTrained(Actual);
	}
	return Actual;
}

bool AHexCity::CanConscript(int32 Amount) const
{
	// 守军未满 且 粮食够 且 本回合还有可下单额度（Amount<=0 时按"至少能补1个"估算）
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
	return FMath::Min3(Room, QuotaLeft, Want) <= ByGold;
}

int32 AHexCity::GetMaxConscript() const
{
	// 与 OrderConscript 内部算法一致：本回合剩余额度 ∩ 剩余容量 ∩ 资金可支撑量，三者取最小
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
	return FMath::Max(0, FMath::Min(Room, FMath::Min(QuotaLeft, ByGold)));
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

AHexSoldier* AHexCity::IssueUnit(int32 Amount, int32 FoodToSpend, int32 GoldToSpend)
{
	// 校验：数量合法 + 守军够拨 + 粮/金库存付得起传入消耗（CanRecruit 已含全部校验）
	if (!CanRecruit(Amount, FoodToSpend, GoldToSpend))
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] IssueUnit 被拒：Amount=%d 守军=%d 粮=%d需%d 金=%d需%d"),
			*GetName(), Amount, GetTroops(),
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
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] IssueUnit 扣钱粮失败，已退回守军 %d"), *GetName(), Amount);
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
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] IssueUnit 失败：城外无相邻空格"), *GetName());
		return nullptr;
	}

	// 出兵兵种：优先 DefaultSoldierClass，留空退用 AHexSoldier（项目只有一种兵）
	TSubclassOf<AHexSoldier> SoldierClass = DefaultSoldierClass ? DefaultSoldierClass.Get() : AHexSoldier::StaticClass();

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
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] IssueUnit 成功：出%d兵, 守军 %d→%d, 扣粮%d金%d"),
			*GetName(), Amount, BeforeIssue, GetTroops(), FoodNeed, GoldNeed);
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
		*GetName(), Unit->GetTroops(), BeforeCancel, GetTroops());

	// 兵携带的钱粮一并回收入库（销毁前把 Stockpile 交回城池，避免撤兵丢钱粮）
	for (const TPair<EResourceType, int32>& Pair : Unit->GetStockpile())
	{
		if (Pair.Value > 0)
		{
			AddResource(Pair.Key, Pair.Value);
			OnResourceProduced(Pair.Key, Pair.Value);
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
			OnResourceProduced(Pair.Key, Deposit); // 城池入账飘字/UI 刷新
		}
	}

	Unit->SetTroops(Unit->GetTroops() - ReturnAmount);
	const int32 BeforeReinf = GetTroops();
	AddGarrison(ReturnAmount);
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] Reinforce +%d (来自%s): 守军 %d→%d"),
		*GetName(), ReturnAmount, *Unit->GetName(), BeforeReinf, GetTroops());
}

