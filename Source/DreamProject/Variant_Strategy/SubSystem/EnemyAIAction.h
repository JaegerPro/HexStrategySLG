// EnemyAIAction.h - 敌方 AI 的可扩展行为单元（效用评分行动 / Ability 形态）
//
// 设计（经与用户对齐）：
//   - UEnemyAISubsystem = 总指挥：只管定预算(书)、按回合计、循环挑最高分执行。不写任何行为逻辑。
//   - UEnemyAIAction    = 能力(Ability)：自己管"该不该做(Score)"和"怎么做(Execute)"。
//   - FEnemyAITurn      = 本回合的决策情境，一次性建好、整轮传递：
//        World/Cfg 只读（Score 只读评估）；Ledger 由 Execute 写入（协调各 action 不重复动作）。
//   - 共享查询/原子操作放在 EnemyAI 命名空间（free function），不挂进任何 struct，也不回子系统。
//
// 加新行为 = 新建一个 UEnemyAIAction 子类（Score 里读 T 算分、Execute 里调领域 API + 写 T.Ledger），
// 在蓝图 Actions 数组里加进去即可。总指挥(子系统)一行不动。

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"   // EHexFaction
#include "HexCity.h"          // AHexCity*（前向）+ EBuildingType
#include "EnemyAIAction.generated.h"

class AHexSoldier;
class UHexMapSubsystem;
class UBuildingSubsystem;
class UDiplomacySubsystem;

// 敌方 AI 日志分类（定义见 EnemyAIAction.cpp，其它 cpp 经本头使用）
DECLARE_LOG_CATEGORY_EXTERN(LogEnemyAI, Log, All);

// 阵营个性：让每个 AI 阵营有"不同的评估标准"和"不同的执行上下文"，而非共享同一套评分与参数。
//  · 评估权重(W_*)：该阵营多看重进攻/发展/防守/外交 → 同一局面下各阵营选不同 action。
//  · 底层倾向(Aggression/Defensiveness/Expansionism/EconomyBias)：调制感知半径、留守比例、
//    发展封顶、建筑取向等"看世界的方式"，即"不同上下文"。
// 默认按 阵营枚举值 + 本局随机种 派生（见 UEnemyAISubsystem::DeriveDefaultPersonality），
// 也可在 UEnemyAISubsystem.FactionPersonalities 里逐阵营覆盖。
USTRUCT(BlueprintType)
struct FEnemyAIPersonality
{
	GENERATED_BODY()

	// —— 评估标准：各行为对阵营的"吸引力"权重（不同阵营看重不同）——
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float W_Attack = 1.f;     // 进攻（攻城 / 攻军 / 宣战）权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float W_Develop = 1.f;    // 发展（建造 / 征兵）权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float W_Defend = 1.f;     // 支援 / 防守 权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float W_Diplomacy = 1.f;  // 外交（结盟）权重

	// —— 底层倾向：调制"执行上下文"（感知尺度 / 阈值 / 取向）——
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float Aggression = 0.5f;     // 激进度：阈值更低、打击/补给半径更大、敢压上更多兵
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float Defensiveness = 0.5f;  // 保守度：留守底线更高、防守半径更大
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float Expansionism = 0.5f;   // 扩张欲：发展封顶更高
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float EconomyBias = 0.5f;    // 经济取向 0~1：平衡时 >=0.5 偏主建筑(产金)，<0.5 偏农场
};

// 本回合的决策情境：整轮传递给各 action。Score 收 const&（只读），Execute 收 &（可读可写）。
struct FEnemyAITurn
{
	// 世界（只读查询入口）
	struct
	{
		UHexMapSubsystem*   Map = nullptr;
		UBuildingSubsystem* Build = nullptr;
		UDiplomacySubsystem* Dip = nullptr;     // 外交状态（结盟 / 宣战），由 BuildTurn 注入
		EHexFaction         SelfFaction = EHexFaction::Faction2;
		int32               PeakGarrison = 0;   // 本局见过的最高敌城守军（自适应阈值用，只读）
		int32               Turn = 0;           // 本回合序号（发展节奏错峰用）
		FEnemyAIPersonality Personality;        // 本阵营个性（评估权重+上下文倾向），由 BuildTurn 注入
		uint32              WorldSeed = 0;     // 本局随机种：建造选址去重用（确定性、可复现）
	} World;

	// 配置（从子系统 UPROPERTY 拷来的只读副本，action 不反向依赖子系统）
	struct
	{
		int32  SupplyRange = 8;
		int32  EngageRange = 3;
		int32  DevelopCap = 4;
		int32  AttackLine = 0;
		float  ReserveFraction = 0.6f;
		int32  MinReserve = 1500;
		bool   bAttackNeutral = true;
		EBuildingType DevelopBuildingType = EBuildingType::Market;
		int32  MaxDevelopBuildings = 2;
		int32  HuntRange = 5;      // 攻军：在我方城池周围多远内搜索敌兵猎杀
		int32  DefendRange = 4;    // 支援：我方城池周围多远内出现敌兵即视为受威胁
		float  DefenseReserveFraction = 0.5f; // 满编压线城出击时留守的底线比例(占阈值)，避免空城
		int32  MinLaunchForce = 30;          // 单次出击最少兵力，过小不出击(无意义且削弱防御)
		float  EmergencyReserveFraction = 0.25f; // 紧急回防时留守底线比例(占阈值)：老家被围宁可少留，优先增援
		int32  EmergencyMinKeep = 10;        // 紧急回防也绝不抽空：单城至少留这么多兵
	} Cfg;

	// 本回合进度（可变，由 Execute 写入以协调各 action 不重复动作）
	struct
	{
		int32 Books = 0;
		TSet<AHexCity*>    BuiltCities;
		TSet<AHexCity*>    LaunchedCities;
		TSet<AHexSoldier*> CommandedSoldiers;
		int32  DevelopCount = 0;
	} Ledger;
};

UCLASS(Abstract, Blueprintable)
class UEnemyAIAction : public UObject
{
	GENERATED_BODY()

public:
	// 只读评估：这回合该不该做、多值得（不碰世界、不改账本）。返回 <=0 表示不可行/不值得。
	virtual float Score(const FEnemyAITurn& T) const { return 0.f; }

	// 执行：直接调领域 API 改世界，把"我做过了"写进 T.Ledger。成功返回 true（已消耗书），失败返回 false。
	virtual bool Execute(FEnemyAITurn& T) { return false; }

	// 本回合内若 Execute 返回 false，总指挥循环把它置 true，之后不再选。
	bool bExhausted = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	FName Id;
};
