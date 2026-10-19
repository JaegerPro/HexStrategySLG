// MessageLogWidget.cpp - 右下角消息播报条实现

#include "MessageLogWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "TimerManager.h"
#include "VariantStrategyLog.h"

// 心跳间隔（秒）：淡出精度与开销的折中。
static constexpr float MessageLogTickRate = 0.1f;

// Slate 控件由 Super::RebuildWidget() 按 WidgetTree 生成，且它早于 NativeConstruct——
// 所以自建的布局必须在这里备好，否则后加的 RootWidget 不会变成画面上的东西（表现为"挂了没反应"）。
TSharedRef<SWidget> UMessageLogWidget::RebuildWidget()
{
	BuildLayout();
	return Super::RebuildWidget();
}

void UMessageLogWidget::NativeConstruct()
{
	Super::NativeConstruct();

	BuildLayout();

	if (UMessageSubsystem* MsgSys = GetMessageSubsystem())
	{
		MsgSys->OnMessageAdded.AddDynamic(this, &UMessageLogWidget::HandleMessageAdded);
		// 进场先补最近几行历史，避免刚打开时一片空白、看不出局势。
		for (const FHexMessage& M : MsgSys->GetRecentMessages(MaxLines))
		{
			ShowMessage(M);
		}
		UE_LOG(LogVariantStrategy, Log, TEXT("[消息UI] 播报条就绪: 容器=%s, 已补历史=%d 条, 控件尺寸=%s"),
			LineBox ? TEXT("正常") : TEXT("缺失!"), Lines.Num(),
			*GetCachedGeometry().GetLocalSize().ToString());
	}
	else
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[消息UI] 播报条就绪失败: 拿不到 UMessageSubsystem（当前 World 里没有该子系统）"));
	}

	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(TickTimerHandle, this, &UMessageLogWidget::TickLines,
		                                  MessageLogTickRate, true);
	}
}

void UMessageLogWidget::NativeDestruct()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(TickTimerHandle);
	}
	if (UMessageSubsystem* MsgSys = GetMessageSubsystem())
	{
		MsgSys->OnMessageAdded.RemoveDynamic(this, &UMessageLogWidget::HandleMessageAdded);
	}
	Lines.Reset();
	Super::NativeDestruct();
}

namespace
{
	// 统一"锚右下 + 自适应大小"的槽设置（自建画布与蓝图自带画布共用）。
	void AnchorToBottomRight(UCanvasPanel* Canvas, UWidget* Child)
	{
		UCanvasPanelSlot* PanelSlot = Canvas->AddChildToCanvas(Child);
		PanelSlot->SetAnchors(FAnchors(1.0f, 1.0f));
		PanelSlot->SetAlignment(FVector2D(1.0f, 1.0f));
		PanelSlot->SetPosition(FVector2D(-24.0f, -24.0f));
		PanelSlot->SetAutoSize(true);
	}
}

void UMessageLogWidget::BuildLayout()
{
	if (LineBox || !WidgetTree)
	{
		return;   // 已构建过：RebuildWidget 与 NativeConstruct 都会调，保持幂等
	}

	// 已被当子控件放进别的界面（根是蓝图自带画布）→ 直接用它的画布，锚右下。
	if (UCanvasPanel* HostCanvas = Cast<UCanvasPanel>(WidgetTree->RootWidget))
	{
		LineBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MessageLineBox"));
		AnchorToBottomRight(HostCanvas, LineBox);
		return;
	}

	// 根是别的容器（Overlay / VerticalBox…）→ 交由其自身布局摆放，不自作主张。
	if (UPanelWidget* Root = Cast<UPanelWidget>(WidgetTree->RootWidget))
	{
		LineBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MessageLineBox"));
		Root->AddChild(LineBox);
		return;
	}

	// 空 Widget：C++ 自建画布，蓝图里不必摆任何控件。
	UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
	WidgetTree->RootWidget = Canvas;
	LineBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MessageLineBox"));
	AnchorToBottomRight(Canvas, LineBox);
}

void UMessageLogWidget::ShowMessage(const FHexMessage& Msg)
{
	if (!LineBox || !WidgetTree)
	{
		return;
	}

	UTextBlock* Line = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Line->SetText(bUseDisplayText ? Msg.DisplayText : Msg.Text);
	FSlateFontInfo Font = Line->GetFont();
	Font.Size = FontSize;
	Line->SetFont(Font);
	Line->SetColorAndOpacity(FSlateColor(ColorFor(Msg)));
	Line->SetJustification(ETextJustify::Right);
	Line->SetAutoWrapText(false);
	// 描边：右下角常压在地图/UI 上，浅色文字没阴影会看不清。
	Line->SetShadowOffset(FVector2D(1.0f, 1.0f));
	Line->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
	LineBox->AddChildToVerticalBox(Line);

	Lines.Add(FMessageLine{ Line, Msg.bNeedsDecision ? 0.0f : LineLifeTime });

	while (Lines.Num() > MaxLines)
	{
		RemoveLine(0);
	}
}

void UMessageLogWidget::RemoveLine(int32 Index)
{
	if (!Lines.IsValidIndex(Index))
	{
		return;
	}
	if (UTextBlock* Text = Lines[Index].Text.Get())
	{
		Text->RemoveFromParent();
	}
	Lines.RemoveAt(Index);
}

void UMessageLogWidget::TickLines()
{
	// 自愈：被当子控件塞进别的界面、但那个位置根本没给尺寸（0×0，等于一个点）时，自己挪到视口全屏显示。
	// 消息能不能显示不该取决于别人页面的布局，所以这里自己解决，不用去改蓝图。
	if (!bEscapedToViewport && GetParent() && GetCachedGeometry().GetLocalSize().IsNearlyZero())
	{
		bEscapedToViewport = true;
		RemoveFromParent();
		AddToViewport(100);
		UE_LOG(LogVariantStrategy, Log, TEXT("[消息UI] 所在位置尺寸为 0，已自动改为全屏视口显示"));
	}

	for (int32 i = Lines.Num() - 1; i >= 0; --i)
	{
		FMessageLine& Line = Lines[i];
		UTextBlock* Text = Line.Text.Get();
		if (!Text)
		{
			Lines.RemoveAt(i);
			continue;
		}
		if (Line.Remain <= 0.0f)
		{
			continue;   // 0 = 常驻（需拍板的消息）
		}

		Line.Remain -= MessageLogTickRate;
		if (Line.Remain <= 0.0f)
		{
			RemoveLine(i);
			continue;
		}
		if (FadeTime > 0.0f && Line.Remain <= FadeTime)
		{
			Text->SetRenderOpacity(FMath::Max(Line.Remain / FadeTime, 0.0f));
		}
	}
}

void UMessageLogWidget::HandleMessageAdded(FHexMessage Msg)
{
	ShowMessage(Msg);
}

FLinearColor UMessageLogWidget::ColorFor(const FHexMessage& Msg) const
{
	switch (Msg.Severity)
	{
	case EHexMessageSeverity::Warning:  return WarningColor;
	case EHexMessageSeverity::Critical: return CriticalColor;
	default:                            return InfoColor;
	}
}

UMessageSubsystem* UMessageLogWidget::GetMessageSubsystem() const
{
	UWorld* World = GetWorld();
	return World ? World->GetSubsystem<UMessageSubsystem>() : nullptr;
}
