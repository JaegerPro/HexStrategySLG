// HexGridManager.cpp

#include "HexGridManager.h"
#include "Engine/World.h"              // LineTraceSingleByChannel（地形高度射线）
#include "CollisionQueryParams.h"      // FCollisionQueryParams
// 【阶段 4 断环】这里原本 include 了 HexMapSubsystem.h / SubSystem/DiplomacySubsystem.h（Core 反向依赖上层）。
// 现在阵营色改为注入、登记改由组装点负责，Core 不再认识任何 SubSystem —— 这两个 include 已删。
#include "Engine/Texture2D.h"              // 归属查询表（运行时贴图）
#include "Engine/Texture.h"                // FTexturePlatformData
#include "Components/SceneComponent.h"     // 纯逻辑 Actor 的根组件
#include "Materials/MaterialInstanceDynamic.h" // 给地形材质设贴图参数
#include "EngineUtils.h"                   // TActorIterator（找地形）
#include "LandscapeProxy.h"                // ALandscapeProxy
#include "LandscapeComponent.h"            // ULandscapeComponent
#include "WaterBodyActor.h"                // AWaterBody（自动判定水体范围）
#include "WaterBodyComponent.h"            // UWaterBodyComponent::GetWaterSurfaceInfoAtLocation
#include "WaterSplineComponent.h"          // UWaterSplineComponent（沿样条取真实形状）
#include "WaterSplineMetadata.h"           // RiverWidth（河宽：半宽，from center）

// 归属 → 查询表颜色：中立 / 无效 = 该格底板色（NeutralColor，默认草地绿）；
// 真实阵营 = 上层注入的阵营色。材质直接把这个颜色当最终底色显示，不需要 alpha 遮罩。
// 【阶段 4 断环】原实现直接 GetSubsystem<UDiplomacySubsystem>() 取色 —— 那是 Core 反向依赖上层。
// 现在改为注入（见头文件 SetFactionColorProvider）；未注入时与历史一致（灰），不会崩。
FLinearColor AHexGridManager::ResolveFactionTexColor(EHexFaction F, const FLinearColor& NeutralColor) const
{
	if (F == EHexFaction::Neutral || F == EHexFaction::None)
	{
		return NeutralColor;   // 中立/无效 = 该格地形色（水蓝/低地绿/丘陵土黄/岩灰）
	}
	// 唯一色源：全局风格表（空表回退灰，与历史一致）。不再需要注入、不认识任何子系统。
	return FactionColorProvider ? FactionColorProvider(F) : FLinearColor::Gray;
}

// 点是否在 XY 多边形内部（射线法）。用来把"湖"的闭合样条轮廓当多边形做范围判定 ——
// 比矩形包围盒准得多（矩形会把湖外一大片陆地也算进去）。
static bool PointInPolygonXY(const TArray<FVector2D>& Poly, const FVector2D& P)
{
	const int32 N = Poly.Num();
	if (N < 3)
	{
		return false;
	}

	bool bInside = false;
	for (int32 i = 0, j = N - 1; i < N; j = i++)
	{
		const FVector2D& A = Poly[i];
		const FVector2D& B = Poly[j];
		if (((A.Y > P.Y) != (B.Y > P.Y)) &&
			(P.X < (B.X - A.X) * (P.Y - A.Y) / (B.Y - A.Y) + A.X))
		{
			bInside = !bInside;
		}
	}
	return bInside;
}

// ---- 水判定的两条射线工具 ----
//
// 【为什么不能按"视线通道"打水】水体默认碰撞 profile 是 WaterBodyCollision，定义在
// WaterEditorModule.cpp：QueryOnly + ObjectType=WorldStatic + **Visibility = ECR_Ignore**。
// 也就是说视线通道直接穿水而过 —— LineTraceSingleByChannel(..., ECC_Visibility, ...)
// 永远打不到水面。想打到水，必须**按物体类型查**（ObjectType = WorldStatic）。

// 某个"已知在水面上"的点，附近有没有水体碰撞？（决定能否用逐格射线法）
static bool ProbeWaterCollisionAt(const UWorld* World, const FVector2D& XY, float SurfaceZ, const AActor* Ignore)
{
	if (!World)
	{
		return false;
	}

	TArray<FHitResult> Hits;
	FCollisionQueryParams Params(TEXT("HexWaterProbe"), /*bTraceComplex=*/false, Ignore);
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);

	// 只在水面上下 100 的薄层里找：够短，不会把水底的地形当成结果
	const FVector Start(XY.X, XY.Y, SurfaceZ + 100.f);
	const FVector End  (XY.X, XY.Y, SurfaceZ - 100.f);
	if (!World->LineTraceMultiByObjectType(Hits, Start, End, ObjectParams, Params))
	{
		return false;
	}

	for (const FHitResult& Hit : Hits)
	{
		if (Hit.GetActor() && Hit.GetActor()->IsA(AWaterBody::StaticClass()))
		{
			return true;
		}
	}
	return false;
}

// 从格心正上方往下打一条射线，找第一个"有意义的"命中：
//   · 命中水体 → 这格是水（水在陆地之上，射线才会先碰到水）
//   · 命中地形 → 这格是陆地（地面在水面之上）
// 中间的树 / 建筑 / 桥会**跳过**继续往下看 —— 否则长在水里的树会把那一格判成陆地。
// 返回 false = 这条射线上既没水也没地形（格子在图上之外）。
static bool ProbeWaterOrGroundAt(const UWorld* World, const FVector& Center, float TraceRange,
                                 bool& bOutIsWater, const AActor* Ignore)
{
	if (!World)
	{
		return false;
	}

	TArray<FHitResult> Hits;
	FCollisionQueryParams Params(TEXT("HexWaterOrGround"), /*bTraceComplex=*/false, Ignore);
	FCollisionObjectQueryParams ObjectParams;
	ObjectParams.AddObjectTypesToQuery(ECC_WorldStatic);

	const FVector Start(Center.X, Center.Y, Center.Z + TraceRange);
	const FVector End  (Center.X, Center.Y, Center.Z - TraceRange);
	if (!World->LineTraceMultiByObjectType(Hits, Start, End, ObjectParams, Params))
	{
		return false;
	}

	for (const FHitResult& Hit : Hits)
	{
		const AActor* HitActor = Hit.GetActor();
		if (!HitActor)
		{
			continue;
		}
		if (HitActor->IsA(AWaterBody::StaticClass()))
		{
			bOutIsWater = true;
			return true;
		}
		// 地形碰撞组件（ULandscapeHeightfieldCollisionComponent）挂在 ALandscapeProxy 上，
		// 主 Actor 与那 16 个分块代理都算。
		if (HitActor->IsA(ALandscapeProxy::StaticClass()))
		{
			bOutIsWater = false;
			return true;
		}
	}
	return false;
}

