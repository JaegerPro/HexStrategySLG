// Fill out your copyright notice in the Description page of Project Settings.


#include "HexMathLibrary.h"
#include "HexEntity.h"            // AHexEntity（ResolveHitCoord 命中实体分支用）

TArray<FHexCoord> UHexMathLibrary::GetTilesInRange(FHexCoord Center, int Range)
{
    TArray<FHexCoord> Result;

	for (int32 q = -Range; q <= Range; ++q)
	{
		const int32 r1 = FMath::Max(-Range, -q - Range);
		const int32 r2 = FMath::Min(Range, -q + Range);
		for (int32 r = r1; r <= r2; ++r)
		{
			// 必须相对 Center 偏移，否则会得到固定原点范围（与 Center 无关）
			Result.Add(FHexCoord(Center.Q + q, Center.R + r));
		}
	}
	return Result;
}

bool UHexMathLibrary::ResolveHitCoord(const FHitResult& Hit, FHexCoord& OutCoord)
{
	OutCoord = FHexCoord{};
	if (!Hit.bBlockingHit)
	{
		return false;
	}

	// 命中实体：用实体缓存坐标（大实体命中点会落隔壁格，缓存才准）
	if (AHexEntity* Entity = Cast<AHexEntity>(Hit.GetActor()))
	{
		OutCoord = Entity->GetHexCoord();
		return true;
	}

	// 命中地面/网格：命中点直接做 WorldToHex（网格原点取世界原点 0,0,0，HexSize 默认 100）
	OutCoord = UHexMathLibrary::WorldToHex(Hit.Location, 100.0f);
	return true;
}