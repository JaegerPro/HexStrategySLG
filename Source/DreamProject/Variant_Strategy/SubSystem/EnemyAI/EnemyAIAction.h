// EnemyAIAction.h - 敌方 AI 行为单元：Score/Execute 无参（问 Owner）；加新行为 = 新建子类挂进 Actions
// 数值旋钮不在这里：性格/共享参数见 EnemyAIParams.h，战略层参数见 EnemyAIBrainParams.h

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"   // EHexFaction
#include "HexCity.h"          // AHexCity*（前向）+ EBuildingType
#include "EnemyAIParams.h"    // FEnemyAIPersonality / FEnemyAIParams（数值集中处）
#include "EnemyAIAction.generated.h"

class AHexSoldier;
class UEnemyAISubsystem;
class UHexMapSubsystem;
class UBuildingSubsystem;
class UDiplomacySubsystem;

// 敌方 AI 日志分类（定义见 EnemyAIAction.cpp，其它 cpp 经本头使用）
DECLARE_LOG_CATEGORY_EXTERN(LogEnemyAI, Log, All);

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
