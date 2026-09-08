// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "StrategyPlayerController.generated.h"

class AStrategyPawn;
class UInputMappingContext;
struct FInputActionValue;
class AStrategyHUD;
class UInputAction;

UENUM(BlueprintType)
enum EStrategyInputMode : uint8
{
	SIM_Mouse	UMETA(DisplayName = "Mouse"),
	SIM_Touch	UMETA(DisplayName = "Touch")
};

/**
 *  俯视策略游戏 Player Controller。
 *  仅负责相机控制与输入框架。RTS 单位选框 / 选中 / 移动 / 交互已移除，
 *  后续单位控制由 HexSoldier + SelectionSubsystem 重新实现。
 */
UCLASS(abstract)
class AStrategyPlayerController : public APlayerController
{
	GENERATED_BODY()

protected:

	/** 关联的 Strategy Pawn */
	TObjectPtr<AStrategyPawn> ControlledPawn;

	/** 关联的 Strategy HUD */
	UPROPERTY(BlueprintReadOnly, Category = "Input")
	TObjectPtr<AStrategyHUD> StrategyHUD;

	UPROPERTY(EditAnywhere, Category="Input")
	TEnumAsByte<EStrategyInputMode> InputMode = SIM_Mouse;

	UPROPERTY(EditAnywhere, Category="Input")
	UInputMappingContext* MouseMappingContext;

	UPROPERTY(EditAnywhere, Category="Input")
	UInputMappingContext* TouchMappingContext;

	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* MoveCameraAction;

	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* ZoomCameraAction;

	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* ResetCameraAction;

	/** 按住以拖拽相机（鼠标右键 / 触摸长按） */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* InteractHoldAction;

	/** 触摸第一指（长按拖拽相机 / 点按待重做） */
	UPROPERTY(EditAnywhere, Category="Input")
	UInputAction* TouchPrimaryHoldAction;

	/** 触摸第一指按下起始位置（拖拽相机用） */
	FVector2D StartingInteractionPosition;

	/** 当前相机缩放 */
	float CameraZoom;
	float DefaultZoom;

	UPROPERTY(EditAnywhere, Category = "Camera", meta = (ClampMin = 0, ClampMax = 10000))
	float MinZoomLevel = 1000.0f;

	UPROPERTY(EditAnywhere, Category = "Camera", meta = (ClampMin = 0, ClampMax = 10000))
	float MaxZoomLevel = 2500.0f;

	UPROPERTY(EditAnywhere, Category = "Camera", meta = (ClampMin = 0, ClampMax = 1000))
	float ZoomScaling = 100.0f;

	UPROPERTY(EditAnywhere, Category = "Camera", meta = (ClampMin = 0, ClampMax = 10000))
	float DragMultiplier = 0.1f;

	/** 触摸：第一指按下时刻（区分点按与长按拖拽） */
	float LastTapPressTime = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Touch Input", meta = (ClampMin = 0, ClampMax = 1, Units="s"))
	float TouchTapMaxAllowedTime = 0.15f;

	/** 点击地面用的 trace 通道（未来单位控制重做时复用） */
	UPROPERTY(EditAnywhere, Category = "Selection")
	TEnumAsByte<ETraceTypeQuery> SelectionTraceChannel;

public:

	AStrategyPlayerController();

	virtual void SetupInputComponent() override;
	virtual void OnPossess(APawn* InPawn);

protected:

	void MoveCamera(const FInputActionValue& Value);
	void ZoomCamera(const FInputActionValue& Value);
	void ResetCamera(const FInputActionValue& Value);

	void InteractHoldStarted(const FInputActionValue& Value);
	void InteractHoldTriggered(const FInputActionValue& Value);

	void TouchPrimaryHoldStarted(const FInputActionValue& Value);
	void TouchPrimaryHoldTriggered(const FInputActionValue& Value);

	/** 拖拽相机（鼠标右键 / 触摸长按） */
	void DoDragScrollCommand();

	/** 光标下世界坐标，成功返回 true */
	bool GetLocationUnderCursor(FVector& Location);

	/** 触摸点投影到地面世界坐标 */
	FVector ProjectTouchPointToWorldSpace();
};
