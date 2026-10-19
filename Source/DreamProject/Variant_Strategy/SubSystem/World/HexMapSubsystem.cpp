// HexMapSubsystem.cpp

#include "HexMapSubsystem.h"
#include "VariantStrategyLog.h" // LogVariantStrategy：占位冲突/调试快照统一日志类别
#include "HexEntity.h"
#include "HexSoldier.h"          // Cast<AHexSoldier>（查敌方军队用）
#include "HexCity.h"             // Cast<AHexCity>（GetCitiesOfFaction 用）/ GetTroops 等完整定义
#include "HexBuilding.h"         // FilterPaintableTiles 里 IsA<AHexBuilding>（别靠 HexCity.h 顺带包含）
#include "HexMathLibrary.h"      // ResolveHitCoord / WorldToHex / HexToWorld / HexDistance / GetHexNeighbors
#include "TurnSubsystem.h"       // 订阅 OnTurnAdvanced 做每回合领地重算
// 【阶段 4 断环】这里原本 include 了 DiplomacySubsystem.h（门面反向依赖外交）。
// 敌对判定改为注入（见 SetHostileChecker），本模块不再认识外交子系统 —— include 已删。
#include "Kismet/GameplayStatics.h"
#include "Algo/Reverse.h"        // FindPath 回溯路径反转
#include "HexReuseDiagnostics.h" // 复用残留自检（实现放在 Entity 侧，与"复用≡新建"契约同处）

// 【验收测试钩子 · 池总开关】与属性 bEnableSoldierPool 是"与"关系：默认 1 = 启用。
// 为什么要有它：bEnableSoldierPool 只能在编辑器/蓝图里改，而"开池 vs 关池"必须是一个能用**同一跑法**
// 反复对照的实验变量 —— 用来量两件事：① 关池的代价（wall time）；② 池到底把哪些差异带进来。
// 做成控制台变量后，跑法里 -ExecCmds="Hex.PoolEnabled 0,..." 就能切换，无需重编译、无需进编辑器。
// 0 = 该局完全不复用 Actor：释放走 Destroy、生成走新建（= 回到引入对象池之前的行为）。
static TAutoConsoleVariable<int32> CVarPoolEnabled(
	TEXT("Hex.PoolEnabled"), 1,
	TEXT("士兵对象池总开关：1=启用（默认）0=关闭（每兵新建/销毁，用于对照测量）。"));

void UHexMapSubsystem::RegisterEntity(AHexEntity* Entity)
{
	if (!Entity)
	{
		return;
	}

	// 全量 Init 已跑过：运行期动态生成的实体，当场算坐标 + 登记 + 调 Init
	if (bAllEntitiesInitialized)
	{
		InitEntity(Entity);
		return;
	}

	// 关卡加载阶段：只收引用，不依赖 Grid。坐标/登记统一在 InitAllEntities 处理
	ReferencedEntities.Add(Entity);
}

void UHexMapSubsystem::InitAllEntities()
{
	if (bAllEntitiesInitialized)
	{
		return; // 防重入
	}

	// GameMode BeginPlay 时 Grid 必已就绪；若没有则先不标记，等下次
	if (!GetGridManager())
	{
		UE_LOG(LogTemp, Warning, TEXT("[HexMap] InitAllEntities: GridManager 未就绪，跳过。"));
		return;
	}

	for (auto It = ReferencedEntities.CreateIterator(); It; ++It)
	{
		if (AHexEntity* Entity = It->Get())
		{
			InitEntity(Entity);
		}
		It.RemoveCurrent(); // 失效实体顺手回收
	}

	// 全量登记完成：归属由各城 OnGridRegistered → SpreadTerritory 自行涂定，此处无需全图重算。

	bAllEntitiesInitialized = true;
}

void UHexMapSubsystem::InitEntity(AHexEntity* Entity)
{
	if (!Entity)
	{
		return;
	}

	// 坐标唯一真相在 Grid：此时（GameMode BeginPlay 或动态注册）Grid 必已就绪
	AHexGridManager* Grid = GetGridManager();
	if (!Grid)
	{
		return;
	}

	const FHexCoord Coord = UHexMathLibrary::WorldToHex(Entity->GetActorLocation(), Grid->HexSize);

	// 业务规则：同坐标已登记且不是同一个实体 -> 拒绝（避免重叠占用，格子真相以 Registry 为准）
	if (AHexEntity* Existing = GetEntityAt(Coord))
	{
		if (Existing != Entity)
		{
			UE_LOG(LogTemp, Warning,
				TEXT("[HexMap] InitEntity: Coord (%d,%d) already occupied by another entity, rejected."),
				Coord.Q, Coord.R);
			return;
		}
	}

	// 类型/阵营唯一真相在 Entity->Info 里
	const EHexContentType Type = Entity->Info.EntityType;
	const EHexFaction Faction = Entity->Info.OwnerFaction;

	// 登记：坐标 -> 实体弱引用（其余从 Entity 实时取）
	Registry.FindOrAdd(Coord) = Entity;

	// 把占用真相落到格子数据（Manager 的单格写入）
	Grid->SetTileContent(Coord, Type, Faction, Entity->bBlockMovementWhenPlaced);

	// 坐标唯一写入点：算一次，回填给实体
	Entity->SetCachedHexCoord(Coord);

	// 登记完成回调（坐标已就位）：城在此把周围半径染成自己阵营，与破城易主共用 SpreadTerritory
	Entity->OnGridRegistered();

	// 单格归属由城自身 OnGridRegistered → SpreadTerritory 涂定，这里不单独刷。
}

void UHexMapSubsystem::UpdateEntityCell(AHexEntity* Entity, const FHexCoord& NewCoord)
{
	if (!Entity)
	{
		return;
	}

	AHexGridManager* Grid = GetGridManager();
	if (!Grid)
	{
		return;
	}

	// 坐标没变不用动（移动路径里可能包含起点格）
	const FHexCoord OldCoord = Entity->GetHexCoord();
	if (OldCoord == NewCoord)
	{
		return;
	}

	// 新格被别的实体占着：不覆盖，跳过迁移（寻路已绕开，理论上不会触发）
	if (AHexEntity* Existing = GetEntityAt(NewCoord))
	{
		if (Existing != Entity)
		{
			UE_LOG(LogVariantStrategy, Error,
				TEXT("[HexMap] UpdateEntityCell: ★%s 想迁到 (%d,%d)，但该格已被 %s 占住 —— 迁移被拒绝。"
					 "调用方（ExecuteMove）必须自己在结算前逐格复查并截断，绝不能当成'走成功了'。"),
				*Entity->GetShortName(), NewCoord.Q, NewCoord.R, *Existing->GetShortName());
			return;
		}
	}

	// 清旧格占用（仅当旧格登记的确实还是自己，避免误删后来覆盖到这格的实体）
	if (AHexEntity* OldRec = GetEntityAt(OldCoord))
	{
		if (OldRec == Entity)
		{
			Registry.Remove(OldCoord);
			Grid->ClearTileContent(OldCoord);
		}
	}

	// 写新格占用（类型/阵营/阻挡都从实体实时取）
	Registry.FindOrAdd(NewCoord) = Entity;
	Grid->SetTileContent(NewCoord, Entity->Info.EntityType, Entity->Info.OwnerFaction, Entity->bBlockMovementWhenPlaced);

	// 归属(涂色)由 HexSoldier::ExecuteMove 在本步落子时本地涂 1 格；无需全图重算，
	// 连通性只在补给判定(IsUnitSupplied)时只读查询，不回写颜色。

	// 回填实体坐标（唯一写入点）
	Entity->SetCachedHexCoord(NewCoord);
}

