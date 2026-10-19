// HexCommandOccupyRegion.h - 占领区域：把"我要占这块区域"记进谱（区域是占领的单元）。
//
// 为什么这是**输入**、而"格子变色"不是：
//   回放时读回这一条，会让同一支部队在同一个回合再执行一次"占领"，涂色自然重演；
//   若把"格子归属变了"也记成指令，同一次占领会被执行两遍（与"占领城池"那次的坑同源 ——
//   那是任务**重演出来的结果**，不是输入，记了就会双执行）。
//
// 载荷就一个 RegionId，够不够重演？够：区域划分（RegionId 本身）只有两个写口
//   （ClaimRegionTiles / ClearAll，见 Region.contract.md），占领期间**不动**；
//   格子颜色与补给连通都是从"谁占了这块区域"派生出来的结果。
//   这也正是当初把区域做成"抢的单元"的意思 —— 一个 id 就是一处战场。

#pragma once

#include "HexCommand.h"
#include "HexSoldier.h"        // 喂回时的落点（AHexSoldier::OccupyRegion）
#include "HexCommandOccupyRegion.generated.h"

UCLASS()
class UHexCommandOccupyRegion : public UHexCommand
{
	GENERATED_BODY()

public:
	/** 要占的区域 id（0 = 未划区，非法；收口会拒绝且不进谱）。 */
	UPROPERTY()
	int32 RegionId = 0;

	virtual bool Execute(UWorld* World) override;
};
