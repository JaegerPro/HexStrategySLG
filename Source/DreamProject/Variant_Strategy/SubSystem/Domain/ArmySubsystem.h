// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexGridManager.h"   // EHexFaction / FHexCoord（本文件按值/引用使用，需完整定义）
#include "ArmySubsystem.generated.h"

// 【实验 · IWYU】AHexEntity / AHexSoldier / AHexCity 在本文件只作为 UFUNCTION 的**指针参数**出现
// （第 69-112 行），不需要完整定义 ⇒ 用前向声明替代 include，完整定义归各自的 .cpp。
// 依据：依赖体检（Saved\runcmd\dep_survey.ps1）显示本头文件传递闭包 = 11，其中这三条贡献了大部分。
// 若 UHT 拒绝（要求 UFUNCTION 参数反射可见的完整类型），本条即回退 —— 那本身也是一条结论。
class AHexEntity;
class AHexSoldier;
class AHexCity;

// 移动终点裁决结果（进入 / 就位 / 取消）。
// 【2026-09-20】落点裁决已搬进 Entity/MissionRule_<类型>.cpp（一个任务一个文件）⇒ 本枚举当前**无消费方**。
// 它记录的那一维（EHexOrderMode：遇敌绕开 / 迎敌）仍未接线 —— 将来接的时候属于"任务规则"，不在本类。
UENUM(BlueprintType)
enum class EHexMoveResolution : uint8
{
	Enter,        // 终点为空，正常进入
	StopAdjacent, // 终点被占且 mission 允许就位（Attack 敌占实体 / Capture 敌占结构），停在相邻空闲格
	BlockedAbort, // 终点被占但 mission 不允许就位（MoveTo/Construct 落点被占、Attack 友方阻挡），取消本次移动
};

// 【2026-09-18 迁出】EHexOrderMode 已移到 Entity/HexSoldier.h（作为 FHexArmyPolicy 的一个维度）。
// 原因：策略要随命令进指令谱，而 FHexMission/FHexArmyPolicy 在 HexSoldier.h、本文件又 include 它 —— 留此会成环。
// 【同日扫描发现·未处理】蓝图自己做了一套避障/迎敌分支（C++ 这一维的入口在蓝图 0 命中）。同一条规则活了两遍，待合并。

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

	// 【2026-09-20 落点已搬家】ResolveMoveDestination 已删除 —— 按任务类型的落点裁决现在住在
	// Entity/MissionRule_<类型>.cpp（一个任务一个文件，问它的方式是 GetMissionRule(类型).ResolveGoal(...)）。

	/**
	 * 两军交战结算（纯逻辑、无动画）：仅当攻击者在射程内、且双方均未死亡时，
	 * 调 Defender->TakeDamageAmount(Attacker->AttackPower) 瞬间结算扣血。
	 * 死亡/受击表现由 TakeDamageAmount 内部的表现钩子触发（表现后行；原 OnDeath/OnDamageTaken 蓝图事件已删），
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
	 * TakeDamageAmount 内部的表现钩子触发（表现后行；原 OnDamageTaken 已删，OnCityCaptured 仍在），本函数不碰动画。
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
