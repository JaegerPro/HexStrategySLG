#include "HexEntity.h"
#include "HexGridManager.h"
#include "HexMapSubsystem.h"
#include "HexMathLibrary.h"  // SnapWorldToGrid
#include "Kismet/GameplayStatics.h"
#include "VariantStrategyLog.h"  // LogVariantStrategy 统一日志类别
#include "Components/MeshComponent.h"
#include "Components/SceneComponent.h"  // 稳定根组件
#include "Materials/MaterialInstanceDynamic.h"

AHexEntity::AHexEntity()
{
	// 这种"摆件"不需要每帧 Tick
	PrimaryActorTick.bCanEverTick = false;

	// 稳定根组件：在构造函数里先于任何组件注册建好，保证 actor 永远有合法 RootComponent。
	// 之前 actor 没有 C++ 根，根完全依赖蓝图里的身体 SkeletalMesh；编辑器拖动重建时只要根瞬间缺失，
	// 身体 Mesh 会被脱节/销毁，随之 GetActorLocation() 返回 (0,0,0)，
	// 而 SnapToGrid 把这个 000 写回 → actor 被拽到世界原点；子组件（小兵）也一并丢失。
	// 有了这个稳定根，身体 Mesh 与小兵都挂它下面，重建时根始终存在，000 与 Mesh 丢失同时消失。
	EntityRoot = CreateDefaultSubobject<USceneComponent>(TEXT("EntityRoot"));
	SetRootComponent(EntityRoot);

	// 每个实例生成一次稳定唯一 ID（编辑期拖放 / 运行期派生都各得一个）
	if (!Runtime.EntityID.IsValid())
	{
		Runtime.EntityID = FGuid::NewGuid();
	}

	// 阵营配色默认值：中立=灰、玩家=蓝、敌方=红（蓝图 Class Defaults 可改/增）
	FactionColors.Add(EHexFaction::Neutral, FLinearColor::Gray);
	FactionColors.Add(EHexFaction::Player,  FLinearColor(0.1f, 0.3f, 1.0f));
	FactionColors.Add(EHexFaction::Faction2, FLinearColor(1.0f, 0.15f, 0.15f));  // AI阵营2（旧名 Enemy，阵营重构改名）
	// 多势力配色（与枚举 Faction3..Faction13 对应，保证新阵营实体也能正确染色）
	FactionColors.Add(EHexFaction::Faction3, FLinearColor(0.2f, 0.8f, 0.3f));  // 绿
	FactionColors.Add(EHexFaction::Faction4, FLinearColor(1.0f, 0.7f, 0.1f));  // 橙黄
	FactionColors.Add(EHexFaction::Faction5, FLinearColor(0.7f, 0.2f, 0.9f));  // 紫
	FactionColors.Add(EHexFaction::Faction6, FLinearColor(0.1f, 0.8f, 0.8f));  // 青
	FactionColors.Add(EHexFaction::Faction7, FLinearColor(0.9f, 0.4f, 0.6f));  // 粉
	FactionColors.Add(EHexFaction::Faction8, FLinearColor(0.55f, 0.55f, 0.6f)); // 深灰
	FactionColors.Add(EHexFaction::Faction9,  FLinearColor(0.2f, 0.2f, 0.8f));  // 深蓝
	FactionColors.Add(EHexFaction::Faction10, FLinearColor(0.6f, 0.4f, 0.2f));  // 棕
	FactionColors.Add(EHexFaction::Faction11, FLinearColor(0.6f, 0.9f, 0.2f));  // 青柠
	FactionColors.Add(EHexFaction::Faction12, FLinearColor(0.9f, 0.2f, 0.4f));  // 玫红
	FactionColors.Add(EHexFaction::Faction13, FLinearColor(0.0f, 0.5f, 0.5f));  // 深青
}

void AHexEntity::Init(const FHexEntityInfo& InInfo)
{
	// 只写展示数据，坐标交给 Map 的 InitEntity 处理
	Info = InInfo;
}

void AHexEntity::ResetForReuse(const FHexEntityInfo& InInfo)
{
	// 基类只重设展示数据 + 池标记；坐标/登记由 HexMapSubsystem::SpawnEntity 复用路径处理。
	Info = InInfo;
	bInPool = false;
}

void AHexEntity::OnReleased()
{
	// 基类默认无操作；子类（士兵）清对外引用/停动画。
}

