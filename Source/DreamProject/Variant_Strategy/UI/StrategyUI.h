// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "GameFramework/Actor.h"
#include "SubSystem/DiplomacySubsystem.h"   // 保留：避免牵连其它通过本文件间接用到外交类型的代码
#include "StrategyUI.generated.h"

/**
 *  Strategy game UI 基类：栈式界面（菜单 / 详情面板等）都继承它。
 *  - Push 时由 UIManager 自动调用 Init 绑定所属 Actor（即“打开”时机）。
 *  - Pop 时由 UIManager 直接 RemoveFromParent 关闭，无需额外钩子。
 *  - 子类在 BP 里重写 BP_Init 拿 Actor 做自己的初始化。
 *
 *  注意：外交消息 Toast 系统【不】放在这里，避免所有 UI 都背上这套逻辑。
 *  它独立成层 UStrategyToastLayer（见 StrategyToastLayer.h），由 HUD 单独 spawn 叠在主 UI 之上。
 */
UCLASS(abstract)
class UStrategyUI : public UUserWidget
{
	GENERATED_BODY()
	
protected:

	/** 该界面绑定的 Actor，由 Init 传入 */
	UPROPERTY(BlueprintReadOnly, Category="UI")
	AActor* OwningActor = nullptr;

public:

	/** 初始化：绑定所属 Actor（C++ 一定先存好），再触发 BP_Init。Push 时由 UIManager 自动调用。
	 *  声明为 virtual 以便子类（如 HexDetailUI）覆写并扩展头部填充逻辑。 */
	UFUNCTION(BlueprintCallable, Category="UI")
	virtual void Init(AActor* InOwningActor);

	/** BP 子类重写：拿 Actor 做自己的初始化（无需调父级） */
	UFUNCTION(BlueprintImplementableEvent, Category="UI")
	void BP_Init(AActor* InOwningActor);

	/** 取绑定的 Actor（子类只读） */
	UFUNCTION(BlueprintPure, Category="UI")
	AActor* GetOwningActor() const { return OwningActor; }
};
