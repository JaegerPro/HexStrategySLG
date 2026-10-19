// EnemyAIDirection.h - 方向压力表：多条规则各自投票，得票最高的"枢纽城 + 目标城"就是本回合的进攻方向。
//
// 为什么有它：
//   每回合从零挑"最弱的城"，兵就会东一榔头西一棒子；地图上只看到散点，看不出"谁朝我来了"。
//   方向表把"往哪使劲"变成一个**有有效期**的决定（默认 4 回合），期间所有出征都服务它——
//   于是玩家看到的是"一股兵朝一个方向"，而不是每座城各打各的。
//
// 规则（各自只投一票，互不知道对方；票数可追溯是"可读性"的全部来源）：
//   ① 受压   ：枢纽城被敌人影响力压过 → 战斗就在这里（票 = 敌/我 比）
//   ② 机会   ：这个方向上有"值钱且守军少"的敌城（票 = 价值/(1+守军)/(1+距离)）
//   ③ 求援   ：盟友的城在附近被压 → 顺手帮一把（权重小，纯加分）
//   ④ 缺兵   ：可投入兵力 < 打下目标所需 → 负票（别送死，先攒）
//   ⑤ 性格   ：Aggression 放大 ①②，保守阵营更看 ①、扩张阵营更看 ②
//
// 输出仍然只有三样：往哪座城（Target）、从哪出兵（Hub）、值不值（Pressure）。

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"     // EHexFaction
#include "HexCity.h"            // AHexCity（TWeakObjectPtr 需要完整类型）
#include "EnemyAIInfluence.h"   // FEnemyAIInfluenceField

class UEnemyAISubsystem;

// 一个阵营当前的进攻方向（跨回合保留）。
struct FEnemyAIDirection
{
	TWeakObjectPtr<AHexCity> Hub;      // 方向锚点：我方枢纽城（兵从这里出去）
	TWeakObjectPtr<AHexCity> Target;   // 这个方向要打的敌城

	float Pressure = 0.f;              // 总票数（结算只看它）
	float Threat = 0.f;                // ① 受压票
	float Opportunity = 0.f;           // ② 机会票
	float AllyCall = 0.f;              // ③ 求援票
	float Shortage = 0.f;              // ④ 缺兵票（<=0）

	int32 LockedUntilTurn = 0;         // 有效期：到期前不换方向（目标失效除外）
	FString Reason;                    // 一行"为什么是这个方向"（日志）
};

namespace EnemyAIDirection
{
	// 重算所有阵营的方向；锁定期内保留旧方向（目标失效/超时才重算）。只读世界，无副作用。
	void Rebuild(const UEnemyAISubsystem* Owner, const FEnemyAIInfluenceField& Field,
	             TMap<EHexFaction, FEnemyAIDirection>& InOut, int32 Turn);

	// 一行日志：`[EnemyAI] 方向 T40 阵营8：枢纽=城A 目标=城B 票=3.2（压2.0 机1.1 援0.0 缺-0.4）`
	FString FormatOne(int32 Turn, EHexFaction Self, const FEnemyAIDirection& D);

	// 打下目标城所需兵力（粗估：守军 × 系数；系数住在参数表里，可调）。
	int32 RequiredTroops(const UEnemyAISubsystem* Owner, const AHexCity* Target);
}