AHexGridManager* AHexEntity::GetGridManager() const
{
	if (UWorld* World = GetWorld())
	{
		// 运行时有地图子系统，优先用其缓存的网格管理器
		if (UHexMapSubsystem* MapSys = World->GetSubsystem<UHexMapSubsystem>())
		{
			return MapSys->GetGridManager();
		}
		// 编辑器构造期没有子系统，直接找场景里的网格管理器（拖放吸附用）
		return Cast<AHexGridManager>(
			UGameplayStatics::GetActorOfClass(World, AHexGridManager::StaticClass()));
	}
	return nullptr;
}

void AHexEntity::SnapToGrid()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] SnapToGrid: World 为空，跳过"), *GetName());
		return;
	}

	// 根组件不存在说明正处于编辑器重建/重注册过程中（组件尚未就绪），此时 GetActorLocation()
	// 会返回 (0,0,0)。若照常吸附会把 actor 误拽到世界原点——直接跳过，等根就绪后由
	// OnConstruction / PostEditMove 再次触发吸附即可。（有了稳定 C++ 根后基本不会走到这里，纯防御）
	if (!GetRootComponent())
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] SnapToGrid: 根组件缺失，跳过（重建中）"), *GetName());
		return;
	}

	// 统一走地图子系统（内部取缓存的 GridManager）；编辑器构造期无子系统时回退直接找管理器
	if (UHexMapSubsystem* MapSys = World->GetSubsystem<UHexMapSubsystem>())
	{
		FVector SnapPos;
		if (MapSys->SnapWorldToGrid(GetActorLocation(), SnapPos))
		{
			UE_LOG(LogVariantStrategy, Log, TEXT("[%s] Snap OK %s -> %s"), *GetName(), *GetActorLocation().ToString(), *SnapPos.ToString());
			SetActorLocation(FVector(SnapPos.X, SnapPos.Y, GetActorLocation().Z));
		}
		else
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] Snap FAILED @ %s (MapSys 已找到，但 SnapWorldToGrid 返回 false)"), *GetName(), *GetActorLocation().ToString());
		}
		return;
	}

	// 回退：编辑器构造期（极少情况无子系统）直接找场景里的网格管理器做吸附
	AHexGridManager* Grid = Cast<AHexGridManager>(
		UGameplayStatics::GetActorOfClass(World, AHexGridManager::StaticClass()));
	if (!Grid)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] Snap 回退：未找到 GridManager @ %s"), *GetName(), *GetActorLocation().ToString());
		return;
	}
	const FVector Local = GetActorLocation() - Grid->GetActorLocation();
	const FHexCoord Coord = UHexMathLibrary::WorldToHex(Local, Grid->HexSize);
	FHexTile Tile;
	if (Grid->FindTile(Coord, Tile))
	{
		const FVector SnapPos = Grid->GetActorLocation() + UHexMathLibrary::HexToWorld(Coord, Grid->HexSize);
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] Snap(回退) OK %s -> %s"), *GetName(), *GetActorLocation().ToString(), *SnapPos.ToString());
		SetActorLocation(FVector(SnapPos.X, SnapPos.Y, GetActorLocation().Z));
	}
	else
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] Snap(回退) FAILED Coord(%d,%d) 不在网格内 @ %s"), *GetName(), Coord.Q, Coord.R, *GetActorLocation().ToString());
	}
}

FHexCoord AHexEntity::GetHexCoordAtCurrentLocation() const
{
	// 没网格管理器就回退到缓存坐标，避免返回脏数据
	if (AHexGridManager* Grid = GetGridManager())
	{
		return UHexMathLibrary::WorldToHex(GetActorLocation(), Grid->HexSize);
	}
	return CachedHexCoord;
}

void AHexEntity::ApplyFactionTint(UMeshComponent* TargetMesh)
{
	if (!TargetMesh)
	{
		return;
	}

	// 取当前阵营对应的颜色（没配就用灰兜底）
	const FLinearColor* Found = FactionColors.Find(Info.OwnerFaction);
	const FLinearColor Color = Found ? *Found : FLinearColor::Gray;

	// 取基础材质：没有则无法克隆动态实例，直接返回
	UMaterialInterface* BaseMat = TargetMesh->GetMaterial(0);
	if (!BaseMat)
	{
		return;
	}

	// 克隆一份仅属于该 Mesh 的动态实例，写颜色参数，互不影响
	UMaterialInstanceDynamic* MID = TargetMesh->CreateDynamicMaterialInstance(0, BaseMat);
	if (MID)
	{
		MID->SetVectorParameterValue(FactionColorParamName, Color);
	}
}