void UHexMapSubsystem::DumpEntityOccupancy() const
{
	// 按坐标聚合，找出同一格挂多个实体的情况
	TMap<FHexCoord, TArray<FString>> ByCoord;
	for (const TPair<FHexCoord, TWeakObjectPtr<AHexEntity>>& Pair : Registry)
	{
		if (AHexEntity* E = Pair.Value.Get())
		{
			ByCoord.FindOrAdd(Pair.Key).Add(FString::Printf(TEXT("%s[类%d 阵营%d]"),
				*E->GetLogName(), (int32)E->Info.EntityType, (int32)E->Info.OwnerFaction));
		}
	}

	int32 Conflicts = 0;

	// ① 同一格挂了多个实体（真·占位冲突）
	for (const TPair<FHexCoord, TArray<FString>>& Pair : ByCoord)
	{
		if (Pair.Value.Num() > 1)
		{
			++Conflicts;
			UE_LOG(LogVariantStrategy, Error, TEXT("[占位] ★占位冲突 (%d,%d)：%s"),
				Pair.Key.Q, Pair.Key.R, *FString::Join(Pair.Value, TEXT(" | ")));
		}
		else
		{
			// 每格一行只打 Verbose：正常局无冲突时这些是纯噪音（大图每回合几百行）。
			// 需要看全表清单时把类别调到 Verbose：-LogCmds="LogVariantStrategy Verbose"。
			UE_LOG(LogVariantStrategy, Verbose, TEXT("[占位]   (%d,%d) %s"),
				Pair.Key.Q, Pair.Key.R, *Pair.Value[0]);
		}
	}

	// ② 实体自称坐标 ≠ 登记表坐标：逻辑坐标与占位表脱节，也是"看着像重合"的常见来源
	for (const TPair<FHexCoord, TWeakObjectPtr<AHexEntity>>& Pair : Registry)
	{
		if (AHexEntity* E = Pair.Value.Get())
		{
			const FHexCoord Self = E->GetHexCoord();
			if (!(Self == Pair.Key))
			{
				++Conflicts;
				UE_LOG(LogVariantStrategy, Error,
					TEXT("[占位] ★坐标脱节：%s 自称 (%d,%d)，登记表却挂在 (%d,%d)"),
					*E->GetLogName(), Self.Q, Self.R, Pair.Key.Q, Pair.Key.R);
			}
		}
	}

	// 汇总只在"确实有问题"时打：健康局每回合零输出，出问题才吵。
	// 需要无条件拿一份全表（含正常格）时把类别开到 Verbose。
	if (Conflicts > 0)
	{
		UE_LOG(LogVariantStrategy, Warning,
			TEXT("[占位] 占位快照：登记实体 %d / 占用格 %d，发现 %d 处冲突（冲突明细见上；全表清单需 Verbose）。"),
			Registry.Num(), ByCoord.Num(), Conflicts);
	}
	else
	{
		UE_LOG(LogVariantStrategy, Verbose,
			TEXT("[占位] 占位快照：登记实体 %d / 占用格 %d，无冲突。"),
			Registry.Num(), ByCoord.Num());
	}
}

AHexEntity* UHexMapSubsystem::SpawnEntity(TSubclassOf<AHexEntity> Class, const FHexCoord& Coord, const FHexEntityInfo& Info)
{
	UWorld* World = GetWorld();
	if (!World || !Class)
	{
		return nullptr;
	}

	// 落点必须先能解析出世界坐标（Grid 就绪才有意义）
	FVector SpawnLocation;
	if (!GetTileWorldLocation(Coord, SpawnLocation))
	{
		UE_LOG(LogTemp, Warning, TEXT("[HexMap] SpawnEntity: Coord (%d,%d) 无法解析世界坐标（Grid 未就绪？），取消生成。"), Coord.Q, Coord.R);
		return nullptr;
	}

	// 落点已被占则取消，避免生成出"不登记"的孤儿实体
	if (!IsCellFree(Coord))
	{
		UE_LOG(LogTemp, Warning, TEXT("[HexMap] SpawnEntity: Coord (%d,%d) 已被占用，取消生成。"), Coord.Q, Coord.R);
		return nullptr;
	}

	// 士兵优先从对象池取用：复用已回收 Actor（连同 24 个小兵组件），跳过 SpawnActorDeferred/BeginPlay/组件创建，
	// 削大回合 AI 造兵的分配/初始化尖峰。复用路径手动补 InitEntity（等价 BeginPlay->RegisterEntity->InitEntity）。
	if (bEnableSoldierPool && CVarPoolEnabled.GetValueOnGameThread() != 0
		&& Class->IsChildOf(AHexSoldier::StaticClass()))
	{
		// 上面已判过 Class->IsChildOf(AHexSoldier)，这里可以安全收窄成士兵类
		const TSubclassOf<AHexSoldier> PoolClass = Class.Get();
		if (AHexSoldier* Reused = AcquireSoldierFromPool(PoolClass))
		{
			++PoolHits;

			// ★ 顺序要紧：必须先 ResetForReuse，再 SetActorLocation。
			//   原因：ResetForReuse → StopMoving 会把 Actor 吸附到"它自己记录的旧坐标"（逻辑是真相），
			//   而 InitEntity 是拿 Actor 的世界位置反算格子坐标的（见下方 WorldToHex）。
			//   若先 SetActorLocation 摆好新落点，就会被这次吸附拽回旧格 →
			//   复用出来的兵凭空出现在"上一个阵亡地点"（= 敌人兵刷在我家）。
			// 正确顺序：先让复用流程把旧状态清干净（含那次吸附），再摆到新落点，最后 InitEntity 反算。
			Reused->ResetForReuse(Info);
			Reused->SetActorLocation(SpawnLocation);
			Reused->SetActorHiddenInGame(false);
			Reused->SetActorEnableCollision(true);
			Reused->SetActorTickEnabled(true);
			InitEntity(Reused); // 从当前 Actor 位置反算坐标 + 写 Registry + 占格
			HexReuseDiag::CheckAfterFullInit(Reused); // 【自检】复用完成后对照 CDO（实体侧实现，只读、只打日志）
			return Reused;
		}
		++PoolMisses; // 士兵但池空，只能新建
	}

	// 延迟生成：先拿到实体，写 Info，再 FinishSpawning 触发 BeginPlay -> RegisterEntity
	AHexEntity* Entity = World->SpawnActorDeferred<AHexEntity>(
		Class, FTransform(SpawnLocation), nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Entity)
	{
		return nullptr;
	}

	Entity->Init(Info);
	Entity->FinishSpawning(FTransform(SpawnLocation));
	return Entity;
}
static TAutoConsoleVariable<int32> CVarPoolOrder(
	TEXT("Hex.PoolOrder"), 0,
	TEXT("士兵池取法（验收用）：0=后进先出(默认) 1=先进先出。两个取值必须走出同一份指纹。"));

