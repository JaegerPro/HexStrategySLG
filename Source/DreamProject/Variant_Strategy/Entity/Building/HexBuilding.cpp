// HexBuilding.cpp

#include "HexBuilding.h"
#include "TurnSubsystem.h"             // UTurnSubsystem（BeginPlay/EndPlay 订阅 OnTurnAdvanced；原先靠 HexBuilding.h 透传）
#include "HexCity.h"   // AHexCity（SetupBuilding 向归属城注册）
#include "Components/MeshComponent.h"   // GetComponents<UMeshComponent>（阵营染色取自身所有 Mesh）
#include "MessageSubsystem.h"           // 完工播报（玩家可见）

namespace
{
	// 完工播报：只在 bCompleted 由 false 转 true 的那一次调用（SetupBuilding 立即完工 / AdvanceBuild 倒计时归零）。
	void ReportBuildingCompleted(UWorld* World, const AHexBuilding* Building)
	{
		UMessageSubsystem* Messages = World ? World->GetSubsystem<UMessageSubsystem>() : nullptr;
		if (!Messages || !Building)
		{
			return;
		}
		Messages->PostMessage(
			FText::FromString(FString::Printf(TEXT("%s 的 %s 建造完成"),
				*Messages->GetFactionName(Building->Info.OwnerFaction).ToString(),
				*Building->GetDisplayName().ToString())),
		EHexMessageChannel::Build, EHexMessageSeverity::Info, Building->Info.OwnerFaction);
	}
}

AHexBuilding::AHexBuilding()
{
	PrimaryActorTick.bCanEverTick = false;
	// 建筑耐久：打建筑无守军保护（不反击、不享城防减伤），所以基础耐久给厚一点。
	// 500 相当于士兵 BreakPower=150 打 3~4 次（受 SubTurnCount 折算实际更耐），蓝图可再调。
	Runtime.MaxHealth = 500.f;
	Runtime.Health = Runtime.MaxHealth;
}

void AHexBuilding::BeginPlay()
{
	Super::BeginPlay();

	// 阵营染色：建筑继承建造者阵营（SpawnInfo.OwnerFaction 经 Init 在生成时写入 Info，早于 BeginPlay）。
	// 遍历自身所有网格组件上色（建筑可能是多网格/子组件，避免只取第一个漏掉可见体），
	// 不依赖蓝图 OnEntityVisualReady 是否接线（蓝图接了也只重涂同色，无害）。
	// 立即染一次；并预约下一帧补染一次——兜底"蓝图在自己 BeginPlay 体、Parent 之后才给 Mesh 赋材质"
	// 导致本帧 GetMaterial(0) 为空、首染落空"的时序问题（ApplyFactionTint 对该情况已打 Warning）。
	auto TintSelf = [this]()
	{
		if (!IsValid(this))
		{
			return;
		}
		RefreshFactionTint();
	};
	TintSelf();
	if (UWorld* W = GetWorld())
	{
		W->GetTimerManager().SetTimerForNextTick(TintSelf);
	}

	// 订阅大回合推进事件，自行推进建造进度。
	// 无论建筑是城造（注册进 OwnedBuildings）还是军队造（无主），
	// 只要 SetupBuilding 回填了 BuildTurnsLeft/TotalBuildTurns，进度就会每回合自动累加。
	// OnTurnAdvanced 是动态多播委托，须用 AddDynamic 绑定 UFUNCTION。
	if (UTurnSubsystem* TurnSub = GetWorld()->GetSubsystem<UTurnSubsystem>())
	{
		TurnSub->OnTurnAdvanced.AddDynamic(this, &AHexBuilding::OnTurnAdvanced);
	}
}

void AHexBuilding::RefreshFactionTint()
{
	// 遍历自身**所有**网格组件上色：建筑可能是多网格/子组件，只取第一个会漏掉看不见的部件。
	// 调用方：BeginPlay 首染（+下一帧补染）、破城易主、设施随地块易主（TakeOverStructuresInTiles）。
	TArray<UMeshComponent*> Meshes;
	GetComponents<UMeshComponent>(Meshes);
	for (UMeshComponent* Mesh : Meshes)
	{
		ApplyFactionTint(Mesh);
	}
}

