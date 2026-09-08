#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "StrategyGameMode.generated.h"

// 一局游戏的逻辑基类：回合 / 胜负 / 连接等。
// 蓝图派生 BP_GameMode，在其事件图表里写具体逻辑。
// 地图与实体管理已抽到 UHexMapSubsystem（World 级），不再放在这里。
UCLASS(Blueprintable)
class AStrategyGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AStrategyGameMode();

	// 一局开始时统一初始化所有 HexEntity（算坐标 + 登记），此时 Grid 必已就绪
	virtual void BeginPlay() override;
};
