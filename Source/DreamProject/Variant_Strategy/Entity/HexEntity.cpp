#include "HexEntity.h"
#include "ConfigInject.h"        // 出生即按配置表注入同名字段
#include "HexGridManager.h"
#include "HexMapSubsystem.h"
#include "DiplomacySubsystem.h" // 单一色源：FactionPalette（与地板材质 Palette[10] 同源）
#include "HexMathLibrary.h"  // SnapWorldToGrid
#include "Kismet/GameplayStatics.h"
#include "VariantStrategyLog.h"  // LogVariantStrategy 统一日志类别
#include "HexActionLogSubsystem.h" // 受击进谱（城/建筑走基类这条）
#include "Components/MeshComponent.h"
#include "Components/SceneComponent.h"  // 稳定根组件
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	/** 取引擎 Actor 名尾部序号（BP_Soldier_C_3 -> "3"）。
	 *  引擎一次性分配、运行期【不随移动变化】，适合当 debug 用的稳定标识。
	 *  编辑器摆放的实体尾部是 UAID 长串（..._1358819399，10 位），超过位数阈值判为无效、返回空。 */
	FString ExtractEngineIndex(const FString& ActorName)
	{
		int32 LastUnderscore = INDEX_NONE;
		if (!ActorName.FindLastChar(TEXT('_'), LastUnderscore) || LastUnderscore == INDEX_NONE)
		{
			return FString();
		}

		const FString Tail = ActorName.Mid(LastUnderscore + 1);
		return (Tail.IsNumeric() && Tail.Len() <= 6) ? Tail : FString();
	}
}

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

FString AHexEntity::GetShortName() const
{
	// 显示名优先；没填就用类名（BP_HexCity_C -> City）。
	// 不走 GetDisplayName()：它回退到实例名，而实例名对编辑器摆放的实体带 UAID 长串
	// （BP_City_C_UAID_FC4CEA1AAAA373F402_1358819399），当短名用太长。
	FString Base = Info.DisplayName.ToString();
	if (Base.IsEmpty())
	{
		Base = GetClass() ? GetClass()->GetName() : GetName();
		Base.RemoveFromStart(TEXT("BP_"));
		Base.RemoveFromStart(TEXT("Hex"));
		if (Base.EndsWith(TEXT("_C")))
		{
			Base.LeftChopInline(2);
		}
	}

	// ① 引擎序号优先：运行期生成的实体（兵/建筑）名字尾部带引擎分配的序号（BP_Soldier_C_3 -> 3），
	//    它由引擎一次性分配、【不随移动变化】，正是 debug 需要的稳定标识（坐标会随行军一直变，不能做标识）。
	const FString FixedIndex = ExtractEngineIndex(GetName());
	if (!FixedIndex.IsEmpty())
	{
		return FString::Printf(TEXT("%s#%s"), *Base, *FixedIndex);
	}

	// ② 退化到格子坐标：只有编辑器手动摆放的实体走到这（其名字尾部是 UAID 长串，无序号可取）。
	//    这类实体本身不需要移动（城池等），坐标是固定的，可当稳定标识。
	if (bHasCachedCoord)
	{
		return FString::Printf(TEXT("%s(%d,%d)"), *Base, CachedHexCoord.Q, CachedHexCoord.R);
	}
	return Base;
}

FString AHexEntity::GetLogName() const
{
	FString Out = GetShortName();

	// 追加 Actor 实例名（排查时习惯 grep 的串，如 BP_Market_C_8）。
	// 关卡里手动摆放的实体实例名带 UAID 长串（BP_City_C_UAID_FC4CEA1A..._1358819399），
	// 又长又不可检索 —— 这类只给短名；在 World Outliner 里改成可读名即可恢复可 grep。
	// 用圆括号而非方括号包实例名：调用方的日志格式串外层已经有一层 [ ]，
	// 这里再用 [ ] 会叠成 "[农田#8[BP_Farm_C_8]]" 那种双层括号，难读。
	const FString InstName = GetName();
	if (!InstName.Contains(TEXT("UAID_")))
	{
		Out += FString::Printf(TEXT(" (%s)"), *InstName);
	}
	return Out;
}

