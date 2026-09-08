// HexMapSubsystem.cpp

#include "HexMapSubsystem.h"
#include "HexEntity.h"
#include "HexSoldier.h"          // Cast<AHexSoldier>（查敌方军队用）
#include "HexCity.h"             // Cast<AHexCity>（GetCitiesOfFaction 用）/ GetTroops 等完整定义
#include "HexMathLibrary.h"      // ResolveHitCoord / WorldToHex / HexToWorld / HexDistance / GetHexNeighbors
#include "TurnSubsystem.h"       // 订阅 OnTurnAdvanced 做每回合领地重算
#include "DiplomacySubsystem.h"  // IsHostileFaction（敌对判定统一走外交，修复盟友互殴）
#include "Kismet/GameplayStatics.h"
#include "Algo/Reverse.h"        // FindPath 回溯路径反转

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

	// 全量登记完成：先重算势力圈底层，再按连通性推导全部有效领地（占领线 + 占用 + 势力圈）。
	RecomputeSphere();
	RecomputeTerritory();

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

	// 单格归属稍后由 InitAllEntities 末尾的 RecomputeSphere + RecomputeTerritory 统一推导，这里不单独刷。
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
			UE_LOG(LogTemp, Warning,
				TEXT("[HexMap] UpdateEntityCell: 目标格 (%d,%d) 已被其他实体占用，跳过迁移。"),
				NewCoord.Q, NewCoord.R);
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

	// 归属(领地)重算集中在 HexSoldier::MoveAlongPath 末尾统一跑 RecomputeTerritory()，
	// 这样行军沿途写下的"占领线"(ClaimFaction) 会与本步落子一并纳入连通性判定，避免"走一格回弹一格"。

	// 回填实体坐标（唯一写入点）
	Entity->SetCachedHexCoord(NewCoord);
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
	if (bEnableSoldierPool && Class->IsChildOf(AHexSoldier::StaticClass()))
	{
		if (AHexSoldier* Reused = AcquireSoldierFromPool())
		{
			++PoolHits;
			Reused->SetActorLocation(SpawnLocation);
			Reused->ResetForReuse(Info);
			Reused->SetActorHiddenInGame(false);
			Reused->SetActorEnableCollision(true);
			Reused->SetActorTickEnabled(true);
			InitEntity(Reused); // 重新算坐标 + 写 Registry + 占格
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

AHexSoldier* UHexMapSubsystem::AcquireSoldierFromPool()
{
	for (int32 i = SoldierPool.Num() - 1; i >= 0; --i)
	{
		AHexSoldier* S = SoldierPool[i].Get();
		if (S && S->IsValidLowLevel() && !S->IsUnreachable())
		{
			SoldierPool.RemoveAt(i);
			return S;
		}
		SoldierPool.RemoveAt(i);
	}
	return nullptr;
}

void UHexMapSubsystem::ReleaseEntity(AHexEntity* Entity)
{
	if (!Entity || Entity->bInPool)
	{
		return;
	}

	// 通知实体自身清理（清任务/停动画/清对外引用由子类 OnReleased 负责）
	Entity->OnReleased();
	++ReleaseCount;
	// 移出登记表 + 清占格（UnregisterEntity 内部会按连通性重算领地）
	UnregisterEntity(Entity->GetHexCoord(), Entity);

	Entity->SetActorHiddenInGame(true);
	Entity->SetActorEnableCollision(false);
	Entity->SetActorTickEnabled(false);
	Entity->bInPool = true;

	// 仅士兵入池；城/建筑/PendingKill 或溢出池上限则真销毁
	if (AHexSoldier* S = Cast<AHexSoldier>(Entity))
	{
		if (bEnableSoldierPool && SoldierPool.Num() < MaxSoldierPoolSize)
		{
			SoldierPool.Add(S);
			PoolPeak = FMath::Max(PoolPeak, SoldierPool.Num());
			return;
		}
	}
	Entity->Destroy();
}

int32 UHexMapSubsystem::VerifyPool()
{
	int32 Problems = 0;

	// 1) 池中兵自身不变量：必须停用、未登记、无任务（否则复用会串味或挡路）
	for (int32 i = 0; i < SoldierPool.Num(); ++i)
	{
		AHexSoldier* S = SoldierPool[i].Get();
		if (!S)
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] 池中第 %d 项为失效指针（悬挂条目未清理）"), i);
			continue;
		}
		const FString N = S->GetName();
		if (!S->bInPool)
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但 bInPool=false"), *N);
		}
		if (!S->IsHidden())
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但未隐藏（会被看见/渲染）"), *N);
		}
		if (S->GetActorEnableCollision())
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 在池中但碰撞未关闭（会挡寻路/命中）"), *N);
		}
		if (S->IsActorTickEnabled())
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

	// 2) 悬空检测：在场兵的任务目标不得指向池中停用兵（验证 bInPool 契约是否被各处遵守）
	for (AHexEntity* E : GetAllEntities())
	{
		AHexSoldier* S = Cast<AHexSoldier>(E);
		if (!S || S->bInPool)
		{
			continue;
		}
		AHexEntity* T = S->CurrentMission.TargetEntity;
		if (T && T->bInPool)
		{
			++Problems;
			UE_LOG(LogTemp, Error, TEXT("[PoolVerify] %s 的任务目标 %s 已回收入池（悬空引用，应被判 Gone）"),
				*S->GetName(), *T->GetName());
		}
	}

	// 3) 池容量
	if (SoldierPool.Num() > MaxSoldierPoolSize)
	{
		++Problems;
		UE_LOG(LogTemp, Error, TEXT("[PoolVerify] 池大小 %d 超过上限 %d"), SoldierPool.Num(), MaxSoldierPoolSize);
	}

	UE_LOG(LogTemp, Log, TEXT("[PoolVerify] 完成：问题=%d | 复用=%d 新建=%d 回收=%d 池中=%d 峰值=%d"),
		Problems, PoolHits, PoolMisses, ReleaseCount, SoldierPool.Num(), PoolPeak);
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

			// 占用者消失：重算领地。若该格的占领线已与本土断开则回弹敌色，否则仍归原方。
			RecomputeTerritory();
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

		// 敌对判定：与全局外交规则统一走 UDiplomacySubsystem::IsHostileFaction，
		// 而非朴素的"非中立且非我方"。否则结盟/和睦阵营会被战术自动索敌当成敌人互殴（自相残杀）。
		// 外交子系统缺失时回退到旧行为（全阵营敌对），保证不出现更糟的回归。
		const EHexFaction Other = Entity->Info.OwnerFaction;
		bool bHostile;
		if (UDiplomacySubsystem* Dip = GetWorld()->GetSubsystem<UDiplomacySubsystem>())
		{
			bHostile = Dip->IsHostileFaction(RefFaction, Other);
		}
		else
		{
			bHostile = (Other != EHexFaction::Neutral && Other != RefFaction);
		}
		if (!bHostile)
		{
			continue;
		}

		if (AHexSoldier* Soldier = Cast<AHexSoldier>(Entity))
		{
			Result.Add(Soldier);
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

	return Result;
}

