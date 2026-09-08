// HexGridManager.cpp

#include "HexGridManager.h"
#include "HexMapSubsystem.h"
#include "SubSystem/DiplomacySubsystem.h"  // 阵营调色板槽位（与实体染色同一来源）

// 取阵营对应的地板调色板槽位（统一来源）。取不到子系统时回退原始枚举值，保证不崩。
static int32 GetFactionPaletteIndex(AHexGridManager* Self, EHexFaction F)
{
	if (Self && Self->GetWorld())
	{
		if (const UDiplomacySubsystem* Dip = Self->GetWorld()->GetSubsystem<UDiplomacySubsystem>())
		{
			return Dip->GetFactionPaletteIndex(F);
		}
	}
	return static_cast<int32>(static_cast<uint8>(F));
}

AHexGridManager::AHexGridManager()
{
	PrimaryActorTick.bCanEverTick = false;

	// 创建 HISM 并设为根组件
	HexMesh = CreateDefaultSubobject<UHierarchicalInstancedStaticMeshComponent>(TEXT("HexMesh"));
	SetRootComponent(HexMesh);

}

void AHexGridManager::BeginPlay()
{
	Super::BeginPlay();

	// 把自己登记进地图子系统，供 HexEntity 统一取用（不再各自 GetActorOfClass）
	if (UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>())
	{
		MapSys->RegisterGridManager(this);
	}

	if (AutoGenerateRadius > 0)
	{
		GenerateHexGrid(AutoGenerateRadius);
	}
}

// ---- 辅助：坐标 → Actor 本地坐标（供 ISM AddInstance 使用） ----

FVector AHexGridManager::HexToLocalPosition(const FHexCoord& Coord) const
{
	// UHexMathLibrary::HexToWorld 返回的就是平顶六边形的世界偏移，我们当成 Actor 本地坐标即可
	return UHexMathLibrary::HexToWorld(Coord, HexSize);
}

// ---- 生成 / 清空 ----

void AHexGridManager::GenerateHexGrid(int32 Radius)
{
	if (Radius <= 0)
	{
		return;
	}

	// 必须设置 StaticMesh 才能 AddInstance，否则必崩
	if (!HexMesh || !ensureMsgf(HexMesh->GetStaticMesh(), TEXT("HexGridManager: HexMesh has no StaticMesh assigned! Assign one in the Details panel.")))
	{
		return;
	}

	ClearAll();

	// 预分配：六边形半径 R 的格子总数 = 1 + 6 * R * (R + 1) / 2 = 1 + 3*R*(R+1)
	const int32 EstimatedCount = 1 + 3 * Radius * (Radius + 1);

	TileMap.Reserve(EstimatedCount);
	InstanceToCoord.Reserve(EstimatedCount);
	// HISM 不支持 Reserve，但可以通过预分配 transform 数组提升性能
	// 这里逐个添加也能接受，因为只是初始化时跑一次

	for (int32 q = -Radius; q <= Radius; ++q)
	{
		const int32 r1 = FMath::Max(-Radius, -q - Radius);
		const int32 r2 = FMath::Min(Radius, -q + Radius);
		for (int32 r = r1; r <= r2; ++r)
		{
			AddTile(FHexCoord(q, r));
		}
	}

	UE_LOG(LogTemp, Log, TEXT("[Gen] this=%p Name=%s Radius=%d"), this, *GetName(), Radius);
	UE_LOG(LogTemp, Log, TEXT("HexGridManager: Generated %d tiles (Radius=%d)"), GetTileCount(), Radius);
}

void AHexGridManager::ClearAll()
{
	HexMesh->ClearInstances();
	TileMap.Empty();
	InstanceToCoord.Empty();
}

// ---- 添加 / 移除 ----

int32 AHexGridManager::AddTile(const FHexCoord& Coord)
{
	if (TileMap.Contains(Coord))
	{
		UE_LOG(LogTemp, Warning, TEXT("HexGridManager: Coord (%d,%d) already registered"), Coord.Q, Coord.R);
		return INDEX_NONE;
	}

	// 安全保险：如果没设置 StaticMesh，AddInstance 会崩溃
	if (!ensureMsgf(HexMesh && HexMesh->GetStaticMesh(), TEXT("HexGridManager: Cannot AddTile — HexMesh has no StaticMesh!")))
	{
		return INDEX_NONE;
	}

	const FVector LocalPos = HexToLocalPosition(Coord);
	const FTransform LocalTransform(FRotator::ZeroRotator, LocalPos, FVector::OneVector);
	const int32 InstanceID = HexMesh->AddInstance(LocalTransform);
	UE_LOG(LogTemp, Log, TEXT("[AddTile] this=%p Coord(%d,%d) -> InstanceID=%d"), this, Coord.Q, Coord.R, InstanceID);

	// 正向表
	TileMap.Add(Coord, FHexTile(InstanceID));

	// 反向索引：扩容并用 Sentinel 填充空洞
	if (InstanceID >= InstanceToCoord.Num())
	{
		const int32 OldNum = InstanceToCoord.Num();
		InstanceToCoord.SetNum(InstanceID + 1);
		for (int32 i = OldNum; i < InstanceToCoord.Num(); ++i)
		{
			InstanceToCoord[i] = FHexCoord(TNumericLimits<int32>::Min(), TNumericLimits<int32>::Min());
		}
	}

	InstanceToCoord[InstanceID] = Coord;
	return InstanceID;
}