FSoldierPoolBucket* UHexMapSubsystem::FindSoldierPoolBucket(TSubclassOf<AHexSoldier> Class, bool bCreate)
{
	if (!Class)
	{
		return nullptr;
	}
	for (FSoldierPoolBucket& B : SoldierPools)
	{
		if (B.Class == Class)
		{
			return &B;
		}
	}
	if (!bCreate)
	{
		return nullptr;
	}
	FSoldierPoolBucket& NewBucket = SoldierPools.AddDefaulted_GetRef();
	NewBucket.Class = Class;
	return &NewBucket;
}

int32 UHexMapSubsystem::TotalSoldierPoolSize() const
{
	int32 Total = 0;
	for (const FSoldierPoolBucket& B : SoldierPools)
	{
		Total += B.Items.Num();
	}
	return Total;
}

AHexSoldier* UHexMapSubsystem::AcquireSoldierFromPool(TSubclassOf<AHexSoldier> Class)
{
	// 【按类取桶，不可跨类】UClass 是 Actor 的不可变身份：拿 BP_Army 的实例去跑 BP_Archer 的规则
	// （射程 2 / 外观）就是兵种被静默改写 —— 只有一种兵种时无害，加第二种兵种立刻暴露。
	// 桶内取法仍由 Hex.PoolOrder 决定（0=LIFO 默认 / 1=FIFO 验收），两个取值必须走出同一指纹。
	FSoldierPoolBucket* Bucket = FindSoldierPoolBucket(Class, false);
	if (!Bucket)
	{
		return nullptr;
	}
	TArray<TObjectPtr<AHexSoldier>>& Items = Bucket->Items;
	if (CVarPoolOrder.GetValueOnGameThread() != 0)
	{
		for (int32 i = 0; i < Items.Num(); ++i)
		{
			AHexSoldier* S = Items[i].Get();
			if (S && S->IsValidLowLevel() && !S->IsUnreachable())
			{
				Items.RemoveAt(i);
				return S;
			}
			Items.RemoveAt(i);
			--i;   // 删掉一项后后面元素前移，游标跟着退一格
		}
		return nullptr;
	}

	for (int32 i = Items.Num() - 1; i >= 0; --i)
	{
		AHexSoldier* S = Items[i].Get();
		if (S && S->IsValidLowLevel() && !S->IsUnreachable())
		{
			Items.RemoveAt(i);
			return S;
		}
		Items.RemoveAt(i);
	}
	return nullptr;
}

void UHexMapSubsystem::ReleaseEntity(AHexEntity* Entity, bool bDeactivateNow)
{
	if (!Entity || Entity->IsInPool())
	{
		return;
	}

	// 通知实体自身清理（清任务/停动画/清对外引用由子类 OnReleased 负责）
	Entity->OnReleased();
	++ReleaseCount;
	// 移出登记表 + 清占格（UnregisterEntity 内部会按连通性重算领地）
	UnregisterEntity(Entity->GetHexCoord(), Entity);

	// 【逻辑 vs 表现已拆开】bDeactivateNow=false：只做"逻辑入池"，**不隐藏**这个 Actor，
	// 让阵亡单位的死亡动画把最后一段演完（表现侧在动画结束时再隐藏）。
	// 为什么必须拆：入池时机决定"后续 spawn 复用哪个 Actor"，而 Actor 身份决定 OnSubTurn 的
	// 注册（订阅）顺序 → 会改同一小回合内的执行次序。以前入池跟动画时长绑死，两趟跑法就复用出了
	// 不同的兵（30 回合长谱实测：同一座城同样兵力，Army#14 vs Army#8），后面全线分叉。
	// 隐藏/碰撞/Tick 这些"看得见"的部分允许随演出走；Presence=Pooled / 池表 / 登记表**必须在逻辑时刻定死**。
	if (bDeactivateNow)
	{
		Entity->SetActorHiddenInGame(true);
		Entity->SetActorTickEnabled(false);   // 迁尸体的滑行由 Tick 驱动：要演完就不能关
	}
	Entity->SetActorEnableCollision(false);
	Entity->SetPresence(EHexPresence::Pooled);   // 入池 = 生命周期进入 Pooled（唯一的写法）

	// 仅士兵入池；城/建筑/PendingKill 或溢出池上限则真销毁
	if (AHexSoldier* S = Cast<AHexSoldier>(Entity))
	{
		if (bEnableSoldierPool && CVarPoolEnabled.GetValueOnGameThread() != 0
			&& TotalSoldierPoolSize() < MaxSoldierPoolSize)
		{
			// 按类入桶：复用只能同类（见 AcquireSoldierFromPool / FSoldierPoolBucket）
			if (FSoldierPoolBucket* Bucket = FindSoldierPoolBucket(S->GetClass(), true))
			{
				Bucket->Items.Add(S);
				PoolPeak = FMath::Max(PoolPeak, TotalSoldierPoolSize());
				return;
			}
		}
	}
	Entity->Destroy();
}

