// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexGridManager.h"   // EHexFaction（本管理器按阵营管理军队）
#include "HexEntity.h"        // AHexEntity* 参数（GetEntityAt 返回类型 + Info）
#include "HexSoldier.h"       // AHexSoldier* 参数
#include "HexCity.h"          // AHexCity* 参数（攻城结算）
#include "ArmySubsystem.generated.h"

// 移动终点判定结果。只查"最终目的地"（整条规划路径最后一格），不修改任何状态——
// 纯查询工具，蓝图里拿到结果自己拼后续逻辑（进入 / 相邻就位 / 取消）。
//
// 现状（Step17 拍板：暂保留，仅作可达性信号）：C++ 侧只以 BlockedAbort 表示"无可达落点"
// （GetStandGoal 据此返回 false），Enter / StopAdjacent 仅作语义标注、不参与分支逻辑；
// 蓝图侧"按 OrderMode × EHexMoveResolution 做避障（MarchAvoid 遇敌绕开 / Engage 迎敌就位）"
// 的落地逻辑至今未写，故本枚举当前对避障决策无实际作用——待补 Step 接入 EHexOrderMode 后再真正消费。
UENUM(BlueprintType)
enum class EHexMoveResolution : uint8
{
	Enter,        // 终点为空，正常进入
	StopAdjacent, // 终点被占且 mission 允许就位（Attack 敌占实体 / Capture 敌占结构），停在相邻空闲格
	BlockedAbort, // 终点被占但 mission 不允许就位（MoveTo/Construct 落点被占、Attack 友方阻挡），取消本次移动
};

// 移动命令语义（"遇敌决策"层，区别于 EHexMissionType 的"到站干嘛"任务层）：
// 决定移动时遇到敌人怎么决策——MarchAvoid（赶路避障：遇敌绕开/取消该段，不主动接战）vs
// Engage（迎敌：遇敌方士兵就位邻格并交战）。蓝图在下达指令时持有本枚举表达遇敌意图。
// 注意：本枚举是有效的"遇敌决策"来源，勿废弃。而 EHexMoveResolution 目前仅为 ResolveMoveDestination
// 的返回类型（C++ 侧仅用 BlockedAbort 表示"无可达落点"），蓝图侧"按 OrderMode × EHexMoveResolution
// 做避障分支"的落地逻辑尚未编写，故 EHexMoveResolution 当前对避障决策无实际作用（待补 Step）。
UENUM(BlueprintType)
enum class EHexOrderMode : uint8
{
	MarchAvoid, // 赶路避障：遇敌绕开/取消该段，不主动接战
	Engage,     // 迎敌：遇敌方士兵就位邻格并交战
};

/**
 * 军队行动与交互管理器（World 级）。随关卡生命周期，关卡切换自动重建。
 *
 * 本职（单一职责）——管理"军队层"的行动与交互，即跨单位的全军级操作：
 *   - 单位 / 军队登记：按阵营归属的登记表（需求驱动，见契约 §5，目前延后）
 *   - 下令入口：向某阵营军队下达移动 / 集结等指令
 *   - 交互结算入口：两军交战、单位间交互的结算
 *
 * 不负责（归专门的阵营阶段子系统，由用户另行实现）：
 *   - "回合内行动顺序 / 谁先动"：FactionOrder、ActiveFaction、轮转、阶段闸门等
 *     属于回合结构层，不属于军队层。本类将来只通过公开接口查询"当前可行动阵营"，
 *     不参与其调度，也不订阅 TurnSubsystem。
 *
 * 当前无具体军队需求，保留为聚焦且空的骨架（OnWorldBeginPlay 钩子预留），不预铺摊子。
 */
