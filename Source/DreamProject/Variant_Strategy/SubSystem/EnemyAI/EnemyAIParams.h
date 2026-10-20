// EnemyAIParams.h - AI 的"旋钮"集中放这里（性格 + 决策期共享参数）。
//
// 为什么单独一个文件：这些字段原来和 Action 基类挤在 EnemyAIAction.h 里，
// 加一个旋钮就要翻一整个头文件。拆开后：**看行为去 Action 文件，调数值来这个文件**。
// 字段保持扁平（不加子结构），因为 ini 的键名就是字段名 —— 嵌套会改键名，配置要跟着改。

#pragma once

#include "CoreMinimal.h"
#include "EnemyAIParams.generated.h"

// 阵营个性：各阵营的评估权重(W_*)与底层倾向（激进/保守/扩张/经济）不同；留空按 枚举值+种子 派生
USTRUCT(BlueprintType)
struct FEnemyAIPersonality
{
	GENERATED_BODY()

	// 进攻（攻城 / 攻军 / 宣战）权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float W_Attack = 1.f;

	// 发展（建造 / 征兵）权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float W_Develop = 1.f;

	// 支援 / 防守 权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float W_Defend = 1.f;

	// 外交（结盟）权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float W_Diplomacy = 1.f;

	// 激进度：阈值更低、打击/补给半径更大、敢压上更多兵
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float Aggression = 0.5f;

	// 保守度：留守底线更高、防守半径更大
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float Defensiveness = 0.5f;

	// 扩张欲：发展封顶更高
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float Expansionism = 0.5f;

	// 经济取向 0~1：平衡时 >=0.5 偏主建筑(产金)，<0.5 偏农场
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float EconomyBias = 0.5f;
};

// 决策期共享参数表：多处方读的旋钮住这里（独占的放那个 action 身上）；唯一实例 = BaseParams
USTRUCT(BlueprintType)
struct FEnemyAIParams
{
	GENERATED_BODY()

	// 目标城距离限制：0 = 不设限（默认）；>0 = 只打兵站半径内的城（旧行为，对照用）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 SupplyRange = 0;

	// 选目标城：每远 1 格折算成多少"等价守军"（近+弱的综合分，见 EnemyAIQueries.cpp）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 TargetDistanceWeight = 100;

	// 攻城前清场半径（CaptureCity / Reinforce 共用 → 属共用，留这里）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 EngageRange = 3;

	// 出兵阈值；>0 固定值，=0 自适应
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 AttackLine = 0;

	// 自适应阈值：留家比例
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float ReserveFraction = 0.6f;

	// 自适应阈值下限
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 MinReserve = 1500;

	// 是否打中立城
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	bool bAttackNeutral = true;

	// 支援/发展共用：我方城池周围多远内出现敌兵即视为受威胁
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 DefendRange = 4;

	// 满编压线城出击时留守的底线比例(占阈值)，避免空城
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float DefenseReserveFraction = 0.5f;

	// 单次出击最少兵力，过小不出击(无意义且削弱防御)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 MinLaunchForce = 30;

	// 紧急回防时留守底线比例(占阈值)：老家被围宁可少留，优先增援
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float EmergencyReserveFraction = 0.25f;

	// 紧急回防也绝不抽空：单城至少留这么多兵
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 EmergencyMinKeep = 10;

	// 从军率上限（在役兵 ≤ 总人力×此值）；0 = 关闭该约束
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MaxConscriptionRatio = 0.3f;

	// 打下一座城大致需要多少倍守军的兵力（方向表判"够不够打"用）。真实结算见 ResolveSiege，这只是量级。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI", meta = (ClampMin = "1.0"))
	float SiegeAdvantageRatio = 1.5f;

	// 出击部队里远程兵的占比目标：0 = 全近战（原行为）；1 = 全远程；0.4 = 混编阵型。
	// 为什么是"占比"而不是"指定兵种"：一支军队只能是一个兵种（IssueUnit 一次 spawn 一个类），
	// 混编只能跨部队 —— 按"现有部队里远程占比低于目标就补远程"来配，天然形成近战在前、远程在后的阵型。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float RangedRatio = 0.4f;
};
