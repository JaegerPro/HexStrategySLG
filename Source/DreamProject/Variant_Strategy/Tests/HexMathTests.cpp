// HexMathTests.cpp - 六边形数学与格子规则的自动化测试（纯函数，无 World 依赖）
// 跑法：编辑器 工具 -> 测试自动化，搜索 DreamProject，勾选后 Start Tests
// 规范：断言只写"设计规则"，禁止把实现输出抄进预期值（见 AGENTS.md §8）

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "HexMathLibrary.h"   // 距离 / 换算 / 邻居
#include "HexGridManager.h"   // FHexTile 通行规则

#if WITH_DEV_AUTOMATION_TESTS

// ---- 规则：6 个邻居互不重复、不含中心自身、每个到中心的距离必为 1 ----
// 中心故意选非原点，避免"只在原点特例下成立"的假绿
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHexNeighborTest,
	"DreamProject.HexMath.六个邻居不重复且距离为1",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::SmokeFilter)

bool FHexNeighborTest::RunTest(const FString& Parameters)
{
	const FHexCoord Center(2, -1);
	const TArray<FHexCoord> Neighbors = UHexMathLibrary::GetHexNeighbors(Center);

	TestEqual("邻居数量应为 6", Neighbors.Num(), 6);

	// 去重后仍应剩 6 个（TSet 按 FHexCoord::operator== 判重）
	const TSet<FHexCoord> Unique(Neighbors);
	TestEqual("邻居不应有重复", Unique.Num(), 6);

	for (const FHexCoord& N : Neighbors)
	{
		TestTrue(*FString::Printf(TEXT("邻居(%d,%d)不应是中心自身"), N.Q, N.R), N != Center);
		TestEqual(*FString::Printf(TEXT("邻居(%d,%d)到中心距离应为 1"), N.Q, N.R),
			UHexMathLibrary::HexDistance(Center, N), 1);
	}
	return true;
}

// ---- 规则：距离公式对称（d(A,B)==d(B,A)），且已知样本值正确 ----
// 样本用立方坐标 max(|x|,|y|,|z|) 手工验算过，与实现方式无关：
//   (2,1)->cube(2,-3,1) 距离3；(3,-3)->cube(3,0,-3) 距离3；(5,0)->cube(5,-5,0) 距离5
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHexDistanceTest,
	"DreamProject.HexMath.距离公式对称且样本正确",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::SmokeFilter)

bool FHexDistanceTest::RunTest(const FString& Parameters)
{
	TestEqual("(0,0)->(2,1) 距离应为 3",
		UHexMathLibrary::HexDistance(FHexCoord(0, 0), FHexCoord(2, 1)), 3);
	TestEqual("(0,0)->(3,-3) 距离应为 3",
		UHexMathLibrary::HexDistance(FHexCoord(0, 0), FHexCoord(3, -3)), 3);
	TestEqual("(0,0)->(5,0) 距离应为 5",
		UHexMathLibrary::HexDistance(FHexCoord(0, 0), FHexCoord(5, 0)), 5);

	// 对称性：朝向交换后距离必须一致（寻路启发函数依赖此性质）
	for (int32 q = -3; q <= 3; ++q)
	{
		for (int32 r = -3; r <= 3; ++r)
		{
			const FHexCoord A(0, 0);
			const FHexCoord B(q, r);
			TestEqual(*FString::Printf(TEXT("(%d,%d) 距离应对称"), q, r),
				UHexMathLibrary::HexDistance(A, B),
				UHexMathLibrary::HexDistance(B, A));
		}
	}
	return true;
}

// ---- 规则：坐标->像素->坐标 必须无损还原 ----
// 立方坐标取整修正是最容易改坏的地方（边界格误差最大），所以扫 -5..5 全网格
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHexRoundtripTest,
	"DreamProject.HexMath.像素换算往返还原",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::SmokeFilter)

bool FHexRoundtripTest::RunTest(const FString& Parameters)
{
	const float HexSize = 100.f;
	for (int32 q = -5; q <= 5; ++q)
	{
		for (int32 r = -5; r <= 5; ++r)
		{
			const FHexCoord Input(q, r);
			const FVector World = UHexMathLibrary::HexToWorld(Input, HexSize);
			const FHexCoord Out = UHexMathLibrary::WorldToHex(World, HexSize);
			TestEqual(*FString::Printf(TEXT("(%d,%d) 往返后 Q 应还原"), q, r), Out.Q, Input.Q);
			TestEqual(*FString::Printf(TEXT("(%d,%d) 往返后 R 应还原"), q, r), Out.R, Input.R);
		}
	}
	return true;
}

// ---- 规则：可走 = 地形允许 且 未被实体挡路；不可走格的代价必须大到 A* 直接淘汰 ----
// 注意：代价断言用"大于任何真实路径总和"而非具体数值——具体多大是实现自由
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHexTileWalkableTest,
	"DreamProject.Rules.格子通行与进入代价",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::SmokeFilter)

bool FHexTileWalkableTest::RunTest(const FString& Parameters)
{
	FHexTile Tile;

	// 四种组合的通行判定（两个条件缺一不可）
	Tile.bPassable = true;  Tile.bBlockMovement = false;
	TestTrue("地形可走且未被挡：应可走", Tile.IsWalkable());
	Tile.bPassable = true;  Tile.bBlockMovement = true;
	TestFalse("被实体挡住：不可走", Tile.IsWalkable());
	Tile.bPassable = false; Tile.bBlockMovement = false;
	TestFalse("地形不可走：不可走", Tile.IsWalkable());
	Tile.bPassable = false; Tile.bBlockMovement = true;
	TestFalse("地形不可走且被挡：不可走", Tile.IsWalkable());

	// 不可走格代价：只断言"够大"（大过任何正常路径总和），不断言具体值
	Tile.bPassable = false; Tile.MoveCost = 1.f;
	TestTrue("不可走格代价应超过任何正常路径总和", Tile.GetEnterCost() > 1000000.f);

	// 可走格代价：就等于 MoveCost（森林/山地加权由这里生效）
	Tile.bPassable = true; Tile.MoveCost = 2.5f;
	TestEqual("可走格代价应等于 MoveCost", Tile.GetEnterCost(), 2.5f);

	return true;
}

#endif
