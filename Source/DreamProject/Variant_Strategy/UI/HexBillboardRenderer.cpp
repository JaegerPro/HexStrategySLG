// HexBillboardRenderer.cpp - 头顶血条渲染器实现（HUD Canvas 批量绘制，无 Widget / 无组件）

#include "HexBillboardRenderer.h"

#include "CanvasItem.h"                 // FCanvasTileItem（纯色矩形，可批处理的轻量绘制项）
#include "Engine/Canvas.h"               // UCanvas（ClipX/ClipY/Project）
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"

#include "HexMapSubsystem.h"             // 遍历场上全部实体
#include "HexEntity.h"                   // GetHealthPercent / FactionColors / Info
#include "HexSoldier.h"                  // 军队 -> 军粮条（GetFoodPercent）
#include "HexCity.h"                     // 城池 -> 城防条（GetHealthPercent）
#include "HexBuilding.h"                 // 建筑 -> 耐久条（GetHealthPercent）
#include "Engine/Engine.h"               // UEngine::GetSmallFont()

namespace
{
	/** 按类型决定该实体头顶条显示什么；不显示则返回负值。 */
	float ResolveBarRatio(const AHexEntity* Entity, bool bShowSoldier, bool bShowCity, bool bShowBuilding)
	{
		if (!Entity)
		{
			return -1.f;
		}

		// 判定顺序：士兵 -> 城池 -> 建筑（三者互斥，都派生自 AHexGarrisonEntity / AHexEntity）
		if (const AHexSoldier* Soldier = Cast<AHexSoldier>(Entity))
		{
			// 三国志14：部队头顶条 = 军粮剩余天数（不是兵力、不是血量）
			return bShowSoldier ? Soldier->GetFoodPercent() : -1.f;
		}
		if (const AHexCity* City = Cast<AHexCity>(Entity))
		{
			// 城池头顶条 = 城防耐久（被攻城时实时掉）
			return bShowCity ? City->GetHealthPercent() : -1.f;
		}
		if (const AHexBuilding* Building = Cast<AHexBuilding>(Entity))
		{
			return bShowBuilding ? Building->GetHealthPercent() : -1.f;
		}
		return -1.f;
	}
}

void UHexBillboardRenderer::DrawHealthBars(UWorld* World, APlayerController* PC, UCanvas* Canvas)
{
	if (!World || !Canvas || !PC)
	{
		return;
	}

	UHexMapSubsystem* MapSys = World->GetSubsystem<UHexMapSubsystem>();
	if (!MapSys)
	{
		return;
	}

	// 视点位置（距离剔除用）：优先相机，回退视目标
	FVector ViewLoc = FVector::ZeroVector;
	if (PC->PlayerCameraManager)
	{
		ViewLoc = PC->PlayerCameraManager->GetCameraLocation();
	}
	else if (AActor* ViewTarget = PC->GetViewTarget())
	{
		ViewLoc = ViewTarget->GetActorLocation();
	}

	const float SizeX = Canvas->ClipX;
	const float SizeY = Canvas->ClipY;
	const float MaxDistSq = MaxDrawDistance > 0.f ? MaxDrawDistance * MaxDrawDistance : -1.f;

	// 文本字体取一次复用（避免每个实体重复取）
	UFont* SmallFont = bShowTroopText ? UEngine::GetSmallFont() : nullptr;

	int32 Drawn = 0;

	// 注：GetAllEntities() 每帧构造一次数组（几百个指针，开销远小于任何 Widget 方案）；
	// 若将来实体数上万需要极致优化，可改为复用成员缓冲的 Collect 版本。
	for (AHexEntity* Entity : MapSys->GetAllEntities())
	{
		// 隐藏实体不画（含对象池中停用待复用的兵）
		if (!Entity || Entity->IsHidden())
		{
			continue;
		}
		if (Drawn >= MaxBarsPerFrame)
		{
			break;
		}

		const float Ratio = ResolveBarRatio(Entity, bShowSoldierBars, bShowCityBars, bShowBuildingBars);
		if (Ratio < 0.f)
		{
			continue;
		}
		if (bHideWhenFull && Ratio >= 1.f)
		{
			continue;
		}

		const FVector WorldPos = Entity->GetActorLocation() + FVector(0.f, 0.f, WorldOffsetZ);

		// 距离剔除
		if (MaxDistSq > 0.f && FVector::DistSquared(WorldPos, ViewLoc) > MaxDistSq)
		{
			continue;
		}

		// 投影到屏幕：Z <= 0 表示在相机背后
		const FVector Proj = Canvas->Project(WorldPos);
		if (Proj.Z <= 0.f)
		{
			continue;
		}

		const FVector2D ScreenPos(Proj.X, Proj.Y);
		if (ScreenPos.X < -ScreenMargin || ScreenPos.X > SizeX + ScreenMargin ||
			ScreenPos.Y < -ScreenMargin || ScreenPos.Y > SizeY + ScreenMargin)
		{
			continue;
		}

		// 前景条颜色：阵营色 或 按剩余量渐变
		FLinearColor BarColor = FallbackFactionColor;
		if (bUseFactionColor)
		{
			if (const FLinearColor* FactionCol = Entity->FactionColors.Find(Entity->Info.OwnerFaction))
			{
				BarColor = *FactionCol;
			}
		}
		else
		{
			BarColor = FMath::Lerp(LowColor, HighColor, FMath::Clamp(Ratio, 0.f, 1.f));
		}
		BarColor.A = 1.f;

		const float X = ScreenPos.X - BarWidth * 0.5f;
		const float Y = ScreenPos.Y;

		// 底条（半透明黑底，保证前景在任何背景上可读）
		FCanvasTileItem Bg(FVector2D(X, Y), FVector2D(BarWidth, BarHeight), BackgroundColor);
		Bg.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Bg);

		// 填充条（按比例）
		const float FillW = BarWidth * FMath::Clamp(Ratio, 0.f, 1.f);
		if (FillW > 0.f)
		{
			FCanvasTileItem Fg(FVector2D(X, Y), FVector2D(FillW, BarHeight), BarColor);
			Fg.BlendMode = SE_BLEND_Translucent;
			Canvas->DrawItem(Fg);
		}

		// 条下方一行文本：士兵=兵力、城池=守军、建筑=建造进度/耐久
		if (SmallFont)
		{
			FString Label;
			if (const AHexSoldier* Soldier = Cast<AHexSoldier>(Entity))
			{
				Label = FString::Printf(TEXT("%d"), Soldier->GetTroops());
			}
			else if (const AHexCity* City = Cast<AHexCity>(Entity))
			{
				Label = FString::Printf(TEXT("%d"), City->GetGarrison());
			}
			else if (const AHexBuilding* Building = Cast<AHexBuilding>(Entity))
			{
				if (!Building->bCompleted)
				{
					Label = FString::Printf(TEXT("建造 %d%%"), FMath::RoundToInt(Building->GetBuildProgress() * 100.f));
				}
				else
				{
					Label = FString::Printf(TEXT("%d%%"), FMath::RoundToInt(Building->GetHealthPercent() * 100.f));
				}
			}

			if (!Label.IsEmpty())
			{
				FCanvasTextItem TextItem(FVector2D(ScreenPos.X, Y + BarHeight + 2.f), FText::FromString(Label), SmallFont, TextColor);
				TextItem.bCentreX = true;
				TextItem.ShadowColor = TextShadowColor;
				TextItem.ShadowOffset = FVector2D(1.f, 1.f);
				Canvas->DrawItem(TextItem);
			}
		}

		++Drawn;
	}
}
