// Copyright Epic Games, Inc. All Rights Reserved.

#include "UIManagerSubsystem.h"
#include "Blueprint/UserWidget.h"
#include "StrategyUI.h"
#include "Entity/HexEntity.h"   // AHexEntity

UUserWidget* UUIManagerSubsystem::PushWidget(TSubclassOf<UUserWidget> WidgetClass, int32 ZOrder, AActor* OwnerActor)
{
	if (!WidgetClass)
	{
		return nullptr;
	}

	UGameInstance* GI = GetGameInstance();
	if (!IsValid(GI))
	{
		return nullptr;
	}

	UUserWidget* Widget = CreateWidget<UUserWidget>(GI, WidgetClass);
	if (!IsValid(Widget))
	{
		return nullptr;
	}

	Widget->AddToViewport(ZOrder);
	SetTopWidgetVisibility(false);
	WidgetStack.Add(Widget);
	if (UStrategyUI* S = Cast<UStrategyUI>(Widget))
	{
		S->Init(OwnerActor);   // 绑定所属 Actor 并触发 BP_Init
	}
	OnWidgetPushed(Widget);   // 蓝图钩子：无重写则空操作
	return Widget;
}

void UUIManagerSubsystem::SetTopWidgetVisibility(bool IsVisible)
{
	UUserWidget* TopWidget = PeekTop();
	if (IsValid(TopWidget))
	{
		if (IsVisible)
		{
			TopWidget->SetVisibility(ESlateVisibility::Visible);
		}
		else
		{

			TopWidget->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}

void UUIManagerSubsystem::PopWidget()
{
	if (WidgetStack.Num() == 0)
	{
		return;
	}

	UUserWidget* Widget = WidgetStack.Pop();
	OnWidgetPopped(Widget);   // 蓝图钩子：无重写则空操作
	if (IsValid(Widget))
	{
		Widget->RemoveFromParent();
	}
	SetTopWidgetVisibility(true);
}

void UUIManagerSubsystem::PopToBase()
{
	// 保留最后一个（栈底），其余全出栈
	while (WidgetStack.Num() > 1)
	{
		PopWidget();
	}
}

void UUIManagerSubsystem::ClearAllUI()
{
	// 全清：逐个出栈并摘除（触发 OnWidgetPopped 钩子）
	while (WidgetStack.Num() > 0)
	{
		PopWidget();
	}
	// 一并清掉详情面板
	HideDetail();
}

UUserWidget* UUIManagerSubsystem::ShowDetailFor(AHexEntity* Entity)
{
	if (!IsValid(Entity))
	{
		HideDetail();
		return nullptr;
	}

	TSubclassOf<UUserWidget>* Cls = DetailMap.Find(Entity->Info.EntityType);
	if (!Cls || !*Cls)
	{
		HideDetail();   // 该类型没配详情面板，关掉
		return nullptr;
	}

	// 同类型且 Owner 相同则直接复用，不重建
	if (DetailWidget && DetailWidget->GetClass() == Cls->Get()
		&& Cast<UStrategyUI>(DetailWidget) && Cast<UStrategyUI>(DetailWidget)->GetOwningActor() == Entity)
	{
		DetailWidget->SetVisibility(ESlateVisibility::Visible);
		return DetailWidget;
	}

	HideDetail();

	UGameInstance* GI = GetGameInstance();
	if (!IsValid(GI))
	{
		return nullptr;
	}

	DetailWidget = CreateWidget<UUserWidget>(GI, *Cls);
	if (!IsValid(DetailWidget))
	{
		return nullptr;
	}

	DetailWidget->AddToViewport(20);   // 详情面板固定 z-order，盖在菜单之上
	if (UStrategyUI* S = Cast<UStrategyUI>(DetailWidget))
	{
		S->Init(Entity);
	}
	return DetailWidget;
}

void UUIManagerSubsystem::HideDetail()
{
	if (DetailWidget)
	{
		DetailWidget->RemoveFromParent();
		DetailWidget = nullptr;
	}
}

UUserWidget* UUIManagerSubsystem::PeekTop() const
{
	if (WidgetStack.Num() == 0)
	{
		return nullptr;
	}
	return WidgetStack.Last();
}

int32 UUIManagerSubsystem::GetStackDepth() const
{
	return WidgetStack.Num();
}
