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

	// 同时交战上限（含"不往已在挨打的那家身上加战线"）。默认 99 = 关。
	// ⚠ 实测限战是负收益：同种子 200 回合，放开=9 次占领 / 限 2 条=5 / 限 1 条=2，饥荒反而从 334 → 1389。
	//   原因：AI 的进攻依赖"多方向试探"，砍掉战线后它只会原地不动。留着当实验旋钮，别默认开。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy", meta = (ClampMin = "1"))
	int32 MaxSimultaneousWars = 99;

	// 只打"我对它的态度 ≤ 此值"的阵营（中立=0，负=有仇）。避免见谁都点火。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	int32 MaxAttitudeToDeclare = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	float WarScore = 70.f;
};

// 停战（发起方）：仗打太久且没进展（或多线），向"最不恨的那一家"求和，把兵腾出来打主敌。
UCLASS()
class UEnemyAIActionCeasefire : public UEnemyAIAction
{
	GENERATED_BODY()
public:
	virtual float Score() const override;
	virtual bool Execute() override;

	// 一场仗打满这么多回合才算"拖住了"
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy", meta = (ClampMin = "1"))
	int32 WarWearyTurns = 8;

	// 战力低于对方这个倍数 → 单线也要考虑求和
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy", meta = (ClampMin = "0.1"))
	float LoseRatio = 0.8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	float CeasefireScore = 90.f;
};

// 考虑停战（接收方）：对收到的停战提议按"对方怎么看我"+"我打不打得动"决定接受/拒绝。
UCLASS()
class UEnemyAIActionConsiderCeasefire : public UEnemyAIAction
{
	GENERATED_BODY()
public:
	virtual float Score() const override;
	virtual bool Execute() override;

	// 我方战力低于对方这个倍数时无条件接受（打不动了，先停）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy", meta = (ClampMin = "0.1"))
	float ForceAcceptBelow = 0.7f;

	// 仗打满这么多回合也接受（消耗战没有意义）。
	// ⚠ 不能用"对方对我的态度 ≥ 阈值"当主判据：交战本身就把态度压到 -90 左右，永远过不了线。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy", meta = (ClampMin = "1"))
	int32 AcceptAfterWarTurns = 6;

	// 态度仍作微调：对方态度低于此值时，即使打久了也再撑一下（不跟死敌停战）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	int32 RefuseAttitudeBelow = -90;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Diplomacy")
	float ConsiderScore = 95.f;
};
