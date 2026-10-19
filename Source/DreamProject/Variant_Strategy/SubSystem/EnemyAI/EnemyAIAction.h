// EnemyAIAction.h - 敌方 AI 行为单元：Score/Execute 无参（问 Owner）；加新行为 = 新建子类挂进 Actions

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"   // EHexFaction
#include "HexCity.h"          // AHexCity*（前向）+ EBuildingType
#include "EnemyAIAction.generated.h"

class AHexSoldier;
class UEnemyAISubsystem;
class UHexMapSubsystem;
class UBuildingSubsystem;
class UDiplomacySubsystem;

// 敌方 AI 日志分类（定义见 EnemyAIAction.cpp，其它 cpp 经本头使用）
DECLARE_LOG_CATEGORY_EXTERN(LogEnemyAI, Log, All);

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

UCLASS(Abstract, Blueprintable)
class UEnemyAIAction : public UObject
{
	GENERATED_BODY()

public:
	// 只读评估：这回合该不该做、多值得（不碰世界、不改账本）。返回 <=0 表示不可行/不值得。
	// 无参：世界 / 参数 / 剩余书一律问 Owner（见下）。
	virtual float Score() const { return 0.f; }

	// 执行：直接调领域 API 改世界，把"我做过了"记进自己的本回合盒子（见 ResetTurnState）。
	// 成功返回 true（一般已消耗书），失败返回 false（总指挥循环会把它标 exhausted）。
	virtual bool Execute() { return false; }

	// 本回合内若 Execute 返回 false，总指挥循环把它置 true，之后不再选。
	bool bExhausted = false;

	// 本 action 的拥有者（子系统，建/绑定时填一次）；Score/Execute 要的一切都问它
	UPROPERTY()
	UEnemyAISubsystem* Owner = nullptr;

	// 本回合盒子：子系统每阵营开跑前清一次（加新行为只加自己的盒子，共享结构不动）
	virtual void ResetTurnState() {}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	FName Id;
};
