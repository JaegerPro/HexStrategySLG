// EnemyAIBrainParams.h - 战略层（主脑）的旋钮：情绪与战略节奏。
// 与之无关的兵力/攻城旋钮在 EnemyAIParams.h；这里只放"主脑自己"会读的东西。

#pragma once

#include "CoreMinimal.h"
#include "EnemyAIBrainParams.generated.h"

USTRUCT(BlueprintType)
struct FEnemyAIBrainParams
{
	GENERATED_BODY()

	// —— 恐惧：来源 → 影响 ——
	// 每丢一座城涨这么多（丢得越多越怕，封顶 1）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Emotion", meta = (ClampMin = "0.0"))
	float FearPerCityLost = 0.3f;

	// 一回合内总兵力掉超过 20% 也算"主力被歼"，涨这么多
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Emotion", meta = (ClampMin = "0.0"))
	float FearPerTroopLoss = 0.2f;

	// 每回合自然遗忘（怕也会忘；不然打一次就永远怂）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Emotion", meta = (ClampMin = "0.0"))
	float FearDecayPerTurn = 0.02f;

	// 恐惧对"留家比例"的放大：Fear=1 时留家比例 ×(1+此值)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Emotion", meta = (ClampMin = "0.0"))
	float FearReserveBoost = 0.5f;

	// 恐惧超过这个值就主动求和/结盟（哪怕只有一条战线）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Emotion", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FearPeaceThreshold = 0.5f;
};
