// HexBillboardRenderer.h - 头顶血条 / 信息条渲染器（HUD Canvas 批量绘制）
//
// 为什么不用 WidgetComponent：几百个单位各挂一个 WidgetComponent = 几百个独立 Slate Widget
// + 世界空间渲染 + 逐组件 Tick，实测直接性能爆炸。
// 这里改为：每帧在 AStrategyHUD::DrawHUD 里一次性遍历所有实体，把世界坐标投影到屏幕，
// 用 FCanvasTileItem 画纯色矩形条——不创建任何 UObject/Widget、不挂组件、不 Tick，
// 数百单位的开销只是一批极廉价的 Canvas tile 绘制（可批处理成极少的 draw call）。
//
// 三国志14 风格：
//   · 军队（AHexSoldier）：头顶条 = 军粮剩余天数 GetFoodPercent()（部队"血条"就是粮）
//   · 城池（AHexCity）  ：头顶条 = 城防耐久    GetHealthPercent()
//   · 建筑（AHexBuilding）：头顶条 = 耐久      GetHealthPercent()（默认关闭）
//
// 条宽按屏幕固定像素（不随距离缩放）——保证远处小单位也看得清，这也是 RTS 的通行做法。

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "HexBillboardRenderer.generated.h"

class UCanvas;
class APlayerController;
class UWorld;

UCLASS(Blueprintable)
class UHexBillboardRenderer : public UObject
{
	GENERATED_BODY()

public:
	// —— 外观（蓝图 Class Defaults 可调）——

	/** 血条宽度（屏幕像素，固定不随距离缩放）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Bar")
	float BarWidth = 60.f;

	/** 血条高度（屏幕像素）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Bar")
	float BarHeight = 5.f;

	/** 头顶偏移（世界单位，Z 方向）：条画在实体原点上方这个高度。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Bar")
	float WorldOffsetZ = 140.f;

	/** 底条颜色（半透明黑，让前景条在任何背景下都看得清）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Bar")
	FLinearColor BackgroundColor = FLinearColor(0.f, 0.f, 0.f, 0.55f);

	/** 前景条按阵营配色表上色（一队一色，与单位本体同色）。关掉则按剩余量渐变。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Bar")
	bool bUseFactionColor = true;

	/** 按剩余量渐变时的"满"色（bUseFactionColor=false 用）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Bar")
	FLinearColor HighColor = FLinearColor(0.2f, 0.9f, 0.35f);

	/** 按剩余量渐变时的"空"色（bUseFactionColor=false 用）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Bar")
	FLinearColor LowColor = FLinearColor(0.95f, 0.2f, 0.15f);

	/** 阵营配色表里查不到时的回退色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Bar")
	FLinearColor FallbackFactionColor = FLinearColor::White;

	// —— 性能与剔除（这几项是"不炸"的关键）——

	/** 超过此距离（世界单位）不画，0 表示不限制。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Perf")
	float MaxDrawDistance = 8000.f;

	/** 单帧最多画多少条（防御极端情况，超出按遍历顺序截断）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Perf")
	int32 MaxBarsPerFrame = 400;

	/** 屏幕外这个 margin（像素）内仍绘制，避免单位走到边缘时血条突兀消失。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Perf")
	float ScreenMargin = 100.f;

	// —— 显示过滤 ——

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Filter")
	bool bShowSoldierBars = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Filter")
	bool bShowCityBars = true;

	/** 建筑头顶条默认开：建造中显示进度，完工显示耐久。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Filter")
	bool bShowBuildingBars = true;

	/** 满条时隐藏（画面更干净；三国志14 满粮时条是满的，默认仍显示）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Filter")
	bool bHideWhenFull = false;

	// —— 文本标注（条下方一行数字，读起来更快）——

	/** 是否绘制兵力/进度文本（士兵=兵力、城池=守军、建筑=建造进度/耐久）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	bool bShowTroopText = true;

	/** 文本颜色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	FLinearColor TextColor = FLinearColor::White;

	/** 文本阴影色（让白字在亮背景上也读得清）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	FLinearColor TextShadowColor = FLinearColor(0.f, 0.f, 0.f, 0.85f);

	/** 主入口：由 AStrategyHUD::DrawHUD 每帧调用一次。 */
	UFUNCTION(BlueprintCallable, Category = "Billboard")
	void DrawHealthBars(UWorld* World, APlayerController* PC, UCanvas* Canvas);
};
