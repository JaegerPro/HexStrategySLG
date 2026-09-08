// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "HexBillboardRenderer.h"   // 头顶血条渲染器（HUD Canvas 批量绘制，非 Widget）
#include "StrategyHUD.generated.h"

class UStrategyUI;
class UStrategyToastLayer;

/**
 *  简化策略游戏 HUD。RTS 选框 / 单位高亮已移除，仅保留 UI Widget 挂载。
 */
UCLASS(abstract)
class AStrategyHUD : public AHUD
{
	GENERATED_BODY()
	
protected:

	UPROPERTY()
	TObjectPtr<UStrategyUI> UIWidget;

	UPROPERTY(EditAnywhere, Category="UI")
	TSubclassOf<UStrategyUI> UIWidgetClass;

	// 外交消息 Toast 层（独立叠在主 UI 之上）。指向一个 UStrategyToastLayer 子类（如 WBP_ToastLayer）。
	UPROPERTY(EditAnywhere, Category="UI")
	TSubclassOf<UStrategyToastLayer> ToastLayerClass;

	// 头顶血条渲染器（纯 Canvas 绘制，不挂任何 Widget/组件）。
	// DrawHUD 每帧调它一次，批量画完全场血条。参数可在蓝图里给个子类改默认配置。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UI")
	TObjectPtr<UHexBillboardRenderer> BillboardRenderer;

public:

	virtual void BeginPlay() override;

protected:

	virtual void DrawHUD() override;
};
