#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AutoAttackComponent.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnAutoAttackFired, AHexEntity*, Target);

// 自动攻击组件：挂在有攻击能力的实体（城池 / 箭塔等）上，订阅小回合脉冲自动开火。
// 用组合而非继承——城池(AHexGarrisonEntity)与建筑(AHexEntity)继承链不同，资源点也不该带攻击能力。
UCLASS(ClassGroup=(Combat), meta=(BlueprintSpawnableComponent))
class UAutoAttackComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UAutoAttackComponent();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Combat")
	int32 AttackDamage = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Combat")
	int32 AttackRange = 0;

	// 若 owner 是未完工的建筑（AHexBuilding 且 !bCompleted），自动跳过开火；建好后自动生效。
	// owner 为建筑时，需等其 OnBuildingCompleted 广播后才置 true；非建筑（城池）BeginPlay 即 true。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Combat")
	bool bAutoAttack = true;

	// owner 为建筑时，完工前不武装；收到 OnBuildingCompleted 后武装。城池无此约束，BeginPlay 即设 true。
	bool bArmed = false;

	// 开火回调（蓝图绑箭矢特效 / 飘字）
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FOnAutoAttackFired OnAutoAttackFired;

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION() void OnSubTurnTick(int32 SubTurnIndex);

	UFUNCTION() void OnOwnerBuildingCompleted();

	void TryAttack();
};
