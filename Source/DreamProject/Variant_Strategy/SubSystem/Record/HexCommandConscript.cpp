// HexCommandConscript.cpp - 征兵的"喂回"：交还给 AHexCity::OrderConscript

#include "HexCommandConscript.h"

#include "HexCity.h"

bool UHexCommandConscript::Execute(UWorld* World)
{
	AHexCity* City = Cast<AHexCity>(EntityAt(World, ActorCoord));
	if (!City)
	{
		return FailFeed(TEXT("该格没有城池"));
	}
	return City->OrderConscript(Amount) > 0 ? true : FailFeed(TEXT("征兵没接单（额度/容量/资金不足）"));
}
