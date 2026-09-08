#include "StrategyGameMode.h"
#include "HexMapSubsystem.h"   // InitAllEntities

AStrategyGameMode::AStrategyGameMode()
{
	// 策略游戏可能需要 Tick（回合 / AI），默认可用，蓝图里不需要时可关
	PrimaryActorTick.bCanEverTick = true;
}

void AStrategyGameMode::BeginPlay()
{
	Super::BeginPlay();

	// 统一初始化所有已登记的 HexEntity。GameMode BeginPlay 是关卡里最晚的，
	// GridManager 和所有实体都早已 BeginPlay，坐标计算必能成功。
	if (UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>())
	{
		MapSys->InitAllEntities();
	}

	// 外交关系由 UDiplomacySubsystem::Initialize 每局（含 PIE 重开）自动清空（回到群雄混战），无需在此手动重置。
}
