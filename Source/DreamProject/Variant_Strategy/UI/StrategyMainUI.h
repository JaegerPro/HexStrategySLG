// Copyright Epic Games, Inc. All Rights Reserved.
//
//  注意：外交消息 Toast 逻辑已抽到独立的 UStrategyToastLayer（见 StrategyToastLayer.h），
//  由 HUD 单独 spawn。本类现在只是 UStrategyUI 的一个薄子类 / 标记类，方便主 UI BP 继续挂它，
//  不再承载任何 toast 代码。

#pragma once

#include "CoreMinimal.h"
#include "StrategyUI.h"
#include "StrategyMainUI.generated.h"

UCLASS()
class UStrategyMainUI : public UStrategyUI
{
	GENERATED_BODY()
};