void AHexEntity::SetPresence(EHexPresence NewPresence)
{
	// 生命周期是单向的（见 EHexPresence）：OnBoard → Leaving → Pooled →（复用/出生）→ OnBoard。
	// 唯一真正非法的是"从池里退回离场态" —— 说明有人把顺序搞反了，或复用没走出生路径。
	// 这类"状态被谁改回去了"是最难查的偏差之一，所以宁可吵一声，也不静默接受。
	if (Presence == EHexPresence::Pooled && NewPresence == EHexPresence::Leaving)
	{
		UE_LOG(LogVariantStrategy, Warning,
			TEXT("[Presence] %s 非法回退 Pooled→Leaving（生命周期单向，见 EHexPresence）"), *GetName());
	}
	Presence = NewPresence;
}

void AHexEntity::ResetForReuse(const FHexEntityInfo& InInfo)
{
	// 基类只重设展示数据 + 在场状态；坐标/登记由 HexMapSubsystem::SpawnEntity 复用路径处理。
	Info = InInfo;
	SetPresence(EHexPresence::OnBoard);

	// 【池化 ≡ 新建】复用 = 重新出生，所以"每个实例一份"的运行期状态必须回到出生值：
	//  - EntityID：它是"登记表反查 / 存档 主键"（见字段注释）。沿用旧 GUID 会让一个复用兵
	//    在存档/反查里冒充上一世的身份 —— 换个 Actor 复用还会让主键与"谁是谁"错位。
	//  - Health/MaxHealth：MaxHealth 是设计值（来自 Class Defaults，保持不动），Health 是运行值，
	//    复用必须以满血出生。之前没有任何地方复位它（基类只重置 Info/bInPool，士兵重置表里也没有）。
	Runtime.EntityID = FGuid::NewGuid();
	Runtime.Health = Runtime.MaxHealth;

	BP_OnReused();
}

void AHexEntity::OnReleased()
{
	// 【自动护栏：取消潜在动作（蓝图 Delay 等）】这类东西会在复用后打到新兵身上，
	// 属于"复用 ≠ 新建"里最隐蔽的一类（和之前"死亡回调打到复用兵"同一家族）。
	// 注意：这里**不清定时器** —— 本项目的"表现压钟"用计数器 + 定时器配对（AddSubTurnHold/RemoveSubTurnHold），
	// 盲目 ClearAllTimersForObject 会让计数无法回落 → 回合永久卡死。
	// 【2026-09-18】原末尾的 BP_OnReleased() 蓝图钩子已删（全资产 0 命中）；没有蓝图侧定时器要清了。
	if (UWorld* W = GetWorld())
	{
		W->GetLatentActionManager().RemoveActionsForObject(this);
	}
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
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] SnapToGrid: World 为空，跳过"), *GetLogName());
		return;
	}

	// 根组件不存在说明正处于编辑器重建/重注册过程中（组件尚未就绪），此时 GetActorLocation()
	// 会返回 (0,0,0)。若照常吸附会把 actor 误拽到世界原点——直接跳过，等根就绪后由
	// OnConstruction / PostEditMove 再次触发吸附即可。（有了稳定 C++ 根后基本不会走到这里，纯防御）
	if (!GetRootComponent())
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] SnapToGrid: 根组件缺失，跳过（重建中）"), *GetLogName());
		return;
	}

	// 统一走地图子系统（内部取缓存的 GridManager）；编辑器构造期无子系统时回退直接找管理器
	if (UHexMapSubsystem* MapSys = World->GetSubsystem<UHexMapSubsystem>())
	{
		FVector SnapPos;
		if (MapSys->SnapWorldToGrid(GetActorLocation(), SnapPos))
		{
			UE_LOG(LogVariantStrategy, Log, TEXT("[%s] Snap OK %s -> %s"), *GetLogName(), *GetActorLocation().ToString(), *SnapPos.ToString());
			// Z 用 SnapPos 带回来的地形高度（SnapWorldToGrid 已按地形取高度），不再保留原 Z
			SetActorLocation(SnapPos);
		}
		else
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] Snap FAILED @ %s (MapSys 已找到，但 SnapWorldToGrid 返回 false)"), *GetLogName(), *GetActorLocation().ToString());
		}
		return;
	}

	// 回退：编辑器构造期（极少情况无子系统）直接找场景里的网格管理器做吸附
	AHexGridManager* Grid = Cast<AHexGridManager>(
		UGameplayStatics::GetActorOfClass(World, AHexGridManager::StaticClass()));
	if (!Grid)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] Snap 回退：未找到 GridManager @ %s"), *GetLogName(), *GetActorLocation().ToString());
		return;
	}
	const FVector Local = GetActorLocation() - Grid->GetActorLocation();
	const FHexCoord Coord = UHexMathLibrary::WorldToHex(Local, Grid->HexSize);
	FHexTile Tile;
	if (Grid->FindTile(Coord, Tile))
	{
		FVector SnapPos;
		Grid->GetTileWorldLocationOnTerrain(Coord, SnapPos);   // 统一走唯一的贴地实现（不再手拼 XY+Z）
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] Snap(回退) OK %s -> %s"), *GetLogName(), *GetActorLocation().ToString(), *SnapPos.ToString());
		SetActorLocation(SnapPos);
	}
	else
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] Snap(回退) FAILED Coord(%d,%d) 不在网格内 @ %s"), *GetLogName(), Coord.Q, Coord.R, *GetActorLocation().ToString());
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

	// 取当前阵营对应的颜色（统一走 ResolveFactionColor，与地板同源；没配则灰兜底）
	const FLinearColor Color = ResolveFactionColor();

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

