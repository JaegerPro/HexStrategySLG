#include "MissionRule.h"

#include "HexMapSubsystem.h"   // GetEntityAt / IsCellFree
#include "HexMathLibrary.h"    // GetTilesInRange / HexDistance
#include "HexEntity.h"         // AHexEntity::GetHexCoord / Info

// 各类型的规则实例定义在各自的 .cpp（MissionRule_*.cpp）。
const FMissionRule& GetMissionRule_Attack();
const FMissionRule& GetMissionRule_Capture();
const FMissionRule& GetMissionRule_Construct();
const FMissionRule& GetMissionRule_EnterCity();

namespace
{
    // 默认规则 = 坐标型任务的通用行为（MoveTo，以及任何没登记的类型）。
    const FMissionRule& DefaultRule()
    {
        static FMissionRule R;
        return R;
    }

    // —— 登记表：加一个新任务类型 = 在这里加一行（其余文件一行不动）——
    // 这是本机制里唯一剩下的一处 switch，它是"目录"不是"逻辑"：每行只说"这个类型去哪找规则"。
    const FMissionRule& Lookup(EHexMissionType Type)
    {
        switch (Type)
        {
        case EHexMissionType::Attack:    return GetMissionRule_Attack();
        case EHexMissionType::Capture:   return GetMissionRule_Capture();
        case EHexMissionType::Construct: return GetMissionRule_Construct();
        case EHexMissionType::EnterCity: return GetMissionRule_EnterCity();
        default:                         return DefaultRule();   // MoveTo / Idle / 未登记
        }
    }
}

const FMissionRule& GetMissionRule(EHexMissionType Type)
{
    return Lookup(Type);
}

FHexCoord FMissionRule::DestinationCoord(const FMissionContext& C)
{
    // 走 GetLiveTargetEntity（身份判据的唯一出口）：目标被池复用成别人时视同没有实体目标。
    if (AHexEntity* Live = C.Mission.GetLiveTargetEntity()) return Live->GetHexCoord();
    return C.Mission.TargetCoord;
}

bool FMissionRule::MapMissingFallback(const FMissionContext& C, FHexCoord& OutGoal)
{
    if (C.World && C.World->GetSubsystem<UHexMapSubsystem>())
    {
        return false;   // 地图在 → 继续正常裁决
    }
    // 取不到地图子系统：保守按可进处理，落点取目标格（与原实现一致）。
    OutGoal = DestinationCoord(C);
    return true;
}

bool FMissionRule::FindStandoff(const FMissionContext& C, const FHexCoord& Center, int32 Range, FHexCoord& OutGoal)
{
    UHexMapSubsystem* MapSys = C.World ? C.World->GetSubsystem<UHexMapSubsystem>() : nullptr;
    if (!MapSys)
    {
        OutGoal = DestinationCoord(C);
        return true;
    }

    const FHexCoord Cur = C.SelfCoord;
    FHexCoord Best;
    float BestDist = TNumericLimits<float>::Max();
    bool bFound = false;

    for (const FHexCoord& Cand : UHexMathLibrary::GetTilesInRange(Center, Range))
    {
        if (Cand == Center) continue;   // 中心本身不可站
        const bool bIsCur = (Cand == Cur);
        const AHexEntity* Occ = MapSys->GetEntityAt(Cand);
        if (bIsCur || (MapSys->IsCellFree(Cand) && !Occ))
        {
            const float D = static_cast<float>(UHexMathLibrary::HexDistance(Cur, Cand));
            if (D < BestDist) { BestDist = D; Best = Cand; bFound = true; }
        }
    }

    if (!bFound)
    {
        // 圈内没有空位可站（被围死）：远处照常朝目标逼近（到跟前再等），已在圈内则原地等待。
        // 为什么不能返回 false：那会让 GetStandGoal 失败 → 末段不补 → 计划路径为空 → 原地卡死。
        OutGoal = (UHexMathLibrary::HexDistance(Cur, Center) <= Range) ? Cur : Center;
        return true;
    }
    OutGoal = Best;
    return true;
}

// —— 默认（坐标型，MoveTo 那一类）——
// 该去哪：目标格空着就进去；被别人占即取消。
bool FMissionRule::ResolveGoal(const FMissionContext& C, FHexCoord& OutGoal) const
{
    if (MapMissingFallback(C, OutGoal)) return true;

    const FHexCoord DestCoord = DestinationCoord(C);

    // ★ 先判"我已经站在落点上了"——这种情况必须直接成立。
    // 为什么（已实测的卡死 bug）：单位每进入一格都会把自己登记在脚下那格的占用表里
    // （AdvanceMove → UpdateEntityCell），所以一旦到站，GetEntityAt(DestCoord) 返回的
    // "占用者"就是它【自己】。原写法把它当成"落点被占"而返回 false，连锁后果是：
    //   · GetStandGoal 失败 → RebuildPathThrough 不补末段（并刷"取执行位置失败"警告）
    //   · IsAtDestination 恒 false → Readiness 恒 = NoPath → 单位原地卡死，每小回合重试无果
    // 实测（Saved/Logs/DreamProject.log 2026-09-20 09:24 那次运行）：BP_Army_C_0 在 T1 按
    // MoveTo(-2,1) 走到 (-2,1) 后，T1/S3 与 T1/S4 两份 Replay 指纹【完全相同】(hash=E6CFECFA)，
    // 且每小回合各刷两条本函数的警告 —— 就是这一句造成的。
    // 对照：FindStandoff 里那句 `bIsCur || (MapSys->IsCellFree(Cand) && !Occ)` 早就在放行
    // "我自己站的格"，本函数原先漏了同一条豁免。这里只补对自己；【别人】占着落点照旧取消，
    // "被占即取消"的原语义不变。
    if (DestCoord == C.SelfCoord)
    {
        OutGoal = DestCoord;
        return true;
    }

    UHexMapSubsystem* MapSys = C.World->GetSubsystem<UHexMapSubsystem>();
    if (MapSys->GetEntityAt(DestCoord))
    {
        // 落点被占：远处照常走到落点（占用是"到跟前才管"的事，不该半路取消整条路）；
        // 已紧邻 → 原地等待（落点不变，占用者一走即恢复成"走进去"）。
        // 为什么不能返回 false：那会让末段不补、计划路径为空 → Readiness 恒 NoPath → 原地卡死刷屏。
        OutGoal = (UHexMathLibrary::HexDistance(C.SelfCoord, DestCoord) <= 1) ? C.SelfCoord : DestCoord;
        return true;
    }
    OutGoal = DestCoord;
    return true;
}

// 该干嘛：先走到执行位置；到了才 Ready。
EHexActReadiness FMissionRule::Readiness(const FMissionContext& C) const
{
    if (C.bPathNotEmpty) return EHexActReadiness::Moving;
    if (!IsAtDestination(C)) return EHexActReadiness::NoPath;
    return EHexActReadiness::Ready;
}
