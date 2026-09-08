// HexGarrisonEntity.cpp - 驻军实体实现
// Troops/MaxTroops/IsDead/GetTroopsPercent 都是头内函数或内联字段。
// 此处只放核心写入口 SetTroops / 消耗 ConsumeUpkeep / 便捷增减 AddGarrison / SpendGarrison。

#include "HexGarrisonEntity.h"
#include "VariantStrategyLog.h"

void AHexGarrisonEntity::SetTroops(int32 NewValue)
{
	// 唯一整量写入口：封顶 MaxTroops（<=0 不限制）、底线 0，写后广播 OnTroopsChanged 供 UI 刷新。
	const int32 OldValue = Troops;
	int32 Clamped = FMath::Max(0, NewValue);
	if (MaxTroops > 0)
	{
		Clamped = FMath::Min(Clamped, MaxTroops);
	}
	if (Clamped == Troops)
	{
		return; // 无变化不广播，避免 UI 无谓刷新
	}
	Troops = Clamped;
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] Troops: %d -> %d (Max=%d)"),
		*GetName(), OldValue, Troops, MaxTroops);
	OnTroopsChanged.Broadcast(Troops);
}

void AHexGarrisonEntity::Init(const FHexEntityInfo& InInfo)
{
	Super::Init(InInfo);
	// 出兵(IssueUnit)时把真实兵力经 SpawnInfo.InitialTroops 传入，必须赶在 BeginPlay
	// （视觉组件按兵力建小兵）之前落地：否则 BeginPlay 会先用类默认 Troops（常为 1000）
	// 渲染满编，而通用刷新只增不删，多余 mesh 永远收不回。先设上限再设兵力，避免被默认上限夹到 0。
	if (InInfo.InitialTroops != INDEX_NONE)
	{
		MaxTroops = InInfo.InitialTroops;
		SetTroops(InInfo.InitialTroops);
	}
}

void AHexGarrisonEntity::ModifyTroops(float Delta)
{
	// 浮点增量扣兵：小数累到 TroopsFraction，攒够 1 兵才并入 Troops（走唯一写入口封顶/广播），
	// 避免每小回合 RoundToInt 把 0.43 等小数蒸发成 0（攻城/反击/战斗按比例扣兵用）。
	TroopsFraction += Delta;
	const int32 Whole = FMath::FloorToInt(TroopsFraction);
	if (Whole == 0)
	{
		return; // 这一笔还不够 1 兵，先累计着
	}
	TroopsFraction -= static_cast<float>(Whole);
	SetTroops(Troops + Whole);
}

void AHexGarrisonEntity::AddGarrison(int32 Amount)
{
	const int32 Before = GetTroops();
	// 收口到 SetTroops（统一封顶/广播）
	SetTroops(GetTroops() + Amount);
	if (Amount != 0)
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] %s Troops: %d → %d"),
			*GetName(), (Amount > 0 ? TEXT("+") : TEXT("-")), Before, GetTroops());
	}
}

bool AHexGarrisonEntity::SpendGarrison(int32 Amount)
{
	if (Amount <= 0)
	{
		return true; // 非正花费视为无消耗
	}
	if (GetTroops() < Amount)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] SpendGarrison 失败：需要%d 仅有%d"),
			*GetName(), Amount, GetTroops());
		return false; // 兵力不足，不动
	}
	const int32 Before = GetTroops();
	SetTroops(GetTroops() - Amount);
	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] SpendGarrison -%d: %d → %d"),
		*GetName(), Amount, Before, GetTroops());
	return true;
}
