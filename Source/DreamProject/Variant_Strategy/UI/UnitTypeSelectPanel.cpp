// UnitTypeSelectPanel.cpp - 兵种选择器实现（全部控件 C++ 动态生成，蓝图零布局）

#include "UnitTypeSelectPanel.h"

#include "Entity/HexCity.h"       // AHexCity::GetRecruitableSoldierTypes
#include "Blueprint/WidgetTree.h"  // UWidgetTree::ConstructWidget / RootWidget
#include "Components/TextBlock.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Styling/CoreStyle.h"    // 默认字体（未指定 LabelFont 时用）

// —— UUnitTypeButton ——

void UUnitTypeButton::HandleSelfClicked()
{
	// UButton::OnClicked 不带发送者，所以每个按钮自己转一层：把"我"播出去，面板才知道点的是谁。
	OnTypeButtonClicked.Broadcast(this);
}

// —— UUnitTypeSelectPanel ——

void UUnitTypeSelectPanel::NativeConstruct()
{
	Super::NativeConstruct();

	// 补建：InitForCity 有可能在控件树还没就绪时就被调用（那时 BuildWidgets 会直接返回）。
	// 反过来 InitForCity 在构造之后调也能正常建 —— 两个时序都成立，调用方不用关心先后。
	BuildWidgets();
}

void UUnitTypeSelectPanel::InitForCity(AHexCity* City)
{
	// 同一座城且已经建好：什么都不做（打开/关闭面板反复调它也不会闪重建）
	if (TargetCity == City && RootBox)
	{
		return;
	}

	TargetCity = City;
	ClearWidgets();
	BuildWidgets();
}

void UUnitTypeSelectPanel::SelectType(EHexSoldierType Type)
{
	// 列表里没有的兵种不接受选中：否则会出现"选中了某个没按钮的兵种"的怪状态
	if (!TypeButtons.Contains(Type))
	{
		return;
	}

	SelectedType = Type;
	ApplySelectionVisual();
	OnUnitTypePicked.Broadcast(SelectedType);
}

void UUnitTypeSelectPanel::HandleTypeButtonClicked(UUnitTypeButton* Button)
{
	if (!IsValid(Button))
	{
		return;
	}
	SelectType(Button->SoldierType);
}

void UUnitTypeSelectPanel::BuildWidgets()
{
	// 无控件树 / 没指定城 / 已经建过 —— 三种情况都直接返回，保证本函数可被反复调用
	if (!WidgetTree || !TargetCity || RootBox)
	{
		return;
	}

	RootBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	ButtonRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	if (!RootBox || !ButtonRow)
	{
		return;
	}
	RootBox->AddChild(ButtonRow);

	// 数值行：按钮上只写兵种名（保持等宽好点），攻/防/射程/带兵放这行
	if (bShowStatsText)
	{
		StatsText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		if (StatsText)
		{
			StatsText->SetFont(MakeFont());
			StatsText->SetColorAndOpacity(FSlateColor(StatsTextColor));
			RootBox->AddChild(StatsText);
		}
	}

	// 挂到根：蓝图里放了根控件就塞进去；没放（纯 C++ 类/空 WBP）就把整箱直接设为根
	if (UPanelWidget* RootPanel = Cast<UPanelWidget>(GetRootWidget()))
	{
		RootPanel->AddChild(RootBox);
	}
	else
	{
		WidgetTree->RootWidget = RootBox;
	}

	for (const EHexSoldierType Type : TargetCity->GetRecruitableSoldierTypes())
	{
		CreateTypeButton(Type);
	}

	// 默认选中第一个兵种：不留"一个都没选"的中间态，
	// 出兵界面读 GetSelectedType() 永远拿得到一个合法值。
	if (TypeButtons.Num() > 0 && !TypeButtons.Contains(SelectedType))
	{
		SelectedType = TypeButtons.CreateConstIterator()->Key;
	}
	ApplySelectionVisual();
}

void UUnitTypeSelectPanel::ClearWidgets()
{
	for (const TPair<EHexSoldierType, TObjectPtr<UUnitTypeButton>>& Pair : TypeButtons)
	{
		if (IsValid(Pair.Value))
		{
			Pair.Value->RemoveFromParent();
		}
	}
	TypeButtons.Empty();
	TypeLabels.Empty();

	if (IsValid(RootBox))
	{
		RootBox->RemoveFromParent();
	}
	RootBox = nullptr;
	ButtonRow = nullptr;
	StatsText = nullptr;
}

