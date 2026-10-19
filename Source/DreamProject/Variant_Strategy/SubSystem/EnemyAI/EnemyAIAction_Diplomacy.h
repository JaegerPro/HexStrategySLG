// EnemyAIAction_Diplomacy.h - 外交行动：结盟请求 / 应答结盟 / 宣战（背刺），经 Owner->GetDip() 改写关系

#pragma once

#include "CoreMinimal.h"
#include "EnemyAIAction.h"
#include "EnemyAIAction_Diplomacy.generated.h"

class UDiplomacySubsystem;

// 结盟（发起方）：多线作战(>= MinHostileFronts 个敌对阵营)且自身无待决/无盟友时，
// 向"当前最弱的敌对阵营"发出结盟请求。真正结盟要等对方 AcceptAlly 拍板。
UCLASS()
class UEnemyAIActionAlly : public UEnemyAIAction
{
	GENERATED_BODY()
public:
	virtual float Score() const override;
	virtual bool Execute() override;

	// 敌对阵营少于此数不主动求盟（单线无需分兵）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	int32 MinHostileFronts = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	float AllianceScore = 55.f;
};

// 考虑结盟（接收方）：在本阵营回合审视发给自己的结盟请求，按策略接受或拒绝。
// 这是"请求/应答"模型的应答侧——结盟不是单方面宣布。
UCLASS()
class UEnemyAIActionConsiderAlliance : public UEnemyAIAction
{
	GENERATED_BODY()
public:
	virtual float Score() const override;
	virtual bool Execute() override;

	// 仅接受战力不超过我方此倍数的提议方（不强结盟明显更强的阵营，防被吞）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	float AcceptStrengthFactor = 1.5f;

	// 自身敌对前线少于此数时，对来犯提议兴趣不大（无多线压力则不必妥协）。默认 1（有敌即愿减压）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	int32 MinHostileFrontsToAccept = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	float ConsiderScore = 80.f;
};

// 宣战（背刺 / 扩张）：需我方总战力 ≥ BetrayAdvantage 倍才动手，避免弱小阵营无脑开战
UCLASS()
class UEnemyAIActionDeclareWar : public UEnemyAIAction
{
	GENERATED_BODY()
public:
	virtual float Score() const override;
	virtual bool Execute() override;

	// 我方战力需 ≥ 目标战力的此倍数才宣战（背刺盟友 / 压制中立弱邻通用）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	float BetrayAdvantage = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	float WarScore = 70.f;
};