int32 UHexMapSubsystem::VerifyPool()
{
	int32 Problems = 0;

	// 1) 池中兵自身不变量：必须停用、未登记、无任务（否则复用会串味或挡路）
	TArray<AHexSoldier*> Pooled;
	for (const FSoldierPoolBucket& Bucket : SoldierPools)
	{
		for (const TObjectPtr<AHexSoldier>& Item : Bucket.Items)
		{
			Pooled.Add(Item.Get());
		}
	}
	for (int32 i = 0; i < Pooled.Num(); ++i)
	{
		AHexSoldier* S = Pooled[i];
		if (!S)
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] 池中第 %d 项为失效指针（悬挂条目未清理）"), i);
			continue;
		}
		const FString N = S->GetShortName();
		if (!S->IsInPool())
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但 Presence != Pooled"), *N);
		}
		// 例外：bCorpsePerforming —— 阵亡后"尸体还在演死亡动画"的池中兵。它逻辑上已入池，
		// 但表现侧特意保持可见（见 ReleaseEntity 的 bDeactivateNow 注释），演出结束会自动隐藏。
		if (!S->IsHidden() && !S->bCorpsePerforming)
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但未隐藏（会被看见/渲染）"), *N);
		}
		if (S->GetActorEnableCollision())
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但碰撞未关闭（会挡寻路/命中）"), *N);
		}
		if (S->IsActorTickEnabled() && !S->bCorpsePerforming)   // 尸体在演最后一段时允许继续 Tick
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但 Tick 未关闭（会空转插值）"), *N);
		}
		if (const TWeakObjectPtr<AHexEntity>* Rec = Registry.Find(S->GetHexCoord()))
		{
			if (Rec->Get() == S)
			{
				++Problems;
				UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但仍占登记表（幽灵占用，该格放不下新实体）"), *N);
			}
		}
		if (S->CurrentMission.Type != EHexMissionType::Idle)
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但仍持有任务(type=%d)（复用时会串味）"),
				*N, static_cast<int32>(S->CurrentMission.Type));
		}
	}

	// 2) 悬空检测：在场兵的任务目标不得指向池中停用兵（验证 Presence 契约是否被各处遵守）
	for (AHexEntity* E : GetAllEntities())
	{
		AHexSoldier* S = Cast<AHexSoldier>(E);
		if (!S || S->IsInPool())
		{
			continue;
		}
		AHexEntity* T = S->CurrentMission.TargetEntity;
		if (T && T->IsInPool())
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 的任务目标 %s 已回收入池（悬空引用，应被判 Gone）"),
				*S->GetShortName(), *T->GetName());
		}
	}

	// 3) 池容量
	if (TotalSoldierPoolSize() > MaxSoldierPoolSize)
	{
		++Problems;
		UE_LOG(LogTemp, Error, TEXT("[PoolVerify] 池大小 %d 超过上限 %d"), TotalSoldierPoolSize(), MaxSoldierPoolSize);
	}

	UE_LOG(LogTemp, Log, TEXT("[PoolVerify] 完成：问题=%d | 复用=%d 新建=%d 回收=%d 池中=%d 峰值=%d"),
		Problems, PoolHits, PoolMisses, ReleaseCount, TotalSoldierPoolSize(), PoolPeak);
	return Problems;
}

void UHexMapSubsystem::UnregisterEntity(const FHexCoord& Coord, AHexEntity* Entity)
{
	if (TWeakObjectPtr<AHexEntity>* Rec = Registry.Find(Coord))
	{
		// 只有登记者仍是自己时才移除，避免误删后来覆盖到这格的实体
		if (Rec->Get() == Entity)
		{
			Registry.Remove(Coord);

			// 清掉格子占用（Manager 的单格清空）
			if (AHexGridManager* Grid = GetGridManager())
			{
				Grid->ClearTileContent(Coord);
			}

			// 占用者消失：涂色保持不变（颜色是持久的，与连通性无关）。
			// 断粮与否由 IsUnitSupplied 只读判定，不在这里改写归属。
		}
	}
}

AHexEntity* UHexMapSubsystem::GetEntityAt(const FHexCoord& Coord) const
{
	if (const TWeakObjectPtr<AHexEntity>* Rec = Registry.Find(Coord))
	{
		return Rec->Get();
	}
	return nullptr;
}

bool UHexMapSubsystem::ResolveHostile(EHexFaction A, EHexFaction B) const
{
	// 【阶段 4 断环】敌对规则不再由本模块去"问外交"，而是上层注入进来。
	// 未注入时的兜底 = 历史行为（B 非中立 且 B≠A）。
	return HostileChecker ? HostileChecker(A, B) : (B != EHexFaction::Neutral && B != A);
}

TArray<AHexSoldier*> UHexMapSubsystem::FindHostileSoldiersInRange(const FHexCoord& CenterCoord, EHexFaction QueryFaction, int32 Radius) const
{
	TArray<AHexSoldier*> Result;
	if (Radius < 0)
	{
		return Result;
	}

	// 只枚举半径内的格子（含中心），逐格查登记表——不是全表扫描。
	TArray<FHexCoord> Tiles = UHexMathLibrary::GetTilesInRange(CenterCoord, Radius);

	// 参考阵营：优先取 CenterCoord 上实体的真实阵营（攻击者自身阵营）。
	// 蓝图常误把 QueryFaction 硬编码成 Player，导致"以玩家为参照"把同阵营友军也算成敌（自相残杀）；
	// 直接从中心实体取阵营可彻底免疫这种误传。中心无实体（如查空格）才回退 QueryFaction。
	const EHexFaction RefFaction = [&]() -> EHexFaction
	{
		if (AHexEntity* CenterEnt = GetEntityAt(CenterCoord))
		{
			return CenterEnt->Info.OwnerFaction;
		}
		return QueryFaction;
	}();

	for (const FHexCoord& Coord : Tiles)
	{
		// 中心格是查询者自己所在格：直接排除，避免把自己算作"附近敌人"。
		// 这是根治自引用 bug 的唯一可靠手段，不依赖阵营参数的传入方式。
		if (Coord == CenterCoord)
		{
			continue;
		}

		AHexEntity* Entity = GetEntityAt(Coord);
		if (!Entity)
		{
			continue;
		}

		// 只认军队（士兵）；城池 / 建筑 / 资源不计入"敌方军队"
		if (Entity->Info.EntityType != EHexContentType::Soldier)
		{
			continue;
		}

		// 敌对判定走注入的规则（默认 = 外交的 IsHostileFaction），而非朴素的"非中立且非我方"——
		// 否则结盟/和睦阵营会被战术自动索敌当成敌人互殴（自相残杀）。
		const EHexFaction Other = Entity->Info.OwnerFaction;
		if (!ResolveHostile(RefFaction, Other))
		{
			continue;
		}

		if (AHexSoldier* Soldier = Cast<AHexSoldier>(Entity))
		{
			// 排除已被击败者（各类实体"是否已败"的判据，士兵=兵力<=0）。
			// 放在这里而不是让每个调用方各筛一遍：这是"谁算可打目标"的唯一判据。
			// 今天它多为保险（阵亡单位在死亡当帧就由 MarkLeftBoard() 摘表），但那条假设翻过一次
			// （早期设计是尸体留册到动画播完），所以钉在查询内部最稳。
			if (!Soldier->IsDefeated())
			{
				Result.Add(Soldier);
			}
		}
	}

	// 按到中心的距离升序：最近的敌人排最前，AI 取首个即为最优目标。
	// 用手写选择排序，规避 TArray::Sort 谓词模板在 MSVC 下的引用/const 推断问题；
	// 敌方单位数量通常很小，O(N^2) 开销可忽略。
	const int32 Count = Result.Num();
	for (int32 i = 0; i < Count - 1; ++i)
	{
		int32 MinIndex = i;
		for (int32 j = i + 1; j < Count; ++j)
		{
			if (UHexMathLibrary::HexDistance(Result[j]->GetHexCoord(), CenterCoord)
				< UHexMathLibrary::HexDistance(Result[MinIndex]->GetHexCoord(), CenterCoord))
			{
				MinIndex = j;
			}
		}
		if (MinIndex != i)
		{
			Result.Swap(MinIndex, i);
		}
	}

	// 【2026-09-18 收成一个查询名字】结果已按距离升序 + 已排除已被击败者 ⇒ **取 [0] 即最近可打目标**。
	// 原先另有一个 FindEngageTargetInRange 专门做这件事，它只是本函数外面套一层筛选/取首 —— 已删除。
	// 判定依据（实测）：把它改成"不筛存活、直接取第一个"跑长谱，指纹逐字相同 ⇒ 那层包装没有独立判据。
	return Result;
}

