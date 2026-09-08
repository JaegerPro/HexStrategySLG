// HexBuilding.h - 建筑（继承自 HexEntity）
// 设计：建筑是"数据驱动的产出单元"，自身只持有归属城 + 产出加成 + 建造状态，
// 真正的资源账本仍在城（AHexCity）上，建筑只是城 ProduceResources 时的一个"数据源"。
// 归属：建筑由城发起建造（AHexCity::BuildBuilding），建造时绑定 OwnerCity；
//       城持有 OwnedBuildings 列表，建筑持有 OwnerCity 反向引用。拆除=从列表移除，产出自动停。

#pragma once

#include "CoreMinimal.h"
#include "HexEntity.h"
#include "TurnSubsystem.h"   // 订阅 OnTurnAdvanced 自推建造进度

class AHexCity;

#include "HexBuilding.generated.h"

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnBuildingCompleted);

UCLASS(Blueprintable)
class AHexBuilding : public AHexEntity
{
	GENERATED_BODY()

public:
	AHexBuilding();

	// 生命周期：BeginPlay 订阅回合推进事件，自建自推建造进度（城造/军队造都适用）；EndPlay 取消订阅。
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	// 回合推进回调（动态委托绑定须为 UFUNCTION）：对在建建筑调 AdvanceBuild()（已完工为空操作）。
	UFUNCTION()
	void OnTurnAdvanced(int32 NewTurn);

	// —— 建筑身份 / 数据 ——

	// 建筑类型（从 FBuildableInfo 回填，便于未来按类型查逻辑）
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Building")
	EBuildingType BuildingType = EBuildingType::None;

	// 建成后每回合产出加成（归属城 ProduceResources 时累加）。从 FBuildableInfo 回填。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Building")
	TMap<EResourceType, int32> YieldBonus;

	// 归属城（建造时绑定）。建筑不参与资源账本，只把 YieldBonus 贡献给这座城。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Building")
	AHexCity* OwnerCity = nullptr;

	// —— 建造状态 ——

	// 剩余建造回合（>0 表示在建中，归零即完工）。从 FBuildableInfo::BuildTurns 回填。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Building")
	int32 BuildTurnsLeft = 0;

	// 建造所需总回合数（建造起始时锁定，用于进度条计算）。与 BuildTurnsLeft 初始值相同。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Building")
	int32 TotalBuildTurns = 0;

	// 是否已完工（完工前不计入产出，不触发 OnBuildingCompleted）。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Building")
	bool bCompleted = false;

	// 建造进度（0=刚开工，1=完工）。进度条直接使用；非在建时返回 1。
	UFUNCTION(BlueprintCallable, BlueprintPure, Category = "Building")
	float GetBuildProgress() const;

	// 由城在发起建造时调用：回填类型/产出/归属城/建造回合，并自动向城注册。
	// @param InType       建筑类型枚举
	// @param InYieldBonus 建成后每回合产出加成
	// @param InOwnerCity  归属城（非空）
	// @param InBuildTurns 建造所需大回合数（<=0 立即完工）
	UFUNCTION(BlueprintCallable, Category = "Building")
	void SetupBuilding(EBuildingType InType, const TMap<EResourceType, int32>& InYieldBonus, AHexCity* InOwnerCity, int32 InBuildTurns);

	// 大回合推进时由城调用：建造倒计时 -1；归零即标记完工并广播。
	// 已完工的建筑调用本函数是空操作。
	UFUNCTION(BlueprintCallable, Category = "Building")
	void AdvanceBuild();

	// 完工广播（蓝图 / 组件均可订阅）。仅在从"在建"转"完工"那一次触发。
	UPROPERTY(BlueprintAssignable, Category = "Building")
	FOnBuildingCompleted OnBuildingCompleted;

	// 拆除广播（蓝图可绑做"拆除"表现）。由城在 RemoveBuilding 时调用。
	UFUNCTION(BlueprintImplementableEvent, Category = "Building")
	void OnBuildingDemolished();

	// 被击败处理（士兵攻击建筑、耐久归零时由基类 TakeDamageAmount→HandleDefeated 调用）：
	// 直接摧毁拆除（不归敌方，建筑是城的产出单元，逻辑上拆了就没了）。
	// 有归属城→走 OwnerCity->RemoveBuilding(this)（会先广播 OnBuildingDemolished 再销毁+停产出）；
	// 无归属城（军队临时造的）→ 直接 Destroy。
	virtual void HandleDefeated(AHexEntity* Attacker) override;
};