AHexGridManager::AHexGridManager()
{
	PrimaryActorTick.bCanEverTick = false;

	// 纯逻辑 Actor：不渲染任何东西，只需要一个根组件（视觉由 Landscape + 材质负责）
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
}

void AHexGridManager::BeginPlay()
{
	Super::BeginPlay();

	// 一格一像素的三张查询表（归属 / 高光 / 区域）。C++ 写、地形材质查。
	OwnerTexture = CreateLookupTexture(TEXT("HexOwnerTex"));
	HighlightTexture = CreateLookupTexture(TEXT("HexHighlightTex"));
	RegionTexture = CreateLookupTexture(TEXT("HexRegionTex"), /*bSRGB=*/false);   // 数据表：不能走 sRGB
	OwnerTexPixels.SetNumZeroed(OwnerTexSize * OwnerTexSize * 4);
	HighlightTexPixels.SetNumZeroed(OwnerTexSize * OwnerTexSize * 4);
	RegionTexPixels.SetNumZeroed(OwnerTexSize * OwnerTexSize * 4);
	if (!OwnerTexture || !HighlightTexture || !RegionTexture)
	{
		UE_LOG(LogTemp, Warning, TEXT("[HexGridManager] 查询表创建失败（UTexture2D::CreateTransient 返回空）"));
	}

	// 【阶段 4 断环】这里原本自己 RegisterGridManager 到 UHexMapSubsystem —— 属"底层反向依赖上层"。
	// 改由组装点（AStrategyGameMode::BeginPlay）在 InitAllEntities 之前登记；
	// HexMapSubsystem::GetGridManager() 本身带"未登记时惰性查找并缓存"的兜底，
	// 所以删掉这段不会让任何调用方找不到网格。

	if (AutoGenerateRadius > 0)
	{
		GenerateHexGrid(AutoGenerateRadius);
	}

	// 地形高度烘焙：一格一个高度，写进 FHexTile::Height。
	// 只采高度，不改可通行 / 移动代价 —— 所以这一步不改变任何寻路或玩法行为。
	if (bBakeTerrainOnBeginPlay)
	{
		BakeTerrainHeights();
	}

	RebuildOwnerTexture();
	RebuildRegionTexture();   // 此刻城市还没注册，整张表是 0（未划区）；各城注册时会自己划一次

	// 把三张查询表喂给地形材质（材质里需有 Texture 参数：HexOwnerTex / HexHighlightTex / HexRegionTex）
	ApplyLookupTexturesToLandscape();
}

// ---- 辅助：坐标 → Actor 本地坐标（供 ISM AddInstance 使用） ----

FVector AHexGridManager::HexToLocalPosition(const FHexCoord& Coord) const
{
	// UHexMathLibrary::HexToWorld 返回的就是平顶六边形的世界偏移，我们当成 Actor 本地坐标即可
	return UHexMathLibrary::HexToWorld(Coord, HexSize);
}

FHexCoord AHexGridManager::WorldToCoord(const FVector& WorldLocation) const
{
	// 相对本网格原点换算，HexSize 用本 Actor 的——与材质里的 GridOrigin/HexSize 同源
	const FVector Local = WorldLocation - GetActorLocation();
	return UHexMathLibrary::WorldToHex(Local, HexSize);
}

bool AHexGridManager::TryGetTerrainHeightAt(const FVector& WorldLocation, float& OutHeight) const
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}

	const FVector Start(WorldLocation.X, WorldLocation.Y, WorldLocation.Z + TerrainTraceRange);
	const FVector End  (WorldLocation.X, WorldLocation.Y, WorldLocation.Z - TerrainTraceRange);

	FCollisionQueryParams Params(TEXT("HexTerrainHeight"), /*bTraceComplex=*/false, this);

	FHitResult Hit;
	if (World->LineTraceSingleByChannel(Hit, Start, End, TerrainTraceChannel, Params))
	{
		OutHeight = Hit.ImpactPoint.Z;
		return true;
	}
	return false;
}

float AHexGridManager::GetTerrainHeightAt(const FVector& WorldLocation, float FallbackZ) const
{
	float Height = FallbackZ;
	TryGetTerrainHeightAt(WorldLocation, Height);   // 打不到地形就保持 FallbackZ
	return Height;
}

bool AHexGridManager::GetCoordAndHeightAt(const FVector& WorldLocation, FHexCoord& OutCoord, float& OutHeight) const
{
	OutCoord = WorldToCoord(WorldLocation);
	OutHeight = GetTerrainHeightAt(WorldLocation, WorldLocation.Z);
	return true;
}

bool AHexGridManager::GetTileWorldLocationOnTerrain(const FHexCoord& Coord, FVector& OutLocation) const
{
	// 先取格心的 XY（Z 是网格 Actor 的 Z），再把 Z 换成该处地形高度
	const FVector CenterXY = GetActorLocation() + UHexMathLibrary::HexToWorld(Coord, HexSize);
	OutLocation = FVector(CenterXY.X, CenterXY.Y, GetTerrainHeightAt(CenterXY, CenterXY.Z));
	return true;
}

// ========== 一格一像素查询表（归属 / 高光，给地形材质采样）==========

UTexture2D* AHexGridManager::CreateLookupTexture(const TCHAR* DebugName, bool bSRGB)
{
	UTexture2D* Tex = UTexture2D::CreateTransient(OwnerTexSize, OwnerTexSize, PF_B8G8R8A8);
	if (Tex)
	{
		Tex->Filter = TF_Nearest;      // 关键：格与格之间不插值，避免串色
		Tex->AddressX = TA_Clamp;
		Tex->AddressY = TA_Clamp;
		Tex->SRGB = bSRGB;             // 颜色表 true；数据表（区域 id）false
		Tex->UpdateResource();
	}
	return Tex;
}

void AHexGridManager::SetTexelCPU(TArray<uint8>& Pixels, const FHexCoord& Coord, const FLinearColor& Color)
{
	const int32 X = Coord.Q + OwnerTexBias;
	const int32 Y = Coord.R + OwnerTexBias;
	if (X < 0 || X >= OwnerTexSize || Y < 0 || Y >= OwnerTexSize)
	{
		return;   // 超出查询表范围：|Q|/|R| 需 < OwnerTexBias
	}
	const int32 Idx = (Y * OwnerTexSize + X) * 4;
	if (!Pixels.IsValidIndex(Idx + 3))
	{
		return;
	}
	const FColor C = Color.ToFColor(true);   // 线性 → sRGB，配合贴图 SRGB=true
	Pixels[Idx + 0] = C.B;                   // 内存顺序 BGRA
	Pixels[Idx + 1] = C.G;
	Pixels[Idx + 2] = C.R;
	Pixels[Idx + 3] = C.A;
}

