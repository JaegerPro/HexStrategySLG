// SelectionSubsystem.h - 选中 + 悬停状态（World 级子系统）
// 与 HexMap（地图数据）、Interaction（模式栈）正交：只回答"现在选了哪格 / 哪格被悬停"。
// 它只维护坐标状态并通过委托广播，不直接写高光；高亮由规则层算出集合后调用 UHighlightSubsystem::SetHighlight 处理。
// UI、建造预览都从它读选中真相，不要各自 GetPC 轮询。
// 蓝图可绑定 OnSlotSelected / OnSlotCleared 响应选中变化，无需派生本类。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Engine/EngineTypes.h"          // FHitResult
#include "HexMathLibrary.h"  // FHexCoord / UHexMathLibrary
#include "HexMapSubsystem.h"             // 经它取 Grid；高光/阵营统一走 Map 门面，不再直接碰 Grid
#include "SelectionSubsystem.generated.h"

class AHexEntity;

// 悬停变化广播：Coord = 当前悬停格（bHasHover=false 时仍是上次坐标），bHasHover = 是否悬停在地图格上。
// 高光由规则层订阅此委托算出集合后调用 UHighlightSubsystem::SetHighlight；SelectionSubsystem 自身不写高光。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnHoverChanged, FHexCoord, Coord, bool, bHasHover);

// 选中槽角色：同一格坐标可同时按不同"角色"持有多个目的地（主选中/焦点、移动目的地、建造目的地 …）。
// hover 只做悬停可视化，不再承载任何目的地语义；所有目的地一律走命名槽。
// Primary 也只是其中一个普通槽角色，与其它角色无区别地存于 Slots 中（不存在独立的 SelectedCoord 等字段）。
UENUM(BlueprintType)
enum class ESelectionSlot : uint8
{
	Primary     UMETA(DisplayName = "主选中/焦点"),
	MoveTarget  UMETA(DisplayName = "移动目的地"),
	BuildTarget UMETA(DisplayName = "建造目的地"),
};

// 单个槽的数据：坐标 + 该格实体（选空格为 null）
USTRUCT(BlueprintType)
struct FSelectionSlotData
{
	GENERATED_BODY()
	UPROPERTY(BlueprintReadOnly, Category = "Selection") FHexCoord Coord;
	UPROPERTY(BlueprintReadOnly, Category = "Selection") TObjectPtr<AHexEntity> Entity = nullptr;
};

// 槽变化广播：角色 + 坐标 + 实体（须在 ESelectionSlot / FSelectionSlotData 之后声明）
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FOnSelectionSlotChanged, ESelectionSlot, Slot, FHexCoord, Coord, AHexEntity*, Entity);

