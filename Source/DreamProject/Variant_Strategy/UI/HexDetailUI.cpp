// Copyright Epic Games, Inc. All Rights.

#include "HexDetailUI.h"
#include "Entity/HexEntity.h"   // AHexEntity
#include "UObject/Class.h"      // StaticEnum<EHexFaction>()：取枚举自带的 DisplayName
#include "Blueprint/WidgetTree.h"   // UWidgetTree::ConstructWidget
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"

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

	// 挂到根：有根控件就插到最前，否则设为本 Widget 的内容
	if (UPanelWidget* Root = Cast<UPanelWidget>(GetRootWidget()))
	{
		if (UVerticalBox* RootBox = Cast<UVerticalBox>(Root->GetChildAt(0)))
		{
			RootBox->InsertChildAt(0, Header);
		}
	}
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
