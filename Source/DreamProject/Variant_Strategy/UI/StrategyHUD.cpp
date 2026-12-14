// Copyright Epic Games, Inc. All Rights Reserved.


#include "StrategyHUD.h"
#include "StrategyUI.h"
#include "StrategyToastLayer.h"
#include "EnvoyNotice.h"

#include "CanvasItem.h"          // FCanvasTileItem / FCanvasTextItem（右下角信息条：底衬 + 描边文字）
#include "Engine/Canvas.h"       // UCanvas（ClipX / ClipY / StrLen）
#include "Engine/Engine.h"       // UEngine::GetMediumFont()

#include "HexMapSubsystem.h"     // FindTile（格数据：进入代价）
#include "SelectionSubsystem.h"  // 悬停格 HoverCoord / bHasHover + 选中单位（边代价的起点）
#include "HexEntity.h"           // AHexEntity::GetHexCoord（选中单位的格）
#include "Core/HexGridManager.h" // GetEdgeCost（带坡度的边代价）/ HexImpassableCost

void AStrategyHUD::BeginPlay()
{
	Super::BeginPlay();

	// 头顶血条渲染器：没有配置子类就用 C++ 默认实现（参数可在蓝图子类里改）
	if (!BillboardRenderer)
	{
		BillboardRenderer = NewObject<UHexBillboardRenderer>(this);
	}

	UIWidget = CreateWidget<UStrategyUI>(GetOwningPlayerController(), UIWidgetClass);
	check(UIWidget);

	UIWidget->AddToViewport(0);

	// 外交使者图标栏（新）：右侧常驻图标 → 点开大卡。独立叠在主 UI 之上，ZOrder 11。
	bool bEnvoyMounted = false;
	if (bEnableEnvoyNotice)
	{
		UClass* EnvoyClass = EnvoyNoticeLayerClass ? EnvoyNoticeLayerClass.Get() : UEnvoyNoticeLayer::StaticClass();
		if (UEnvoyNoticeLayer* EnvoyLayer = CreateWidget<UEnvoyNoticeLayer>(GetOwningPlayerController(), EnvoyClass))
		{
			EnvoyLayer->AddToViewport(11);
			bEnvoyMounted = true;
		}
	}

	// 旧外交 Toast 层：使者图标栏接管"待决策提议"后不再创建，否则同一件事会提示两次。
	// 回退：把 bEnableEnvoyNotice 取消勾选，这里就会照旧挂载 WBP_ToastLayer。
	if (!bEnvoyMounted && ToastLayerClass)
	{
		if (UStrategyToastLayer* ToastLayer = CreateWidget<UStrategyToastLayer>(GetOwningPlayerController(), ToastLayerClass))
		{
			ToastLayer->AddToViewport(10);
		}
	}
}

void AStrategyHUD::DrawHUD()
{
	Super::DrawHUD();

	// 头顶血条：一次遍历全场实体，Canvas 批量绘制（无 Widget / 无组件，几百单位也不炸）
	if (BillboardRenderer && Canvas)
	{
		BillboardRenderer->DrawHealthBars(GetWorld(), GetOwningPlayerController(), Canvas);
	}

	// 右下角：悬停格 坐标 + 代价（调地形/移动代价时用，见头文件里那段说明）
	if (bShowHoverTileInfo && Canvas)
	{
		DrawHoverTileInfo();
	}
}