void AHexGridManager::SetTexelBytes(TArray<uint8>& Pixels, const FHexCoord& Coord, uint8 R, uint8 G, uint8 B, uint8 A)
{
	const int32 X = Coord.Q + OwnerTexBias;
	const int32 Y = Coord.R + OwnerTexBias;
	if (X < 0 || X >= OwnerTexSize || Y < 0 || Y >= OwnerTexSize)
	{
		return;   // 超出查询表范围：|Q|/|R| 需 < OwnerTexBias
	}
	const int32 Idx = (Y * OwnerTexSize + X) * 4;
	if (!Pixels.IsValidIndex(Idx + 3))
	{
		return;
	}
	Pixels[Idx + 0] = B;   // 内存顺序 BGRA（与 SetTexelCPU 一致）
	Pixels[Idx + 1] = G;
	Pixels[Idx + 2] = R;
	Pixels[Idx + 3] = A;
}

void AHexGridManager::UploadTexture(UTexture2D* Texture, const TArray<uint8>& Pixels)
{
	if (!Texture || Pixels.Num() == 0)
	{
		return;
	}
	FTexturePlatformData* PlatformData = Texture->GetPlatformData();
	if (!PlatformData || PlatformData->Mips.Num() == 0)
	{
		return;
	}
	void* Dest = PlatformData->Mips[0].BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Dest, Pixels.GetData(), Pixels.Num());
	PlatformData->Mips[0].BulkData.Unlock();
	Texture->UpdateResource();
}

void AHexGridManager::WriteOwnerTexel(const FHexCoord& Coord, const FLinearColor& Color)
{
	SetTexelCPU(OwnerTexPixels, Coord, Color);
	UploadTexture(OwnerTexture, OwnerTexPixels);
}

void AHexGridManager::WriteHighlightTexel(const FHexCoord& Coord, const FLinearColor& Color)
{
	SetTexelCPU(HighlightTexPixels, Coord, Color);
	UploadTexture(HighlightTexture, HighlightTexPixels);
}

void AHexGridManager::RebuildOwnerTexture()
{
	if (!OwnerTexture)
	{
		return;
	}
	if (OwnerTexPixels.Num() != OwnerTexSize * OwnerTexSize * 4)
	{
		OwnerTexPixels.SetNumZeroed(OwnerTexSize * OwnerTexSize * 4);
	}
	else
	{
		FMemory::Memzero(OwnerTexPixels.GetData(), OwnerTexPixels.Num());
	}

	if (bDebugPaintAllTilesMagenta)
	{
		// 调试：整张贴图（含格子区域之外）全部填品红。
		// 意义：不管材质的 UV 采到哪一点，只要运行时贴图真的绑上了，地形就会整片变紫。
		for (int32 i = 0; i + 3 < OwnerTexPixels.Num(); i += 4)
		{
			OwnerTexPixels[i + 0] = 255;   // B
			OwnerTexPixels[i + 1] = 0;     // G
			OwnerTexPixels[i + 2] = 255;   // R
			OwnerTexPixels[i + 3] = 255;   // A
		}
	}
	else
	{
		for (const TPair<FHexCoord, FHexTile>& Pair : TileMap)
		{
			// 未归属格按"地形"上色（水蓝 / 低地绿 / 丘陵土黄 / 高处岩灰）；被占领格仍是阵营色。
			SetTexelCPU(OwnerTexPixels, Pair.Key, ResolveFactionTexColor(Pair.Value.OwnerFaction, GetTerrainTint(Pair.Value)));
		}
	}
	UploadTexture(OwnerTexture, OwnerTexPixels);
}

void AHexGridManager::RebuildRegionTexture()
{
	if (!RegionTexture)
	{
		return;
	}
	if (RegionTexPixels.Num() != OwnerTexSize * OwnerTexSize * 4)
	{
		RegionTexPixels.SetNumZeroed(OwnerTexSize * OwnerTexSize * 4);
	}
	else
	{
		FMemory::Memzero(RegionTexPixels.GetData(), RegionTexPixels.Num());
	}

	// 为什么全量重刷：边界是**全局量** —— 一格换了区域，它 6 个邻居的边界位也跟着变。
	// 逐格增量要同时想起邻居，是"漏刷一格 → 边界缺一小段"的来源；全量只多一次遍历，换掉一整类错。
	//
	// ★契约：B 通道是**逐边**的 6 位掩码（不是"整格是不是边界"）—— 位序与材质端的取位代码一一对应：
	//   bit0=(+1,0)  bit1=(-1,0)  bit2=(0,+1)  bit3=(0,-1)  bit4=(+1,-1)  bit5=(-1,+1)
	//   改这个顺序 = 画出来的线会接到错误的边上（不报错，只是线跑到别处），所以两边改动必须同时做。
	//   为什么不用 GetHexNeighbors 的顺序：那个顺序是本文件的实现细节，会被无意间重排；这里写死。
	const FHexCoord EdgeOffsets[6] = {
		FHexCoord( 1,  0), FHexCoord(-1,  0),
		FHexCoord( 0,  1), FHexCoord( 0, -1),
		FHexCoord( 1, -1), FHexCoord(-1,  1),
	};

	for (const TPair<FHexCoord, FHexTile>& Pair : TileMap)
	{
		const int32 Id = Pair.Value.RegionId;

		// 逐边判定：对面格的区域 id 与本格不同 ⇒ 置位（格不存在 = 地图外沿，当作"无区域"）。
		// ★两侧对称置位：区域 A ↔ 区域 B 置两条边，区域 A ↔ 未划区同样置两条边。
		//   材质是在"本格内部"画带的，只标一侧时，区域与荒地之间的线只有内侧那半条（看起来细一半）；
		//   对称置位后，处处都是两条贴同一接缝的带 ⇒ 线的粗细全图一致（2026-09-22 实测踩出来的）。
		//   两侧都 0（都没划区）不置位 —— 否则整张荒地边境都会长线。
		uint8 EdgeMask = 0;
		for (int32 k = 0; k < 6; ++k)
		{
			const FHexCoord NeighborCoord(Pair.Key.Q + EdgeOffsets[k].Q, Pair.Key.R + EdgeOffsets[k].R);
			const FHexTile* Neighbor = TileMap.Find(NeighborCoord);
			const int32 NeighborRegion = Neighbor ? Neighbor->RegionId : 0;
			if (NeighborRegion != Id)
			{
				EdgeMask |= static_cast<uint8>(1 << k);
			}
		}
		if (bDebugAllTilesAreRegionBorder)
		{
			EdgeMask = 0x3F;   // 六条边全算边界：材质接对了的话，整片地形都是线
		}

		// R,G = 区域 id 低 8 位 / 高 8 位；B = 6 位逐边掩码；A = 255（"这格有数据"）
		SetTexelBytes(RegionTexPixels, Pair.Key,
			static_cast<uint8>(Id & 0xFF), static_cast<uint8>((Id >> 8) & 0xFF), EdgeMask, 255);
	}

	UploadTexture(RegionTexture, RegionTexPixels);
}

