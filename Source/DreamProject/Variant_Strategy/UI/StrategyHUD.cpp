// Copyright Epic Games, Inc. All Rights Reserved.


#include "StrategyHUD.h"
#include "StrategyUI.h"
#include "StrategyToastLayer.h"

void AStrategyHUD::BeginPlay()
{
	Super::BeginPlay();

	// 头顶血条渲染器：没有配置子类就用 C++ 默认实现（参数可在蓝图子类里改）
	if (!BillboardRenderer)
	{
		BillboardRenderer = NewObject<UHexBillboardRenderer>(this);
	}

	UIWidget = CreateWidget<UStrategyUI>(GetOwningPlayerController(), UIWidgetClass);
	check(UIWidget);

	UIWidget->AddToViewport(0);

	// 外交 Toast 层：独立叠在主 UI 之上（ZOrder 10），不污染任何游戏界面
	if (ToastLayerClass)
	{
		if (UStrategyToastLayer* ToastLayer = CreateWidget<UStrategyToastLayer>(GetOwningPlayerController(), ToastLayerClass))
		{
			ToastLayer->AddToViewport(10);
		}
	}
}

void AStrategyHUD::DrawHUD()
{
	Super::DrawHUD();

	// 头顶血条：一次遍历全场实体，Canvas 批量绘制（无 Widget / 无组件，几百单位也不炸）
	if (BillboardRenderer && Canvas)
	{
		BillboardRenderer->DrawHealthBars(GetWorld(), GetOwningPlayerController(), Canvas);
	}
}