namespace
{
	// ★契约：**喂给玩法决策的列表，顺序必须由坐标决定，不许由容器（哈希表）决定。**
	// 为什么（2026-09-22 实测）：Registry 是 TMap，遍历顺序取决于插入/删除历史 —— 池的开关/取法、
	// 以及将来任何"删了再插"的改动都会改它；而 AI 挑选是"扫一遍候选、严格更优才换"（用 `<`），
	// 打平时**先被扫到的赢** ⇒ 顺序一变，平局的赢家换人 ⇒ 走向分叉。
	// 实证：开池/关池在 T8/S1 派了**不同的部队**去打同一座城（Army#2 vs Army#7），后面全跟着变。
	// 排序之后候选顺序是逻辑量 ⇒ 池的四种配置（LIFO/FIFO × 开/关）必须给出同一结果。
	bool CoordLess(const FHexCoord& A, const FHexCoord& B)
	{
		return A.Q != B.Q ? A.Q < B.Q : A.R < B.R;
	}

	// 阵营没有"位置"，用枚举值当它的逻辑序（阵营列表也是决策输入：谁先规划）。
	bool FactionLess(EHexFaction A, EHexFaction B)
	{
		return static_cast<int32>(A) < static_cast<int32>(B);
	}
}

TArray<AHexEntity*> UHexMapSubsystem::GetAllEntities() const
{
	// 全量收集登记表内仍有效的实体（弱引用已失效的跳过）；血条 HUD / 小地图等遍历用
	TArray<AHexEntity*> Result;
	Result.Reserve(Registry.Num());
	for (const TPair<FHexCoord, TWeakObjectPtr<AHexEntity>>& Pair : Registry)
	{
		if (AHexEntity* E = Pair.Value.Get())
		{
			Result.Add(E);
		}
	}
	Result.Sort([](const AHexEntity& A, const AHexEntity& B) { return CoordLess(A.GetHexCoord(), B.GetHexCoord()); });
	return Result;
}

TArray<AHexCity*> UHexMapSubsystem::GetCitiesOfFaction(EHexFaction Faction) const
{
	TArray<AHexCity*> Result;
	for (const TPair<FHexCoord, TWeakObjectPtr<AHexEntity>>& Pair : Registry)
	{
		const TWeakObjectPtr<AHexEntity>& WeakEnt = Pair.Value;
		if (!WeakEnt.IsValid())
		{
			continue;
		}
		AHexEntity* Ent = WeakEnt.Get();
		if (!Ent || Ent->Info.OwnerFaction != Faction)
		{
			continue;
		}
		if (AHexCity* City = Cast<AHexCity>(Ent))
		{
			Result.Add(City);
		}
	}
	Result.Sort([](const AHexCity& A, const AHexCity& B) { return CoordLess(A.GetHexCoord(), B.GetHexCoord()); });
	return Result;
}

TArray<EHexFaction> UHexMapSubsystem::GetAIFactions() const
{
	TArray<EHexFaction> Result;
	for (const TPair<FHexCoord, TWeakObjectPtr<AHexEntity>>& Pair : Registry)
	{
		const TWeakObjectPtr<AHexEntity>& WeakEnt = Pair.Value;
		if (!WeakEnt.IsValid())
		{
			continue;
		}
		AHexEntity* Ent = WeakEnt.Get();
		if (!Ent)
		{
			continue;
		}
		if (Cast<AHexCity>(Ent))
		{
			const EHexFaction F = Ent->Info.OwnerFaction;
			if (F == EHexFaction::Player || F == EHexFaction::Neutral || F == EHexFaction::None)
			{
				continue;
			}
			Result.AddUnique(F);
		}
	}
	Result.Sort([](const EHexFaction A, const EHexFaction B) { return FactionLess(A, B); });
	return Result;
}

TArray<AHexSoldier*> UHexMapSubsystem::GetSoldiersOfFaction(EHexFaction Faction) const
{
	TArray<AHexSoldier*> Result;
	for (const TPair<FHexCoord, TWeakObjectPtr<AHexEntity>>& Pair : Registry)
	{
		const TWeakObjectPtr<AHexEntity>& WeakEnt = Pair.Value;
		if (!WeakEnt.IsValid())
		{
			continue;
		}
		AHexEntity* Ent = WeakEnt.Get();
		if (!Ent || Ent->Info.OwnerFaction != Faction)
		{
			continue;
		}
		if (AHexSoldier* Soldier = Cast<AHexSoldier>(Ent))
		{
			Result.Add(Soldier);
		}
	}
	Result.Sort([](const AHexSoldier& A, const AHexSoldier& B) { return CoordLess(A.GetHexCoord(), B.GetHexCoord()); });
	return Result;
}

void UHexMapSubsystem::RegisterGridManager(AHexGridManager* Grid)
{
	if (Grid)
	{
		GridManager = Grid;
	}
}

AHexGridManager* UHexMapSubsystem::GetGridManager() const
{
	if (!GridManager)
	{
		if (UWorld* World = GetWorld())
		{
			GridManager = Cast<AHexGridManager>(
				UGameplayStatics::GetActorOfClass(World, AHexGridManager::StaticClass()));
		}
	}
	return GridManager.Get();
}

// ---- 格子查询透传（内部统一用缓存的 GridManager）----

bool UHexMapSubsystem::FindTile(const FHexCoord& Coord, FHexTile& OutTile) const
{
	const AHexGridManager* Grid = GetGridManager();
	if (Grid)
	{
		return Grid->FindTile(Coord, OutTile);
	}
	OutTile = FHexTile{};
	return false;
}