FLinearColor AHexGridManager::HighlightColorToLinear(EHexHighlightColor Color)
{
	switch (Color)
	{
	case EHexHighlightColor::White:   return FLinearColor(1.00f, 1.00f, 1.00f);
	case EHexHighlightColor::Green:   return FLinearColor(0.10f, 0.80f, 0.20f);
	case EHexHighlightColor::Red:     return FLinearColor(1.00f, 0.20f, 0.20f);
	case EHexHighlightColor::Blue:    return FLinearColor(0.30f, 0.50f, 1.00f);
	case EHexHighlightColor::Yellow:  return FLinearColor(1.00f, 0.90f, 0.20f);
	case EHexHighlightColor::Orange:  return FLinearColor(1.00f, 0.50f, 0.10f);
	case EHexHighlightColor::Purple:  return FLinearColor(0.70f, 0.30f, 1.00f);
	case EHexHighlightColor::Cyan:    return FLinearColor(0.20f, 1.00f, 1.00f);
	case EHexHighlightColor::Magenta: return FLinearColor(1.00f, 0.20f, 0.90f);
	case EHexHighlightColor::Off:
	default:                          return FLinearColor(0.f, 0.f, 0.f, 0.f);   // alpha=0 → 无高光
	}
}

void AHexGridManager::ApplyLookupTexturesToLandscape()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!OwnerTexture || !HighlightTexture || !RegionTexture)
	{
		UE_LOG(LogTemp, Warning, TEXT("[HexGridManager] 查询表对象为空（Owner=%d Highlight=%d Region=%d）"),
			OwnerTexture ? 1 : 0, HighlightTexture ? 1 : 0, RegionTexture ? 1 : 0);
		return;
	}

	int32 BoundCount = 0;

	// 地形真正渲染用的材质，不是 Proxy 上的 LandscapeMaterial，而是每个 ULandscapeComponent
	// 自己的组合材质实例 MaterialInstances；其中只有 MaterialInstancesDynamic（UMaterialInstanceDynamic）
	// 能在运行时改参数，而它仅在 Proxy->bUseDynamicMaterialInstance 为真时、于组件 OnRegister() 里生成。
	// 所以：开关必须开着，参数要设在组件自己的动态实例上。
	for (TActorIterator<ALandscapeProxy> It(World); It; ++It)
	{
		ALandscapeProxy* Landscape = *It;
		if (!Landscape)
		{
			continue;
		}

		if (!Landscape->bUseDynamicMaterialInstance)
		{
			// 不做"运行时改开关 + 重注册组件"的自动补救：那会重建地形组件的物理状态，
			// 副作用（地格射线打不中）比"绑不上贴图"严重得多。只提示。
			UE_LOG(LogTemp, Warning,
				TEXT("[HexGridManager] 地形 %s 没开 \"Use Dynamic Material Instance\"，无法绑贴图。"
				     "请选中地形 → Details 里勾上该项后重跑。"),
				*Landscape->GetActorNameOrLabel());
			continue;
		}

		TArray<ULandscapeComponent*> Comps;
		Landscape->GetComponents<ULandscapeComponent>(Comps);

		for (ULandscapeComponent* Comp : Comps)
		{
			if (!Comp)
			{
				continue;
			}

			const int32 InstanceCount = Comp->GetMaterialInstanceCount(/*InDynamic=*/true);
			for (int32 Index = 0; Index < InstanceCount; ++Index)
			{
				// 用 GetMaterialInstance(..., InDynamic=true)：它带 LANDSCAPE_API 导出；
				// GetMaterialInstanceDynamic() 虽标了 BlueprintCallable 却没导出，跨 DLL 会 LNK2019。
				UMaterialInstance* MI = Comp->GetMaterialInstance(Index, /*InDynamic=*/true);
				UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(MI);
				if (!MID)
				{
					continue;
				}
				MID->SetTextureParameterValue(TEXT("HexOwnerTex"), OwnerTexture);
				MID->SetTextureParameterValue(TEXT("HexHighlightTex"), HighlightTexture);
				// 材质里还没加这个参数时，这一行是静默空操作（不会报错）—— 所以可以先上 C++，再补材质。
				MID->SetTextureParameterValue(TEXT("HexRegionTex"), RegionTexture);
				++BoundCount;
			}
		}
	}

	if (BoundCount == 0)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[HexGridManager] 没有可绑的动态材质实例 → 请在关卡里选中地形(Landscape)，"
			     "Details 勾选 \"Use Dynamic Material Instance\" 后重跑。"));
	}
}

// ========== 地形烘焙（从地形量出每格高度）==========

float AHexGridManager::GetTileHeight(const FHexCoord& Coord) const
{
	const FHexTile* Tile = TileMap.Find(Coord);
	return Tile ? Tile->Height : GetActorLocation().Z;
}

FLinearColor AHexGridManager::GetTerrainTint(const FHexTile& Tile) const
{
	// 水 → 蓝（用可调的水色）
	if (Tile.IsWater())
	{
		return WaterTileColor;
	}

	// 其余按归一化高度做三段渐变：低地草绿 → 中段黄褐 → 高处灰岩。
	// 归一化用烘焙得到的 min/max（同一张地形来的，稳定）。
	const float Range = FMath::Max(BakedMaxHeight - BakedMinHeight, 1.f);
	const float T = FMath::Clamp((Tile.Height - BakedMinHeight) / Range, 0.f, 1.f);

	if (T < 0.5f)
	{
		return FMath::Lerp(LowLandColor, MidLandColor, T * 2.f);
	}
	return FMath::Lerp(MidLandColor, HighLandColor, (T - 0.5f) * 2.f);
}

float AHexGridManager::GetEdgeCost(const FHexCoord& From, const FHexCoord& To) const
{
	const FHexTile* ToTile = TileMap.Find(To);
	if (!ToTile)
	{
		return HexImpassableCost;   // 目标格不在网格内
	}

	// 单格代价上限：见 MaxTileMoveCost 的注释（保证任何可通行格都买得起，杜绝"永远进不去"的死锁）。
	// 只夹可通行的代价；不可通行的哨兵值原样放行，A* 才能把它识别成硬阻挡。
	auto ClampTileCost = [this](float In) -> float
	{
		return (MaxTileMoveCost > 0.f && In < HexImpassableCost) ? FMath::Min(In, MaxTileMoveCost) : In;
	};

	// 基础代价：沿用 GetEnterCost（bPassable=false → 哨兵值；否则 = MoveCost）。
	// 这里不判 bBlockMovement —— 实体占位的例外（终点 / 移动方自身格）由 A* 那边处理。
	float Cost = ClampTileCost(ToTile->GetEnterCost());

	// 两个开关都关 → 地形完全不参与移动
	if (!bTerrainAffectsCost && !bTerrainBlocksMovement)
	{
		return Cost;
	}

	// 没采到地形高度（地图之外 / 地形还没流送完）→ **不阻挡也不加价**，只按基础代价走。
	// 采样失败只是"这一块数据暂时拿不到"；把它挡死会让整张地图瞬间不可通行（部队一步都动不了）。
	// 失败必须倒向可玩那边。
	const FHexTile* FromTile = TileMap.Find(From);
	if (!ToTile->bTerrainSampled || !FromTile)
	{
		return Cost;
	}

	// 坡度 = 两侧高度差 / 相邻格心距（平顶六边形 = √3 × HexSize）。用绝对值 → 对称。
	const float Drop = FMath::Abs(ToTile->Height - FromTile->Height);

	// 硬阻挡：太陡，从这一面根本上不去（默认关，因为可能把地图切成两块）
	if (bTerrainBlocksMovement && CliffDropThreshold > 0.f && Drop > CliffDropThreshold)
	{
		return HexImpassableCost;
	}

	// 软影响：坡越陡越贵（只加价，绝不会让路消失）
	if (bTerrainAffectsCost && SlopeCostFactor > 0.f && HexSize > KINDA_SMALL_NUMBER)
	{
		const float TileSpacing = 1.7320508f * HexSize;
		Cost *= 1.0f + (Drop / TileSpacing) * SlopeCostFactor;
	}

	// 坡度加成是乘法，可能把代价放大得很高（陡坡 + 水会叠加），最后再夹一次上限。
	return ClampTileCost(Cost);
}