void AHexBuilding::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// 解绑动态委托，避免悬空回调。
	if (UTurnSubsystem* TurnSub = GetWorld()->GetSubsystem<UTurnSubsystem>())
	{
		TurnSub->OnTurnAdvanced.RemoveDynamic(this, &AHexBuilding::OnTurnAdvanced);
	}
	Super::EndPlay(EndPlayReason);
}

void AHexBuilding::OnTurnAdvanced(int32 NewTurn)
{
	// 已完工建筑 AdvanceBuild 内部为空操作，这里直接调即可。
	AdvanceBuild();
}

int32 AHexBuilding::GetFreeWorkSlots() const
{
	return bCompleted ? FMath::Max(0, WorkSlots - AssignedWorkers) : 0;
}

void AHexBuilding::SetAssignedWorkers(int32 NewValue)
{
	// 唯一写入口：夹到 [0, 岗位数]；在建建筑未投产，恒为 0。
	AssignedWorkers = bCompleted ? FMath::Clamp(NewValue, 0, FMath::Max(0, WorkSlots)) : 0;
}

void AHexBuilding::SetupBuilding(EBuildingType InType, AHexCity* InOwnerCity, int32 InBuildTurns)
{
	BuildingType = InType;
	OwnerCity = InOwnerCity;

	// 建造倒计时：<=0 立即完工
	BuildTurnsLeft = FMath::Max(0, InBuildTurns);
	// 锁定总回合数（进度条分母）；与起始 BuildTurnsLeft 一致
	TotalBuildTurns = BuildTurnsLeft;
	if (BuildTurnsLeft <= 0)
	{
		bCompleted = true;
		OnBuildingCompleted.Broadcast();
		ReportBuildingCompleted(GetWorld(), this);
	}

	// 向归属城注册（城持有 OwnedBuildings，作为产出汇总与拆除的依据）
	if (OwnerCity)
	{
		OwnerCity->RegisterBuilding(this);
	}
}

void AHexBuilding::AdvanceBuild()
{
	// 已完工：空操作（避免重复触发 OnBuildingCompleted）
	if (bCompleted)
	{
		return;
	}

	// 倒计时 -1；归零即完工
	BuildTurnsLeft = FMath::Max(0, BuildTurnsLeft - 1);
	if (BuildTurnsLeft <= 0)
	{
		bCompleted = true;
		OnBuildingCompleted.Broadcast();
		ReportBuildingCompleted(GetWorld(), this);
	}
}

float AHexBuilding::GetBuildProgress() const
{
	// 已完工（或无需建造）：进度满
	if (bCompleted || TotalBuildTurns <= 0)
	{
		return 1.f;
	}
	// 已用回合数 / 总回合数
	const int32 Elapsed = TotalBuildTurns - BuildTurnsLeft;
	return FMath::Clamp(static_cast<float>(Elapsed) / static_cast<float>(TotalBuildTurns), 0.f, 1.f);
}

TMap<EResourceType, int32> AHexBuilding::GetCurrentYield() const
{
	TMap<EResourceType, int32> Out;
	// 在建（未投产）/ 没人在岗 ⇒ 空转，产出为空。
	const int32 Workers = GetAssignedWorkers();
	if (Workers <= 0)
	{
		return Out;
	}
	// 岗位产出 = 在岗人数 × 每人产出（字段值由配置表注入）。
	if (FoodPerWorker != 0)
	{
		Out.FindOrAdd(EResourceType::Food) += FoodPerWorker * Workers;
	}
	if (GoldPerWorker != 0)
	{
		Out.FindOrAdd(EResourceType::Gold) += GoldPerWorker * Workers;
	}
	return Out;
}

void AHexBuilding::HandleDefeated(AHexEntity* Attacker)
{
	// 建筑耐久归零：直接摧毁拆除（不归敌方——建筑是城的产出单元，拆了就没了）。
	// 有归属城→走 OwnerCity->RemoveBuilding(this)：内部停产出 + Destroy（原 OnBuildingDemolished 已删）；
	// 无归属城（军队临时造的）→ 直接销毁。两段都只 Destroy 一次，不重复。
	if (OwnerCity)
	{
		OwnerCity->RemoveBuilding(this); // 内部已 Destroy()
	}
	else
	{
		Destroy();
	}
}
