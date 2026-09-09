#include "GameGlobalLibrary.h"
#include "Engine/EngineTypes.h"   // UEngineTypes::ConvertToTraceType
#include "StrategyGameMode.h"
#include "StrategyPlayerController.h"
#include "Engine/GameInstance.h"
#include "SubSystem/UIManagerSubsystem.h"
#include "InteractionSubsystem.h"  // UInteractionSubsystem
#include "HighlightSubsystem.h"    // UHighlightSubsystem
#include "Core/HexGridManager.h" // AHexGridManager
#include "SubSystem/SelectionSubsystem.h" // USelectionSubsystem
#include "HexMapSubsystem.h"    // GetHexMapSubsystem
#include "ArmySubsystem.h"      // GetArmySubsystem
#include "DiplomacySubsystem.h" // GetDiplomacySubsystem

AStrategyGameMode* UGameGlobalLibrary::GetStrategyGameMode(const UObject* WorldContextObject)
{
	return Cast<AStrategyGameMode>(UGameplayStatics::GetGameMode(WorldContextObject));
}

AStrategyPlayerController* UGameGlobalLibrary::GetStrategyPC(const UObject* WorldContextObject)
{
	return Cast<AStrategyPlayerController>(UGameplayStatics::GetPlayerController(WorldContextObject, 0));
}

UHexMapSubsystem* UGameGlobalLibrary::GetHexMapSubsystem(const UObject* WorldContextObject)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UHexMapSubsystem>() : nullptr;
}

UArmySubsystem* UGameGlobalLibrary::GetArmySubsystem(const UObject* WorldContextObject)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UArmySubsystem>() : nullptr;
}

UDiplomacySubsystem* UGameGlobalLibrary::GetDiplomacySubsystem(const UObject* WorldContextObject)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UDiplomacySubsystem>() : nullptr;
}

bool UGameGlobalLibrary::GetHitUnderCursor(const UObject* WorldContextObject, ETraceTypeQuery TraceChannel, FHitResult& OutHit)
{
	return UGameplayStatics::GetPlayerController(WorldContextObject, 0)->GetHitResultUnderCursorByChannel(TraceChannel, true, OutHit);
}

void UGameGlobalLibrary::ResetToNormal(const UObject* WorldContextObject)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	if (!World)
	{
		return;
	}

	// ① 交互模式栈：一步回 Normal（内部 LIFO 逐层广播，向后兼容按模式退出的监听）
	if (UInteractionSubsystem* Interaction = World->GetSubsystem<UInteractionSubsystem>())
	{
		Interaction->PopToMode(EStrategyInteractionMode::Normal);
	}

	// ② UI：清空所有 Widget（含栈底主菜单层），不留临时覆盖层
	if (UGameInstance* GI = UGameplayStatics::GetGameInstance(World))
	{
		if (UUIManagerSubsystem* UI = UGameInstance::GetSubsystem<UUIManagerSubsystem>(GI))
		{
			UI->ClearAllUI();
		}
	}

	// ③ 高光：清空所有规则源（含 Selection / Build / March）
	if (UHighlightSubsystem* Highlight = World->GetSubsystem<UHighlightSubsystem>())
	{
		Highlight->ClearAll();
	}
}

FSelectionSlotData UGameGlobalLibrary::GetSelectionSlot(const UObject* WorldContextObject, ESelectionSlot Slot)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	if (USelectionSubsystem* Sel = World ? World->GetSubsystem<USelectionSubsystem>() : nullptr)
	{
		FSelectionSlotData Data;
		Data.Coord = Sel->GetSlotCoord(Slot);
		Data.Entity = Sel->GetSlotEntity(Slot);
		return Data;
	}
	return FSelectionSlotData{};
}