bool UHexMapSubsystem::HasHostileSoldierNearby(const FHexCoord& CenterCoord, EHexFaction QueryFaction, int32 Radius) const
{
	if (Radius < 0)
	{
		return false;
	}

	// 只枚举半径内的格子（含中心），逐格查登记表——不是全表扫描。
	TArray<FHexCoord> Tiles = UHexMathLibrary::GetTilesInRange(CenterCoord, Radius);

	// 参考阵营：同 FindHostileSoldiersInRange，优先取 CenterCoord 实体的真实阵营，免疫蓝图误传 QueryFaction。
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
		// 排除中心格自身
		if (Coord == CenterCoord)
		{
			continue;
		}

		AHexEntity* Entity = GetEntityAt(Coord);
		if (!Entity)
		{
			continue;
		}

		if (Entity->Info.EntityType != EHexContentType::Soldier)
		{
			continue;
		}

		// 敌对判定：与全局外交规则统一走 IsHostileFaction，避免结盟/和睦阵营被当成敌人。
		const EHexFaction Other = Entity->Info.OwnerFaction;
		bool bHostile;
		if (UDiplomacySubsystem* Dip = GetWorld()->GetSubsystem<UDiplomacySubsystem>())
		{
			bHostile = Dip->IsHostileFaction(RefFaction, Other);
		}
		else
		{
			bHostile = (Other != EHexFaction::Neutral && Other != RefFaction);
		}
		if (!bHostile)
		{
			continue;
		}

		return true;
	}

	return false;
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
	OutLocation = Grid->GetActorLocation() + UHexMathLibrary::HexToWorld(Coord, Grid->HexSize);
	return true;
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

	// 吸到格子中心（加回网格世界原点）
	OutSnapLocation = Grid->GetActorLocation() + UHexMathLibrary::HexToWorld(Coord, Grid->HexSize);
	return true;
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

			const float TentG = GScore[Current] + NbTile.GetEnterCost();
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

	return Path;   // 开放列表耗尽仍到不了终点 -> 空数组（不可达）
}

