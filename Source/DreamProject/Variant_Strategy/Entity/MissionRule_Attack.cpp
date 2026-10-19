// 迎敌（Attack）：目标必须仍是敌对；目标按坐标反查实体；
//   就位 = "以敌格为心、射程内最近的空闲格"（兵一进射程就停火）。
//   该干嘛 = 先走完路 → 再看射程（不在射程 = 距离不够，需重新接敌）。
#include "MissionRule.h"

#include "HexMapSubsystem.h"

namespace
{
    class FRule_Attack : public FMissionRule
    {
    public:
        bool HasEntityTarget() const override { return true; }

        // 预期敌对：目标已变友军 / 中立 → 失效（中立算敌，由调用方按外交判定传入 bHostile）。
        EMissionTargetState ValidateTarget(bool bHostile) const override
        {
            return bHostile ? EMissionTargetState::Valid : EMissionTargetState::FactionConflicts;
        }

        bool ResolveGoal(const FMissionContext& C, FHexCoord& OutGoal) const override
        {
            if (MapMissingFallback(C, OutGoal)) return true;

            const FHexCoord DestCoord = DestinationCoord(C);
            UHexMapSubsystem* MapSys = C.World->GetSubsystem<UHexMapSubsystem>();
            AHexEntity* Dest = MapSys->GetEntityAt(DestCoord);
            if (!Dest)
            {
                OutGoal = DestCoord;   // 目标格空了：按可进处理
                return true;
            }
            if (Dest->Info.OwnerFaction == C.SelfFaction)
            {
                return false;          // 目标已变友军：不接敌（取消本次移动）
            }
            // 就位半径取射程（含远程）：中转终点即射程边缘，一进射程就停火。
            return FindStandoff(C, DestCoord, FMath::Max(1, C.AttackRange), OutGoal);
        }

        EHexActReadiness Readiness(const FMissionContext& C) const override
        {
            // 先走完规划路径（迎敌途中、路径未空一律 Moving），到站且进射程才开火。
            if (C.bPathNotEmpty) return EHexActReadiness::Moving;
            return C.bTargetInRange ? EHexActReadiness::Ready : EHexActReadiness::OutOfRange;
        }

        // ⑤ 到站执行：打**本任务记的那个目标**（目标可能已经移动 ⇒ 用实体指针现取，不存坐标）。
        // ★契约：别改成"打射程内最近的敌兵" —— 那是"行军遇敌处置(orderMode=Engage)"的判据，
        //   住在 AHexSoldier::RunMissionStep ⑤。两者曾被合并过，实测后果：一支弱兵会去打旁边另一个
        //   邻居而被反杀（golden 从 T19/S4 起分叉）。
        void Execute(AHexSoldier& Self) const override
        {
            Self.AttackMissionTarget();
        }
    };

    FRule_Attack GRuleAttack;
}

const FMissionRule& GetMissionRule_Attack() { return GRuleAttack; }