void AHexGridManager::BakeTerrainHeights()
{
	if (TileMap.Num() == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("[HexGridManager] 地形高度烘焙：TileMap 为空（网格还没生成）"));
		return;
	}

	BakedTileCount = 0;
	BakedMissCount = 0;
	BakedMinHeight = TNumericLimits<float>::Max();
	BakedMaxHeight = TNumericLimits<float>::Lowest();
	BakedMaxNeighborDrop = 0.f;
	BakedWaterTileCount = 0;
	BakedWaterBodyCount = 0;
	BakedReachableTileCount = 0;
	BakedIsolatedTileCount = 0;

	// 收集场上水体（Water 插件）：每个水体记录"它的 XY 范围 + 它自己的水面高度"。
	//
	// 【关键】水面高度必须**在它自己的中心**查。因为那个查询的语义是"取离该点最近的水面信息"——
	// 河是样条，拿地图上任意点去问，它都会返回"最近点的水面"，于是全图都被判成水
	// （这正是之前 `水格 2791` 的原因，跟深度/高度检查无关）。
	// 在它自己的中心问就一定在体内，结果可信；范围判定改用它的包围盒。
	struct FWaterRegion
	{
		float              SurfaceZ = 0.f;
		bool               bIsRiver = false;
		// 仅河用。【单位】RiverWidth 是**本地空间**的半宽，判定却用的是世界坐标 ——
		// 必须乘上组件的横向缩放才是世界半宽，见 SampleHalfWidths。
		float              HalfWidth = 0.f;       // 世界半宽的代表值（取最宽处；日志 + 兜底）
		float              LocalHalfWidth = 0.f;  // RiverWidth 原值（本地），仅日志用
		float              LateralScale = 1.f;    // 本地横向单位向量 → 世界长度的倍数，仅日志用
		bool               bHasCollision = false; // 这个水体的碰撞能不能被射线打到（能 → 走射线法）
		TArray<FVector2D>  Samples;               // 沿样条采出来的真实形状（XY，世界坐标）
		TArray<float>      SampleHalfWidths;      // 与 Samples 一一对应：该点处的**世界**半宽
	};
	// 采样间距（世界单位）。100 对 11km 的河 ≈ 110 个点，够贴合形状，代价可忽略。
	constexpr float WaterSampleSpacing = 100.f;
	constexpr float RiverHalfWidthFallback = 2048.f;   // 引擎自己的默认半宽（FWaterSplineCurveDefaults::DefaultWidth）
	TArray<FWaterRegion> WaterRegions;
	BakedWaterBodyCount = 0;
	int32 WaterBodiesWithCollision = 0;   // 其中"碰撞能被射线打到"的个数 → >0 就启用逐格射线法
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AWaterBody> It(World); It; ++It)
		{
			AWaterBody* Body = *It;
			if (!Body)
			{
				continue;
			}
			UWaterBodyComponent* WaterComp = Body->GetWaterBodyComponent();
			if (!WaterComp)
			{
				continue;
			}

			FWaterRegion Region;
			Region.bIsRiver = (WaterComp->GetWaterBodyType() == EWaterBodyType::River);

			// 水面高度：在水体自己的中心查（这点一定在体内，结果可信）
			const FVector BodyCenter = Body->GetActorLocation();
			FVector SurfaceLoc, SurfaceNormal, SurfaceVel;
			float SurfaceDepth = 0.f;
			Region.SurfaceZ = WaterComp->GetWaterSurfaceInfoAtLocation(
					BodyCenter, SurfaceLoc, SurfaceNormal, SurfaceVel, SurfaceDepth, /*bIncludeDepth=*/false)
				? SurfaceLoc.Z
				: BodyCenter.Z;   // 查不到就退化成它自己的 Z

			// 沿样条采出真实形状：湖 = 闭合轮廓（做多边形内点判定），河 = 中心线 + 每点的世界半宽。
			//
			// 【单位】样条上的量都不在世界空间，必须过组件 Transform，三个都要过：
			//   · 位置：GetLocationAtDistanceAlongSpline(..., World) 自带缩放 → 没问题。
			//   · 长度：GetSplineLength() 是**本地**长度 → 采样间距要乘缩放，否则采样密度不对。
			//   · 宽度：RiverWidth 是**本地**半宽 → 之前直接当世界半宽用，水体一旦被缩放过，
			//          位置对、宽度错，症状正好就是"河看着没那么宽，水格却一大片"。
			const UWaterSplineComponent* Spline = WaterComp->GetWaterSpline();
			const UWaterSplineMetadata* Meta = WaterComp->GetWaterSplineMetadata();
			if (Spline)
			{
				const FTransform& SplineToWorld = Spline->GetComponentTransform();
				const float LengthScale = FMath::Max(SplineToWorld.GetMaximumAxisScale(), KINDA_SMALL_NUMBER);
				const float SplineLen = Spline->GetSplineLength();   // 本地长度
				const int32 SampleCount = FMath::Clamp(
					FMath::CeilToInt(SplineLen * LengthScale / WaterSampleSpacing), 8, 1024);
				Region.Samples.Reserve(SampleCount + 1);
				Region.SampleHalfWidths.Reserve(SampleCount + 1);

				for (int32 i = 0; i <= SampleCount; ++i)
				{
					const float Dist = SplineLen * static_cast<float>(i) / static_cast<float>(SampleCount);

					const FVector P = Spline->GetLocationAtDistanceAlongSpline(Dist, ESplineCoordinateSpace::World);
					Region.Samples.Add(FVector2D(P.X, P.Y));

					if (!Region.bIsRiver)
					{
						continue;
					}

					// 该点的本地半宽：RiverWidth 的 X 轴是样条输入 key（默认等于点序号）；
					// 曲线为空时 Eval 返回传入的兜底值（引擎默认半宽）。
					float LocalHalfWidth = RiverHalfWidthFallback;
					if (Meta)
					{
						LocalHalfWidth = Meta->RiverWidth.Eval(
							Spline->GetInputKeyValueAtDistanceAlongSpline(Dist), RiverHalfWidthFallback);
					}

					// 把"本地横向单位向量"变换到世界，它的长度就是这一处横向的缩放倍数 ——
					// 非等比缩放（比如只拉宽 X）也对，因为取的就是横向那一轴被拉伸后的实际长度。
					const FVector RightWorld = SplineToWorld.TransformVector(
						Spline->GetRightVectorAtDistanceAlongSpline(Dist, ESplineCoordinateSpace::Local));

					if (i == 0)
					{
						Region.LocalHalfWidth = LocalHalfWidth;
						Region.LateralScale = RightWorld.Size();
					}
					Region.SampleHalfWidths.Add(FMath::Max(LocalHalfWidth * RightWorld.Size(), 50.f));
				}
			}

			// 河：HalfWidth 只作"代表值"（最宽处），真正判定逐点用 SampleHalfWidths。
			// 想收窄河：在编辑器里改河的 RiverWidth（本地量）。
			for (const float SampleWidth : Region.SampleHalfWidths)
			{
				Region.HalfWidth = FMath::Max(Region.HalfWidth, SampleWidth);
			}

			// 这个水体的碰撞能不能被射线打到？能 → 整张图改用"逐格射线法"（见下方水判定）。
			// 探测点必须**在体内**：湖用轮廓的形心（一定是内部点），河用中心线上的采样点。
			if (Region.Samples.Num() >= 2)
			{
				if (Region.bIsRiver)
				{
					Region.bHasCollision = ProbeWaterCollisionAt(World, Region.Samples[0], Region.SurfaceZ, this);
				}
				else
				{
					FVector2D Centroid = FVector2D::ZeroVector;
					for (const FVector2D& S : Region.Samples)
					{
						Centroid += S;
					}
					Centroid /= static_cast<float>(Region.Samples.Num());

					Region.bHasCollision = ProbeWaterCollisionAt(World, Centroid, Region.SurfaceZ, this)
						// 形心可能落在凹形湖的外面 → 再就着轮廓上几个点各试一次
						|| ProbeWaterCollisionAt(World, Region.Samples[0], Region.SurfaceZ, this);
				}
				if (Region.bHasCollision)
				{
					++WaterBodiesWithCollision;
				}
			}

			WaterRegions.Add(Region);
			++BakedWaterBodyCount;

			// 每个水体一行：形状点数 / 水面高度 / 河宽（本地值 × 缩放 = 世界值），出问题只看这几个数。
			FString WidthDesc;
			if (Region.bIsRiver)
			{
				WidthDesc = FString::Printf(
					TEXT(" 半宽=本地%.0f×横向缩放%.3f→世界%.0f（最宽处）"),
					Region.LocalHalfWidth, Region.LateralScale, Region.HalfWidth);
			}
			UE_LOG(LogTemp, Log,
				TEXT("[HexGridManager] 水体 %d: %s（%s）样条点 %d 水面Z=%.1f%s"),
				BakedWaterBodyCount, *Body->GetName(), *Body->GetClass()->GetName(),
				Region.Samples.Num(), Region.SurfaceZ, *WidthDesc);
		}
	}

	const float FallbackZ = GetActorLocation().Z;

	// 只要场上有一个水体"碰撞能被射线打到"，就整体改用逐格射线法（上面探过）。
	// 一个都没有 → 退回形状法，并在日志里明说原因。
	const bool bUseWaterRaycast = (WaterBodiesWithCollision > 0);
	int32 RayDecidedTileCount = 0;    // 射线给出结论的格数（水或陆）
	int32 RayWaterTileCount = 0;      // 其中判为水的格数
	int32 ShapeFallbackTileCount = 0; // 射线没结论、只能用形状法兜底的格数

	for (TPair<FHexCoord, FHexTile>& Pair : TileMap)
	{
		// 格心世界 XY（Z 只用来当射线上下限的基准，不影响 XY 处的命中）
		const FVector Center = GetActorLocation() + UHexMathLibrary::HexToWorld(Pair.Key, HexSize);

		float Height = FallbackZ;
		const bool bHit = TryGetTerrainHeightAt(Center, Height);
		if (bHit)
		{
			++BakedTileCount;
			BakedMinHeight = FMath::Min(BakedMinHeight, Height);
			BakedMaxHeight = FMath::Max(BakedMaxHeight, Height);
		}
		else
		{
			// 没采到（格子在地形之外 / 地形分块还没流送完）：保持网格 Actor 的 Z，并计入未采数
			++BakedMissCount;
		}

		Pair.Value.Height = Height;
		Pair.Value.bTerrainSampled = bHit;

		// 水判定。
		//
		// 【首选】逐格从上往下打射线：直接问场景"这一格的正上方是水还是地"，跟渲染看到的一致，
		// 不受样条宽度 / 缩放 / 旋转 / 凹形湖这些事影响。前提是水体确实有碰撞（默认有，上面
		// ProbeWaterCollisionAt 探过；没有就整体退回形状法）。
		//
		// 【兜底】形状法：河 = 格心到"样条中心线"的距离 ≤ 该处河半宽（RiverWidth）；湖 = 格心
		// 落在"闭合轮廓"多边形内部；外加必要条件"地面必须低于该水体的水面"。
		bool bIsWater = false;
		bool bDecided = false;
		if (bUseWaterRaycast)
		{
			bDecided = ProbeWaterOrGroundAt(GetWorld(), Center, TerrainTraceRange, bIsWater, this);
			if (bDecided)
			{
				++RayDecidedTileCount;
				RayWaterTileCount += bIsWater ? 1 : 0;
			}
		}
		const FVector2D Tile2D(Center.X, Center.Y);
		for (const FWaterRegion& Region : WaterRegions)
		{
			if (bDecided)
			{
				break;   // 射线已经给出结论 → 形状法整个跳过
			}
			if (Height >= Region.SurfaceZ)
			{
				continue;   // 地面高于水面 → 这格在岸上
			}
			if (Region.Samples.Num() < 2)
			{
				continue;
			}

			if (Region.bIsRiver)
			{
				// 逐点判：找最近的中心线采样点，用**它自己那处的半宽**比 —— 河不等宽（RiverWidth
				// 是曲线）时，单一半宽会一处偏松一处偏紧。提前收工的闸门取"最窄处"：比它还近，
				// 无论最近点是哪个都一定在水里。
				const bool bPerSample = (Region.SampleHalfWidths.Num() == Region.Samples.Num());
				float MinHalfWidth = TNumericLimits<float>::Max();
				for (const float SampleWidth : Region.SampleHalfWidths)
				{
					MinHalfWidth = FMath::Min(MinHalfWidth, SampleWidth);
				}

				float Nearest = TNumericLimits<float>::Max();
				int32 NearestIndex = INDEX_NONE;
				for (int32 i = 0; i < Region.Samples.Num(); ++i)
				{
					const float D = FVector2D::Distance(Region.Samples[i], Tile2D);
					if (D < Nearest)
					{
						Nearest = D;
						NearestIndex = i;
					}
					if (bPerSample && Nearest <= MinHalfWidth)
					{
						break;
					}
				}

				const float NearestHalfWidth =
					(bPerSample && Region.SampleHalfWidths.IsValidIndex(NearestIndex))
						? Region.SampleHalfWidths[NearestIndex]
						: Region.HalfWidth;
				if (Nearest <= NearestHalfWidth)
				{
					bIsWater = true;
					break;
				}
			}
			else if (PointInPolygonXY(Region.Samples, Tile2D))
			{
				bIsWater = true;
				break;
			}
		}
		if (!bDecided)
		{
			++ShapeFallbackTileCount;   // 这格的水/陆结论来自形状法（或两者都没结论 → 判为陆）
		}
		Pair.Value.Terrain = bIsWater ? EHexTerrain::Water : EHexTerrain::Land;

		// 可通行性：只有"硬阻挡开关 + 水屏障"都开时，水才断格。
		// （陡崖的阻挡在 GetEdgeCost 里按边判定，不走这里。）
		const bool bWaterBlocking = bTerrainBlocksMovement && bWaterIsBarrier;
		Pair.Value.bPassable = !(bIsWater && bWaterBlocking);

		// 移动代价：软影响关着时一律 1；开着时，水是"能涉但很慢"（属于代价层，不断路）。
		Pair.Value.MoveCost = (bIsWater && bTerrainAffectsCost && !bWaterBlocking)
			? FMath::Max(WaterMoveCost, 1.f)
			: 1.f;

		if (bIsWater)
		{
			++BakedWaterTileCount;
		}
	}

	// 第二遍：算相邻格最大落差（两格都已采到才计入）。
	// 它 = "最陡的那一面"，用来决定 CliffDropThreshold 该拧到多少。
	for (const TPair<FHexCoord, FHexTile>& Pair : TileMap)
	{
		for (const FHexCoord& Nb : UHexMathLibrary::GetHexNeighbors(Pair.Key))
		{
			const FHexTile* NbTile = TileMap.Find(Nb);
			if (!NbTile)
			{
				continue;
			}
			// 两边都必须"真的采到"才算：否则"真高度 705 挨着占位 0"会被算成 705 的假落差。
			if (!Pair.Value.bTerrainSampled || !NbTile->bTerrainSampled)
			{
				continue;
			}
			BakedMaxNeighborDrop = FMath::Max(BakedMaxNeighborDrop,
				FMath::Abs(NbTile->Height - Pair.Value.Height));
		}
	}

	// 第三遍：连通性自检 —— 从任意一格出发，只走"代价小于哨兵值"的边，看能到达多少格。
	// "部队走不动"这种故障最难查（表面只看到"寻路返回空"），这一遍让它当场现形。
	{
		TArray<FHexCoord> Queue;
		TSet<FHexCoord> Visited;
		const TArray<FHexCoord> AllCoords = GetAllTileCoords();
		if (AllCoords.Num() > 0)
		{
			const FHexCoord Start = AllCoords[0];
			Queue.Add(Start);
			Visited.Add(Start);
		}
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const FHexCoord Cur = Queue[Head];
			for (const FHexCoord& Nb : UHexMathLibrary::GetHexNeighbors(Cur))
			{
				if (Visited.Contains(Nb) || !TileMap.Contains(Nb))
				{
					continue;
				}
				// 两向都得能走才算连通（对称实现下等价，保险起见两边都查）
				if (GetEdgeCost(Cur, Nb) >= HexImpassableCost ||
					GetEdgeCost(Nb, Cur) >= HexImpassableCost)
				{
					continue;
				}
				Visited.Add(Nb);
				Queue.Add(Nb);
			}
		}
		BakedReachableTileCount = Visited.Num();
		BakedIsolatedTileCount = TileMap.Num() - Visited.Num();
	}

	if (BakedTileCount == 0)
	{
		BakedMinHeight = 0.f;
		BakedMaxHeight = 0.f;
		UE_LOG(LogTemp, Warning,
			TEXT("[HexGridManager] 地形高度烘焙：一格都没采到 —— 检查 TerrainTraceChannel 是否指向地形真正 Block 的通道"));
		return;
	}

	UE_LOG(LogTemp, Log,
		TEXT("[HexGridManager] 水判定=%s（水体 %d 个，其中碰撞可被射线打到 %d 个）；"
		     "射线给结论 %d 格（其中水 %d），形状法兜底 %d 格"),
		bUseWaterRaycast ? TEXT("逐格射线 ObjectType=WorldStatic") : TEXT("样条形状"),
		BakedWaterBodyCount, WaterBodiesWithCollision,
		RayDecidedTileCount, RayWaterTileCount, ShapeFallbackTileCount);

	if (BakedWaterBodyCount > 0 && !bUseWaterRaycast)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[HexGridManager] 水体存在但射线打不到它 → 已退回形状法。想让判定跟画面完全一致："
			     "选中水体 → Details → Collision 里确认碰撞开启（默认 profile 是 WaterBodyCollision）。"));
	}

	UE_LOG(LogTemp, Log,
		TEXT("[寻路] 地形高度烘焙完成：采到 %d 格，未采到 %d 格；高度范围 %.1f ~ %.1f；相邻格最大落差 %.1f；水体 %d 个 → 水格 %d；可到达 %d / 隔离 %d"),
		BakedTileCount, BakedMissCount, BakedMinHeight, BakedMaxHeight, BakedMaxNeighborDrop,
		BakedWaterBodyCount, BakedWaterTileCount, BakedReachableTileCount, BakedIsolatedTileCount);

	if (BakedIsolatedTileCount > 0)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[寻路] ⚠ 地形（水 / 陡崖）把地图切成了互不连通的区域：有 %d 格谁都走不到。"
			     "落在小区域里的部队会「寻路返回空、只能原地挪」。三种解法：① 关掉 bWaterIsBarrier（水改成可涉）"
			     "② 调大 CliffDropThreshold（少判点崖）③ 在地形上留出通道（渡口 / 隘口）"),
			BakedIsolatedTileCount);
	}

	if (BakedMissCount > 0)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[寻路] 有 %d 格没采到地形高度，已判为不可通行。两种可能：① 网格比地形大，"
			     "这些格在地形范围之外；② 地形分块还没流送完。点一下 Details 里的 \"Bake Terrain Heights\" "
			     "重烤即可分辨 —— 数字不变 = 是①（网格太大，把 AutoGenerateRadius 调小或把地形铺大）；"
			     "变小 = 是②（流送没完，重烤就行）。"),
			BakedMissCount);
	}
}

