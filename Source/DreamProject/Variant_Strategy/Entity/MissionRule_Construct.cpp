// 建造（Construct）：建造格必须保持空闲（房子要盖在那一格），兵绝不踏入；
//   改为在以建造格为心、半径取建造者 BuildRange 内就位"最近空闲格"。
//   建造格被占 → 命令前提破坏，取消。
#include "MissionRule.h"

#include "HexMapSubsystem.h"
#include "BuildingSubsystem.h"   // GetBuildRangeFor（与 DoAction 的范围校验同源）

namespace
{
    class FRule_Construct : public FMissionRule
    {
    public:
        bool ResolveGoal(const FMissionContext& C, FHexCoord& OutGoal) const override
        {
            if (MapMissingFallback(C, OutGoal)) return true;

            const FHexCoord DestCoord = DestinationCoord(C);
            UHexMapSubsystem* MapSys = C.World->GetSubsystem<UHexMapSubsystem>();
            if (MapSys->GetEntityAt(DestCoord)) return false;   // 建造格被占 → 取消

            // 就位半径与 BuildingSubsystem 的建造范围同源，保证站定后仍能盖到目标格。
            int32 Range = 2;   // 取不到建造子系统时的回退默认
            if (UBuildingSubsystem* BuildSys = C.World->GetSubsystem<UBuildingSubsystem>())
            {
                Range = BuildSys->GetBuildRangeFor(C.MoverEntityType);
            }
            return FindStandoff(C, DestCoord, FMath::Max(1, Range), OutGoal);   // 至少邻格
        }

        // ⑤ 到站执行：在目标格造出该建筑。建造动作收口在建造子系统（扣费 → spawn → 回填进度）。
        //    归属城传 nullptr：军队造的是**无主建筑**（进度由建筑自己订阅回合推进）。
        //    落点空闲由 ③ ResolveGoal 保证（被占即取消），所以走到这里应当能建；
        //    真失败（造价不足等）ExecuteBuild 会返回空且不扣账，这里不额外处理。
        void Execute(AHexSoldier& Self) const override
        {
            UBuildingSubsystem* BuildSys = Self.GetWorld() ? Self.GetWorld()->GetSubsystem<UBuildingSubsystem>() : nullptr;
            if (!BuildSys) return;

            BuildSys->ExecuteBuild(Self.CurrentMission.BuildType,
                                   Self.GetMissionDestinationCoord(),   // 建造格：Construct 无实体目标，即 TargetCoord
                                   &Self,
                                   nullptr);
        }
    };

    FRule_Construct GRuleConstruct;
}

const FMissionRule& GetMissionRule_Construct() { return GRuleConstruct; }