bool AHexGridManager::RemoveTile(const FHexCoord& Coord)
{
	const FHexTile* Tile = TileMap.Find(Coord);
	if (!Tile)
	{
		return false;
	}

	const int32 RemoveID = Tile->InstanceID;
	const int32 LastID = HexMesh->GetInstanceCount() - 1;
	UE_LOG(LogTemp, Log, TEXT("[RemoveTile] Coord(%d,%d) RemoveID=%d LastID=%d"), Coord.Q, Coord.R, RemoveID, LastID);

	if (RemoveID != LastID)
	{
		// swap-and-pop：把最后一个实例移动到被删的位置
		FTransform LastTransform;
		if (HexMesh->GetInstanceTransform(LastID, LastTransform, false))
		{
			HexMesh->UpdateInstanceTransform(RemoveID, LastTransform, false, false, false);
		}

		// 找到最后一个实例对应的坐标，更新它的 InstanceID
		FHexCoord LastCoord;
		if (FindCoordByInstance(LastID, LastCoord))
		{
			TileMap[LastCoord].InstanceID = RemoveID;
			InstanceToCoord[RemoveID] = LastCoord;
		}
	}

	// 移除最后一个实例（不会影响前面的索引）
	HexMesh->RemoveInstance(LastID);

	// 清理反向数组最后一个位置
	if (InstanceToCoord.IsValidIndex(LastID))
	{
		InstanceToCoord[LastID] = FHexCoord(TNumericLimits<int32>::Min(), TNumericLimits<int32>::Min());
	}

	TileMap.Remove(Coord);
	return true;
}

// ---- 查询 ----

bool AHexGridManager::FindTile(const FHexCoord& Coord, FHexTile& OutTile) const
{
	const FHexTile* Found = TileMap.Find(Coord);
	if (Found)
	{
		OutTile = *Found;
		return true;
	}
	return false;
}

bool AHexGridManager::FindCoordByInstance(int32 InstanceID, FHexCoord& OutCoord) const
{
	UE_LOG(LogTemp, Log, TEXT("[FindCoordByInstance] InstanceID=%d ValidIndex=%d"), InstanceID, InstanceToCoord.IsValidIndex(InstanceID));
	if (InstanceToCoord.IsValidIndex(InstanceID))
	{
		const FHexCoord& Coord = InstanceToCoord[InstanceID];
		if (Coord.Q != TNumericLimits<int32>::Min()) // Sentinel 检查
		{
			OutCoord = Coord;
			UE_LOG(LogTemp, Log, TEXT("[FindCoordByInstance] -> Coord(%d,%d)"), Coord.Q, Coord.R);
			return true;
		}
	}
	return false;
}

TArray<FHexCoord> AHexGridManager::GetAllCoords() const
{
	TArray<FHexCoord> Result;
	TileMap.GetKeys(Result);
	return Result;
}

// ---- 单格写入（占用层）----

bool AHexGridManager::SetTileContent(const FHexCoord& Coord, EHexContentType Type, EHexFaction Faction, bool bBlock)
{
	FHexTile* Tile = TileMap.Find(Coord);
	if (!Tile)
	{
		return false;
	}
	Tile->ContentType = Type;
	Tile->bBlockMovement = bBlock;

	// 同步阵营到材质槽0（底色配色）。需 NumCustomDataFloats >= 2。
	// 领地格（TerritoryFaction != None）底色由城池持久染定，实体占用不得覆盖，否则士兵路过会把领地刷成默认色。
	if (Tile->TerritoryFaction == EHexFaction::None)
	{
		Tile->OwnerFaction = Faction;
		if (HexMesh && HexMesh->NumCustomDataFloats > HexCD_Faction)
		{
			// true：运行时改阵营底色也要重新上传实例缓冲，否则画面停在旧值（攻城易主不刷新）。
			HexMesh->SetCustomDataValue(Tile->InstanceID, HexCD_Faction,
				static_cast<float>(GetFactionPaletteIndex(this, Faction)), true);
		}
	}
	return true;
}