bool UHexMapSubsystem::GetTileWorldLocation(const FHexCoord& Coord, FVector& OutLocation) const
{
	OutLocation = FVector::ZeroVector;
	const AHexGridManager* Grid = GetGridManager();
	if (!Grid)
	{
		return false;
	}
	// Z 用地形高度：生成出来的兵 / 建筑 / 城直接站在地表，不再钉在网格 Actor 的高度上
	return Grid->GetTileWorldLocationOnTerrain(Coord, OutLocation);
}

bool UHexMapSubsystem::IsCellFree(const FHexCoord& Coord) const
{
	FHexTile Tile;
	if (FindTile(Coord, Tile))
	{
		return Tile.ContentType == EHexContentType::None;
	}
	return false;
}

bool UHexMapSubsystem::GetFreeAdjacentCoord(const FHexCoord& CenterCoord, FHexCoord& OutCoord) const
{
	// 出兵落点：遍历 6 邻居，第一个"格子有效 + 无 Content 占用 + 无已 spawn 实体"的格即返回。
	// 不用 IsCellFree 单独判断，是因为它只看 ContentType；已生成的军队 entity 不一定改 ContentType，
	// 故再叠加 GetEntityAt 查登记表，避免落在另一支军队身上（一格一 entity 规则）。
	for (const FHexCoord& N : UHexMathLibrary::GetHexNeighbors(CenterCoord))
	{
		FHexTile Tile;
		if (!FindTile(N, Tile))
		{
			continue; // 超出网格范围
		}
		if (Tile.ContentType != EHexContentType::None)
		{
			continue; // 被城/资源/建筑等静态内容占
		}
		if (GetEntityAt(N) != nullptr)
		{
			continue; // 已有动态实体（另一支军队）
		}
		OutCoord = N;
		return true;
	}
	return false;
}

bool UHexMapSubsystem::SnapWorldToGrid(const FVector& WorldLocation, FVector& OutSnapLocation) const
{
	OutSnapLocation = FVector::ZeroVector;
	const AHexGridManager* Grid = GetGridManager();
	if (!Grid)
	{
		return false;
	}

	// 世界坐标相对网格管理器原点 -> 轴坐标
	const FVector Local = WorldLocation - Grid->GetActorLocation();
	const FHexCoord Coord = UHexMathLibrary::WorldToHex(Local, Grid->HexSize);

	// 该坐标必须在已生成的网格内才吸附，避免吸到不存在的幻影格
	FHexTile Tile;
	if (!Grid->FindTile(Coord, Tile))
	{
		return false;
	}

	// 吸到格子中心并贴地：统一走"格子号 → 贴地世界坐标"的唯一实现，不再自己拼 XY+Z。
	return Grid->GetTileWorldLocationOnTerrain(Coord, OutSnapLocation);
}

TArray<FHexCoord> UHexMapSubsystem::FindPath(const FHexCoord& Start, const FHexCoord& Goal, const AHexEntity* Mover) const
{
	TArray<FHexCoord> Path;
	const AHexGridManager* Grid = GetGridManager();
	if (!Grid)
	{
		return Path;
	}

	// 起点 / 终点只需存在于网格内（起点可能被自己的单位挡、终点可能被敌方占，都允许作为寻路端点）
	FHexTile StartTile, GoalTile;
	if (!Grid->FindTile(Start, StartTile) || !Grid->FindTile(Goal, GoalTile))
	{
		// 端点不在网格内 = 无路。以前这里静默返回空，是排查盲区，必须留痕。
		UE_LOG(LogTemp, Warning,
			TEXT("[寻路] FindPath 端点不在网格内：(%d,%d)->(%d,%d)（Mover=%s）"),
			Start.Q, Start.R, Goal.Q, Goal.R, Mover ? *Mover->GetName() : TEXT("-"));
		return Path;
	}

	// 起点即终点
	if (Start == Goal)
	{
		Path.Add(Start);
		return Path;
	}

	// 移动方自身当前格：若传入 Mover，则该格对自己永不视为障碍（避免"自己挡自己"）。
	const FHexCoord MoverCoord = Mover ? Mover->GetHexCoord() : FHexCoord{};

	// gScore[格] = 从起点到该格的累计代价；cameFrom[格] = 来自哪一格
	TMap<FHexCoord, float>     GScore;
	TMap<FHexCoord, FHexCoord> CameFrom;
	TArray<FHexCoord>          Open;          // 待探索格（开放列表）

	GScore.Add(Start, 0.0f);
	Open.Add(Start);

	// 启发式：到终点的六边形距离（admissible，保证最短）
	auto Heuristic = [&](const FHexCoord& C) { return UHexMathLibrary::HexDistance(C, Goal); };

	while (Open.Num() > 0)
	{
		// 线性扫描取 f 最小（f = g + h）；地图几百格够用
		int32 BestIdx = 0;
		float  BestF  = TNumericLimits<float>::Max();
		for (int32 i = 0; i < Open.Num(); ++i)
		{
			const float F = GScore[Open[i]] + Heuristic(Open[i]);
			if (F < BestF)
			{
				BestF  = F;
				BestIdx = i;
			}
		}
		const FHexCoord Current = Open[BestIdx];

		// 命中终点 -> 沿 cameFrom 回溯并反转
		if (Current == Goal)
		{
			FHexCoord Step = Current;
			do
			{
				Path.Add(Step);
				Step = CameFrom[Step];
			}
			while (Step != Start);
			Path.Add(Start);
			Algo::Reverse(Path);
			return Path;
		}

		Open.RemoveAt(BestIdx);

		// 扩展 6 个邻居：不在网格内跳过；不可走默认跳过。
		// 两类例外放行：① 终点（可能被占，攻击就位用）；② 移动方自己的当前格（自己不能挡自己，
		// 否则会出现"寻路绕开选中的军队自己"、甚至被自身占位挤到无路）。
		// 队友 / 敌人 / 建筑等其它占用格仍照常阻挡（不豁免）。
		for (const FHexCoord& Nb : UHexMathLibrary::GetHexNeighbors(Current))
		{
			FHexTile NbTile;
			if (!Grid->FindTile(Nb, NbTile))
			{
				continue;
			}
			if (!NbTile.IsWalkable())
			{
				if (Nb == Goal)
				{
					// 终点例外：允许抵达被占格（含被敌方占据时攻击就位）
				}
				else if (Mover && Nb == MoverCoord)
				{
					// 自己格例外：移动方自身当前格对自己永远可穿越
				}
				else
				{
					continue;
				}
			}

			// 代价按"这条边"算（含坡度/悬崖/水），而不是只看目标格 —— 同一座山从缓的一面
			// 上来便宜、从陡的一面根本上不去。对称实现，路径依旧可逆。
			const float EdgeCost = Grid->GetEdgeCost(Current, Nb);

			// 代价 >= 哨兵值 = 硬阻挡（陡崖 / 地图外 / 当屏障的水）→ 直接跳过。
			// 关键：不跳过的话，A* 会"贴着这个天价硬穿过去" —— 那正是"再陡的山、水面都能给你找条路出来"的原因。
			if (EdgeCost >= HexImpassableCost)
			{
				continue;
			}

			const float TentG = GScore[Current] + EdgeCost;
			const float* GPtr = GScore.Find(Nb);
			if (!GPtr || TentG < *GPtr)
			{
				CameFrom.Add(Nb, Current);   // TMap::Add 对已有键覆盖
				GScore.Add(Nb, TentG);
				if (!Open.Contains(Nb))
				{
					Open.Add(Nb);
				}
			}
		}
	}

	// 开放列表耗尽仍到不了终点 = 真·不可达（被地形或实体围死）。
	// 这是"无路可达"最直接的证据：A* 在起点与终点之间找不到任何通路。
	UE_LOG(LogTemp, Warning,
		TEXT("[寻路] FindPath 不可达：(%d,%d)->(%d,%d)（Mover=%s）—— 起点与终点之间无任何通路"),
		Start.Q, Start.R, Goal.Q, Goal.R, Mover ? *Mover->GetName() : TEXT("-"));

	return Path;   // 空数组（不可达）
}

