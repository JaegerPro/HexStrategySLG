// Copyright Epic Games, Inc. All Rights.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "InteractionSubsystem.generated.h"

/**
 * 游戏内交互模式：区分现在是"正常操作"还是"建造放置"。
 * 注意这跟输入设备 (SIM_Mouse / SIM_Touch) 是两码事——它描述「玩家当前在干嘛」。
 * 这是「现在是不是建造模式」的唯一真相，C++ 和蓝图都读它。
 * 原定义在 StrategyPlayerController.h，已搬入本子系统，使 PC 不再持有任何交互模式逻辑。
 */
UENUM(BlueprintType)
enum class EStrategyInteractionMode : uint8
{
	Normal	UMETA(DisplayName = "正常"),
	UI		UMETA(DisplayName = "UI"),
	Build	UMETA(DisplayName = "建造"),
	March	UMETA(DisplayName = "行军"),
};

/**
 * 交互模式状态：用「栈」管理嵌套模式。
 * 栈底固定 Normal（不能弹出），栈顶 = 当前模式。蓝图只做只读查询，进出栈由本子系统负责。
 * 这样 Normal → UI → Build 取消时，Build 弹掉回到 UI，UI 再弹掉回到 Normal，不会错乱；
 * 想一步回 Normal 用 PopToMode(Normal)。
 */
USTRUCT(BlueprintType)
struct FStrategyInteractionState
{
	GENERATED_BODY()

	// 模式栈：Stack[0] 永远为 Normal（栈底），最后一个元素是当前模式
	UPROPERTY(BlueprintReadOnly, Category = "Interaction")
	TArray<EStrategyInteractionMode> Stack;

	// 当前交互模式（栈顶）。栈为空时退回 Normal。
	EStrategyInteractionMode GetCurrentMode() const
	{
		return Stack.Num() > 0 ? Stack.Last() : EStrategyInteractionMode::Normal;
	}

	// 当前是否处于指定模式（比较栈顶）。
	bool IsInMode(EStrategyInteractionMode Mode) const
	{
		return GetCurrentMode() == Mode;
	}
};

// 模式切换广播（进入/退出都触发）：高光等纯视觉协调器订阅它按新模式重算。蓝图与 C++ 都走此委托（PC 不再有 BP 钩子）。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnInteractionModeChanged, EStrategyInteractionMode, NewMode, EStrategyInteractionMode, OldMode);

/**
 * 交互模式栈（World 级）。从 PC 搬来，跟随当前关卡生命周期，关卡切换自动重建。
 * 唯一真相，现由本子系统独占：PC 不再持有任何交互模式逻辑/转发/钩子。
 * 栈底固定 Normal，进出用 Push/Pop/PopToMode，不要直接改 Stack。
 */
UCLASS(Blueprintable, Abstract)
class UInteractionSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	// 进入指定模式（压栈）。与当前模式相同则忽略。变化后触发 OnInteractionModeChanged。
	UFUNCTION(BlueprintCallable, Category = "Interaction")
	void PushInteractionMode(EStrategyInteractionMode NewMode);

	// 退回上一层（弹栈，不会弹掉栈底 Normal）。返回退出前的模式。
	UFUNCTION(BlueprintCallable, Category = "Interaction")
	EStrategyInteractionMode PopInteractionMode();

	// 回退到指定模式到栈顶；若栈里没有该模式，则回退到底 Normal（永不出栈底）。返回回退后的当前模式。
	// 场景：军->UI->建造 建完后想直接回 Normal，调 PopToMode(Normal) 一步到位。
	UFUNCTION(BlueprintCallable, Category = "Interaction")
	EStrategyInteractionMode PopToMode(EStrategyInteractionMode TargetMode);

	// 当前模式（栈顶）。
	UFUNCTION(BlueprintPure, Category = "Interaction")
	EStrategyInteractionMode GetCurrentInteractionMode() const { return InteractionState.GetCurrentMode(); }

	// 当前是否处于指定模式。
	UFUNCTION(BlueprintPure, Category = "Interaction")
	bool IsInInteractionMode(EStrategyInteractionMode Mode) const { return InteractionState.IsInMode(Mode); }

	// 模式变化广播（Push/Pop/PopToMode 造成栈顶变化时触发；PopToMode 逐层 LIFO 广播，每层退出发一次）。高光协调器订阅它重算。
	UPROPERTY(BlueprintAssignable, Category = "Interaction")
	FOnInteractionModeChanged OnInteractionModeChanged;

private:
	void BroadcastModeChanged(EStrategyInteractionMode NewMode, EStrategyInteractionMode OldMode);

	UPROPERTY()
	FStrategyInteractionState InteractionState;
};
