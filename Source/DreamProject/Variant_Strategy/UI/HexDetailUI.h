// Copyright Epic Games, Inc. All Rights.

#pragma once

#include "CoreMinimal.h"
#include "StrategyUI.h"
#include "HexGridManager.h"   // EHexFaction
#include "HexDetailUI.generated.h"

class UVerticalBox;
class UTextBlock;
class AHexEntity;   // 前向声明：头里只用指针，避免引入 Entity 模块完整依赖
class AHexCity;

/**
 * 详情面板基类：所有"选中 entity 弹出的详情 UI"都继承它（城池/士兵/建筑/资源）。
 *
 * 懒人版：不要求蓝图放任何控件。Init 时读通用信息（名字/阵营/等级/简述），
 * 在 NativeConstruct 时自动动态生成一组纯文本行挂到面板顶部（无进度条、无美术）。
 * 子类蓝图只需在 BP_Init 里用 AddChild 往自身加"独有内容"即可，不画头部。
 */
UCLASS(abstract, Blueprintable)
class UHexDetailUI : public UStrategyUI
{
	GENERATED_BODY()

public:
	/** 重写：先存 Actor，Cast 出 AHexEntity 缓存通用信息，再触发 BP_Init 让子类补特有内容。 */
	virtual void Init(AActor* InOwningActor) override;

	/** 控件构造完成后把通用文本行挂到面板顶部（动态生成，无需蓝图摆控件）。 */
	virtual void NativeConstruct() override;

	/** Init 末尾调用：在 bHasEntity 确定、控件已构建后动态生成通用头部。 */
	void BuildHeader();

	/** 绑定的实体（已 Cast 好的 AHexEntity，子类直接用，省得每处再 Cast）。无效则为 null。 */
	UPROPERTY(BlueprintReadOnly, Category = "UI")
	AHexEntity* DetailEntity = nullptr;

	/** 阵营显示名（中立/玩家/敌方）。蓝图可直接调。 */
	UFUNCTION(BlueprintPure, Category = "UI")
	FText GetFactionDisplayName() const;

protected:
	// 通用头部文本行（Init 时算好，NativeConstruct 时填进动态生成的 TextBlock）
	FText CachedName;
	FText CachedFaction;
	FText CachedLevel;
	FText CachedDesc;
	bool bHasEntity = false;

	// —— 城池详情：文明6 式人口/经济区块 ——
	// 通用头部（名字/阵营/等级/简述）之外，城池再多一段：人口数 → 人口增长条 → 粮金产出 → 耕地/守军。
	// 人口增长条用 UProgressBar 动态生成，蓝图同样不需要摆任何控件。

	/** 是否为城池追加人口/经济区块（选中城池时由 BuildHeader 调用）。 */
	void BuildCitySection(UVerticalBox* Parent, const AHexCity* City);

	/** 人口增长条颜色：按"净粮"分三档（长人 / 停滞 / 缺粮），语义同 HUD 上那条条。 */
	FLinearColor ResolveGrowthBarColor(int32 NetFood) const;

	/** 增长中（净粮>0）的条形色：文明6 的绿条。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|City")
	FLinearColor GrowthBarColor = FLinearColor(0.35f, 0.85f, 0.30f);

	/** 停滞（净粮=0）的条形色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|City")
	FLinearColor StallBarColor = FLinearColor(0.95f, 0.80f, 0.20f);

	/** 缺粮（净粮<0，人口要掉）的条形色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|City")
	FLinearColor StarveBarColor = FLinearColor(0.90f, 0.20f, 0.15f);

	/** 正收益文字色（粮/金为正）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|City")
	FLinearColor PositiveYieldColor = FLinearColor(0.45f, 0.90f, 0.40f);

	/** 负收益文字色（粮为负 = 在吃库存）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|City")
	FLinearColor NegativeYieldColor = FLinearColor(0.95f, 0.35f, 0.30f);

	/** 人口大字的颜色（文明6 里人口是城市条上最醒目的数字）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|City")
	FLinearColor PopulationTextColor = FLinearColor(1.f, 0.96f, 0.80f);
};
