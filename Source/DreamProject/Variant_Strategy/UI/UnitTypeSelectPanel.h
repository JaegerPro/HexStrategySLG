// UnitTypeSelectPanel.h - 兵种选择器（C++ 生成按钮 + 互斥高亮，蓝图零布局）
//
// 为什么要有它：出兵 UI 需要"列出所有可出兵种，点哪个高亮哪个"。
// 纯蓝图做法要为每个兵种手摆按钮，加兵种就得改界面；这里把"列兵种 / 生成按钮 / 互斥高亮 / 报选中"
// 全收进 C++，蓝图只做两件事：把它挂进取位、读选中的兵种。
//
// 用法（懒人版）：
//   1. 建 WBP（Parent Class 选本类）或直接用 C++ 类，丢进你的出兵界面（AddChild 到容器）；
//   2. 打开面板时调 InitForCity(你的城)；
//   3. 绑 OnUnitTypePicked（想即时反馈），或出兵时读 GetSelectedType()；
//   4. 出兵：City → Issue Unit(数量, 粮, 金, 选中的兵种)。
//
// 加兵种不用动这个文件：只改 EHexSoldierType 加一项 + Config/GameConfig.ini 的 [SoldierTypes] 加一行，
// 这里会自动多出一个按钮（配置表里没配类的兵种会被跳过，不会出现点了没反应的死按钮）。

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Components/Button.h"     // UUnitTypeButton 继承 UButton
#include "Engine/Font.h"           // UFont 完整定义（TObjectPtr<UFont> 成员需要它，否则无法转 UObject*）
#include "HexSoldier.h"            // EHexSoldierType（枚举的家）
#include "UnitTypeSelectPanel.generated.h"

class AHexCity;
class UHorizontalBox;
class UVerticalBox;
class UTextBlock;
class UUnitTypeButton;
class UUnitTypeSelectPanel;

/** 单兵种按钮被点的广播（参数 = 被点的那个按钮，面板据此知道选的是哪个兵种）。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnUnitTypeButtonClicked, UUnitTypeButton*, Button);

/** 选中的兵种发生变化（蓝图绑它做即时反馈）。 */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnUnitTypeSelected, EHexSoldierType, Type);

/**
 * 单个兵种按钮。
 * 存在的唯一理由：UButton::OnClicked 是**不带发送者**的委托，点谁都调同一个函数、分不出是哪一个；
 * 继承一层、让按钮自己把"我是哪个兵种"播出去，面板才能知道玩家点了什么。
 * 蓝图不用管它，属于实现细节。
 */
UCLASS(Blueprintable)
class UUnitTypeButton : public UButton
{
	GENERATED_BODY()

public:
	/** 本按钮代表的兵种（面板生成按钮时填）。 */
	UPROPERTY(BlueprintReadOnly, Category = "UI|UnitType")
	EHexSoldierType SoldierType = EHexSoldierType::Melee;

	/** 被点：把"自己"播出去。 */
	UPROPERTY(BlueprintAssignable, Category = "UI|UnitType")
	FOnUnitTypeButtonClicked OnTypeButtonClicked;

	/** 内部：绑到自身 OnClicked 上，收到后转发给 OnTypeButtonClicked。 */
	UFUNCTION()
	void HandleSelfClicked();
};

/**
 * 兵种选择器：给一个城 → 自动列出该城可出的兵种，每个兵种一个按钮，点击互斥高亮。
 * 用 TMap 按兵种存按钮而不是靠数组下标：兵种增删时不会错位。
 */
UCLASS(Blueprintable)
class UUnitTypeSelectPanel : public UUserWidget
{
	GENERATED_BODY()

public:
	/** 指定展示哪个城的可出兵种。同城重复调用无操作；换城会重建按钮并默认选中第一个。 */
	UFUNCTION(BlueprintCallable, Category = "UI|UnitType")
	void InitForCity(AHexCity* City);

	/** 当前选中的兵种：出兵界面在点"出兵"时读它，接给 IssueUnit 的第 4 个参数。 */
	UFUNCTION(BlueprintPure, Category = "UI|UnitType")
	EHexSoldierType GetSelectedType() const { return SelectedType; }

