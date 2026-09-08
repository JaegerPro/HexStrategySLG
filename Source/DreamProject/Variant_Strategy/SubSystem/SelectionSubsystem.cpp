// SelectionSubsystem.cpp

#include "SelectionSubsystem.h"
#include "InteractionSubsystem.h"  // EStrategyInteractionMode / UInteractionSubsystem
#include "HexEntity.h"              // AHexEntity
#include "HexMathLibrary.h"        // ResolveHitCoord

void USelectionSubsystem::ResolveHit(const FHitResult& Hit, FHexCoord& OutCoord, AHexEntity*& OutEntity) const
{
	OutEntity = Cast<AHexEntity>(Hit.GetActor());

	// 找格子统一走 ResolveHitCoord（命中实体/地面两种分支都包含），保证与建造系统同源
	UHexMathLibrary::ResolveHitCoord(Hit, OutCoord);
}

void USelectionSubsystem::HandleSelectClick(const FHitResult& Hit)
{
	if (!Hit.bBlockingHit)
	{
		return;
	}

	// 先分析射线打到哪：解析出格子坐标 + 该格实体
	FHexCoord Coord;
	AHexEntity* Entity = nullptr;
	ResolveHit(Hit, Coord, Entity);

	// 读当前交互模式：决定这次点击是"选格子"还是"交给 UI"
	EStrategyInteractionMode Mode = EStrategyInteractionMode::Normal;
	if (UInteractionSubsystem* IS = GetWorld()->GetSubsystem<UInteractionSubsystem>())
	{
		Mode = IS->GetCurrentInteractionMode();
	}

	switch (Mode)
	{
	case EStrategyInteractionMode::Normal:
		// Normal：选格子（有实体连实体一起选）
		Select(Coord, Entity);
	}
}

void USelectionSubsystem::Select(const FHexCoord& Coord, AHexEntity* Entity, ESelectionSlot Slot)
{
	// 唯一数据源是 Slots：切换同角色旧值前先广播清除
	if (FSelectionSlotData* Existing = Slots.Find(Slot))
	{
		OnSlotCleared.Broadcast(Slot, Existing->Coord, Existing->Entity);
	}
	FSelectionSlotData& Data = Slots.FindOrAdd(Slot);
	Data.Coord = Coord;
	Data.Entity = Entity;
	OnSlotSelected.Broadcast(Slot, Coord, Entity);

	// 主选中额外同步一次悬停，保留"选哪亮哪" UX
	if (Slot == ESelectionSlot::Primary)
	{
		SetHover(Coord);
	}
}

void USelectionSubsystem::ClearSelection()
{
	// 清空所有槽（含 Primary），逐个广播 OnSlotCleared
	TArray<ESelectionSlot> Keys;
	Slots.GetKeys(Keys);
	for (ESelectionSlot Slot : Keys)
	{
		if (const FSelectionSlotData* Data = Slots.Find(Slot))
		{
			OnSlotCleared.Broadcast(Slot, Data->Coord, Data->Entity);
		}
	}
	Slots.Empty();
}

void USelectionSubsystem::HandleHoverHit(const FHitResult& Hit)
{
	if (!Hit.bBlockingHit)
	{
		ClearHover();
		return;
	}

	FHexCoord Coord;
	AHexEntity* Entity = nullptr;
	ResolveHit(Hit, Coord, Entity);

	// 只更新悬停坐标并广播；高光由规则层按当前交互模式算出集合后调 UHighlightSubsystem::SetHighlight 写入。
	SetHover(Coord);
}

void USelectionSubsystem::SetHover(const FHexCoord& Coord)
{
	HoverCoord = Coord;
	bHasHover = true;
	OnHoverChanged.Broadcast(HoverCoord, bHasHover);
}

void USelectionSubsystem::ClearHover()
{
	bHasHover = false;
	// 广播让高光协调器重算（把悬停格移出集合），仍带上一次坐标供其差量。
	OnHoverChanged.Broadcast(HoverCoord, bHasHover);
}

FHexCoord USelectionSubsystem::GetSlotCoord(ESelectionSlot Slot) const
{
	if (const FSelectionSlotData* Data = Slots.Find(Slot))
	{
		return Data->Coord;
	}
	return FHexCoord{};
}

AHexEntity* USelectionSubsystem::GetSlotEntity(ESelectionSlot Slot) const
{
	if (const FSelectionSlotData* Data = Slots.Find(Slot))
	{
		return Data->Entity;
	}
	return nullptr;
}

bool USelectionSubsystem::HasSlot(ESelectionSlot Slot) const
{
	return Slots.Contains(Slot);
}

void USelectionSubsystem::ClearSlot(ESelectionSlot Slot)
{
	if (FSelectionSlotData* Data = Slots.Find(Slot))
	{
		OnSlotCleared.Broadcast(Slot, Data->Coord, Data->Entity);
		Slots.Remove(Slot);
	}
}