void AStrategyHUD::DrawHoverTileInfo()
{
	if (!Canvas)
	{
		return; // 用 AHUD 自身的 Canvas（只从 DrawHUD 调，走到这里它必有效；防御性判一下）
	}

	UWorld* World = GetWorld();
	USelectionSubsystem* Selection = World ? World->GetSubsystem<USelectionSubsystem>() : nullptr;
	if (!Selection || !Selection->bHasHover)
	{
		return; // 光标不在任何格上：整行不画（不留一个空框）
	}
	const FHexCoord Coord = Selection->HoverCoord;

	UHexMapSubsystem* Map = World->GetSubsystem<UHexMapSubsystem>();
	FHexTile Tile;
	if (!Map || !Map->FindTile(Coord, Tile))
	{
		return; // 悬停格不在已生成的网格里（比如地图边界外）
	}

	// 代价分两段，两个数都是既有只读接口给出的，这里只负责拼字：
	//   ① 该格自己的**进入代价**：GetEnterCost()（平地=MoveCost、水=WaterMoveCost、不可通行=哨兵大数）；
	//   ② 若当前**选中有单位**：再加"从选中格跨进这格"的**边代价** GetEdgeCost（含坡度、带上限夹取）——
	//      这正是 A* 用的那个数，也是推演日志里 代价=[…] 的来源；没有选中单位就不显示这一段（起点不明）。
	const float EnterCost = Tile.GetEnterCost();
	FString Line = (EnterCost >= HexImpassableCost)
		? FString::Printf(TEXT("格 (%d,%d)   代价：不可通行"), Coord.Q, Coord.R)
		: FString::Printf(TEXT("格 (%d,%d)   代价 %.2f"), Coord.Q, Coord.R, EnterCost);

	if (const AHexEntity* Selected = Selection->GetSelectedEntity())
	{
		if (const AHexGridManager* Grid = Map->GetGridManager())
		{
			const FHexCoord From = Selected->GetHexCoord();
			Line += FString::Printf(TEXT("   边价 %.2f（自选中 (%d,%d)）"),
				Grid->GetEdgeCost(From, Coord), From.Q, From.R);
		}
	}

	// 排版：贴屏幕右下角（ClipX/ClipY 是画布尺寸），底衬 + 四向描边 —— 与头顶血条同款，
	// 保证在亮天空/雪地/浅色地形上也读得清（`FCanvasTextItem` 只有一层 shadow，不够）。
	UFont* Font = UEngine::GetMediumFont();
	if (!Font)
	{
		return;
	}
	float TextW = 0.f, TextH = 0.f;
	Canvas->StrLen(Font, Line, TextW, TextH);
	TextW *= HoverInfoTextScale;
	TextH *= HoverInfoTextScale;

	constexpr float PadX = 8.f;
	constexpr float PadY = 4.f;
	const FVector2D TopLeft(Canvas->ClipX - TextW - HoverInfoMargin - PadX,
		Canvas->ClipY - TextH - HoverInfoMargin - PadY);

	FCanvasTileItem Backplate(TopLeft - FVector2D(PadX, PadY),
		FVector2D(TextW + PadX * 2.f, TextH + PadY * 2.f), FLinearColor(0.f, 0.f, 0.f, 0.55f));
	Backplate.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Backplate);

	auto MakeItem = [&](float OffX, float OffY, const FLinearColor& Col)
	{
		FCanvasTextItem Item(TopLeft + FVector2D(OffX, OffY), FText::FromString(Line), Font, Col);
		Item.Scale = FVector2D(HoverInfoTextScale, HoverInfoTextScale);
		Item.ShadowColor = FLinearColor(0.f, 0.f, 0.f, 0.f);
		Item.ShadowOffset = FVector2D::ZeroVector;
		return Item;
	};

	// DrawItem 取非常量左值引用，临时对象绑不上 → 先落具名变量（与 HexBillboardRenderer 同款处理）
	const FLinearColor Outline(0.f, 0.f, 0.f, 0.9f);
	FCanvasTextItem OutL = MakeItem(-1.f, 0.f, Outline);
	FCanvasTextItem OutR = MakeItem( 1.f, 0.f, Outline);
	FCanvasTextItem OutT = MakeItem(0.f, -1.f, Outline);
	FCanvasTextItem OutB = MakeItem(0.f,  1.f, Outline);
	Canvas->DrawItem(OutL);
	Canvas->DrawItem(OutR);
	Canvas->DrawItem(OutT);
	Canvas->DrawItem(OutB);

	FCanvasTextItem Main = MakeItem(0.f, 0.f, FLinearColor::White);
	Canvas->DrawItem(Main);
}
