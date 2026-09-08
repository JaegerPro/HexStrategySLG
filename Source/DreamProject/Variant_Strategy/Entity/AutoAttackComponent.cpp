#include "AutoAttackComponent.h"
#include "HexEntity.h"
#include "HexBuilding.h"
#include "HexSoldier.h"          // AHexSoldier::IsDead（选目标时跳过已死亡/正在播死亡动画的尸体，避免建筑攻击尸体）
#include "HexMapSubsystem.h"
#include "TurnSubsystem.h"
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
	if (Owner->bInPool)
	{
		return;
	}

	UHexMapSubsystem* MapSub = GetWorld()->GetSubsystem<UHexMapSubsystem>();
	if (!MapSub)
	{
		return;
	}

	const TArray<AHexSoldier*>& Hostiles = MapSub->FindHostileSoldiersInRange(Owner->GetHexCoord(), Owner->Info.OwnerFaction, AttackRange);
	if (Hostiles.Num() == 0)
	{
		return;
	}

	// 跳过已死亡（正在播死亡动画/已覆灭）的目标：建筑不应继续攻击尸体，否则每小回合都对尸体
	// TakeDamageAmount，反复触发死亡表现。只取范围内最近的、还活着的敌人。
	AHexEntity* Target = nullptr;
	for (AHexSoldier* Candidate : Hostiles)
	{
		if (Candidate && !Candidate->IsDead())
		{
			Target = Candidate;
			break;
		}
	}
	if (!Target)
	{
		return;
	}
	Target->TakeDamageAmount(static_cast<float>(AttackDamage), Owner);
	OnAutoAttackFired.Broadcast(Target);

	// 调试表现：攻击者→目标的连线 + 目标头顶伤害字（开发期可见，无需美术资源/蓝图）。
	const FVector From = Owner->GetActorLocation() + FVector(0.f, 0.f, 50.f);
	const FVector To = Target->GetActorLocation() + FVector(0.f, 0.f, 50.f);
	DrawDebugLine(GetWorld(), From, To, FColor::Red, false, 0.3f, 0, 3.f);
	DrawDebugString(GetWorld(), To, FString::Printf(TEXT("-%d"), AttackDamage), nullptr, FColor::Red, 0.8f);
}
