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
#include "Engine/Font.h"   // UFont（可配置字体：默认引擎字体不含中文，项目自备中文字体时在此指定）
#include "HexBillboardRenderer.generated.h"

class UCanvas;
class APlayerController;
class UWorld;

/** 头顶名字的主来源。 */
UENUM(BlueprintType)
enum class EBillboardNameSource : uint8
{
	/** 用实体 DisplayName（另加后缀，见 SuffixMode）。好看（"农田 #2"），推荐。 */
	DisplayName UMETA(DisplayName = "显示名+后缀"),
	/** 直接用引擎 Actor 名（BP_HexBuilding_C_2）。难看但天然唯一，
	 *  且与 UE_LOG 里打的名字【完全一致】，查 log 时一对一不用换算。
	 *  注意：编辑器里手动摆放的 Actor 会带上 UAID 唯一段，名字极长（城常用这个）。 */
	ActorName        UMETA(DisplayName = "引擎Actor名"),
	/** 紧凑 Actor 名：剥掉 UAID 唯一段与 BP_ 前缀，短且可读，尾号仍可与 log 对账。
	 *  BP_City_C_UAID_xxx_1358819399 -> City_1358819399；BP_HexBuilding_C_2 -> HexBuilding_2。 */
	CompactActorName UMETA(DisplayName = "紧凑Actor名"),
	/** 短名：实体 GetShortName()，即"名字(格Q,格R)"，如"城池(3,5)"/"农田(4,5)"。
	 *  与 UE_LOG / 战报里打出来的字符串【完全一致】，既短又能定位到地图哪一格。 */
	ShortName        UMETA(DisplayName = "短名(名字+坐标)"),
};

/** 头顶名字的唯一后缀来源。
 *  背景：同类实体 DisplayName 常常完全相同（建筑的 DisplayName 被 BuildingSubsystem
 *  填成了类型名"农田"），需要后缀才能分清个体。 */
