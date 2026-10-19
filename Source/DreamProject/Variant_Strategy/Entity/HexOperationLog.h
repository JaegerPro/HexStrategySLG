// HexOperationLog.h - 操作谱（玩家 / AI 的"操作"记录，纯 debug）
//
// ★ 它就是一个 log —— 不建子系统、不存内存、不参与逻辑与表现。
//   每条操作直接 UE_LOG 打进日志文件（自带 T/S 时间戳），grep "操作谱" 就能捞出来。
//   为什么不建子系统：操作谱只用于 debug，日志文件本身就是"记录"；
//   再搞一个内存数组，就得跟着管生命周期、回合清空、dump 时机 —— 全是白搭的复杂度。
//
// 与「军队行动谱」(UHexActionLogSubsystem) 的分工 —— 两本谱各管一层：
//   军队行动谱：单位【已执行的动作】(Move/Attack/Damaged/Died/...)，供【表现层读取并驱动播放】。
//               它需要内存结构，因为表现层要按 Actor 筛、按时间顺序取来播。
//   操作谱    ：玩家/AI 【下达的操作与决定】(出兵/下令/建造/征兵/AI决策/过回合/易主)。
//               只给人看，所以打完即走，不占任何内存。
//
// 埋点原则：只在【唯一收口函数】里埋，不在调用方到处埋。
//   ① 收口处玩家和 AI 都会经过（例如 IssueUnit / SetMission），埋一处两边都覆盖，不会漏；
//   ② 纯 C++ 收口，不需要改蓝图。
// 已知盲区：玩家"点了一下"在 C++ 里看不到（输入分发全在蓝图）。
//   所以这里记的是"某个操作被发起了"；来源（玩家/AI）由操作主体的阵营判断。

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"   // EHexFaction

class AHexEntity;

namespace HexOperationLog
{
	// 记一条操作：阵营 + 操作名 + 细节。
	// 驱动链自动从军队行动谱取 —— 这是操作谱最有价值的一栏，直接回答"这一步是谁驱动的"：
	//   "EnemyAI:UEnemyAIActionCaptureCity_0" / "蓝图:OnTacticalStepEvent" / "-"
	// WorldContext 传任意有 World 的对象（一般传 this）。
	void Record(const UObject* WorldContext, EHexFaction Faction, const FString& Operation, const FString& Detail);

	// 同上，阵营自动从实体取（Actor 为空则记 None）。
	void RecordFrom(const UObject* WorldContext, const AHexEntity* Actor, const FString& Operation, const FString& Detail);
}
