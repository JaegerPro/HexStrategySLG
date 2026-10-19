// Copyright Epic Games, Inc. All Rights.

#include "HexDetailUI.h"
#include "Entity/HexEntity.h"   // AHexEntity
#include "Entity/HexCity.h"     // AHexCity / FCityPopulationRule（城池人口区块）
#include "HexBuilding.h"        // AHexBuilding（汇总岗位：在岗/总岗位）
#include "UObject/Class.h"      // StaticEnum<EHexFaction>()：取枚举自带的 DisplayName
#include "Blueprint/WidgetTree.h"   // UWidgetTree::ConstructWidget
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/ProgressBar.h"   // 人口增长条（文明6 风格）
#include "Components/SizeBox.h"       // 给进度条压高度，做出细条效果

void UHexDetailUI::Init(AActor* InOwningActor)
{
	Super::Init(InOwningActor);   // 存 OwningActor + 触发 BP_Init（子类特有内容在这里加）

	DetailEntity = Cast<AHexEntity>(InOwningActor);
	bHasEntity = IsValid(DetailEntity);
	if (!bHasEntity)
	{
		return;
	}

	CachedName = DetailEntity->GetDisplayName();
	CachedFaction = GetFactionDisplayName();
	CachedLevel = FText::FromString(FString::Printf(TEXT("等级 %d"), DetailEntity->Info.Level));
	CachedDesc = DetailEntity->Info.Description;

	// 头部生成放在 Init 末尾：此时 bHasEntity 已确定、控件已由引擎构建完成（NativeConstruct 先于 Init 执行）。
	// 若 NativeConstruct 先于 Init 跑，那时 bHasEntity 还是 false，头部会被跳过，所以这里才是可靠的生成时机。
	BuildHeader();
}

void UHexDetailUI::NativeConstruct()
{
	Super::NativeConstruct();
	// 头部不在 NativeConstruct 生成：因为它依赖 Init 里才算出的 bHasEntity / Info。
	// 引擎保证 NativeConstruct 早于 Init，故生成逻辑移到 Init::BuildHeader。
}

void UHexDetailUI::BuildHeader()
{
	if (!bHasEntity)
	{
		return;
	}

	UVerticalBox* Header = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	if (!IsValid(Header))
	{
		return;
	}

	auto AddLine = [&](const FText& Text)
	{
		if (Text.IsEmpty())
		{
			return;
		}
		UTextBlock* T = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		T->SetText(Text);
		Header->AddChild(T);
	};

	AddLine(CachedName);
	AddLine(CachedFaction);
	AddLine(CachedLevel);
	AddLine(CachedDesc);

	// 城池：在通用头部之后追加"文明6 式"人口/经济区块（人口 → 增长条 → 产出 → 土地/守军）。
	// 只对城池生效，士兵/建筑仍只有通用头部那几行。
	if (const AHexCity* City = Cast<AHexCity>(DetailEntity))
	{
		BuildCitySection(Header, City);
	}

	// 挂到根：有根控件就插到最前，否则设为本 Widget 的内容
	if (UPanelWidget* Root = Cast<UPanelWidget>(GetRootWidget()))
	{
		if (UVerticalBox* RootBox = Cast<UVerticalBox>(Root->GetChildAt(0)))
		{
			RootBox->InsertChildAt(0, Header);
		}
	}
}

