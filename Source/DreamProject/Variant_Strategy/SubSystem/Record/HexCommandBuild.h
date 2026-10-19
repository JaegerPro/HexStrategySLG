// HexCommandBuild.h - 建造：在哪一格、造什么、建成后叫什么

#pragma once

#include "HexCommand.h"
#include "HexGridManager.h"      // EBuildingType
#include "HexCommandBuild.generated.h"

UCLASS()
class UHexCommandBuild : public UHexCommand
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FHexCoord AtCoord;                       // 建造格

	UPROPERTY()
	EBuildingType BuildType = EBuildingType::None;

	UPROPERTY()
	FString BuildingName;                    // 建成后那个建筑的名字（诊断）

	virtual bool Execute(UWorld* World) override;
};