void AHexEntity::RefreshFactionColor(UMeshComponent* TargetMesh)
{
	// 易主/占领后重涂：未传 Mesh 则自动取自身首个 Mesh 组件（与 FlashRed 一致）。
	if (!TargetMesh)
	{
		TargetMesh = FindComponentByClass<UMeshComponent>();
	}
	if (TargetMesh)
	{
		ApplyFactionTint(TargetMesh);
	}
}

void AHexEntity::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] OnConstruction @ %s"), *GetName(), *Transform.GetLocation().ToString());
	SnapToGrid(); // 一拖进场景或移动，就自动对齐格子中心
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] After SnapToGrid @ %s"), *GetName(), *GetActorLocation().ToString());
}

#if WITH_EDITOR
void AHexEntity::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] PostEditMove bFinished=%d @ %s"), *GetName(), bFinished, *GetActorLocation().ToString());
	if (bFinished)
	{
		SnapToGrid(); // 松手那一刻再吸一次，确保落在格心
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] PostEditMove After SnapToGrid @ %s"), *GetName(), *GetActorLocation().ToString());
	}
}
#endif

void AHexEntity::BeginPlay()
{
	Super::BeginPlay();

	// BeginPlay 只把"自身引用"交给 MapSubsystem；坐标由 Map 算并回填。
	// 真正的初始化（Init）留给 GameMode 在 BeginPlay 时统一执行。
	if (UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>())
	{
		MapSys->RegisterEntity(this);
	}

	// 自身引用登记完成后，发出视觉就绪钩子：蓝图此时把自己的根 Mesh 传给
	// ApplyFactionTint 即可完成初始化上色（Mesh 在 BeginPlay 时一定已就绪）。
	OnEntityVisualReady();
}

void AHexEntity::TakeDamageAmount(float Damage, AHexEntity* Attacker)
{
	// 结算：扣 Runtime.Health（血量真相在此一步定死）
	Runtime.Health -= static_cast<float>(Damage);
	if (Runtime.Health < 0.f)
	{
		Runtime.Health = 0.f;
	}

	// 表现：闪红（C++ 自动）+ 蓝图受击钩子
	FlashRed();
	OnDamageTaken(Damage);

	if (Runtime.Health <= 0.f)
	{
		HandleDefeated(Attacker);
		OnDefeated();
	}
}

void AHexEntity::PulseScale(float Multiplier, float Duration)
{
	const FVector Base = GetActorScale3D();
	SetActorScale3D(Base * Multiplier);

	FTimerHandle Timer;
	GetWorld()->GetTimerManager().SetTimer(Timer, [this, Base]()
	{
		if (IsValid(this))
		{
			SetActorScale3D(Base);
		}
	}, Duration, false);
}

void AHexEntity::FlashRed(float Duration)
{
	if (UMeshComponent* Mesh = FindComponentByClass<UMeshComponent>())
	{
		if (UMaterialInterface* BaseMat = Mesh->GetMaterial(0))
		{
			if (UMaterialInstanceDynamic* MID = Mesh->CreateDynamicMaterialInstance(0, BaseMat))
			{
				MID->SetVectorParameterValue(FactionColorParamName, FLinearColor::Red);
			}
		}
		FTimerHandle Timer;
		GetWorld()->GetTimerManager().SetTimer(Timer, [this, Mesh]()
		{
			if (IsValid(this) && IsValid(Mesh))
			{
				ApplyFactionTint(Mesh);
			}
		}, Duration, false);
	}
}

bool AHexEntity::IsDefeated() const
{
	// 基类默认：血量 <= 0 即败。士兵覆写为按兵力（Troops<=0），城池沿用此血量判断。
	return Runtime.Health <= 0.f;
}

void AHexEntity::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWorld* World = GetWorld())
	{
		if (UHexMapSubsystem* MapSys = World->GetSubsystem<UHexMapSubsystem>())
		{
			MapSys->UnregisterEntity(CachedHexCoord, this);
		}
	}
	Super::EndPlay(EndPlayReason);
}