void UHexDetailUI::BuildCitySection(UVerticalBox* Parent, const AHexCity* City)
{
	if (!Parent || !City || !WidgetTree)
	{
		return;
	}

	// 本区块的文本行（与 BuildHeader 的 AddLine 同思路，但那是个只在本函数可见的局部 lambda）
	auto AddLine = [&](const FString& Text, const FLinearColor& Color)
	{
		if (Text.IsEmpty())
		{
			return;
		}
		UTextBlock* T = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		T->SetText(FText::FromString(Text));
		T->SetColorAndOpacity(FSlateColor(Color));
		Parent->AddChild(T);
	};

	AddLine(TEXT("—————— 城市 ——————"), FLinearColor(0.55f, 0.55f, 0.55f));

	const int32 Pop = City->GetPopulation();
	const int32 MaxPop = FMath::Max(1, City->Pop.MaxPopulation);

	// 劳动力汇总：人口是资源、建筑岗位是消耗它的容器，两个数必须并排看才读得出
	// "人够不够、岗位吃满没有"。只统计已完工建筑（在建的还没岗位、也不占人）。
	int32 TotalSlots = 0;
	int32 TotalWorkers = 0;
	for (const AHexBuilding* Building : City->OwnedBuildings)
	{
		if (Building && Building->bCompleted)
		{
			TotalSlots += Building->WorkSlots;
			TotalWorkers += Building->GetAssignedWorkers();
		}
	}

	// 人口行：人口规模 + 岗位占用并排（"人口 100/1000   在岗 7/12"）
	AddLine(FString::Printf(TEXT("人口 %d / %d      在岗 %d / %d"),
		Pop, MaxPop, TotalWorkers, TotalSlots), PopulationTextColor);

	// 人口增长条（文明6 的绿条）：进度 = 净粮累积 / 每次增长所需粮
	UProgressBar* GrowBar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass());
	if (IsValid(GrowBar))
	{
		const int32 Need = FMath::Max(1, City->Pop.FoodToGrowPerPop);
		GrowBar->SetPercent(FMath::Clamp(
			static_cast<float>(City->FoodGrowthProgress) / static_cast<float>(Need), 0.f, 1.f));
		GrowBar->SetFillColorAndOpacity(ResolveGrowthBarColor(City->GetFoodPerTurn()));

		// 用 SizeBox 压高度，做出"细条"而不是一整块色块
		USizeBox* BarBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		if (IsValid(BarBox))
		{
			BarBox->SetHeightOverride(10.f);
			BarBox->AddChild(GrowBar);
			Parent->AddChild(BarBox);
		}
		else
		{
			Parent->AddChild(GrowBar);
		}
	}

	// 增长倒计时：直接回答玩家最关心的"还要多久长人"。
	// 缺粮（Turns<0）不打字：增长条已变红、下面的"粮"那行本身就是负数，再写一句是重复噪音。
	const int32 Turns = City->GetTurnsToGrow();
	if (Turns == 0)
	{
		AddLine(TEXT("人口已满（达到上限）"), FLinearColor(0.65f, 0.65f, 0.65f));
	}
	else if (Turns > 0)
	{
		AddLine(FString::Printf(TEXT("距下次人口增长：%d 回合"), Turns), FLinearColor(0.88f, 0.88f, 0.88f));
	}

	// 产出：粮 / 金。带正负号 + 红绿配色——玩家一眼看出这城是在盈余还是在吃库存。
	const int32 NetFood = City->GetFoodPerTurn();
	const int32 Gold = City->GetGoldPerTurn();
	AddLine(FString::Printf(TEXT("粮 %+d / 回合"), NetFood),
		NetFood >= 0 ? PositiveYieldColor : NegativeYieldColor);
	AddLine(FString::Printf(TEXT("金 %+d / 回合"), Gold),
		Gold >= 0 ? PositiveYieldColor : NegativeYieldColor);

	// 军事：守军（与人口无关，单列一行）
	AddLine(FString::Printf(TEXT("守军 %d"), City->GetGarrison()),
		FLinearColor(0.88f, 0.88f, 0.88f));
}

FLinearColor UHexDetailUI::ResolveGrowthBarColor(int32 NetFood) const
{
	if (NetFood > 0)
	{
		return GrowthBarColor;
	}
	if (NetFood < 0)
	{
		return StarveBarColor;
	}
	return StallBarColor;
}

FText UHexDetailUI::GetFactionDisplayName() const
{
	if (!IsValid(DetailEntity))
	{
		return FText::GetEmpty();
	}
	// 统一取枚举自带的 DisplayName：新增阵营不必再来这里补 case，也省掉一份重复维护的名字表。
	if (const UEnum* FactionEnum = StaticEnum<EHexFaction>())
	{
		return FactionEnum->GetDisplayValueAsText(DetailEntity->Info.OwnerFaction);
	}
	return NSLOCTEXT("HexDetail", "FactionUnknown", "未知势力");
}
