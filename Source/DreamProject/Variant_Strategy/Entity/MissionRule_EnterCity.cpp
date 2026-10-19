// 进军进城（EnterCity）：目标必须是友方城池；目标按坐标反查实体；
//   就位 = 城外空闲邻格（兵停城门外、逻辑坐标正常落位，不因城本格被占而判等失败）。
//   并入与销毁由 ArmySubsystem::ResolveEnterCity 在 Ready 分支收口（非友军城会拒绝并 ClearMission）。
#include "MissionRule.h"

#include "HexMapSubsystem.h"
#include "HexCity.h"        // Cast<AHexCity>
#include "ArmySubsystem.h"  // ResolveEnterCity（并入结算的唯一收口）

namespace
{
    class FRule_EnterCity : public FMissionRule
    {
    public:
        bool HasEntityTarget() const override { return true; }

        // 预期友方：目标被敌占 → 失效（不再往里并兵）。
        EMissionTargetState ValidateTarget(bool bHostile) const override
        {
            return bHostile ? EMissionTargetState::FactionConflicts : EMissionTargetState::Valid;
        }

        bool ResolveGoal(const FMissionContext& C, FHexCoord& OutGoal) const override
        {
            if (MapMissingFallback(C, OutGoal)) return true;

            const FHexCoord DestCoord = DestinationCoord(C);
            UHexMapSubsystem* MapSys = C.World->GetSubsystem<UHexMapSubsystem>();
            AHexEntity* Dest = MapSys->GetEntityAt(DestCoord);
            if (Dest && Cast<AHexCity>(Dest))
            {
                return FindStandoff(C, DestCoord, 1, OutGoal);   // 城外空闲邻格
            }
            // 终点没有城（城被摧毁移出 / 误下命令到空地）→ 取消；结算时 ResolveEnterCity 再裁决。
            return false;
        }

        // ⑤ 到站执行：并入己城。目标校验（非友军城 / 城已陷落 → 拒绝并 ClearMission）、
        //    兵力并入与单位销毁，全部收口在 ArmySubsystem::ResolveEnterCity。
        void Execute(AHexSoldier& Self) const override
        {
            AHexCity* City = Cast<AHexCity>(Self.CurrentMission.GetLiveTargetEntity());
            if (!City) return;

            if (UArmySubsystem* Army = Self.GetWorld() ? Self.GetWorld()->GetSubsystem<UArmySubsystem>() : nullptr)
            {
                Army->ResolveEnterCity(&Self, City);
            }
        }
    };

    FRule_EnterCity GRuleEnterCity;
}

const FMissionRule& GetMissionRule_EnterCity() { return GRuleEnterCity; }
