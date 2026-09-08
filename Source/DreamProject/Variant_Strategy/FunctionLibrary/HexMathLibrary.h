#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "HexMathLibrary.generated.h"

// 六边形轴向坐标（Q, R），平顶六边形 (flat-top)
USTRUCT(BlueprintType)
struct FHexCoord
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Hex")
	int32 Q = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Hex")
	int32 R = 0;

	FHexCoord() = default;
	FHexCoord(int32 InQ, int32 InR) : Q(InQ), R(InR) {}

	// 相等比较：TMap / TSet 的 Key 需要 operator==
	friend bool operator==(const FHexCoord& A, const FHexCoord& B)
	{
		return A.Q == B.Q && A.R == B.R;
	}

	// 不等于：有些 STL / 算法会用到
	friend bool operator!=(const FHexCoord& A, const FHexCoord& B)
	{
		return !(A == B);
	}
};

// 哈希函数：TMap / TSet 的 Key 必须提供（由函数版的） GetTypeHash
FORCEINLINE uint32 GetTypeHash(const FHexCoord& Key)
{
	return HashCombine(::GetTypeHash(Key.Q), ::GetTypeHash(Key.R));
}

// 六边形网格数学工具库，供蓝图直接调用，无需实例化
UCLASS()
class UHexMathLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// 轴坐标(Q,R) 转换为世界坐标（平顶六边形 flat-top）
	// X = 格子大小 * 1.5 * Q
	// Y = 格子大小 * (√3/2 * Q + √3 * R)
	UFUNCTION(BlueprintPure, Category = "HexMath")
	static FVector HexToWorld(const FHexCoord& C, float HexSize = 100.0f)
	{
		return FVector(HexSize * 1.5f * C.Q,
		               HexSize * 0.8660254f * C.Q + HexSize * 1.7320508f * C.R,
		               0.0f);
	}

	// 世界坐标 -> 轴坐标(Q,R)（平顶六边形 flat-top），自动四舍五入到最近格子
	// 反推公式：
	//   q = (2/3 * X) / 格子大小
	//   r = (-1/3 * X + √3/3 * Y) / 格子大小
	UFUNCTION(BlueprintPure, Category = "HexMath")
	static FHexCoord WorldToHex(const FVector& World, float HexSize = 100.0f)
	{
		// 反推后点轴向坐标
		const float q = (2.0f / 3.0f * World.X) / HexSize;
		const float r = (-1.0f / 3.0f * World.X + 0.5773503f * World.Y) / HexSize;

		// 转成立方坐标(cube)后做四舍五入，保证 Q+R+S == 0
		const float x = q;
		const float z = r;
		const float y = -x - z;

		float rx = FMath::RoundToFloat(x);
		float ry = FMath::RoundToFloat(y);
		float rz = FMath::RoundToFloat(z);

		// 修正误差最大的那根轴，确保三个坐标仍满足立方约束
		const float dx = FMath::Abs(rx - x);
		const float dy = FMath::Abs(ry - y);
		const float dz = FMath::Abs(rz - z);

		if (dx > dy && dx > dz)      rx = -ry - rz;
		else if (dy > dz)            ry = -rx - rz;
		else                         rz = -rx - ry;

		return FHexCoord(static_cast<int32>(rx), static_cast<int32>(rz));
	}

	// 取某格的 6 个邻居（轴坐标），用于寻路/BFS 的邻居扩展
	// 注意：斜方向是一加一减(±1,∓1)，不是两加或两减，否则会跳格
	UFUNCTION(BlueprintPure, Category = "HexMath")
	static TArray<FHexCoord> GetHexNeighbors(const FHexCoord& C)
	{
		TArray<FHexCoord> Neighbors;
		Neighbors.Reserve(6);
		Neighbors.Add(FHexCoord(C.Q + 1, C.R));      // 右
		Neighbors.Add(FHexCoord(C.Q - 1, C.R));      // 左
		Neighbors.Add(FHexCoord(C.Q,     C.R + 1));  // 右上
		Neighbors.Add(FHexCoord(C.Q,     C.R - 1));  // 左下
		Neighbors.Add(FHexCoord(C.Q + 1, C.R - 1));  // 右下
		Neighbors.Add(FHexCoord(C.Q - 1, C.R + 1));  // 左上
		return Neighbors;
	}

	// 两格之间的六边形距离（轴向坐标），A* 启发函数会用到
	// 公式：(|ΔQ| + |ΔQ+ΔR| + |ΔR|) / 2
	UFUNCTION(BlueprintPure, Category = "HexMath")
	static int32 HexDistance(const FHexCoord& A, const FHexCoord& B)
	{
		const int32 dq = A.Q - B.Q;
		const int32 dr = A.R - B.R;
		return (FMath::Abs(dq) + FMath::Abs(dq + dr) + FMath::Abs(dr)) / 2;
	}

	// 蓝图里的 "==" 节点（HexCoord 相等比较）。
	// C++ 侧的 operator== 不会自动暴露给蓝图，需要这个 UFUNCTION 包装。
	UFUNCTION(BlueprintPure, Category = "HexMath",
	          meta = (DisplayName = "Equal (HexCoord)", CompactNodeTitle = "==", Keywords = "== equal same"))
	static bool EqualHexCoord(const FHexCoord& A, const FHexCoord& B)
	{
		return A == B;
	}

	// 生成坐标式字符串，便于打印/调试：例如 "(1, 2)"
	UFUNCTION(BlueprintPure, Category = "HexMath",
	          meta = (DisplayName = "To String (HexCoord)"))
	static FString HexCoordToString(const FHexCoord& C)
	{
		return FString::Printf(TEXT("(%d, %d)"), C.Q, C.R);
	}
	/** 
     * 获取某格子在指定距离(半径)内的所有格子（不考虑障碍）
     * @param Center 中心格子
     * @param Range 半径（距离几步）
     * @return 范围内所有格子坐标（含中心）
     */
    UFUNCTION(BlueprintPure, Category = "HexMath")
    static TArray<FHexCoord> GetTilesInRange(FHexCoord Center, int Range);

	// 命中 -> 命中格子的轴坐标（"找格子"唯一来源）。
	// 无效命中（非阻挡命中）返回 false 并把 OutCoord 置零。
	// 命中实体用实体缓存坐标（大实体命中点落隔壁格，缓存才准），否则直接对命中点做 WorldToHex（网格原点取世界原点，HexSize 默认 100）。
	// 与 USelectionSubsystem::ResolveHit、建造系统同源，供建造/选中共用。
	UFUNCTION(BlueprintPure, Category = "HexMath")
	static bool ResolveHitCoord(const FHitResult& Hit, FHexCoord& OutCoord);

};