void UHexMapSubsystem::HighlightTile(const FHexCoord& Coord, EHexHighlightColor Color)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		Grid->HighlightTile(Coord, Color);
	}
}

void UHexMapSubsystem::SetTileFaction(const FHexCoord& Coord, EHexFaction Faction)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		Grid->SetTileFaction(Coord, Faction);
	}
}

bool UHexMapSubsystem::ResolveHitCoord(const FHitResult& Hit, FHexCoord& OutCoord) const
{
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
	if (AHexGridManager* Grid = GetGridManager())
	{
		for (const FHexCoord& Coord : Coords)
		{
			Grid->SetTileFaction(Coord, Faction);
		}
	}
}

void UHexMapSubsystem::SetTilesSphere(const TArray<FHexCoord>& Coords, EHexFaction Faction)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		Grid->SetTilesSphere(Coords, Faction);
	}
}

void UHexMapSubsystem::SetTileClaim(const FHexCoord& Coord, EHexFaction Faction)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		Grid->SetTileClaim(Coord, Faction);
	}
}

void UHexMapSubsystem::SetTilesClaim(const TArray<FHexCoord>& Coords, EHexFaction Faction)
{
	if (AHexGridManager* Grid = GetGridManager())
	{
		Grid->SetTilesClaim(Coords, Faction);
	}
}

void UHexMapSubsystem::RecomputeSphere()
{
	AHexGridManager* Grid = GetGridManager();
	if (!Grid) return;

	// 收集所有城池（跨阵营）。势力圈归属规则：每格归「离它最近、且在该城补给范围
	// （CaptureSpreadRadius）内」的城池所属势力；无任何城覆盖则中立（None）。
	TArray<AHexCity*> Cities;
	for (const TPair<FHexCoord, TWeakObjectPtr<AHexEntity>>& Pair : Registry)
	{
		if (AHexCity* City = Cast<AHexCity>(Pair.Value.Get()))
		{
			if (City->IsValidLowLevelFast())
			{
				Cities.Add(City);
			}
		}
	}

	const TArray<FHexCoord> Coords = Grid->GetAllCoords();
	for (const FHexCoord& C : Coords)
	{
		EHexFaction Best = EHexFaction::None;
		int32 BestDist = TNumericLimits<int32>::Max();
		for (AHexCity* City : Cities)
		{
			const int32 D = UHexMathLibrary::HexDistance(C, City->GetHexCoord());
			if (D <= City->CaptureSpreadRadius && D < BestDist)
			{
				Best = City->Info.OwnerFaction;
				BestDist = D;
			}
		}
		Grid->SetTileSphere(C, Best);
	}
}

