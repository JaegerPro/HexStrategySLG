// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "HexMapSubsystem.h"   // EHexContentType
#include "UIManagerSubsystem.generated.h"

class UUserWidget;
class AActor;

/**
 * 层级 UI 管理器（栈）：C++ 只管栈和生命周期，逻辑钩子交给 BP 子类写。
 *
 * 用法：
 *  - 在编辑器建 BP_UIManager 继承本类（基类标了 Abstract，引擎只实例化 BP 子类）。
 *  - 蓝图里重写 OnWidgetPushed / OnWidgetPopped 写"开/关界面时"的业务逻辑。
 *  - 取管理器：C++/蓝图都直接 GetGameInstance()->GetSubsystem<UUIManagerSubsystem>()（蓝图用 GameInstance 上的 Get Subsystem 节点）。
 *  - 末尾 = 栈顶 = 当前最上层、应响应输入的那一层。
 */


UCLASS(Blueprintable, Abstract)
class UUIManagerSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	// 入栈：创建 Widget 加到视口，并返回实例（蓝图直接持引用）。ZOrder 越大越靠上。
	UFUNCTION(BlueprintCallable, Category = "UI", meta = (DeterminesOutputType = "WidgetClass"))
	UUserWidget* PushWidget(TSubclassOf<UUserWidget> WidgetClass, int32 ZOrder = 0, AActor* OwnerActor = nullptr);

	UPROPERTY(EditDefaultsOnly, Category = "UI")
	TMap<EHexContentType, TSubclassOf<UUserWidget>> MenuMap;

	// 详情面板映射：选中 Entity 的 EntityType -> 对应详情 Widget 类（City→WBP_CityInfo 等）。
	// 在 BP_UIManager 的 Class Defaults 里填。
	UPROPERTY(EditDefaultsOnly, Category = "UI")
	TMap<EHexContentType, TSubclassOf<UUserWidget>> DetailMap;

	// 选中一个 entity 时调用：按 EntityType 从 DetailMap 取 Widget，显示详情面板并绑 Owner。
	// 换选别的类型会自动替换旧面板；传 null / 无映射则关掉详情面板。
	UFUNCTION(BlueprintCallable, Category = "UI", meta = (DeterminesOutputType = "ReturnValue"))
	UUserWidget* ShowDetailFor(AHexEntity* Entity);

	// 关掉详情面板（点空地 / 取消选中时调）。
	UFUNCTION(BlueprintCallable, Category = "UI")
	void HideDetail();

	UFUNCTION(BlueprintCallable, Category = "UI")
	void SetTopWidgetVisibility(bool IsVisible);
	// 出栈：移除栈顶 Widget 并从视口摘除。栈空则无操作。
	UFUNCTION(BlueprintCallable, Category = "UI")
	void PopWidget();

	// 出栈到只剩栈底（主菜单层）。例如"返回主菜单"用。
	UFUNCTION(BlueprintCallable, Category = "UI")
	void PopToBase();

	// 清空所有 UI：移除栈内全部 Widget 并从视口摘除。建筑/信息面板这类临时覆盖层用，直接全清。
	UFUNCTION(BlueprintCallable, Category = "UI")
	void ClearAllUI();

	// 栈顶 Widget（最上层）。空栈返回 null。
	UFUNCTION(BlueprintPure, Category = "UI")
	UUserWidget* PeekTop() const;

	// 当前栈深（调试用）。
	UFUNCTION(BlueprintPure, Category = "UI")
	int32 GetStackDepth() const;

	// —— 蓝图钩子：开/关界面时你要做的额外事，在 BP_UIManager 里写 ——
	UFUNCTION(BlueprintImplementableEvent, Category = "UI")
	void OnWidgetPushed(UUserWidget* Widget);

	UFUNCTION(BlueprintImplementableEvent, Category = "UI")
	void OnWidgetPopped(UUserWidget* Widget);

private:
	// 栈：末尾 = 栈顶（最上层）。用 TObjectPtr 保证 GC 可见。
	UPROPERTY()
	TArray<TObjectPtr<UUserWidget>> WidgetStack;

	// 当前详情面板实例（一次最多一个，选中别的 entity 时整体替换）。
	UPROPERTY()
	TObjectPtr<UUserWidget> DetailWidget;
};