FLinearColor AHexEntity::ResolveFactionColor() const
{
	// 单一色源：优先用外交子系统调色板。
	// 地板（地形材质按格号采样归属查询表）走的是 DiplomacySubsystem::GetFactionPaletteIndex，
	// 这里取同一份 FactionPalette，使"实体染色"与"地板染色"彻底一致。
	// （曾试探"不碰外交子系统"是否是分叉触发源 → 实测不影响指纹，已还原。）
	if (const UWorld* W = GetWorld())
	{
		if (const UDiplomacySubsystem* Dip = W->GetSubsystem<UDiplomacySubsystem>())
		{
			if (Dip->FactionPalette.Num() > 0)
			{
				return Dip->GetFactionColor(Info.OwnerFaction);
			}
		}
	}

	// 回退：无外交子系统（如编辑器预览）或未配调色板时，用实体自带的 FactionColors（蓝图可覆写）
	if (const FLinearColor* C = FactionColors.Find(Info.OwnerFaction))
	{
		return *C;
	}
	return FLinearColor::Gray;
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
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] OnConstruction @ %s"), *GetLogName(), *Transform.GetLocation().ToString());
	SnapToGrid(); // 一拖进场景或移动，就自动对齐格子中心
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] After SnapToGrid @ %s"), *GetLogName(), *GetActorLocation().ToString());
}

#if WITH_EDITOR
void AHexEntity::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] PostEditMove bFinished=%d @ %s"), *GetLogName(), bFinished, *GetActorLocation().ToString());
	if (bFinished)
	{
		SnapToGrid(); // 松手那一刻再吸一次，确保落在格心
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] PostEditMove After SnapToGrid @ %s"), *GetLogName(), *GetActorLocation().ToString());
	}
}
#endif

void AHexEntity::BeginPlay()
{
	// 注入配置（Config/GameConfig.ini），必须在最前面。
	// 为什么不在 PostInitProperties：那里还在"从 CDO / 原型拷值"之前 —— 蓝图 Class Defaults 会把它盖掉
	// （实测：BP 存的 Stockpile 是加"人口"之前存的，拷过来就把人口键抹了 ⇒ 人口 0 ⇒ 一个兵都征不出来）。
	// BeginPlay 是构造彻底完成后的第一个回调，写在这里之后读到的才是配置值。
	ConfigInject::ApplyTo(this);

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

	// 表现：闪红（C++ 自动）。【2026-09-18】原 OnDamageTaken(Damage) 蓝图钩子已删（0 命中）。
	FlashRed();

	// 受击进谱：城 / 建筑走基类这一条（士兵有自己的覆写，不走这里）。
	// 用 AppendEvent 而不是 AppendAction——城/建筑不是士兵，没有士兵那本本地表现队列。
	if (UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr)
	{
		LogSys->AppendEvent(EHexActionType::Damaged, this, GetHexCoord(), Attacker,
			FString::Printf(TEXT("受损=%.1f 剩余HP=%.1f 来自=%s"), Damage, Runtime.Health,
				Attacker ? *Attacker->GetShortName() : TEXT("(未知)")));
	}

	if (Runtime.Health <= 0.f)
	{
		HandleDefeated(Attacker);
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
