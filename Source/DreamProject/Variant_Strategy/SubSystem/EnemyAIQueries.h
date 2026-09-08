// EnemyAIQueries.h - 敌方 AI 的共享查询/原子操作（free function，不挂任何 struct）
//
// 这些是无状态(或只读)的编排函数：读 FEnemyAITurn 的世界/配置，必要时写 T.Ledger。
// 它们不属于"情境"本身，也不属于"总指挥"子系统——是 action 之间复用的工具，故独立成命名空间。

#pragma once

#include "CoreMinimal.h"
#include "EnemyAIAction.h"   // FEnemyAITurn

class AHexCity;
class AHexSoldier;

namespace EnemyAI
{
	// 自适应出兵阈值：AttackLine>0 用固定值；否则随峰值兵力缩放（下限 MinReserve）
	int32 GetEffectiveAttackLine(const FEnemyAITurn& T);

	// 候选=玩家城+中立城(按 bAttackNeutral)，过滤掉与任意敌城六边形距离>SupplyRange 的，取守军最少者；无则 nullptr
	AHexCity* FindWeakestReachableCity(const FEnemyAITurn& T);

	// Target 城 Range 内最近的非敌方(玩家/中立)存活军队；无则 nullptr
	AHexSoldier* FindHostileArmyNear(const FEnemyAITurn& T, const AHexCity* Target, int32 Range);

	// 空闲敌兵数（任务=Idle 且本回合未指挥过）
	int32 CountIdleSoldiers(const FEnemyAITurn& T);

	// 溢出敌城数（守军 >= 自适应阈值）
	int32 CountOverflowCities(const FEnemyAITurn& T);

	// 未达阈值敌城数（需要发展：造/征）
	int32 CountBelowThresholdCities(const FEnemyAITurn& T);

	// 造经济建筑（断粮改 Farm，否则 Cfg.DevelopBuildingType）；成功写 Ledger.BuiltCities + 扣书，返回 true
	bool TryBuild(FEnemyAITurn& T);

	// 给离前线最近且未达阈值的敌城征兵至阈值；成功扣书，返回 true
	bool TryConscript(FEnemyAITurn& T);

	// 取得一支作战单位：优先指挥空闲敌兵，否则从敌城出兵。
	// bEmergency=true 时（回防被围城）允许从"低于阈值"的敌城抽兵增援（保留 EmergencyReserveFraction 底线，
	// 且不低于 EmergencyMinKeep），并优先从离 EmergencyNear 最近的敌城出兵（就近防守）；被围城自身不抽。
	// 平时(bEmergency=false)只允许溢出/满编压线城出击。成功写 Ledger + 扣 1 书；无单位可取返回 nullptr。
	AHexSoldier* AcquireCombatUnit(FEnemyAITurn& T, bool bEmergency = false, const AHexCity* EmergencyNear = nullptr);

	// 紧急增援可用：自身有兵可抽(超出紧急底线且 >= MinLaunchForce)的敌城数；Exclude 通常传被围城自身。
	int32 CountDraftableCities(const FEnemyAITurn& T, const AHexCity* Exclude = nullptr);

	// 在我方城池 Range 内最近的敌兵（玩家/中立，存活）；无则 nullptr。供攻军/支援找目标。
	AHexSoldier* FindHostileArmyNearOurCities(const FEnemyAITurn& T, int32 Range);

	// 我方城池中，Range 内出现敌兵且守军最薄弱（最需救援）的一座；无威胁返回 nullptr。供支援选目标。
	AHexCity* FindThreatenedOwnCity(const FEnemyAITurn& T, int32 Range);
}
