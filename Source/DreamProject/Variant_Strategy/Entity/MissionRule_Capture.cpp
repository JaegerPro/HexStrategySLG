// 占领（Capture）：目标必须是敌对结构；目标按坐标反查实体；
//   就位 = 结构外空闲邻格（攻城时兵停结构边、不踏入中心格）。
// 说明：此刻它与 Attack 的"目标有效性"判据相同（将来会分道），但"该去哪"不同（邻格 vs 射程内），
//   所以各自成文件 —— 这是本类型的"家"，改 Capture 的规则只改这里。
#include "MissionRule.h"

#include "HexMapSubsystem.h"
#include "HexCity.h"        // Cast<AHexCity>（本类型的到站目标是城池）
#include "ArmySubsystem.h"  // ResolveSiege（攻城的结算收口）

namespace
{
    class FRule_Capture : public FMissionRule
    {
    public:
        bool HasEntityTarget() const override { return true; }

        // 预期敌对：目标易主归我 / 变中立 → 失效。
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
                OutGoal = DestCoord;   // 保险：理论上 Capture 必有目标实体
                return true;
            }
            // 就位半径 = 自身射程（近战 1 = 邻格；远程到射程边缘即可）——结算层 ResolveSiege 本就只要求
            // IsInAttackRange(City)，就位写死 1 会把远程逼进邻格、挤死后续部队（2026-10-16 实测）。
            return FindStandoff(C, DestCoord, FMath::Max(1, C.AttackRange), OutGoal);
        }

        // ⑤ 到站执行：城已破（守军或城防任一归零）→ 直接易主入驻，**不播攻击动画**；
        //    否则攻城：发起一次攻击（表现），扣血那一半（削城防 + 守军反击）目前在蓝图 OnAttack 事件里。
        //    ★契约：破城那支不要顺手加 ExecuteAttack —— 旧行为里"易主"这一刻没有 PlayAttack，
        //      加了会让它在 OnAttack 里再被削一次城防（实测：一次到站结算两遍）。
        void Execute(AHexSoldier& Self) const override
        {
            AHexCity* City = Cast<AHexCity>(Self.CurrentMission.GetLiveTargetEntity());
            if (!City) return;   // 非城池目标：不臆造动作（Capture 理论上必有城池目标实体）

            if (City->CanBeCaptured())
            {
                City->CaptureCity(&Self);   // 破城：易主 + 攻城方兵力并入守军
                return;
            }
            // 攻城：先表现（朝向 + 动画），再结算。结算原先由蓝图 OnAttack 事件做（2026-09-20 已断开），
            // ★契约：所以这里必须自己调 ResolveSiege —— 删了就是"攻城不再扣城防"。
            Self.ExecuteAttack(City);
            if (UArmySubsystem* Army = Self.GetWorld() ? Self.GetWorld()->GetSubsystem<UArmySubsystem>() : nullptr)
            {
                Army->ResolveSiege(&Self, City);
            }
        }
    };

    FRule_Capture GRuleCapture;
}

const FMissionRule& GetMissionRule_Capture() { return GRuleCapture; }
