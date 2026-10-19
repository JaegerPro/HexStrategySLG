// HexCommandConscript.h - 征兵：哪座城、征多少、花多少金

#pragma once

#include "HexCommand.h"
#include "HexCommandConscript.generated.h"

UCLASS()
class UHexCommandConscript : public UHexCommand
{
	GENERATED_BODY()

public:
	// 记的是【实际接单量】—— 记意愿会重演出没发生的事（玩家要 100 但额度只给 30 时，重放要的是 30）
	UPROPERTY()
	int32 Amount = 0;

	UPROPERTY()
	int32 CostGold = 0;

	virtual bool Execute(UWorld* World) override;
};