void UHexMapSubsystem::HighlightTile(const FHexCoord& Coord, EHexHighlightColor Color)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		Grid->HighlightTile(Coord, Color);
	}
}

void UHexMapSubsystem::SetTileFaction(const FHexCoord& Coord, EHexFaction Faction, bool bRefreshVisual)
{
	// 【守门 · 2026-09-24】设施与它脚下的格必须同阵营 —— "建筑是 A、所属格是 B"就是错位
	//（实测案例：农田#13 建成时 阵营=7 格归属=7，后来格子被人翻了，83 条建成行无一例外都对得上，
	//  ⇒ 错位全是"建成之后的某次涂色"造成的）。判据的家在 FilterPaintableTiles；
	//   这里只负责一件事：谁绕过了它，当场喊出来（喊的这行旁边就是行动谱，能对出是谁干的）。
	if (AHexEntity* Occupant = GetEntityAt(Coord))
	{
		const bool bForeignStructure = (Occupant->IsA<AHexBuilding>() || Occupant->IsA<AHexCity>())
			&& Occupant->Info.OwnerFaction != Faction;
		if (bForeignStructure)
		{
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[领地] 错位警告：%s @(%d,%d) 阵营=%s，脚下格却被涂成 %s —— 有涂色点绕过了 FilterPaintableTiles"),
				*Occupant->GetShortName(), Coord.Q, Coord.R,
				*StaticEnum<EHexFaction>()->GetNameStringByValue(static_cast<int64>(Occupant->Info.OwnerFaction)),
				*StaticEnum<EHexFaction>()->GetNameStringByValue(static_cast<int64>(Faction)));
		}
	}
	if (AHexGridManager* Grid = GetGridManager())
	{
		Grid->SetTileFaction(Coord, Faction, bRefreshVisual);
	}
}

void UHexMapSubsystem::RefreshTileFactionVisual(const FHexCoord& Coord)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		Grid->RefreshTileFactionVisual(Coord);
	}
}

bool UHexMapSubsystem::ResolveHitCoord(const FHitResult& Hit, FHexCoord& OutCoord) const
{
	OutCoord = FHexCoord{};
	if (!Hit.bBlockingHit)
	{
		return false;
	}

	// 命中实体：用实体缓存坐标（大实体命中点会落隔壁格，缓存才准）
	if (AHexEntity* Entity = Cast<AHexEntity>(Hit.GetActor()))
	{
		OutCoord = Entity->GetHexCoord();
		return true;
	}

	// 命中地形/地面：走网格管理器换算（相对网格原点 + 该网格的 HexSize），
	// 与材质的 GridOrigin/HexSize 同源，避免"线画对了但选格偏了"。
	if (const AHexGridManager* Grid = GetGridManager())
	{
		OutCoord = Grid->WorldToCoord(Hit.Location);
		return true;
	}

	// 没网格时回退旧行为（原点 0、HexSize 100）
	return UHexMathLibrary::ResolveHitCoord(Hit, OutCoord);
}

void UHexMapSubsystem::HighlightTiles(const TArray<FHexCoord>& Coords, EHexHighlightColor Color)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		for (const FHexCoord& Coord : Coords)
		{
			Grid->HighlightTile(Coord, Color);
		}
	}
}

void UHexMapSubsystem::SetTilesFaction(const TArray<FHexCoord>& Coords, EHexFaction Faction)
{
	for (const FHexCoord& Coord : Coords)
	{
		// 走单格入口（不再直连 Grid）：守门告警只有一个家，批量涂色同样被它盯着。
		SetTileFaction(Coord, Faction);
	}
}

TArray<FHexCoord> UHexMapSubsystem::FilterPaintableTiles(const TArray<FHexCoord>& Raw, EHexFaction Faction) const
{
	// 与城扩散共用的唯一判据：剔除"站着**别阵营**建筑/城池"的格。
	// 理由（原本写在 AHexCity::SpreadTerritory 里，现在只剩这一处）：设施与它脚下的格必须同阵营，
	//   否则会出现"设施是 A、所属格是 B"的错位；保留原归属即在该处形成飞地，也顺带阻断对方设施处的领地链。
	TArray<FHexCoord> Area;
	Area.Reserve(Raw.Num());
	for (const FHexCoord& C : Raw)
	{
		AHexEntity* Occupant = GetEntityAt(C);
		const bool bForeignStructure = Occupant
			&& (Occupant->IsA<AHexBuilding>() || Occupant->IsA<AHexCity>())
			&& Occupant->Info.OwnerFaction != Faction;
		if (!bForeignStructure)
		{
			Area.Add(C);
		}
	}
	return Area;
}

int32 UHexMapSubsystem::TakeOverStructuresInTiles(const TArray<FHexCoord>& Coords, EHexFaction NewFaction, AHexCity* NewOwnerCity)
{
	// 规则只有一条：**地的归属 = 地上的设施归属**（用户的原话：我的地块里不该有别人的房）。
	// 只接管建筑（AHexBuilding）：城的本格永远属于它自己的区域，不会"站在别人的地块里"。
	int32 Taken = 0;
	for (const FHexCoord& C : Coords)
	{
		AHexBuilding* B = Cast<AHexBuilding>(GetEntityAt(C));
		if (!B || B->Info.OwnerFaction == NewFaction)
		{
			continue; // 没设施 / 本来就是我方（自家设施不动）
		}

		// 1) 旧主城立刻摘出名单：不然它的 ProduceResources 还会把这座房的 YieldBonus 算在自己头上
		//    （"房已经是别人的、产出还记在我头上"是这类易主最容易漏的一处）。
		if (AHexCity* OldCity = B->OwnerCity)
		{
			OldCity->UnregisterBuilding(B);
		}

		// 2) 换主：阵营 + 归属城（可能无主），并重涂显示（一个家：RefreshFactionTint）。
		B->Info.OwnerFaction = NewFaction;
		B->OwnerCity = NewOwnerCity;
		if (NewOwnerCity)
		{
			NewOwnerCity->RegisterBuilding(B);
		}
		B->RefreshFactionTint();

		// 3) 脚下那格跟着走（先易帜再涂 ⇒ 涂色守门不会误报"设施与格不同阵营"）。
		SetTileFaction(C, NewFaction);
		++Taken;
	}
	return Taken;
}