void UUnitTypeSelectPanel::CreateTypeButton(EHexSoldierType Type)
{
	if (!WidgetTree || !ButtonRow)
	{
		return;
	}

	UUnitTypeButton* Button = WidgetTree->ConstructWidget<UUnitTypeButton>(UUnitTypeButton::StaticClass());
	if (!IsValid(Button))
	{
		return;
	}

	Button->SoldierType = Type;
	Button->OnClicked.AddDynamic(Button, &UUnitTypeButton::HandleSelfClicked);
	Button->OnTypeButtonClicked.AddDynamic(this, &UUnitTypeSelectPanel::HandleTypeButtonClicked);

	UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	if (IsValid(Label))
	{
		Label->SetFont(MakeFont());
		// 显示名取枚举 UMETA(DisplayName=...)：改名字只改枚举，界面不会留一份过期硬编码
		const UEnum* TypeEnum = StaticEnum<EHexSoldierType>();
		Label->SetText(TypeEnum ? TypeEnum->GetDisplayValueAsText(Type) : FText::FromString(TEXT("?")));
		Button->AddChild(Label);
	}

	// 用 SizeBox 兜一个最小宽度：否则"近战"(两字)和"远程"(两字)还好，将来出现两字vs四字就会宽窄不齐
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	UWidget* ToAdd = Button;
	if (IsValid(Box))
	{
		Box->SetMinDesiredWidth(ButtonMinWidth);
		Box->AddChild(Button);
		ToAdd = Box;
	}

	// 变量名不能叫 Slot：UWidget 自己有个 Slot 成员，同名会遮蔽它（编译告警 + 易读混）
	if (UHorizontalBoxSlot* BoxSlot = Cast<UHorizontalBoxSlot>(ButtonRow->AddChild(ToAdd)))
	{
		BoxSlot->SetPadding(FMargin(0.f, 0.f, ButtonSpacing, 0.f));
	}

	TypeButtons.Add(Type, Button);
	TypeLabels.Add(Type, Label);
}

void UUnitTypeSelectPanel::ApplySelectionVisual()
{
	for (const TPair<EHexSoldierType, TObjectPtr<UUnitTypeButton>>& Pair : TypeButtons)
	{
		UUnitTypeButton* Button = Pair.Value;
		if (!IsValid(Button))
		{
			continue;
		}

		const bool bSelected = (Pair.Key == SelectedType);
		const FLinearColor Tint = bSelected ? SelectedColor : NormalColor;

		// 三态一起改，不只改 Normal：若只改 Normal，鼠标停在选中按钮上时会被 Hovered 样式盖回原色，
		// 看起来就像"点了没反应"（悬停态用的是 Style 里那份颜色，不是 Button 的 BackgroundColor）。
		FButtonStyle Style = Button->GetStyle();
		Style.Normal.TintColor = FSlateColor(Tint);
		Style.Hovered.TintColor = FSlateColor(bSelected ? SelectedColor : FMath::Lerp(NormalColor, SelectedColor, 0.35f));
		Style.Pressed.TintColor = FSlateColor(Tint);
		Button->SetStyle(Style);

		if (UTextBlock* Label = TypeLabels.FindRef(Pair.Key))
		{
			Label->SetColorAndOpacity(FSlateColor(bSelected ? SelectedTextColor : NormalTextColor));
		}
	}

	if (StatsText)
	{
		StatsText->SetText(MakeStatsText(SelectedType));
	}
}

FText UUnitTypeSelectPanel::MakeStatsText(EHexSoldierType Type) const
{
	FArmyTypeInfo Info;
	if (!AHexSoldier::GetTypeInfo(Type, Info))
	{
		return FText::GetEmpty();
	}

	return FText::FromString(FString::Printf(TEXT("%s   攻 %d   防 %d   射程 %d   带兵 %d"),
		*Info.DisplayName.ToString(),
		FMath::RoundToInt(Info.AttackPower),
		FMath::RoundToInt(Info.Defense),
		Info.AttackRange,
		Info.MaxTroops));
}

FSlateFontInfo UUnitTypeSelectPanel::MakeFont() const
{
	// 先取引擎默认字体（Roboto）确定字号，再按需把字体对象换成项目自备的（中文必需）。
	// 不直接构造 FSlateFontInfo(对象, 字号)：该构造在不同引擎版本签名不一致，改字段更稳。
	FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Regular", FontSize);

	if (LabelFont)
	{
		// 未指定时用默认字体没有中文字形，兵种名"近战/远程"会显示成方块 —— 中文项目必须填这个。
		// FontObject 是 TObjectPtr<const UObject>，不能直接吃 TObjectPtr<UFont>，先退成裸指针再升 const。
		Font.FontObject = static_cast<const UObject*>(LabelFont.Get());
		Font.TypefaceFontName = NAME_None;
	}
	return Font;
}
