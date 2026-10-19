// EnemyAIInfluence.h - 影响力场：把"谁在这儿强"与"这地方值多少"算成两张按格子索引的表。
//
// 为什么有它（2026-10-12 定）：
//   现在的决策只读两类量 —— **全局**（城守军合计 + 散兵数，见 EnemyAIAction_Diplomacy 的 GetFactionPower）
//   和**点**（这座城守军多少、离我多远）。它读不到"面"：
//   同一座"守军 100 / 资源 5000"的城，在我方腹地里，和在敌方三家交汇处，
//   值不值得打、打下来守不守得住，完全是两回事 —— 而今天两者在 Score 里长得一模一样。
//   影响力场就是那张"面"：每格一个数，回答"这地方谁说话算"。
//
// ★ 当前阶段是**纯观察**：只算 + 只打日志。不改任何游戏状态，不被任何 action 读取。
//   第一步唯一的目的，是验证它跟现有的"前线判断"（= 敌城附近的那几座城）**是否真的不一样**：
//     一样   → 它就是同一件事换个算法，直接扔掉；
//     不一样 → 那些差异点就是第一批可以用它的规则。
//
// 开销（实测规模：地图 2791 格 / 源 = 城+兵 约 100~300）：
//   朴素"全图 × 全源"要 84 万次，没必要 —— 1/(1+d²) 在 d=10 处只剩 1%，更远的贡献不改变"谁强"。
//   所以每个源**只撒衰减半径内**的格子：~126 × 331 ≈ 4 万次 ≈ 一次到几次寻路。
//   而且由 UEnemyAISubsystem 只在"要打日志的那一回合"才重算，平时零开销。
//
// 用法（调用方见 UEnemyAISubsystem::ObserveInfluence）：
//   FEnemyAIInfluenceField Field;
//   EnemyAIInfluence::Rebuild(this, Field);
//   UE_LOG(..., TEXT("%s"), *EnemyAIInfluence::FormatThreatMap(Field));

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"   // FHexCoord / EHexFaction / FHexTile

class UEnemyAISubsystem;

// 一张影响力场。按轴向坐标 (Q,R) 稠密索引，边长 Dim = 2*Radius+1。
// 为什么稠密数组而不是 TMap<FHexCoord,float>：内层要跑"源数 × 邻域格数"（几万次），
// 每次查找必须退化成一个数组下标 —— TMap 那点哈希开销会直接把它拖垮。
struct FEnemyAIInfluenceField
{
	// 场覆盖半径 = **地图**半径（由 GetAllCoords 的边界推出），不是衰减半径。
	// 两者必须分开：地图半径 30（要覆盖全图），源的辐射半径默认 10（再远就只剩 1%）。
	int32 Radius = 0;
	int32 Dim    = 0;                 // = 2*Radius+1；0 表示还没算过

	// 该格是否真的在地图上（1/0）。用于画文本地图时把地图外围留空 —— 不靠"假设它是正六边形"。
	TArray<uint8> InMap;

	// 价值场：对**地**不对人（资源点 / 经济建筑 / 城体量）。谁占着都一样值钱。
	TArray<float> Value;

	// 威胁场：分阵营。城与兵按距离衰减辐射，越远越淡。
	TMap<EHexFaction, TArray<float>> Threat;

	// 敌对威胁场：只累计"与我敌对"阵营的贡献（盟友/中立一律不计）。
	// 为什么要另一张：Threat 是原始场（画地图用），而"我这座城危不危险"只能由敌人给出——
	// 把盟友的兵算进来会把友军集结误判成压境。
	TMap<EHexFaction, TArray<float>> HostileThreat;

	// 各阵营影响力总量（一句话汇总用；也是"阵营强弱"最直观的那个数）
	TMap<EHexFaction, float> Total;

	// 本次构建实际参与辐射的源数（城 + 兵）。成本 ≈ 源数 × 邻域格数 ——
	// 注意它由**实体总数**决定，不随阵营数增长（8 家还是 18 家，路上的兵就那么多）。
	int32 SourceCount = 0;

	bool IsValid() const { return Dim > 0 && Value.Num() == Dim * Dim && InMap.Num() == Dim * Dim; }

	int32 Index(int32 Q, int32 R) const { return (Q + Radius) * Dim + (R + Radius); }
	int32 Index(const FHexCoord& C) const { return Index(C.Q, C.R); }
	// 坐标是否落在场里（外面一律读 0，不越界）
	bool InField(int32 Q, int32 R) const
	{
		return IsValid() && Q >= -Radius && Q <= Radius && R >= -Radius && R <= Radius;
	}

	float ValueAt (const FHexCoord& C) const;
	float ThreatAt(const FHexCoord& C, EHexFaction F) const;
	// 该格威胁最大的阵营（全都为 0 时返回 None）。OutValue 可传 nullptr。
	EHexFaction DominantAt(const FHexCoord& C, float* OutValue = nullptr) const;
	// 该格**除 Self 之外**所有阵营的威胁合计 —— 判断"我占这儿守不守得住"用它。
	float ThreatOfOthers(const FHexCoord& C, EHexFaction Self) const;

	// 该格敌对阵营（不含盟友/中立）的威胁合计。判"受压"用它，不要用上面的 ThreatOfOthers。
	float HostileThreatAt(const FHexCoord& C, EHexFaction Self) const;
};

namespace EnemyAIInfluence
{
	// 重算整张场（价值 + 威胁 + 总量）。只读世界，无副作用。
	void Rebuild(const UEnemyAISubsystem* Owner, FEnemyAIInfluenceField& Out);

	// —— 文本地图（交给 UE_LOG，前缀由调用方加）——
	// 威胁图：每格一个字 = 该格最强阵营。`.` = 无人；`1`-`9` = 阵营 1-9；`A`-`H` = 阵营 10-17。
	// 中间那条"两边阵营的字撞在一起"的界线，就是不用定义、自己浮现出来的**前线**。
	FString FormatThreatMap(const FEnemyAIInfluenceField& Field);

	// 价值图：每格一个 0-9 的数字（对数刻度，看相对高低即可）。`.` = 无价值。
	FString FormatValueMap(const FEnemyAIInfluenceField& Field);

	// 一行汇总：各阵营影响力总量（从大到小）。
	FString FormatTotals(const FEnemyAIInfluenceField& Field);
}
