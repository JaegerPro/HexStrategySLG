// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "HexBillboardRenderer.h"   // 头顶血条渲染器（HUD Canvas 批量绘制，非 Widget）
#include "StrategyHUD.generated.h"

class UStrategyUI;
class UStrategyToastLayer;
class UEnvoyNoticeLayer;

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

	// 【旧】外交消息 Toast 层。使者图标栏启用时不会再创建它（避免同一件事提示两次）；
	// 想回退到旧样式，把 bEnableEnvoyNotice 关掉即可，这里不用改。
	UPROPERTY(EditAnywhere, Category="UI")
	TSubclassOf<UStrategyToastLayer> ToastLayerClass;

	// 【新】外交使者图标栏：右侧常驻图标 → 点开大卡做决策。
	// 留空则直接用 C++ 兜底样式（不建蓝图也能看到效果）；要做美术就指到一个 UEnvoyNoticeLayer 子类。
	UPROPERTY(EditAnywhere, Category="UI")
	TSubclassOf<UEnvoyNoticeLayer> EnvoyNoticeLayerClass;

	// 使者图标栏总开关（回退用）：关掉 → 恢复旧 toast 行为。
	UPROPERTY(EditAnywhere, Category="UI")
	bool bEnableEnvoyNotice = true;

	// 头顶血条渲染器（纯 Canvas 绘制，不挂任何 Widget/组件）。
	// DrawHUD 每帧调它一次，批量画完全场血条。参数可在蓝图里给个子类改默认配置。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="UI")
	TObjectPtr<UHexBillboardRenderer> BillboardRenderer;

	// —— 右下角"悬停格"信息（2026-09-24）——
	// 显示 HandleHoverHit 解析出的那个格的**坐标**和**代价**：调地形/移动代价时不用再对着日志猜
	// （"这格到底算几"以前只能靠推演里的 代价=[1.0,1.0] 反推）。
	// 数据来源都是既有只读接口：USelectionSubsystem（HoverCoord）+ AHexGridManager（GetEnterCost / GetEdgeCost）。
	// 纯 Canvas 绘制（与头顶血条同一套），不建 Widget、不 Tick。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HoverInfo")
	bool bShowHoverTileInfo = true;

	// 距屏幕右下角的留白（像素）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HoverInfo", meta=(ClampMin="0.0"))
	float HoverInfoMargin = 18.f;

	// 文字缩放（1 = 引擎 MediumFont 原大小）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="HoverInfo", meta=(ClampMin="0.1"))
	float HoverInfoTextScale = 1.f;

public:

	virtual void BeginPlay() override;

protected:

	virtual void DrawHUD() override;

	// 右下角画"悬停格 坐标 + 代价"（内容与排版都在实现里；这里只做开关判断）。
	// 不收画布入参：直接用 AHUD 自身的 Canvas 成员（只在 DrawHUD 里调用，那时刻它一定有效）——
	// 传参反而会和同名成员撞成"隐藏类成员"告警（本项目 warnings-as-errors）。
	void DrawHoverTileInfo();
};
