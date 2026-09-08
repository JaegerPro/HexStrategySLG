// Copyright Epic Games, Inc. All Rights Reserved.

#include "StrategyUI.h"

void UStrategyUI::Init(AActor* InOwningActor)
{
	OwningActor = InOwningActor;
	BP_Init(InOwningActor);
}