// ---- 生成 / 清空 ----

void AHexGridManager::GenerateHexGrid(int32 Radius)
{
	if (Radius <= 0)
	{
		return;
	}

	ClearAll();

	// 预分配：六边形半径 R 的格子总数 = 1 + 6 * R * (R + 1) / 2 = 1 + 3*R*(R+1)
	const int32 EstimatedCount = 1 + 3 * Radius * (Radius + 1);

	TileMap.Reserve(EstimatedCount);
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
	TileMap.Empty();

	// 三张查询表一起清空，避免清场后残留旧归属 / 高光 / 区域
	FMemory::Memzero(OwnerTexPixels.GetData(), OwnerTexPixels.Num());
	FMemory::Memzero(HighlightTexPixels.GetData(), HighlightTexPixels.Num());
	FMemory::Memzero(RegionTexPixels.GetData(), RegionTexPixels.Num());
	UploadTexture(OwnerTexture, OwnerTexPixels);
	UploadTexture(HighlightTexture, HighlightTexPixels);
	UploadTexture(RegionTexture, RegionTexPixels);
	NextRegionId = 0;   // 新地图：区域 id 重新从 1 开始（否则同一 id 会指向上一张地图的地块）
}

// ---- 添加 / 移除 ----

int32 AHexGridManager::AddTile(const FHexCoord& Coord)
{
	if (TileMap.Contains(Coord))
	{
		UE_LOG(LogTemp, Warning, TEXT("HexGridManager: Coord (%d,%d) already registered"), Coord.Q, Coord.R);
		return INDEX_NONE;
	}

	// 纯逻辑：只登记格子数据，不生成任何渲染实例（视觉由 Landscape 负责）
	TileMap.Add(Coord, FHexTile(INDEX_NONE));
	return INDEX_NONE;
}