	/** 把选中状态切到某兵种（手动预设/回放恢复用）。该兵种不在列表里则忽略。 */
	UFUNCTION(BlueprintCallable, Category = "UI|UnitType")
	void SelectType(EHexSoldierType Type);

	/** 选中变化时广播（可选用；不绑也能用 GetSelectedType 轮询）。 */
	UPROPERTY(BlueprintAssignable, Category = "UI|UnitType")
	FOnUnitTypeSelected OnUnitTypePicked;

	// —— 外观（Class Defaults 可调）——

	/** 未选中按钮的底色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style")
	FLinearColor NormalColor = FLinearColor(0.10f, 0.10f, 0.12f, 0.92f);

	/** 选中按钮的底色（高亮）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style")
	FLinearColor SelectedColor = FLinearColor(0.90f, 0.74f, 0.28f, 1.f);

	/** 未选中按钮的文字色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style")
	FLinearColor NormalTextColor = FLinearColor(0.92f, 0.92f, 0.92f, 1.f);

	/** 选中按钮的文字色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style")
	FLinearColor SelectedTextColor = FLinearColor(0.08f, 0.08f, 0.08f, 1.f);

	/** 按钮最小宽度（像素）：防止"近战/远程"两个字把按钮挤得比别的窄。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style", meta = (ClampMin = "20.0"))
	float ButtonMinWidth = 96.f;

	/** 按钮之间的间距（像素）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style", meta = (ClampMin = "0.0", ClampMax = "40.0"))
	float ButtonSpacing = 6.f;

	/** 文字字号。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style", meta = (ClampMin = "6", ClampMax = "72"))
	int32 FontSize = 16;

	/** 文字字体。留空 = 用 UMG 默认字体（Roboto）——**它不含中文字形**，
	 *  兵种名是"近战/远程"这类中文时请导入中文字体并在此指定，否则显示成方块。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style")
	TObjectPtr<UFont> LabelFont;

	/** 是否在按钮下方显示选中兵种的数值（攻/防/射程/带兵上限）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style")
	bool bShowStatsText = true;

	/** 数值行的文字色。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "UI|UnitType|Style")
	FLinearColor StatsTextColor = FLinearColor(0.85f, 0.85f, 0.85f, 1.f);

protected:
	virtual void NativeConstruct() override;

private:
	/** 某个兵种按钮被点：先全灭再点亮它（互斥靠这一条保证，不靠"记住上一个是谁"）。 */
	UFUNCTION()
	void HandleTypeButtonClicked(UUnitTypeButton* Button);

	/** 建容器与按钮（重复调用无副作用；WidgetTree 未就绪时直接返回，由 NativeConstruct 补建）。 */
	void BuildWidgets();

	/** 清空已建控件（换城时重建）。 */
	void ClearWidgets();

	/** 生成一个兵种按钮并挂进按钮排。 */
	void CreateTypeButton(EHexSoldierType Type);

	/** 按选中兵种刷新视觉（按钮底色/文字色 + 数值行）。 */
	void ApplySelectionVisual();

	/** 拼"近战  攻200  防0  射程1  带兵5000"；查不到该类兵种时返回空。 */
	FText MakeStatsText(EHexSoldierType Type) const;

	/** 造一个文本用的字体信息（统一走 LabelFont + FontSize）。 */
	FSlateFontInfo MakeFont() const;

	/** 待展示的城（InitForCity 存下，BuildWidgets 消费）。 */
	UPROPERTY()
	TObjectPtr<AHexCity> TargetCity = nullptr;

	UPROPERTY()
	TObjectPtr<UVerticalBox> RootBox = nullptr;

	UPROPERTY()
	TObjectPtr<UHorizontalBox> ButtonRow = nullptr;

	UPROPERTY()
	TObjectPtr<UTextBlock> StatsText = nullptr;

	/** 兵种 → 按钮（按兵种索引，兵种增删不会错位）。 */
	UPROPERTY()
	TMap<EHexSoldierType, TObjectPtr<UUnitTypeButton>> TypeButtons;

	/** 兵种 → 按钮上的文字（改文字色用）。 */
	UPROPERTY()
	TMap<EHexSoldierType, TObjectPtr<UTextBlock>> TypeLabels;

	EHexSoldierType SelectedType = EHexSoldierType::Melee;
};
