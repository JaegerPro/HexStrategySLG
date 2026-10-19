// EnemyAIQueries.h - 敌方 AI 共享查询：只读收 const，改世界的收非 const；第一个参数是"问谁拿世界"

// 这儿只放"真有 ≥2 个消费者"的东西（只数到 1 个消费者的函数搬进那个 action）。
// ⚠ 方向（未做完）：真正只读的小工具（如 IsHuntableEnemy）最终该进 FunctionLibrary。

#pragma once

#include "CoreMinimal.h"

class AHexCity;
class AHexSoldier;
class UEnemyAISubsystem;

namespace EnemyAI
{
	// 自适应出兵阈值：AttackLine>0 用固定值；否则随峰值兵力缩放（下限 MinReserve）
	int32 GetEffectiveAttackLine(const UEnemyAISubsystem* Owner);

	// 候选 = 敌对城（含中立按 bAttackNeutral），按 守军 + 距本方国土格数×权重 取最小；⚠ 别加硬半径（角落残敌成免疫区）
	AHexCity* FindWeakestReachableCity(const UEnemyAISubsystem* Owner);

	// 判据：活着 + 不在撤退 + 不是正在进城（只有这一份实现，别在多处再写一遍）
	bool IsHuntableEnemy(const AHexSoldier* S);

	// 场上所有敌兵（按外交判定"敌对"）
	void CollectHostileSoldiers(const UEnemyAISubsystem* Owner, TArray<AHexSoldier*>& Out);

	// 场上所有敌对城池（bIncludeNeutral 决定中立城算不算）
	void CollectHostileCities(const UEnemyAISubsystem* Owner, TArray<AHexCity*>& Out, bool bIncludeNeutral);

	// Target 城 Range 内最近的非敌方(玩家/中立)存活军队；无则 nullptr
	AHexSoldier* FindHostileArmyNear(const UEnemyAISubsystem* Owner, const AHexCity* Target, int32 Range);

	// 空闲敌兵数（任务=Idle 且本回合未指挥过）。
	// 要读"本回合已指挥过谁"（记在子系统上）—— 这是唯一带本回合状态的查询，就不假装它是纯世界查询。
	int32 CountIdleSoldiers(const UEnemyAISubsystem* Owner);

	// 溢出敌城数（守军 >= 自适应阈值）
	int32 CountOverflowCities(const UEnemyAISubsystem* Owner);

	// 取一支作战单位：先指挥空闲敌兵，否则从城出兵（扣 1 书）；bEmergency 时允许从低于阈值的城抽兵（被围城不抽）
	AHexSoldier* AcquireCombatUnit(UEnemyAISubsystem* Owner, bool bEmergency = false, const AHexCity* EmergencyNear = nullptr);

	// 我方城池中，Range 内出现敌兵且守军最薄弱（最需救援）的一座；无威胁返回 nullptr。供支援选目标。
	AHexCity* FindThreatenedOwnCity(const UEnemyAISubsystem* Owner, int32 Range);

	// 人力预算：允许在役 = 总人力×上限（抽丁 = 少一个劳动力，只看军事缺口会把城抽成空壳）

	// ⚠ 上限 <= 0 视为"不设限"（返回 MAX_int32）：算术前必须先用 IsManpowerLimited 判，别直接相加（会溢出）。

	// 从军率上限是否生效（BaseParams.MaxConscriptionRatio > 0）。
	bool IsManpowerLimited(const UEnemyAISubsystem* Owner);

	// 单城按人力上限还能再征多少兵（= 总人力×上限 − 在役兵，下限 0）。未启用返回 MAX_int32。
	int32 ExtraConscriptableByManpower(const UEnemyAISubsystem* Owner, const AHexCity* City);

	// 全阵营人力可支撑的总兵力上限（Σ各城 总人力×上限）。未启用返回 MAX_int32。
	int32 GetManpowerTroopCap(const UEnemyAISubsystem* Owner);
}