bool AHexGridManager::RemoveTile(const FHexCoord& Coord)
{
	const FHexTile* Tile = TileMap.Find(Coord);
	if (!Tile)
	{
		return false;
	}

	// 纯逻辑：直接摘除登记（没有渲染实例需要维护）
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
	// 注意：占用不改写归属（OwnerFaction）。归属是"涂色"的结果，只由 SetTileFaction 写入；
	// 若这里同步 Faction，士兵路过会把持久涂色刷掉，正是"走着走着一大块变色"的病根。
	return true;
}

bool AHexGridManager::ClearTileContent(const FHexCoord& Coord)
{
	FHexTile* Tile = TileMap.Find(Coord);
	if (!Tile)
	{
		return false;
	}
	const EHexContentType OldType = Tile->ContentType;   // 清前先记类型，用于判断城池销毁是否撤涂色
	Tile->ContentType = EHexContentType::None;
	Tile->bBlockMovement = false;

	// 涂色持久：实体移动/清场不得把底色刷掉（此前士兵路过会把领地清成默认色）。
	// 唯一例外是城池自身格被销毁：随城一并撤掉涂色，避免鬼影（易主时的重染由 SpreadTerritory 负责）。
	if (OldType == EHexContentType::City)
	{
		Tile->OwnerFaction = EHexFaction::Neutral;
		// 归属查询表同步清成"中立"（透明，重新露出地表底色）
		WriteOwnerTexel(Coord, ResolveFactionTexColor(EHexFaction::Neutral, GetTerrainTint(*Tile)));

	}
	return true;
}