UENUM(BlueprintType)
enum class EBillboardNameSuffix : uint8
{
	/** 不加后缀，只显示 DisplayName。 */
	None       UMETA(DisplayName = "不加后缀"),
	/** 实体 GUID 短码，如 #A3F1。对所有实体都有效（含编辑器摆放的），但与"士兵序号"风格不一致。 */
	EntityID   UMETA(DisplayName = "实体ID短码"),
	/** 引擎 Actor 名尾号，如 #3（与士兵默认显示一致）。
	 *  只对运行时生成的实体有效（士兵/建筑）；编辑器摆放的尾号是 UAID 长串，会自动回退到实体ID短码。 */
	ActorIndex UMETA(DisplayName = "引擎序号"),
};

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

	// —— 名字标注（条上方一行实体名：城池/建筑/军队都显示）——

	/** 总开关：是否绘制头顶名字。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	bool bShowNameText = true;

	/** 城池显示名字。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	bool bShowCityName = true;

	/** 建筑显示名字。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	bool bShowBuildingName = true;

	/** 军队显示名字。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	bool bShowSoldierName = true;

	/** 超过此距离（世界单位）不再画名字，避免远景糊成一片。0 表示不限制。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name", meta = (ClampMin = "0.0"))
	float NameDrawDistance = 5000.f;

	/** 名字字号缩放（1 = 字体原始大小）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name", meta = (ClampMin = "0.5", ClampMax = "4.0"))
	float NameTextScale = 1.5f;

	/** 名字颜色（bUseFactionColorForName=true 时被阵营色覆盖）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	FLinearColor NameColor = FLinearColor(1.f, 0.95f, 0.78f);

	/** 名字按阵营上色（与头顶条/单位本体同色）。关掉则用 NameColor。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	bool bUseFactionColorForName = true;

	/** 名字字体（留空 = GEngine->GetMediumFont()）。注意：引擎自带字体不含中文字形，
	 *  名字是中文时请在内容浏览器导入中文字体并在此指定，否则显示成方块/空白。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	TObjectPtr<UFont> NameFont;

	/** 头顶名字主来源：显示名+后缀（好看）/ 引擎Actor名（与 log 完全一致）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	EBillboardNameSource NameSource = EBillboardNameSource::ShortName;

	/** 名字后追加的唯一后缀来源（见 EBillboardNameSuffix）。仅 NameSource=显示名时生效。
	 *  想跟士兵显示风格一致就选"引擎序号"；想要对所有实体都稳定生效就选"实体ID短码"。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name")
	EBillboardNameSuffix SuffixMode = EBillboardNameSuffix::ActorIndex;

	/** 后缀取实体ID短码时的位数（GUID 前 N 位）。4 位足够区分同屏几十个实体，位数越多越不易撞。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Name", meta = (ClampMin = "3", ClampMax = "8"))
	int32 UniqueIDSuffixLength = 4;

	// —— 文本标注（条下方一行数据：士兵=兵力、城池=等级+守军、建筑=建造进度/耐久）——

	/** 是否绘制兵力/进度文本（士兵=兵力、城池=守军、建筑=建造进度/耐久）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	bool bShowTroopText = true;

	/** 数据行字号缩放。默认放大（原实现用引擎最小字体，太小看不清）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text", meta = (ClampMin = "0.5", ClampMax = "4.0"))
	float TextScale = 1.3f;

	/** 数据文本颜色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	FLinearColor TextColor = FLinearColor(0.98f, 0.98f, 0.92f);

	/** 文本阴影色（让白字在亮背景上也读得清）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	FLinearColor TextShadowColor = FLinearColor(0.f, 0.f, 0.f, 0.85f);

	/** 数据行字体（留空 = GEngine->GetMediumFont()）。中文同理需自备中文字体。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	TObjectPtr<UFont> TextFont;

	// —— 断粮标记（补给线被切断的部队）——
	// 为什么不复用军粮条：断粮（粮道被切断）与粮尽（库存=0）是两回事——
	// 部队自带粮可能还是满的，光看军粮条完全看不出它已经被围断了补给。
	// 所以必须单独打一个标记，否则玩家只能看着部队莫名掉兵。

	/** 断粮部队是否在头顶条右端内侧打一个"断粮"红标。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Starve")
	bool bShowStarveBadge = true;

	/** 断粮标记文字（想换英文/图标可在此改）。是中文，需与 TextFont 配套的中文字体，否则显示方块。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Starve")
	FString StarveBadgeText = TEXT("断粮");

	/** 断粮标记底色（红）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Starve")
	FLinearColor StarveBadgeColor = FLinearColor(0.85f, 0.12f, 0.10f, 1.f);

	/** 断粮标记文字色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Starve")
	FLinearColor StarveBadgeTextColor = FLinearColor(1.f, 1.f, 1.f, 1.f);

	/** 断粮标记字号缩放。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Starve", meta = (ClampMin = "0.5", ClampMax = "4.0"))
	float StarveBadgeTextScale = 1.2f;

	/** 断粮标记与条之间的水平间隔（像素）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Starve", meta = (ClampMin = "0.0", ClampMax = "40.0"))
	float StarveBadgeGap = 4.f;

	// —— 城池人口（文明6 风格城市条）——
	// 布局（自上而下）：名字 [人口] → 城防条 → 人口增长条 → 粮/金/守军数据行。
	// 人口增长条是文明6 城市条的核心：它回答"这城在长人还是在饿死人"，光看城防条看不出来。

	/** 城池是否显示人口区块（名字旁人口数 + 人口增长条 + 粮金产出数据行）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Population")
	bool bShowCityPopulation = true;

	/** 人口增长条高度（像素）。比城防条略细，视觉上从属于城防条。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Population", meta = (ClampMin = "1.0", ClampMax = "12.0"))
	float PopulationBarHeight = 3.f;

	/** 人口增长条与城防条之间的间隔（像素）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Population", meta = (ClampMin = "0.0", ClampMax = "12.0"))
	float PopulationBarGap = 2.f;

	/** 增长中（净粮 > 0）的填充色：文明6 的绿条。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Population")
	FLinearColor PopulationGrowColor = FLinearColor(0.35f, 0.85f, 0.30f);

	/** 停滞（净粮 = 0，进度不动）的填充色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Population")
	FLinearColor PopulationStallColor = FLinearColor(0.95f, 0.80f, 0.20f);

	/** 缺粮（净粮 < 0，人口要掉）的填充色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Population")
	FLinearColor PopulationStarveColor = FLinearColor(0.90f, 0.20f, 0.15f);

	/** 名字旁人口数的颜色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Population")
	FLinearColor PopulationTextColor = FLinearColor(1.f, 1.f, 1.f);

	// —— 可读性增强（描边 + 底衬，解决"白字在亮背景上看不清"）——

	/** 给文本描一圈边（四向偏移绘制暗色底字），比单阴影更扛杂乱背景。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	bool bTextOutline = true;

	/** 描边颜色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	FLinearColor OutlineColor = FLinearColor(0.f, 0.f, 0.f, 0.95f);

	/** 描边粗细（像素偏移）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text", meta = (ClampMin = "0.5", ClampMax = "3.0"))
	float OutlineSpread = 1.f;

	/** 文本后垫一层半透明底板（在亮天空/雪地上也能读）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	bool bTextBackplate = true;

	/** 底板颜色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text")
	FLinearColor BackplateColor = FLinearColor(0.f, 0.f, 0.f, 0.5f);

	/** 底板内边距（像素）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Billboard|Text", meta = (ClampMin = "0.0", ClampMax = "12.0"))
	float BackplatePadding = 3.f;

	/** 主入口：由 AStrategyHUD::DrawHUD 每帧调用一次。 */
	UFUNCTION(BlueprintCallable, Category = "Billboard")
	void DrawHealthBars(UWorld* World, APlayerController* PC, UCanvas* Canvas);

protected:
	/** 画一行居中文本（可选底衬 + 四向描边 + 阴影），返回绘制高度（像素，已含缩放）。
	 *  TopCenter 为文本顶部中心点。 */
	float DrawTextLine(UCanvas* Canvas, UFont* Font, const FString& Text,
		const FVector2D& TopCenter, float Scale, const FLinearColor& Color) const;

	/** 画一个带底色的文字徽标（纯色底 + 细描边文字），返回绘制宽度（像素，已含缩放）。
	 *  TopLeft 为文字左上角（底色向外扩一圈内边距）。用于"断粮"这类状态标记。 */
	float DrawBadge(UCanvas* Canvas, UFont* Font, const FString& Text, const FVector2D& TopLeft,
		float Scale, const FLinearColor& BgColor, const FLinearColor& TextColor) const;
};
