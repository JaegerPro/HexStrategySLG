// EnemyAIBrain.h - 主脑：把散落的数值收进一个地方，每阵营一份状态。
//
// 分层纪律（重要，防止以后再乱）：
//   输入（客观）  ：影响力场 Influence —— 谁强、哪值钱、谁在压我
//   输入（主观）  ：关系 / 信誉 / 情绪 / 性格 —— 只见于 FEnemyAIWorldView
//   决策（唯一）  ：FEnemyAIStrategy —— 主敌 / 盟友 / 姿态 / 兵力预算
//   执行（无脑）  ：各 Action —— 只读 Strategy，不许自己挑敌人
// 新增任何内容（资源、地形、士气……）只能进 WorldView 或影响力场，**不许写进 Action**。

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"    // EHexFaction
#include "EnemyAIInfluence.h"  // FEnemyAIInfluenceField
#include "EnemyAICampaign.h"   // FEnemyAICampaign（战略引擎，暂留）
#include "EnemyAIDirection.h"  // FEnemyAIDirection（方向引擎，暂留）
#include "EnemyAIBrainParams.h" // 情绪/节奏旋钮

class UEnemyAISubsystem;

// —— 输入：这一回合我"看到"的世界（每阵营一份，只读快照）——
struct FEnemyAIWorldView
{
	EHexFaction Faction = EHexFaction::None;
	int32 Turn = 0;

	int32 CityCount = 0;
	int32 TotalTroops = 0;
	int32 HostileCount = 0;                 // 与几家交战
	EHexFaction NearestHostile = EHexFaction::None;
	int32 NearestHostileDist = MAX_int32;   // 最近敌城距离（扩张的"下一座"就在这个方向）

	// 情绪（第 3 步接入事件源；现在先占位，别在 Action 里读）
	float Fear = 0.f;      // 恐惧：丢城/主力被歼/被围 → 上升，安全 → 衰减
	float Greed = 0.f;     // 贪婪：对手空虚/兵力占优 → 上升
	float Courage = 0.5f;  // 勇敢：性格 + 连胜 + 盟友在侧
	float Cunning = 0.f;   // 狡诈：性格 + 被背刺过

	void Sample(const UEnemyAISubsystem* Owner, const FEnemyAIInfluenceField& Field);
	FString ToLine() const;
};

// —— 决策：主脑唯一的输出（跨回合有效）——
struct FEnemyAIStrategy
{
	EHexFaction PrimaryEnemy = EHexFaction::None;    // 主敌：兵往哪打
	EHexFaction SecondaryEnemy = EHexFaction::None;  // 次要战线：优先停战
	EHexFaction Ally = EHexFaction::None;            // 盟友：共同敌人优先
	FString Posture;                                 // 扩张 / 集结 / 固守
	int32 LockedUntilTurn = 0;

	FString ToLine() const;
};

// 每阵营一份主脑状态：看见的 + 决定的 + 上一回合的对比基线
struct FEnemyAIBrainState
{
	FEnemyAIWorldView World;
	FEnemyAIStrategy Strategy;

	// 情绪需要"变化量"才知道发生了什么（丢城/被歼），所以留一份上回合快照
	int32 PrevCityCount = -1;
	int32 PrevTroops = -1;
};

// 主脑本体：持有全部状态，每回合采样一次；子系统只转发，不存散字段。
class FEnemyAIBrain
{
public:
	void Reset();

	// 每回合调用一次：重建影响力场由调用方负责，这里只做"采样 → 更新情绪 → 修订战略"。
	void Observe(const UEnemyAISubsystem* Owner, const FEnemyAIInfluenceField& Field, int32 Turn,
	             const FEnemyAIBrainParams& Params);

	const FEnemyAIBrainState* Find(EHexFaction F) const;
	const FEnemyAIDirection* FindDirection(EHexFaction F) const;
	const FEnemyAICampaign* FindCampaign(EHexFaction F) const;

private:
	TMap<EHexFaction, FEnemyAIBrainState> States;
	TMap<EHexFaction, FEnemyAICampaign> Campaigns;    // 战略引擎（第 2 步并入 Strategy）
	TMap<EHexFaction, FEnemyAIDirection> Directions;  // 方向引擎（第 2 步并入 Strategy）
};
