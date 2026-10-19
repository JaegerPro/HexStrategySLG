// EnemyAICampaign.h - 战役层：基于影响力快照，给每个阵营定"这一波打谁、从哪打、打到什么时候"。
//
// 为什么有它（2026-10-13）：
//   action 的 Score() 只回答"现在这一步做什么"，它每回合从零重算，**没有跨回合的意图**。
//   所以 AI 会东一榔头西一棒子：这回合打东北，下回合打西南 —— 因为每回合的"最优目标"都在变。
//   战役层就是那个**跨回合的意图**：一个对象活几十个回合，直到达成 / 失败 / 超时。
//
// 为什么不能靠"调权重"实现：
//   权重只能放大"本来就该做的事"。而战略的定义特征是**当下亏、整体赚** ——
//   集结阶段把兵往一个方向调，这几回合什么仗都不打（每一步都是负分）。
//   贪心 + 重调权重做不了这个，只有"一个活着的目标"能做。
//
// ★ 当前阶段是**纯观察**：只算 + 只打日志。不改任何游戏状态，不被任何 action 读取。
//   第一步的唯一目的，是看那几行 `理由` 是不是人话 —— 是，再让 action 读它；不是，改规则。
//
// 规则（4 步，全在这儿，没有随机 / 没有搜索 / 没有训练）：
//   ① 有没有城被压（别的阵营在那格的影响力 > 我方）？
//        有 → 敌手 = 压我最狠那方，阶段 = 巩固，目标 = 我自己那座城
//   ② 没有 → 对每个存活阵营 G 算"边界带"（i 格上 我方影响力>0 且 G 影响力>0）：
//          M = 我方在带内影响力合计，T = G 在带内合计
//          分(G) = (M/T) × 1/(1 + 两国最近城距离)      取分最高者为敌手
//   ③ M/T ≥ K → 阶段 = 推进；否则 阶段 = 集结        （K = UEnemyAISubsystem::CampaignPushRatio）
//   ④ 目标 = 敌手的城当中，"价值 × 1/(1+守军)" 最高的那座
//
// 开销：② 的边界带要扫一遍场（每候选阵营）。8 个候选 × 7651 格 ≈ 6 万次数组读 ≈ 0.1ms。
//       而且与影响力场挂在**同一个评估回合**上（战役必须读刚建好的场，顺序不能反）。

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"     // FHexCoord / EHexFaction
#include "EnemyAIInfluence.h"   // FEnemyAIInfluenceField

class UEnemyAISubsystem;

// 战役阶段。
//   集结 Gather      ：往目标方向调兵，**不主动开战**（这几回合的每一步当下都是负分）
//   推进 Push        ：全力打目标
//   巩固 Consolidate ：回防 / 守住刚拿下的
// 注意：这不是 UENUM —— 它目前只给 C++ 用，不给蓝图，本文件也就不需要 .generated.h。
enum class EEnemyAIStage : uint8
{
	Gather = 0,
	Push,
	Consolidate,
};

// 一个阵营的当前战役（跨回合保留；状态住在 UEnemyAISubsystem 上）。
struct FEnemyAICampaign
{
	EHexFaction   Enemy = EHexFaction::None;          // 打谁（None = 无对手 / 没定）
	FHexCoord     Objective;                          // 打哪
	EEnemyAIStage Stage = EEnemyAIStage::Gather;
	int32         StartTurn = 0;                      // 本战役起始回合（以后做"超时重评"用）
	float         Ratio = 0.f;                        // 边界带 M/T（推进 / 集结的判据）
	FString       Reason;                             // 那一行"理由"（纯日志，也是可读性的全部）
};

namespace EnemyAICampaign
{
	// 重算所有阵营的战役。只读世界 + 读影响力快照，无副作用。
	void Rebuild(const UEnemyAISubsystem* Owner,
	             const FEnemyAIInfluenceField& Field,
	             TMap<EHexFaction, FEnemyAICampaign>& Out);

	// 一行日志：`[EnemyAI] 战役 T40 阵营8：敌手=F7 阶段=集结 目标=(12,-3) ｜ 理由...`
	FString FormatOne(int32 Turn, EHexFaction Self, const FEnemyAICampaign& Campaign);
}