void UHexMapSubsystem::RecomputeTerritory()
{
	AHexGridManager* Grid = GetGridManager();
	if (!Grid) return;

	const TArray<FHexCoord> Coords = Grid->GetAllCoords();
	if (Coords.Num() == 0) return;

	// 占用者阵营（无则中立）
	auto OccupantFaction = [&](const FHexCoord& C) -> EHexFaction
	{
		if (AHexEntity* E = GetEntityAt(C)) return E->Info.OwnerFaction;
		return EHexFaction::None;
	};

	// 1) 收集各阵营"种子"：己方城势力圈 或 己方占用格（城/兵/建筑踩着的那格）。
	TMap<int32, TArray<FHexCoord>> Seeds;
	for (const FHexCoord& C : Coords)
	{
		FHexTile T; if (!Grid->FindTile(C, T)) continue;
		EHexFaction Seed = EHexFaction::None;
		if (T.SphereFaction != EHexFaction::None)
		{
			Seed = T.SphereFaction;
		}
		else
		{
			const EHexFaction Occ = OccupantFaction(C);
			if (Occ != EHexFaction::None) Seed = Occ;
		}
		if (Seed != EHexFaction::None) Seeds.FindOrAdd((int32)Seed).Add(C);
	}

	// 2) 连通性泛洪：从各阵营种子，沿「己方势力圈 ∪ 己方占领线(ClaimFaction) ∪ 己方占用」相邻格扩展。
	//    敌方占用的格阻断且不计入该阵营；记录每格"哪些阵营的洪流抵达过"(连通集合)。
	//    占领线连得上本土就算连通，被切断就不在连通集合里（→ 视为孤立、回弹）。
	TMap<FHexCoord, TSet<int32>> Reach;
	for (const TPair<int32, TArray<FHexCoord>>& Pair : Seeds)
	{
		const EHexFaction F = (EHexFaction)Pair.Key;
		TArray<FHexCoord> Queue = Pair.Value;
		TSet<FHexCoord> Visited;
		int32 Head = 0;
		while (Head < Queue.Num())
		{
			const FHexCoord C = Queue[Head++];
			if (Visited.Contains(C)) continue;
			Visited.Add(C);
			Reach.FindOrAdd(C).Add((int32)F);

			for (const FHexCoord& N : UHexMathLibrary::GetHexNeighbors(C))
			{
				FHexTile NT; if (!Grid->FindTile(N, NT)) continue;
				const EHexFaction NOcc = OccupantFaction(N);
				if (NOcc != EHexFaction::None && NOcc != F) continue; // 敌方占用：阻断且不算己方
				const bool bEligible = (NT.SphereFaction == F) || (NT.ClaimFaction == F) || (NOcc == F);
				if (bEligible && !Visited.Contains(N)) Queue.Add(N);
			}
		}
	}

	// 3) 应用：按优先级解析每格归属，解决多阵营同时连通的争夺（如敌城势力圈与我方占领线重叠）——
	//    ① 占领线优先：行军持久写下的 ClaimFaction 且确实连通回本土 → 归你（压过敌方势力圈）；
	//    ② 占用者：无占领线时，谁踩着归谁；
	//    ③ 势力圈：否则归覆盖到该格的城所属势力；
	//    ④ 兜底：仅单一阵营连通则归它；都连不上则回弹到底层势力圈(SphereFaction，可能已是敌色)。
	for (const FHexCoord& C : Coords)
	{
		FHexTile T; if (!Grid->FindTile(C, T)) continue;
		const TSet<int32>* Rs = Reach.Find(C);

		EHexFaction Final = EHexFaction::None;
		if (Rs && Rs->Num() > 0)
		{
			bool bResolved = false;
			// ① 占领线（已连通）优先
			for (const int32 Fv : *Rs)
			{
				if (T.ClaimFaction == (EHexFaction)Fv) { Final = (EHexFaction)Fv; bResolved = true; break; }
			}
			// ② 占用者
			if (!bResolved)
			{
				for (const int32 Fv : *Rs)
				{
					if (OccupantFaction(C) == (EHexFaction)Fv) { Final = (EHexFaction)Fv; bResolved = true; break; }
				}
			}
			// ③ 势力圈
			if (!bResolved)
			{
				for (const int32 Fv : *Rs)
				{
					if (T.SphereFaction == (EHexFaction)Fv) { Final = (EHexFaction)Fv; bResolved = true; break; }
				}
			}
			// ④ 兜底：单一连通阵营
			if (!bResolved)
			{
				Final = (EHexFaction)(*Rs->begin());
			}
		}
		else
		{
			// 没任何阵营连通：回弹到底层势力圈（可能已是敌色）
			Final = T.SphereFaction;
		}
		Grid->SetTileFaction(C, Final);
	}
}

bool UHexMapSubsystem::IsUnitSupplied(const FHexCoord& UnitCoord, EHexFaction Faction) const
{
	if (Faction == EHexFaction::None) return false;

	AHexGridManager* Grid = GetGridManager();
	if (!Grid) return false;

	// 领地是唯一系统：补给线即"连回己方城池的己方领地链"。
	// 起点：部队脚下那格必须是己方领地（行军踩过会持久染成己方，故正常情况下成立；
	// 被围困在敌方/中立格则视为断绝）。
	FHexTile Start;
	if (!Grid->FindTile(UnitCoord, Start) || Start.TerritoryFaction != Faction)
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
			// 己方城池（领地 + 城）即母城 → 供给连通
			if (Tile.ContentType == EHexContentType::City && Tile.TerritoryFaction == Faction)
			{
				return true;
			}
		}

		for (const FHexCoord& N : UHexMathLibrary::GetHexNeighbors(Cur))
		{
			if (Visited.Contains(N)) continue;
			FHexTile NT;
			if (Grid->FindTile(N, NT) && NT.TerritoryFaction == Faction)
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

