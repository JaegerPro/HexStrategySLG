// Copyright Epic Games, Inc. All Rights.

#include "InteractionSubsystem.h"

void UInteractionSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	InteractionState.Stack.Add(EStrategyInteractionMode::Normal);
}

void UInteractionSubsystem::BroadcastModeChanged(EStrategyInteractionMode NewMode, EStrategyInteractionMode OldMode)
{
	OnInteractionModeChanged.Broadcast(NewMode, OldMode);
}

void UInteractionSubsystem::PushInteractionMode(EStrategyInteractionMode NewMode)
{
	const EStrategyInteractionMode OldMode = InteractionState.GetCurrentMode();
	if (OldMode == NewMode)
	{
		return;
	}

	InteractionState.Stack.Add(NewMode);
	BroadcastModeChanged(InteractionState.GetCurrentMode(), OldMode);
}

EStrategyInteractionMode UInteractionSubsystem::PopInteractionMode()
{
	const EStrategyInteractionMode OldMode = InteractionState.GetCurrentMode();
	if (InteractionState.Stack.Num() <= 1)
	{
		return OldMode;
	}

	InteractionState.Stack.Pop();
	BroadcastModeChanged(InteractionState.GetCurrentMode(), OldMode);
	return OldMode;
}

EStrategyInteractionMode UInteractionSubsystem::PopToMode(EStrategyInteractionMode TargetMode)
{
	const EStrategyInteractionMode OldMode = InteractionState.GetCurrentMode();
	if (OldMode == TargetMode)
	{
		return OldMode;
	}

	// 逐层弹出（LIFO，内层先出）：每弹一层就广播一次，
	// 让任何按"模式退出"收摊的监听（关面板/清高光）都能按顺序正确触发。
	// 所有广播都在本次调用内同步完成、渲染前已跑完，玩家不会看到中间态被画出。
	while (InteractionState.Stack.Num() > 1 && InteractionState.GetCurrentMode() != TargetMode)
	{
		const EStrategyInteractionMode Before = InteractionState.GetCurrentMode();
		InteractionState.Stack.Pop();
		BroadcastModeChanged(InteractionState.GetCurrentMode(), Before);
	}
	return InteractionState.GetCurrentMode();
}