void AHexGridManager::SetTileFaction(const FHexCoord& Coord, EHexFaction Faction, bool bRefreshVisual)
{
	FHexTile* Tile = TileMap.Find(Coord);
	if (!Tile)
	{
		return;
	}

	// 归属数据（逻辑真相）：补给判定 / 后续单位推演读它，必须立即更新
	Tile->OwnerFaction = Faction;

	// 底色显示（表现）：行军涂色传 false，交给表现层"兵走到该格"时再刷，
	// 否则逻辑一提交整片就亮了，染色会抢在军队移动表现前面。
	if (bRefreshVisual)
	{
		RefreshTileFactionVisual(Coord);
	}
}

void AHexGridManager::RefreshTileFactionVisual(const FHexCoord& Coord)
{
	// 只刷底色显示，不改归属。表现层在"兵走到该格"时调用。
	const FHexTile* Tile = TileMap.Find(Coord);
	if (!Tile)
	{
		return;
	}

	// 归属查询表（供地形材质）：该格写成对应阵营色（中立 / 无效 = 透明，不覆盖地表）
	WriteOwnerTexel(Coord, ResolveFactionTexColor(Tile->OwnerFaction, GetTerrainTint(*Tile)));
}


int32 AHexGridManager::ClaimRegionTiles(const TArray<FHexCoord>& Coords, int32 RegionId, const FHexCoord& AnchorCoord)
{
	if (RegionId == 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("[区域] 0 是保留值（未划区），拒绝用它划区"));
		return 0;
	}

	int32 Claimed = 0;
	for (const FHexCoord& Coord : Coords)
	{
		FHexTile* Tile = TileMap.Find(Coord);
		if (!Tile)
		{
			continue;
		}

		// 城的本格永远归本城（Anchor）：先建的城半径大时会把后建城的本格圈走，
		// 那样后者的区域就成了"没有中心的环" —— 而区域必须有锚，锚就是城。
		// 它同时给"先到先得"开了唯一一个例外，理由写在头文件那条 ★规则里。
		const bool bAnchorTile = (Coord == AnchorCoord);

		if (Tile->RegionId != 0 && !bAnchorTile)
		{
			continue;   // 先到先得：别人划过的格不动
		}
		if (Tile->IsWater() && !bAnchorTile)
		{
			continue;   // 区域是"可占领的地块"，水里没得占
		}

		Tile->RegionId = RegionId;
		++Claimed;
	}

	if (Claimed > 0)
	{
		RebuildRegionTexture();   // 边界是全局量：一格改了，邻居的边界位也变
	}
	return Claimed;
}

int32 AHexGridManager::GetRegionIdAt(const FHexCoord& Coord) const
{
	const FHexTile* Tile = TileMap.Find(Coord);
	return Tile ? Tile->RegionId : 0;
}

TArray<FHexCoord> AHexGridManager::GetTilesOfRegion(int32 RegionId) const
{
	TArray<FHexCoord> Out;
	if (RegionId == 0)
	{
		return Out;   // 0 = 未划区：不是"一个区域"，见头文件
	}
	for (const TPair<FHexCoord, FHexTile>& Pair : TileMap)
	{
		if (Pair.Value.RegionId == RegionId)
		{
			Out.Add(Pair.Key);
		}
	}
	return Out;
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

	// 高光搬到"高光查询表"：写该格颜色，材质用同一套 UV 采样后叠加到地表。
	// Off 会写入 alpha=0，材质据此判定"无高光"。
	WriteHighlightTexel(Coord, HighlightColorToLinear(Color));
}
