#include "AutoAttackComponent.h"
#include "HexEntity.h"
#include "HexBuilding.h"
#include "HexSoldier.h"          // AHexSoldier::IsDead（选目标时跳过已死亡/正在播死亡动画的尸体，避免建筑攻击尸体）
#include "HexMapSubsystem.h"
#include "TurnSubsystem.h"
#include "HexActionLogSubsystem.h" // 攻击进谱
#include "DrawDebugHelpers.h"

UAutoAttackComponent::UAutoAttackComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
}

void UAutoAttackComponent::BeginPlay()
{
	Super::BeginPlay();

	// 非建筑（城池等）无完工约束，直接武装；建筑等 OnBuildingCompleted 再武装。
	if (AHexBuilding* Building = Cast<AHexBuilding>(GetOwner()))
	{
		Building->OnBuildingCompleted.AddDynamic(this, &UAutoAttackComponent::OnOwnerBuildingCompleted);
	}
	else
	{
		bArmed = true;
	}

	if (UTurnSubsystem* TurnSub = GetWorld()->GetSubsystem<UTurnSubsystem>())
	{
		TurnSub->OnSubTurn.AddDynamic(this, &UAutoAttackComponent::OnSubTurnTick);
	}
}

void UAutoAttackComponent::OnOwnerBuildingCompleted()
{
	bArmed = true;
}

void UAutoAttackComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UTurnSubsystem* TurnSub = GetWorld()->GetSubsystem<UTurnSubsystem>())
	{
		TurnSub->OnSubTurn.RemoveDynamic(this, &UAutoAttackComponent::OnSubTurnTick);
	}
	Super::EndPlay(EndPlayReason);
}

void UAutoAttackComponent::OnSubTurnTick(int32 SubTurnIndex)
{
	// 驱动标注：自动攻击由【小回合广播】驱动——既不是蓝图决策、也不是 AI 决策，
	// 谱上能直接把这一类动作和另外两类区分开。
	UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr;
	FScopedActionDriver Scope(LogSys, TEXT("小回合广播:自动攻击"));

	TryAttack();
}

void UAutoAttackComponent::TryAttack()
{
	if (!bAutoAttack || !bArmed || AttackDamage <= 0 || AttackRange <= 0)
	{
		return;
	}

	AHexEntity* Owner = Cast<AHexEntity>(GetOwner());
	if (!Owner)
	{
		return;
	}

	// 池中停用实体（已回收进对象池）不自动攻击，避免误击隐藏的复用兵。
	if (Owner->IsInPool())
	{
		return;
	}

	UHexMapSubsystem* MapSub = GetWorld()->GetSubsystem<UHexMapSubsystem>();
	if (!MapSub)
	{
		return;
	}

	// 选目标：射程内的敌方士兵，**取 [0]** 即最近可打目标
	//（查询已按距离升序、已排除已被击败者 —— 判据在 HexMapSubsystem::FindHostileSoldiersInRange 内部，一处）。
	// 2026-09-18：这里原本自己写了一遍"遍历取第一个活着的"，现已并回唯一查询。
	const TArray<AHexSoldier*> Hostiles =
		MapSub->FindHostileSoldiersInRange(Owner->GetHexCoord(), Owner->Info.OwnerFaction, AttackRange);
	AHexEntity* Target = (Hostiles.Num() > 0) ? Cast<AHexEntity>(Hostiles[0]) : nullptr;
	if (!Target)
	{
		return;
	}
	// 攻击进谱：塔/建筑的自动攻击也是"发生了什么"，不能只在受击一方留痕。
	if (UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr)
	{
		LogSys->AppendEvent(EHexActionType::Attack, Owner, Owner->GetHexCoord(), Target,
			FString::Printf(TEXT("自动攻击 伤害=%d"), AttackDamage));
	}
	Target->TakeDamageAmount(static_cast<float>(AttackDamage), Owner);
	OnAutoAttackFired.Broadcast(Target);

	// 调试表现：攻击者→目标的连线 + 目标头顶伤害字（开发期可见，无需美术资源/蓝图）。
	const FVector From = Owner->GetActorLocation() + FVector(0.f, 0.f, 50.f);
	const FVector To = Target->GetActorLocation() + FVector(0.f, 0.f, 50.f);
	DrawDebugLine(GetWorld(), From, To, FColor::Red, false, 0.3f, 0, 3.f);
	DrawDebugString(GetWorld(), To, FString::Printf(TEXT("-%d"), AttackDamage), nullptr, FColor::Red, 0.8f);
}