UCLASS(Blueprintable, Abstract)
class USelectionSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	// ===== 选中（焦点） =====
	// 唯一数据源是下方 Slots（含 Primary）；GetSelectedCoord/GetSelectedEntity/HasSelection 是其便捷封装，
	// 等价于 GetSlotCoord/GetSlotEntity/HasSlot(ESelectionSlot::Primary)。不再有独立选中字段。

	// 处理一次点击：传入 PC 的射线命中结果，内部先分析打到哪（解析出格子坐标 + 该格实体），
	// 再根据当前交互模式决定"选格子"还是"交给 UI"。模式判断在这里做。
	UFUNCTION(BlueprintCallable, Category = "Selection")
	void HandleSelectClick(const FHitResult& Hit);

	// 设某角色的选中目的地：统一写 Slots[Slot]（含 Primary）。
	// 切换同角色旧值前先广播 OnSlotCleared；写入后广播 OnSlotSelected。
	// Slot=Primary 时额外同步一次悬停(SetHover)，保留"选哪亮哪"的 UX。
	// 建造预览 / UI 也能调用，绕过模式判断。
	UFUNCTION(BlueprintCallable, Category = "Selection")
	void Select(const FHexCoord& Coord, AHexEntity* Entity, ESelectionSlot Slot = ESelectionSlot::Primary);

	// 停止选中：清空所有槽（含 Primary）并逐个广播 OnSlotCleared。
	UFUNCTION(BlueprintCallable, Category = "Selection")
	void ClearSelection();

	// 主选中(焦点)便捷封装：等价于 GetSlotCoord/GetSlotEntity/HasSlot(ESelectionSlot::Primary)
	UFUNCTION(BlueprintPure, Category = "Selection")
	FHexCoord GetSelectedCoord() const { return GetSlotCoord(ESelectionSlot::Primary); }

	UFUNCTION(BlueprintPure, Category = "Selection")
	AHexEntity* GetSelectedEntity() const { return GetSlotEntity(ESelectionSlot::Primary); }

	UFUNCTION(BlueprintPure, Category = "Selection")
	bool HasSelection() const { return HasSlot(ESelectionSlot::Primary); }

	// ===== 命名槽（按角色持有多个目的地：主选中 / 移动 / 建造 …；hover 不在此列） =====

	// 所有槽：角色 -> 坐标+实体。Primary 也存于此（它是普通槽之一）。蓝图可直接读，也可用下方 getter。
	UPROPERTY(BlueprintReadOnly, Category = "Selection|Slot")
	TMap<ESelectionSlot, FSelectionSlotData> Slots;

	// 取某角色槽的坐标。无该槽返回默认 (0,0)。
	UFUNCTION(BlueprintPure, Category = "Selection|Slot")
	FHexCoord GetSlotCoord(ESelectionSlot Slot) const;

	// 取某角色槽的实体。无该槽返回 null。
	UFUNCTION(BlueprintPure, Category = "Selection|Slot")
	AHexEntity* GetSlotEntity(ESelectionSlot Slot) const;

	// 是否持有某角色槽。
	UFUNCTION(BlueprintPure, Category = "Selection|Slot")
	bool HasSlot(ESelectionSlot Slot) const;

	// 清除某角色槽（广播 OnSlotCleared 后移除）。
	UFUNCTION(BlueprintCallable, Category = "Selection|Slot")
	void ClearSlot(ESelectionSlot Slot);

	// 槽被设置/更新时广播（切换旧槽前先广播 OnSlotCleared）
	UPROPERTY(BlueprintAssignable, Category = "Selection|Slot")
	FOnSelectionSlotChanged OnSlotSelected;

	// 槽被清除时广播
	UPROPERTY(BlueprintAssignable, Category = "Selection|Slot")
	FOnSelectionSlotChanged OnSlotCleared;

	// 悬停变化广播（坐标变化或离开地图时触发）；高光协调器订阅它来刷新。
	UPROPERTY(BlueprintAssignable, Category = "Selection|Hover")
	FOnHoverChanged OnHoverChanged;

	// ===== 悬停高光（跟随鼠标，与选中共用一套高光逻辑） =====

	// 鼠标当前悬停的格子坐标（未悬停地图时为默认 (0,0) 且 bHasHover=false）
	UPROPERTY(BlueprintReadOnly, Category = "Selection|Hover")
	FHexCoord HoverCoord;

	// 是否悬停在地图格子上
	UPROPERTY(BlueprintReadOnly, Category = "Selection|Hover")
	bool bHasHover = false;

	// 鼠标射线命中后调用：内部 ResolveHit 解析坐标（entity 走缓存坐标，地面/网格走 WorldToHex）
	// → 更新悬停坐标并广播 OnHoverChanged。所有模式下都更新（高光由规则层按当前模式算出集合后调 UHighlightSubsystem::SetHighlight）。
	UFUNCTION(BlueprintCallable, Category = "Selection|Hover")
	void HandleHoverHit(const FHitResult& Hit);

	// 直接设悬停坐标（entity 已转好 coord 的情况也能用）
	UFUNCTION(BlueprintCallable, Category = "Selection|Hover")
	void SetHover(const FHexCoord& Coord);

	// 停止悬停（广播变化；高光由规则层据新状态调 UHighlightSubsystem::SetHighlight / ClearAll 处理）
	UFUNCTION(BlueprintCallable, Category = "Selection|Hover")
	void ClearHover();

private:
	// 从射线命中结果解析"被指到的格子坐标 + 该格上的实体(可能为空)"。
	// entity：取其缓存坐标（大实体命中点会落隔壁格）；地面/网格：命中点 WorldToHex。
	void ResolveHit(const FHitResult& Hit, FHexCoord& OutCoord, AHexEntity*& OutEntity) const;
};
