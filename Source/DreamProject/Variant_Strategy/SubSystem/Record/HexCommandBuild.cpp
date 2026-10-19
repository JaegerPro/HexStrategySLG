// HexCommandBuild.cpp - 建造的"喂回"：交还给 UBuildingSubsystem::ExecuteBuild

#include "HexCommandBuild.h"

#include "BuildingSubsystem.h"
#include "HexCity.h"
#include "HexGarrisonEntity.h"   // 建造者：城与驻军实体共用的基类

bool UHexCommandBuild::Execute(UWorld* World)
{
	AHexEntity* BuilderEntity = EntityAt(World, ActorCoord);
	AHexGarrisonEntity* Builder = Cast<AHexGarrisonEntity>(BuilderEntity);
	if (!Builder)
	{
		return FailFeed(TEXT("该格没有建造者"));
	}
	if (BuildType == EBuildingType::None)
	{
		return FailFeed(TEXT("建筑类型认不出来"));
	}

	// 归属城：城造 → 就是它自己；军队造的无主建筑 → nullptr（与录制时同一规则）
	AHexCity* OwnerCity = Cast<AHexCity>(BuilderEntity);

	UBuildingSubsystem* BuildSys = World ? World->GetSubsystem<UBuildingSubsystem>() : nullptr;
	if (!BuildSys)
	{
		return FailFeed(TEXT("拿不到建造子系统"));
	}
	return BuildSys->ExecuteBuild(BuildType, AtCoord, Builder, OwnerCity) != nullptr
		? true : FailFeed(TEXT("建造失败（落点非法/钱不够）"));
}
