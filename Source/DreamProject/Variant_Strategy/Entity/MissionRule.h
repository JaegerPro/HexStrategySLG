// MissionRule.h - 任务类型的行为规则：一个任务一个文件，里面回答这个任务的全部问题。
//
// 一个任务要回答的问题（每一问的实现都在 MissionRule_<类型>.cpp 里）：
//   ① 目标还算有效吗       ValidateTarget
//   ② 回放要反查实体吗     HasEntityTarget
//   ③ 该去哪（执行位置）   ResolveGoal      ← 落点的唯一家
//   ④ 本小回合该干嘛       Readiness
//   ⑤ 到站干什么           Execute          ← ★唯一允许写世界的钩子（2026-09-20 从蓝图收回）
//
// 公共派生放基类（只有一份，绝不复制进各类型）：IsAtDestination = "我站在 ResolveGoal 给的格上了吗"。
// 它不按类型分支 —— 类型差异已经被 ResolveGoal 吸收了，所以它属于公共处。
//
// ★契约：①②③④ **只读** —— 不改世界、不改状态（它们要问世界什么，都从 FMissionContext 里拿）。
//   ⑤ Execute 是唯一的写口：它替调用方（士兵）动手，且只由 AHexSoldier::RunMissionStep 在
//   "Ready 且已站在执行位置上"时调用一次。除此之外任何地方都不得拿规则去改世界。
#pragma once

#include "CoreMinimal.h"
#include "HexSoldier.h"   // FHexMission / EHexMissionType / EMissionTargetState / EHexActReadiness

// 只读快照：调用方（士兵）在提问之前把自己的现状拍好，整轮传下来。
// World 只是备着 —— 规则按需自己去取子系统，只有真正用到的分支才付这份开销（保持原来的惰性）。
struct FMissionContext
{
    explicit FMissionContext(const FHexMission& InMission) : Mission(InMission) {}

    const FHexMission& Mission;

    FHexCoord       SelfCoord;                                // 我当前所在格
    EHexFaction     SelfFaction = EHexFaction::Neutral;       // 我的阵营（判"目标是否敌对"用）
    int32           AttackRange = 1;                          // 我的射程（Attack 就位半径）
    EHexContentType MoverEntityType = EHexContentType::None;  // 我的兵种（Construct 取建造范围用）
    bool            bPathNotEmpty = false;                    // 路还没走完
    bool            bTargetInRange = false;                   // 目标在射程内

    UWorld* World = nullptr;
};

// 规则无状态 ⇒ 静态实例即可，不需要 UObject（也不必进蓝图 / 存档）。
class FMissionRule
{
public:
    virtual ~FMissionRule() = default;

    // ① 目标还算不算有效。调用方已完成"实体存活且在场"的通用检查，这里只判阵营是否符合本类型的预期。
    virtual EMissionTargetState ValidateTarget(bool bHostile) const { return EMissionTargetState::Valid; }

    // ② 本类型的目标是否是"实体"（回放要按坐标反查它）。坐标型（MoveTo / Construct）为 false。
    virtual bool HasEntityTarget() const { return false; }

    // ③ 该去哪：本类型的"执行位置"。返回 false = 无可达落点（原 BlockedAbort 语义）。
    //    默认 = 坐标型（MoveTo 那一类）：目标格空着就进去，被占即取消。
    virtual bool ResolveGoal(const FMissionContext& C, FHexCoord& OutGoal) const;

    // ④ 本小回合该干嘛。默认 = 坐标型：先走到执行位置才算 Ready（Attack 覆写）。
    virtual EHexActReadiness Readiness(const FMissionContext& C) const;

    // ⑤ 到站"做什么"：本类型的执行动作。默认 = 什么都不做（MoveTo / Idle / 未登记的类型）。
    //    为什么放在这里而不是士兵里（那里原来是一串按 Type 分派的 if/switch）：这就是"一个任务
    //    一个文件"的最后一问 —— 加新任务时只加一个文件 + 登记表一行，编排那边一行都不动。
    virtual void Execute(AHexSoldier& Self) const {}

    // 公共派生 —— 只有这一份："我站在执行位置上了吗"。
    bool IsAtDestination(const FMissionContext& C) const
    {
        FHexCoord Goal;
        return ResolveGoal(C, Goal) && C.SelfCoord == Goal;
    }

protected:
    // —— 共用机械：只服务规则，不对外暴露 ——

    // 任务的目标格：有实体目标就取实体所在格，否则取记录下来的格子。
    static FHexCoord DestinationCoord(const FMissionContext& C);

    // 取不到地图子系统时统一兜底：保守按"可进"处理，落点取目标格。
    // 返回 true = 已裁决完毕（各类型的 ResolveGoal 第一句调它）。
    static bool MapMissingFallback(const FMissionContext& C, FHexCoord& OutGoal);

    // 在以 Center 为心、半径 Range 内挑"离我最近、且空闲（或就是我当前格）"的一格就位。
    // 找不到返回 false（= 原 BlockedAbort）。中心格本身不可站。
    static bool FindStandoff(const FMissionContext& C, const FHexCoord& Center, int32 Range, FHexCoord& OutGoal);
};

// 查规则。**永不返回空**：未登记的类型走默认规则。
const FMissionRule& GetMissionRule(EHexMissionType Type);
