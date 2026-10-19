// HexCommandAbortMission.cpp - 撤令的"喂回"：交还给 AHexSoldier::AbortMission

#include "HexCommandAbortMission.h"

#include "HexSoldier.h"

bool UHexCommandAbortMission::Execute(UWorld* World)
{
	AHexSoldier* Soldier = Cast<AHexSoldier>(EntityAt(World, ActorCoord));
	if (!Soldier)
	{
		return FailFeed(TEXT("该格没有部队"));
	}
	Soldier->AbortMission();
	return true;
}