bool AHexGridManager::ClearTileContent(const FHexCoord& Coord)
{
	FHexTile* Tile = TileMap.Find(Coord);
	if (!Tile)
	{
		return false;
	}
	const EHexContentType OldType = Tile->ContentType;   // 清前先记类型，用于判断城池销毁是否撤领地
	Tile->ContentType = EHexContentType::None;
	Tile->bBlockMovement = false;

	// 领地格：实体移动/清场不得把持久底色刷掉（此前士兵路过会把领地清成默认色）。
	// 但城池自身格销毁时领地随城一并撤掉，避免鬼影（其余领地块的清理由 SpreadTerritory 重染负责）。
	if (Tile->TerritoryFaction == EHexFaction::None || OldType == EHexContentType::City)
	{
		Tile->OwnerFaction = EHexFaction::Neutral;
		Tile->TerritoryFaction = EHexFaction::None;
		if (HexMesh && HexMesh->NumCustomDataFloats > HexCD_Faction)
		{
			// true：运行时清内容也要刷新实例缓冲。
			HexMesh->SetCustomDataValue(Tile->InstanceID, HexCD_Faction,
				static_cast<float>(GetFactionPaletteIndex(this, EHexFaction::Neutral)), true);
		}
	}
	return true;
}

void AHexGridManager::SetTileFaction(const FHexCoord& Coord, EHexFaction Faction)
{
	FHexTile* Tile = TileMap.Find(Coord);
	if (!Tile)
	{
		return;
	}
	Tile->OwnerFaction = Faction;
	Tile->TerritoryFaction = Faction;   // 标记持久领地，实体占用/移动不再覆盖此格底色
	if (HexMesh && HexMesh->NumCustomDataFloats > HexCD_Faction)
	{
		// true：运行时改阵营（如破城易主）必须重新上传实例缓冲，否则屏幕不刷新。
		HexMesh->SetCustomDataValue(Tile->InstanceID, HexCD_Faction,
			static_cast<float>(GetFactionPaletteIndex(this, Faction)), true);
	}
}

void AHexGridManager::SetTileSphere(const FHexCoord& Coord, EHexFaction Faction)
{
	if (FHexTile* Tile = TileMap.Find(Coord))
	{
		Tile->SphereFaction = Faction;
	}
}

void AHexGridManager::SetTilesSphere(const TArray<FHexCoord>& Coords, EHexFaction Faction)
{
	for (const FHexCoord& C : Coords)
	{
		SetTileSphere(C, Faction);
	}
}

void AHexGridManager::SetTileClaim(const FHexCoord& Coord, EHexFaction Faction)
{
	if (FHexTile* Tile = TileMap.Find(Coord))
	{
		Tile->ClaimFaction = Faction;
	}
}

void AHexGridManager::SetTilesClaim(const TArray<FHexCoord>& Coords, EHexFaction Faction)
{
	for (const FHexCoord& C : Coords)
	{
		SetTileClaim(C, Faction);
	}
}


TArray<FHexCoord> AHexGridManager::GetAllTileCoords() const
{
	TArray<FHexCoord> Out;
	TileMap.GenerateKeyArray(Out);
	return Out;
}

// ---- 高光（写槽1，颜色索引） ----

void AHexGridManager::HighlightTile(const FHexCoord& Coord, EHexHighlightColor Color)
{
	FHexTile Tile;
	if (!FindTile(Coord, Tile))
	{
		// 地图外/已删除的格子：悬停或差量清场时常见，静默返回即可，不要刷 Warning。
		return;
	}

	// 需要 NumCustomDataFloats >= 2（槽1 = 高光颜色索引）。组件 Details 里设置。
	if (!HexMesh || HexMesh->NumCustomDataFloats <= HexCD_Highlight)
	{
		UE_LOG(LogTemp, Warning, TEXT("HexGridManager: HighlightTile failed — set NumCustomDataFloats to at least 2 on HexMesh component"));
		return;
	}

	// 写入枚举索引（0=关闭 / 1=白 / 2=绿 …），材质按索引查内置配色表叠加对应高光色。
	// 仅传 1 个 float（槽1），不增加 NumCustomDataFloats。
	// true：运行时高光变化（悬停移动、栈顶切换、撤来源）必须重新上传实例缓冲，否则画面停在旧值。
	HexMesh->SetCustomDataValue(Tile.InstanceID, HexCD_Highlight,
		static_cast<float>(static_cast<uint8>(Color)), true);
}