UCLASS(Blueprintable, Abstract)
class UArmySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	// —— 军队行动 / 交互的公开入口后续在此添加（需求驱动，不预铺）——
	// 例：RegisterUnit / IssueMoveOrder / ResolveCombat

	// 判定"移动者最终目的地上的 Entity"（只查整条路径最后一格，纯查询、无副作用）。
	// 终点格由 Mover->CurrentMission 提供（不再由调用方手传），按 mission 类型决定被占时策略：
	//   Enter       终点为空，实际落点 = mission 落点（一般任务：MoveTo / Construct / EnterCity 的空落点都归此类）；
	//   StopAdjacent mission 允许就位（Attack 敌占实体 / Capture 敌占结构），自动挑"以终点为心、半径
	//              StandoffRange 内离移动者最近的空闲格"作为实际落点（Attack 取 AttackRange、Capture 取邻格，
	//              保证就位后仍在交战/攻城范围内）；
	//              注：EnterCity（进军己方城池）属"可踏入终点本格"型——目标城池是友军时 Enter 落点即城本格，
	//              不归 StopAdjacent；仅当城本格被他人占用（异常）才 BlockedAbort。
	//   BlockedAbort 终点被占但 mission 不允许就位（MoveTo 落点被占、Attack 友方阻挡、Construct 建造格被占、
	//              EnterCity 城本格被占，或就位范围内无空位），移动应取消。
	// OutDestEntity 带回终点上的实体（可能为空），蓝图里可据此做交战/交互/提示分支。
	UFUNCTION(BlueprintCallable, Category = "Army|Move")
	EHexMoveResolution ResolveMoveDestination(
		AHexSoldier* Mover,
		FHexCoord& OutActualGoal,
		AHexEntity*& OutDestEntity) const;

	/**
	 * 两军交战结算（纯逻辑、无动画）：仅当攻击者在射程内、且双方均未死亡时，
	 * 调 Defender->TakeDamageAmount(Attacker->AttackPower) 瞬间结算扣血。
	 * 死亡/受击表现由 TakeDamageAmount 内部的 OnDeath/OnDamageTaken 事件触发（表现后行），
	 * 本函数不参与任何动画/时间轴。射程外或死者直接无效、不结算。
	 * Defender 分派：士兵→兵兵互殴(双向反击)；建筑→被破甲削耐久且不反击(死亡=摧毁拆除，见
	 *     AHexBuilding::HandleDefeated)；城池/资源等非兵非建筑目标不在本函数处理——攻城请用 ResolveSiege。
	 *     死者判定：士兵走 IsDead()(兵力)，建筑走 IsDefeated()(血量)。
	 * 注意：调用方需保证 Defender 是合法敌方目标（阵营判定由蓝图/逻辑层负责）。
	 */
	UFUNCTION(BlueprintCallable, Category = "Army|Combat")
	void ResolveCombat(AHexSoldier* Attacker, AHexEntity* Defender);

	/**
	 * 攻城结算（纯逻辑、无动画）：士兵攻击城池。仅当攻击者在射程内、城池仍存活时，
	 * 调 City->TakeDamageAmount(Attacker->AttackPower, Attacker->Info.OwnerFaction) 瞬间结算扣血；
	 * 城池血量归零即易主给攻击方（见 AHexCity::HandleDefeated）。受击/易主表现由
	 * TakeDamageAmount 内部的 OnDamageTaken/OnCityCaptured 事件触发（表现后行），本函数不碰动画。
	 * 射程外或城池已陷落直接无效、不结算。
	 */
	UFUNCTION(BlueprintCallable, Category = "Army|Combat")
	void ResolveSiege(AHexSoldier* Attacker, AHexCity* City);

	/**
	 * 进军进城结算（纯逻辑、无动画）：仅当 EnterCity 任务 + 目标是【友军己方城池】且城未陷落时，
	 * 把部队兵力并入城池守军（Garrison），调用 City->Reinforce(Unit, Unit->Troops)（并入全军兵力）。
	 * 并入完成后部队直接销毁（兵进入城池逻辑上消失）。校验失败（非友军城池 / 城已陷落）直接
	 * 取消任务（ClearMission），不结算、不销毁。
	 */
	UFUNCTION(BlueprintCallable, Category = "Army|Combat")
	void ResolveEnterCity(AHexSoldier* Unit, AHexCity* City);

	/**
	 * 查询某阵营离 FromCoord 最近、且仍属该阵营的城池（纯查询、无副作用）。
	 * 用于单位"撤退"时定位最近的己方城池。内部遍历全场 AHexCity，按 OwnerFaction 过滤后
	 * 取 HexDistance 最小者；无符合条件的城池返回 nullptr。
	 */
	UFUNCTION(BlueprintCallable, Category = "Army|Query")
	AHexCity* FindNearestOwnCity(EHexFaction Faction, const FHexCoord& FromCoord) const;

	virtual void OnWorldBeginPlay(UWorld& World) override;
};