int32 UHexMapSubsystem::OccupyRegionTiles(int32 RegionId, EHexFaction Faction)
{
	// 0 是"未划区"保留值（不是一个区域）；None 不是"谁的"（涂不出归属）。
	if (RegionId == 0 || Faction == EHexFaction::None)
	{
		return 0;
	}

	AHexGridManager* Grid = GetGridManager();
	if (!Grid)
	{
		return 0;
	}

	const TArray<FHexCoord> Raw = GetTilesOfRegion(RegionId);

	// 先接管地上的别阵营设施（无主：占领方是军队，没有城接手 ⇒ OwnerCity 置空），再涂色。
	// 这一步就是"我的地块里不留别人的房"；接管后 FilterPaintableTiles 基本不会再剔掉谁。
	const int32 TakenOver = TakeOverStructuresInTiles(Raw, Faction, nullptr);
	if (TakenOver > 0)
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[占领] 区域 %d：接管地上的别阵营设施 %d 座（连脚下格一起归 %s）"),
			RegionId, TakenOver,
			*StaticEnum<EHexFaction>()->GetNameStringByValue(static_cast<int64>(Faction)));
	}

	const TArray<FHexCoord> Area = FilterPaintableTiles(Raw, Faction);

	// "实际改动"要先数出来：一格都没变就不该算生效（收口据此不进谱，避免谱里出现空转的令）。
	int32 Changed = 0;
	for (const FHexCoord& C : Area)
	{
		FHexTile Tile;
		if (!Grid->FindTile(C, Tile) || Tile.OwnerFaction != Faction)
		{
			++Changed;
		}
	}
	if (Changed == 0)
	{
		return 0;
	}

	SetTilesFaction(Area, Faction);

	// 打格数：占领会牵动补给连通（补给 BFS 走己方染色格），出问题时"这次涂了多少格"是第一现场。
	UE_LOG(LogVariantStrategy, Log, TEXT("[占领] 区域 %d → %s：%d 格（区域共 %d 格，跳过别阵营设施 %d 格）"),
		RegionId,
		*StaticEnum<EHexFaction>()->GetNameStringByValue(static_cast<int64>(Faction)),
		Changed, Raw.Num(), Raw.Num() - Area.Num());
	return Changed;
}

int32 UHexMapSubsystem::CountRegionTilesOfFaction(int32 RegionId, EHexFaction Faction) const
{
	// 0 = 未划区（不是一个区域）
	if (RegionId == 0)
	{
		return 0;
	}
	int32 Count = 0;
	if (const AHexGridManager* Grid = GetGridManager())
	{
		for (const FHexCoord& C : Grid->GetTilesOfRegion(RegionId))
		{
			FHexTile Tile;
			if (Grid->FindTile(C, Tile) && Tile.OwnerFaction == Faction)
			{
				++Count;
			}
		}
	}
	return Count;
}

int32 UHexMapSubsystem::AllocateRegionId()
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		return Grid->AllocateRegionId();
	}
	return 0;   // 没有网格：0 = 未划区（调用方拿 0 就当划区失败，不会写出幽灵区域）
}

int32 UHexMapSubsystem::ClaimRegionTiles(const TArray<FHexCoord>& Coords, int32 RegionId, const FHexCoord& AnchorCoord)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		return Grid->ClaimRegionTiles(Coords, RegionId, AnchorCoord);
	}
	return 0;
}

int32 UHexMapSubsystem::GetRegionIdAt(const FHexCoord& Coord) const
{
	if (const AHexGridManager* Grid = GetGridManager())
	{
		return Grid->GetRegionIdAt(Coord);
	}
	return 0;
}

TArray<FHexCoord> UHexMapSubsystem::GetTilesOfRegion(int32 RegionId) const
{
	if (const AHexGridManager* Grid = GetGridManager())
	{
		return Grid->GetTilesOfRegion(RegionId);
	}
	return TArray<FHexCoord>();
}

bool UHexMapSubsystem::IsUnitSupplied(const FHexCoord& UnitCoord, EHexFaction Faction) const
{
	if (Faction == EHexFaction::None) return false;

	AHexGridManager* Grid = GetGridManager();
	if (!Grid) return false;

	// 领地是唯一系统：补给线即"连回己方城池的己方涂色链"。
	// 起点：部队脚下那格必须是己方涂色（行军踩过会持久染成己方，故正常情况下成立；
	// 被围困在敌方/中立格则视为断绝）。
	// 本函数只读：连通与否只回答"有没有兵站"，绝不回写地块归属。
	FHexTile Start;
	if (!Grid->FindTile(UnitCoord, Start) || Start.OwnerFaction != Faction)
	{
		return false;
	}

	// BFS：沿「己方领地」相邻格扩展，命中己方城池即代表兵站连通（补给正常）。
	TArray<FHexCoord> Queue;
	TSet<FHexCoord> Visited;
	Queue.Add(UnitCoord);
	Visited.Add(UnitCoord);

	int32 Head = 0;
	while (Head < Queue.Num())
	{
		const FHexCoord Cur = Queue[Head++];

		FHexTile Tile;
		if (Grid->FindTile(Cur, Tile))
		{
			// 己方城池（涂色 + 城）即母城 → 供给连通
			if (Tile.ContentType == EHexContentType::City && Tile.OwnerFaction == Faction)
			{
				return true;
			}
		}

		for (const FHexCoord& N : UHexMathLibrary::GetHexNeighbors(Cur))
		{
			if (Visited.Contains(N)) continue;
			FHexTile NT;
			if (Grid->FindTile(N, NT) && NT.OwnerFaction == Faction)
			{
				Visited.Add(N);
				Queue.Add(N);
			}
		}
	}
	return false;
}

void UHexMapSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// 领地不每回合重算：初始由每座城 OnGridRegistered→SpreadTerritory 染自己的势力范围，
	// 之后领地只由"行军占领(SetTileFaction)/攻城易主(CaptureCity→SpreadTerritory)"改变。
	// 这是三国志14 真实机制：补给线=兵身后持久染出的己方领地链，被敌方占一格才断，城不会被动刷色。
}

