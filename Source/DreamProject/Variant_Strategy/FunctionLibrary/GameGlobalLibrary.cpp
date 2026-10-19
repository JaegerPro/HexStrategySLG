#include "GameGlobalLibrary.h"
#include "Engine/EngineTypes.h"   // UEngineTypes::ConvertToTraceType
#include "Engine/Engine.h"        // GEngine / FWorldContext（解析当前游戏世界）
#include "StrategyGameMode.h"
#include "StrategyPlayerController.h"
#include "Engine/GameInstance.h"
#include "UIManagerSubsystem.h"
#include "InteractionSubsystem.h"  // UInteractionSubsystem
#include "HighlightSubsystem.h"    // UHighlightSubsystem
#include "Core/HexGridManager.h" // AHexGridManager
#include "SelectionSubsystem.h" // USelectionSubsystem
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

namespace
{
	// 没给 WorldContext 时，取"当前正在跑的那个世界"（PIE / Game）。
	// 单世界游戏足够；多世界（分屏 / 编辑器预览）请用带上下文的重载。
	UWorld* ResolveGameWorld()
	{
		if (!GEngine)
		{
			return nullptr;
		}
		for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
		{
			if (Ctx.WorldType == EWorldType::Game || Ctx.WorldType == EWorldType::PIE)
			{
				if (UWorld* W = Ctx.World())
				{
					return W;
				}
			}
		}
		return nullptr;
	}
}

bool UGameGlobalLibrary::GetTileGroundLocation(const UObject* WorldContextObject, const FHexCoord& Coord, FVector& OutLocation)
{
	OutLocation = FVector::ZeroVector;

	UWorld* World = WorldContextObject
		? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull)
		: nullptr;
	if (!World)
	{
		World = ResolveGameWorld();
	}
	if (!World)
	{
		return false;
	}

	const UHexMapSubsystem* Map = World->GetSubsystem<UHexMapSubsystem>();
	const AHexGridManager* Grid = Map ? Map->GetGridManager() : nullptr;
	if (!Grid)
	{
		return false;
	}

	// 唯一的"格子号 → 贴地世界坐标"实现
	return Grid->GetTileWorldLocationOnTerrain(Coord, OutLocation);
}

bool UGameGlobalLibrary::GetTileGroundLocation(const FHexCoord& Coord, FVector& OutLocation)
{
	return GetTileGroundLocation(static_cast<const UObject*>(nullptr), Coord, OutLocation);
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
