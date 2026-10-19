// HexBuilding.h - 建筑（继承自 HexEntity）
// 设计：建筑 = 产出单元 + 岗位的载体。它自己只持有【岗位数 / 每岗位产出 / 在岗人数 / 建造状态】，
// 数值由配置表按类名注入（Config/GameConfig.ini，见 Data/ConfigInject.h），真正的资源账本仍在城（AHexCity）上。
// 归属：建筑由城发起建造（AHexCity::BuildBuilding），建造时绑定 OwnerCity；
//       城持有 OwnedBuildings 列表，建筑持有 OwnerCity 反向引用。拆除=从列表移除，产出自动停。

#pragma once

#include "CoreMinimal.h"
#include "HexEntity.h"
// 【IWYU 修正 · 依赖体检】UTurnSubsystem 只在 BeginPlay/EndPlay 里订阅用（实现层），
// 本头文件从头到尾不引用它 —— include 已于 2026-09-18 挪到 HexBuilding.cpp。
// 效果：改 TurnSubsystem.h 不再牵动 include 本文件的任何编译单元。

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

	// 归属城（建造时绑定）。建筑不参与资源账本，只按"在岗人数"把产出算给这座城。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Building")
	AHexCity* OwnerCity = nullptr;

	// —— 岗位与劳动力（人口在此上工才有产出；对齐文明6"公民在地块/设施上工作"）——
	// 岗位数 / 每岗位产出由配置表按类名自动注入（Config/GameConfig.ini，见 Data/ConfigInject.h），
	// 这里就是几个普通字段 —— 代码里没有任何"读配置"的动作。
	// 只有"在岗人数"是运行期状态，不属于配置。

	// 岗位数：能容纳多少人口上工（配置注入；0 = 不上工）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Building|Work", meta = (ClampMin = "0"))
	int32 WorkSlots = 0;

	// 每名在岗人口每回合产粮（配置注入）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Building|Work")
	int32 FoodPerWorker = 0;

	// 每名在岗人口每回合产金（配置注入）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Building|Work")
	int32 GoldPerWorker = 0;

	// 当前在岗人数（0~WorkSlots，由归属城分配写入；完工前不上工）
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Building|Work")
	int32 AssignedWorkers = 0;

	/** 当前在岗人数（完工前恒为 0） */
	UFUNCTION(BlueprintPure, Category = "Building|Work")
	int32 GetAssignedWorkers() const { return bCompleted ? AssignedWorkers : 0; }

	/** 由归属城分配在岗人数（唯一写入口）：夹到 [0, 岗位数]；完工前恒为 0 */
	// 只有 C++ 调用（AHexCity::AssignWorkersToBuildings），不给蓝图开节点。
	UFUNCTION()
	void SetAssignedWorkers(int32 NewValue);

	/** 还能再上几个人（完工前 / 满员为 0） */
	UFUNCTION(BlueprintPure, Category = "Building|Work")
	int32 GetFreeWorkSlots() const;

	/** 本建筑当前实际产出 = 在岗人数 × 每岗位产出（完工前 / 无人上工为空） */
	UFUNCTION(BlueprintPure, Category = "Building|Work")
	TMap<EResourceType, int32> GetCurrentYield() const;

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

	// 由建造子系统在落成时调用：回填类型/归属城/建造回合，并自动向城注册。
	// 产出数值不从这里传 —— 它由配置表按类名注入（Config/GameConfig.ini）。
	// @param InType       建筑类型枚举
	// @param InOwnerCity  归属城（可为空：军队造的无主建筑）
	// @param InBuildTurns 建造所需大回合数（<=0 立即完工）
	UFUNCTION(BlueprintCallable, Category = "Building")
	void SetupBuilding(EBuildingType InType, AHexCity* InOwnerCity, int32 InBuildTurns);

	// 大回合推进时由城调用：建造倒计时 -1；归零即标记完工并广播。
	// 已完工的建筑调用本函数是空操作。
	UFUNCTION(BlueprintCallable, Category = "Building")
	void AdvanceBuild();

	// 完工广播（蓝图 / 组件均可订阅）。仅在从"在建"转"完工"那一次触发。
	UPROPERTY(BlueprintAssignable, Category = "Building")
	FOnBuildingCompleted OnBuildingCompleted;

	// 【2026-09-18 清理】原 OnBuildingDemolished 蓝图事件已删（全资产 0 命中）。

	// 【地块一致性 · 2026-09-24】按当前 Info.OwnerFaction 重涂自身**所有**网格组件。
	// 一个家：BeginPlay 首染、破城易主、设施随地块易主 都调它 —— 建筑可能是多网格/子组件，
	// 只涂第一个会漏掉看不见的部件（原三处各写一遍遍历，已收成这一处）。
	UFUNCTION(BlueprintCallable, Category = "Building|Faction")
	void RefreshFactionTint();

	// 被击败处理（士兵攻击建筑、耐久归零时由基类 TakeDamageAmount→HandleDefeated 调用）：
	// 直接摧毁拆除（不归敌方，建筑是城的产出单元，逻辑上拆了就没了）。
	// 有归属城→走 OwnerCity->RemoveBuilding(this)（移出列表 + 停产出 + 销毁；原 OnBuildingDemolished 已删）；
	// 无归属城（军队临时造的）→ 直接 Destroy。
	virtual void HandleDefeated(AHexEntity* Attacker) override;
};
