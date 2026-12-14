// EnvoyNotice.cpp - 使者通知实现（图标 → 大卡）。
// 显示部分（Icon / Card）只认 FEnvoyNotice；外交适配集中在文件末尾两个函数。

#include "EnvoyNotice.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "HexCommandPlayerSubsystem.h"   // 回放中不弹需决策的 UI
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "VariantStrategyLog.h"

namespace
{
	// 按底色亮度选黑/白文字，避免深色阵营色上黑字看不清、浅色上白字看不见。
	FSlateColor ContrastTextColor(const FLinearColor& Background)
	{
		const float Luma = 0.299f * Background.R + 0.587f * Background.G + 0.114f * Background.B;
		return FSlateColor(Luma > 0.55f
			? FLinearColor(0.05f, 0.05f, 0.06f, 1.f)
			: FLinearColor(1.f, 1.f, 1.f, 1.f));
	}

	FSlateFontInfo BoldFont(int32 Size)
	{
		return FCoreStyle::GetDefaultFontStyle("Bold", Size);
	}

	FSlateFontInfo RegularFont(int32 Size)
	{
		return FCoreStyle::GetDefaultFontStyle("Regular", Size);
	}

	/** 纯色圆块画刷：圆角半径取直径的一半就是正圆（不依赖任何美术资源）。 */
	FSlateBrush MakeCircleBrush(const FLinearColor& Color, float Diameter)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.TintColor = FSlateColor(Color);
		Brush.ImageSize = FVector2D(Diameter, Diameter);
		const float R = Diameter * 0.5f;
		Brush.OutlineSettings.CornerRadii = FVector4(R, R, R, R);
		Brush.OutlineSettings.Width = 0.f;
		return Brush;
	}

	/** 造一个"带文字的按钮"（C++ 兜底样式用）。
	 *  ButtonSlot 的 padding 必须在 AddChild 之后从返回的 Slot 上设，否则文字贴边。 */
	UButton* MakeTextButton(UWidgetTree* Tree, const FName& Name, const FText& Label,
	                        const FLinearColor& Color, const FSlateFontInfo& Font)
	{
		UButton* Button = Tree->ConstructWidget<UButton>(UButton::StaticClass(), Name);
		Button->SetBackgroundColor(Color);

		UTextBlock* Text = Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		Text->SetText(Label);
		Text->SetFont(Font);
		Text->SetColorAndOpacity(FSlateColor(FLinearColor::White));

		if (UButtonSlot* Slot = Cast<UButtonSlot>(Button->AddChild(Text)))
		{
			Slot->SetPadding(FMargin(20.f, 9.f));
			Slot->SetHorizontalAlignment(HAlign_Center);
			Slot->SetVerticalAlignment(VAlign_Center);
		}
		return Button;
	}

	/** 回放中不弹需决策的 UI：回放会重演历史外交事件，且此时玩家做的决定改不了当下。 */
	bool IsReplayPlaying(const UWorld* World)
	{
		if (const UHexCommandPlayerSubsystem* Player = World ? World->GetSubsystem<UHexCommandPlayerSubsystem>() : nullptr)
		{
			return Player->IsPlaying();
		}
		return false;
	}
}

// —— FEnvoyNotice ——

FText FEnvoyNotice::GetAvatarLetter() const
{
	// 聚合图标用 AvatarLabel 直接显示条数（可能多位数字），不截首字。
	if (!AvatarLabel.IsEmpty())
	{
		return AvatarLabel;
	}
	const FString S = Speaker.ToString();
	return FText::FromString(S.IsEmpty() ? TEXT("?") : S.Left(1));
}

// —— UEnvoyIconWidget ——

TSharedRef<SWidget> UEnvoyIconWidget::RebuildWidget()
{
	if (!bLayoutReady)
	{
		bLayoutReady = true;
		// 蓝图摆了 BtnIcon/AvatarText 就直接用；没摆则 C++ 建兜底样式（不建蓝图也能看到效果）。
		if (!BtnIcon || !AvatarText)
		{
			BuildFallbackLayout();
		}
	}
	return Super::RebuildWidget();
}

void UEnvoyIconWidget::BuildFallbackLayout()
{
	if (!WidgetTree)
	{
		return;
	}

	UCanvasPanel* Canvas = Cast<UCanvasPanel>(WidgetTree->RootWidget);
	if (!Canvas)
	{
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("IconRootCanvas"));
		if (WidgetTree->RootWidget)
		{
			if (UPanelWidget* RootPanel = Cast<UPanelWidget>(WidgetTree->RootWidget))
			{
				RootPanel->AddChild(Canvas);
			}
		}
		else
		{
			WidgetTree->RootWidget = Canvas;
		}
	}

	// SizeBox 撑出固定尺寸（AutoSize 的 Canvas 槽下，没有它按钮会缩成 0）。
	USizeBox* SizeBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("IconSizeBox"));
	SizeBox->SetWidthOverride(FallbackSize.X);
	SizeBox->SetHeightOverride(FallbackSize.Y);

	BtnIcon = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("BtnIcon"));
	BtnIcon->SetBackgroundColor(FLinearColor(1.f, 1.f, 1.f, 0.f));   // 按钮本身透明，颜色交给 Border

	AvatarBorder = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("AvatarBorder"));
	AvatarBorder->SetPadding(FMargin(0.f));
	AvatarBorder->SetBrush(MakeCircleBrush(CurrentNotice.Accent, FallbackSize.X));

	AvatarText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("AvatarText"));
	AvatarText->SetText(FText::FromString(TEXT("?")));
	AvatarText->SetFont(BoldFont(24));
	AvatarText->SetColorAndOpacity(FSlateColor(FLinearColor::White));
	AvatarText->SetJustification(ETextJustify::Center);

	AvatarBorder->SetContent(AvatarText);
	BtnIcon->AddChild(AvatarBorder);
	SizeBox->AddChild(BtnIcon);

	if (UCanvasPanelSlot* CanvasSlot = Canvas->AddChildToCanvas(SizeBox))
	{
		CanvasSlot->SetAutoSize(true);
	}
}

void UEnvoyIconWidget::SetupNotice(const FEnvoyNotice& Notice)
{
	CurrentNotice = Notice;

	// 兜底样式：底色 + 首字（蓝图重写 SetupIcon 可完全覆盖）。
	if (AvatarBorder)
	{
		AvatarBorder->SetBrushColor(Notice.Accent);
	}
	if (AvatarText)
	{
		const FText Label = Notice.GetAvatarLetter();
		AvatarText->SetText(Label);
		// 数字位数多时自动缩字号（"3" 用 24，"12" 用 20，"100+" 用 15），避免溢出圆块。
		const int32 Len = Label.ToString().Len();
		AvatarText->SetFont(BoldFont(Len >= 3 ? 15 : (Len == 2 ? 19 : 24)));
		AvatarText->SetColorAndOpacity(ContrastTextColor(Notice.Accent));
	}

	// 兜底按钮点击只绑一次（控件可能在 RebuildWidget 里才被创建，不能放 NativeOnInitialized）。
	if (BtnIcon && !bButtonBound)
	{
		BtnIcon->OnClicked.AddDynamic(this, &UEnvoyIconWidget::HandleClicked);
		bButtonBound = true;
	}

	// 悬停提示：圆块上只有首字，鼠标停一下能看到全名与来意（不用先点开）。
	if (BtnIcon)
	{
		BtnIcon->SetToolTipText(Notice.Line.IsEmpty()
			? Notice.Speaker
			: FText::Format(NSLOCTEXT("Envoy", "IconTip", "{0}：{1}"), Notice.Speaker, Notice.Line));
	}

	SetupIcon(Notice);
}

void UEnvoyIconWidget::HandleClicked()
{
	if (OwningLayer)
	{
		OwningLayer->NotifyIconClicked(CurrentNotice.NoticeId);
	}
}

// —— UEnvoyCardWidget ——

TSharedRef<SWidget> UEnvoyCardWidget::RebuildWidget()
{
	if (!bLayoutReady)
	{
		bLayoutReady = true;
		if (!BtnAccept || !SpeakerText)
		{
			BuildFallbackLayout();
		}
	}
	return Super::RebuildWidget();
}

void UEnvoyCardWidget::BuildFallbackLayout()
{
	if (!WidgetTree)
	{
		return;
	}

	UCanvasPanel* Canvas = Cast<UCanvasPanel>(WidgetTree->RootWidget);
	if (!Canvas)
	{
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("CardRootCanvas"));
		if (WidgetTree->RootWidget)
		{
			if (UPanelWidget* RootPanel = Cast<UPanelWidget>(WidgetTree->RootWidget))
			{
				RootPanel->AddChild(Canvas);
			}
		}
		else
		{
			WidgetTree->RootWidget = Canvas;
		}
	}

	CardBorder = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("CardBorder"));
	CardBorder->SetBrushColor(FLinearColor(0.03f, 0.03f, 0.05f, 0.94f));
	CardBorder->SetPadding(FMargin(30.f, 26.f));

	UVerticalBox* Box = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("CardBox"));

	SpeakerText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("SpeakerText"));
	SpeakerText->SetFont(BoldFont(30));
	SpeakerText->SetColorAndOpacity(FSlateColor(FLinearColor(1.f, 0.85f, 0.45f)));
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(SpeakerText))
	{
		S->SetPadding(FMargin(0.f, 0.f, 0.f, 12.f));
	}

	LineText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("LineText"));
	LineText->SetFont(RegularFont(20));
	LineText->SetColorAndOpacity(FSlateColor(FLinearColor(0.88f, 0.90f, 0.94f)));
	LineText->SetAutoWrapText(true);
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(LineText))
	{
		S->SetPadding(FMargin(0.f, 0.f, 0.f, 14.f));
	}

	BodyText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("BodyText"));
	BodyText->SetFont(RegularFont(17));
	BodyText->SetColorAndOpacity(FSlateColor(FLinearColor(0.66f, 0.70f, 0.76f)));
	BodyText->SetAutoWrapText(true);
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(BodyText))
	{
		S->SetPadding(FMargin(0.f, 0.f, 0.f, 24.f));
	}

	UHorizontalBox* ButtonRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("CardButtonRow"));
	BtnAccept = MakeTextButton(WidgetTree, TEXT("BtnAccept"), FText::FromString(TEXT("应允")),
		FLinearColor(0.15f, 0.48f, 0.26f, 1.f), RegularFont(18));
	BtnReject = MakeTextButton(WidgetTree, TEXT("BtnReject"), FText::FromString(TEXT("婉拒")),
		FLinearColor(0.52f, 0.18f, 0.18f, 1.f), RegularFont(18));
	BtnClose = MakeTextButton(WidgetTree, TEXT("BtnClose"), FText::FromString(TEXT("关闭")),
		FLinearColor(0.24f, 0.24f, 0.28f, 1.f), RegularFont(18));

	if (UHorizontalBoxSlot* S = ButtonRow->AddChildToHorizontalBox(BtnAccept))
	{
		S->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
	}
	if (UHorizontalBoxSlot* S = ButtonRow->AddChildToHorizontalBox(BtnReject))
	{
		S->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
	}
	ButtonRow->AddChildToHorizontalBox(BtnClose);

	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(ButtonRow))
	{
		S->SetPadding(FMargin(0.f));
	}

	CardBorder->SetContent(Box);

	// 居中：锚点 0.5/0.5 + 自身居中，大卡永远在屏幕正中。
	if (UCanvasPanelSlot* CanvasSlot = Canvas->AddChildToCanvas(CardBorder))
	{
		CanvasSlot->SetAnchors(FAnchors(0.5f, 0.5f));
		CanvasSlot->SetAlignment(FVector2D(0.5f, 0.5f));
		CanvasSlot->SetAutoSize(true);
	}
}

void UEnvoyCardWidget::SetupNotice(const FEnvoyNotice& Notice)
{
	CurrentNotice = Notice;

	if (SpeakerText)
	{
		SpeakerText->SetText(Notice.Speaker);
	}

	// 有台词：正文单独一行显示提议内容；没台词：台词位置直接放正文，避免重复。
	if (LineText)
	{
		LineText->SetText(Notice.Line.IsEmpty() ? Notice.Body : Notice.Line);
	}
	if (BodyText)
	{
		BodyText->SetText(Notice.Body);
		BodyText->SetVisibility(Notice.Line.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
	}

	// 卡底色带一点阵营色，和图标呼应（很淡，不影响文字可读性）。
	if (CardBorder)
	{
		CardBorder->SetBrushColor(FLinearColor(
			Notice.Accent.R * 0.10f, Notice.Accent.G * 0.10f, Notice.Accent.B * 0.10f, 0.95f));
	}

	const ESlateVisibility DecisionVis = Notice.bCanDecide ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	if (BtnAccept)
	{
		BtnAccept->SetVisibility(DecisionVis);
	}
	if (BtnReject)
	{
		BtnReject->SetVisibility(DecisionVis);
	}

	// 按钮点击只绑一次。
	if (!bButtonsBound)
	{
		if (BtnAccept)
		{
			BtnAccept->OnClicked.AddDynamic(this, &UEnvoyCardWidget::HandleAcceptClicked);
		}
		if (BtnReject)
		{
			BtnReject->OnClicked.AddDynamic(this, &UEnvoyCardWidget::HandleRejectClicked);
		}
		if (BtnClose)
		{
			BtnClose->OnClicked.AddDynamic(this, &UEnvoyCardWidget::HandleCloseClicked);
		}
		bButtonsBound = true;
	}

	SetupCard(Notice);
}

void UEnvoyCardWidget::Accept()
{
	if (OwningLayer)
	{
		OwningLayer->NotifyCardDecided(CurrentNotice.NoticeId, true);
	}
	else
	{
		CloseCard();
	}
}

void UEnvoyCardWidget::Reject()
{
	if (OwningLayer)
	{
		OwningLayer->NotifyCardDecided(CurrentNotice.NoticeId, false);
	}
	else
	{
		CloseCard();
	}
}

void UEnvoyCardWidget::CloseCard()
{
	// 关闭 = 不做决定：只把卡收起来，图标保留（玩家之后还能点开）。
	if (OwningLayer)
	{
		OwningLayer->NotifyCardClosed(this);
	}
	RemoveFromParent();
}

void UEnvoyCardWidget::HandleAcceptClicked()
{
	Accept();
}

void UEnvoyCardWidget::HandleRejectClicked()
{
	Reject();
}

void UEnvoyCardWidget::HandleCloseClicked()
{
	CloseCard();
}

// —— UEnvoyNoticeLayer ——

TSharedRef<SWidget> UEnvoyNoticeLayer::RebuildWidget()
{
	// 蓝图根为空时自建画布（蓝图里不必摆任何控件）。
	if (WidgetTree && !WidgetTree->RootWidget)
	{
		WidgetTree->RootWidget = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("EnvoyRootCanvas"));
	}
	BuildLayout();
	return Super::RebuildWidget();
}

void UEnvoyNoticeLayer::BuildLayout()
{
	if (IconBar || !WidgetTree)
	{
		return;   // 幂等：RebuildWidget 与 NativeConstruct 都会调
	}

	IconBar = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("EnvoyIconBar"));
	IconBar->SetVisibility(ESlateVisibility::SelfHitTestInvisible);   // 空白处不挡鼠标，图标仍可点

	bool bAdded = false;
	if (UCanvasPanel* Root = Cast<UCanvasPanel>(GetRootWidget()))
	{
		if (UCanvasPanelSlot* CanvasSlot = Root->AddChildToCanvas(IconBar))
		{
			CanvasSlot->SetAnchors(FAnchors(1.f, 0.f, 1.f, 0.f));   // 右上
			CanvasSlot->SetAlignment(FVector2D(1.f, 0.f));
			CanvasSlot->SetAutoSize(true);
			CanvasSlot->SetPosition(IconBarOffset);
			bAdded = true;
		}
	}
	else if (UPanelWidget* RootPanel = Cast<UPanelWidget>(GetRootWidget()))
	{
		RootPanel->AddChild(IconBar);
		bAdded = true;
	}

	if (!bAdded)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[使者] 图标栏没有可用的根节点，使者 UI 已禁用"));
	}
}

void UEnvoyNoticeLayer::NativeConstruct()
{
	Super::NativeConstruct();

	BuildLayout();

	if (bAutoListenDiplomacy)
	{
		if (UWorld* W = GetWorld())
		{
			if (UDiplomacySubsystem* Dip = W->GetSubsystem<UDiplomacySubsystem>())
			{
				Dip->OnDiplomacyMessageAdded.AddDynamic(this, &UEnvoyNoticeLayer::OnDiplomacyMessageAdded);
			}
		}
	}
}

void UEnvoyNoticeLayer::NativeDestruct()
{
	if (UWorld* W = GetWorld())
	{
		if (UDiplomacySubsystem* Dip = W->GetSubsystem<UDiplomacySubsystem>())
		{
			Dip->OnDiplomacyMessageAdded.RemoveDynamic(this, &UEnvoyNoticeLayer::OnDiplomacyMessageAdded);
		}
	}
	CloseActiveCard();
	Super::NativeDestruct();
}

void UEnvoyNoticeLayer::AddNotice(const FEnvoyNotice& InNotice)
{
	if (!IconBar)
	{
		BuildLayout();
		if (!IconBar)
		{
			return;
		}
	}

	FEnvoyNotice Notice = InNotice;
	if (Notice.NoticeId <= 0)
	{
		Notice.NoticeId = NextNoticeId++;
	}

	// 同一阵营重复提议只留最新一条（新提议覆盖旧提议，避免条数虚高）。
	if (Notice.bCanDecide && Notice.Faction != EHexFaction::None)
	{
		TArray<int32> Stale;
		for (const FEnvoyNotice& Existing : Notices)
		{
			if (Existing.bCanDecide && Existing.Faction == Notice.Faction)
			{
				Stale.Add(Existing.NoticeId);
			}
		}
		for (int32 Id : Stale)
		{
			RemoveNotice(Id);
		}
	}

	Notices.Add(Notice);
	RefreshAggregateIcon();

	UE_LOG(LogVariantStrategy, Log, TEXT("[使者] 待处理 %d 条：%s / %s"),
		Notices.Num(), *Notice.Speaker.ToString(), *Notice.Body.ToString());
}

void UEnvoyNoticeLayer::RefreshAggregateIcon()
{
	if (!IconBar)
	{
		return;
	}

	const int32 Count = Notices.Num();
	if (Count <= 0)
	{
		// 全部处理完：图标整个收起来，右上角恢复干净。
		if (AggregateIcon)
		{
			AggregateIcon->RemoveFromParent();
			AggregateIcon = nullptr;
		}
		return;
	}

	if (!AggregateIcon)
	{
		AggregateIcon = SpawnIcon(FEnvoyNotice());
	}
	if (!AggregateIcon)
	{
		return;
	}

	// 一个图标 + 数字：中心显示待处理条数，底色取最新一条的阵营色（一眼看出刚刚是谁来的）。
	FEnvoyNotice Aggregate;
	Aggregate.Accent = Notices.Last().Accent;
	Aggregate.AvatarLabel = FText::FromString(FString::FromInt(Count));
	Aggregate.Speaker = FText::Format(
		NSLOCTEXT("Envoy", "AggregateSpeaker", "{0} 位使者在外等候"), FText::AsNumber(Count));
	Aggregate.Line = NSLOCTEXT("Envoy", "AggregateLine", "点击查看并逐条答复。");
	Aggregate.bCanDecide = true;

	AggregateIcon->SetupNotice(Aggregate);
}

void UEnvoyNoticeLayer::RemoveNotice(int32 NoticeId)
{
	Notices.RemoveAll([NoticeId](const FEnvoyNotice& N) { return N.NoticeId == NoticeId; });

	if (ActiveCard && ActiveCard->CurrentNotice.NoticeId == NoticeId)
	{
		CloseActiveCard();
	}

	RefreshAggregateIcon();
}

void UEnvoyNoticeLayer::ClearAllNotices()
{
	CloseActiveCard();
	Notices.Reset();
	RefreshAggregateIcon();
}

UEnvoyIconWidget* UEnvoyNoticeLayer::SpawnIcon(const FEnvoyNotice& Notice)
{
	if (!IconBar)
	{
		return nullptr;
	}

	UClass* IconClass = IconWidgetClass ? IconWidgetClass.Get() : UEnvoyIconWidget::StaticClass();
	UEnvoyIconWidget* Icon = CreateWidget<UEnvoyIconWidget>(this, IconClass);
	if (!Icon)
	{
		return nullptr;
	}

	Icon->OwningLayer = this;
	Icon->FallbackSize = IconSize;

	if (UVerticalBoxSlot* VSlot = IconBar->AddChildToVerticalBox(Icon))
	{
		VSlot->SetPadding(FMargin(0.f, 0.f, 0.f, 10.f));
		VSlot->SetHorizontalAlignment(HAlign_Right);
	}

	// 必须在 AddChild 之后塞数据：C++ 兜底控件是在 RebuildWidget 里才建出来的。
	Icon->SetupNotice(Notice);
	return Icon;
}

UEnvoyCardWidget* UEnvoyNoticeLayer::SpawnCard(const FEnvoyNotice& Notice)
{
	UClass* CardClass = CardWidgetClass ? CardWidgetClass.Get() : UEnvoyCardWidget::StaticClass();
	UEnvoyCardWidget* Card = CreateWidget<UEnvoyCardWidget>(this, CardClass);
	if (!Card)
	{
		return nullptr;
	}

	Card->OwningLayer = this;
	Card->AddToViewport(20);    // 盖在图标层之上
	Card->SetupNotice(Notice);  // 同上：进视口后兜底控件才存在
	return Card;
}

void UEnvoyNoticeLayer::CloseActiveCard()
{
	if (ActiveCard)
	{
		ActiveCard->RemoveFromParent();
		ActiveCard = nullptr;
	}
}

void UEnvoyNoticeLayer::NotifyCardClosed(UEnvoyCardWidget* Card)
{
	if (ActiveCard == Card)
	{
		ActiveCard = nullptr;
	}
}

void UEnvoyNoticeLayer::NotifyIconClicked(int32 NoticeId)
{
	// 聚合成一个图标后不再按 id 区分：点它永远是"接见排在最前面的那位"。
	(void)NoticeId;
	ShowCardForFirstNotice();
}

void UEnvoyNoticeLayer::ShowCardForFirstNotice()
{
	if (Notices.Num() == 0)
	{
		return;
	}

	CloseActiveCard();

	// 有多位时在标题带上进度，玩家知道还剩几个要答复。
	FEnvoyNotice Top = Notices[0];
	if (Notices.Num() > 1)
	{
		Top.Speaker = FText::Format(
			NSLOCTEXT("Envoy", "CardProgress", "{0}（第 1/{1} 位）"),
			Top.Speaker, FText::AsNumber(Notices.Num()));
	}

	ActiveCard = SpawnCard(Top);
}

void UEnvoyNoticeLayer::NotifyCardDecided(int32 NoticeId, bool bAccepted)
{
	const FEnvoyNotice* Found = Notices.FindByPredicate(
		[NoticeId](const FEnvoyNotice& N) { return N.NoticeId == NoticeId; });
	if (!Found)
	{
		CloseActiveCard();
		return;
	}

	const FEnvoyNotice Decided = *Found;

	if (Decided.bCanDecide)
	{
		ExecuteDiplomacyDecision(Decided, bAccepted);
	}

	CloseActiveCard();
	RemoveNotice(NoticeId);
	OnNoticeDecided.Broadcast(Decided, bAccepted);

	// 还有别的使者在等：接着接见下一位，不用玩家再点一次图标。
	if (Decided.bCanDecide && Notices.Num() > 0)
	{
		ShowCardForFirstNotice();
	}
}

// —— 唯一认识外交的两处（要接别的系统，请调 AddNotice，不要复制这里）——

void UEnvoyNoticeLayer::OnDiplomacyMessageAdded(FDiplomacyMessage Msg)
{
	// 回放中不弹（回放会重演历史外交事件，且此时的决定改不了当下）。
	if (IsReplayPlaying(GetWorld()))
	{
		return;
	}

	// 只接"对方来找玩家"的消息：我方主动发出的、纯关系变化属于情报，交给消息中心播报。
	const bool bIncomingToPlayer = (Msg.From != EHexFaction::Player) && (Msg.To == EHexFaction::Player);
	if (!bIncomingToPlayer)
	{
		return;
	}

	FEnvoyNotice Notice;
	TranslateDiplomacyMessage(Msg, Notice);
	AddNotice(Notice);
}

void UEnvoyNoticeLayer::TranslateDiplomacyMessage(const FDiplomacyMessage& Msg, FEnvoyNotice& OutNotice) const
{
	OutNotice = FEnvoyNotice();
	OutNotice.Speaker = Msg.Envoy.Name;   // 外交侧已保证非空（未配置时回退阵营名）
	OutNotice.Line = Msg.Envoy.Line;
	OutNotice.Body = Msg.Summary;
	OutNotice.Faction = Msg.Envoy.Faction;
	OutNotice.bCanDecide = (Msg.Type == EDiplomacyMessageType::ProposalReceived);

	if (const UWorld* W = GetWorld())
	{
		if (const UDiplomacySubsystem* Dip = W->GetSubsystem<UDiplomacySubsystem>())
		{
			OutNotice.Accent = Dip->GetFactionColor(OutNotice.Faction);
		}
	}
}

void UEnvoyNoticeLayer::ExecuteDiplomacyDecision(const FEnvoyNotice& Notice, bool bAccepted)
{
	// 只处理"对方阵营 → 玩家"的结盟提议；其余通知即使误调也不会改外交状态。
	if (Notice.Faction == EHexFaction::None || Notice.Faction == EHexFaction::Player)
	{
		return;
	}

	if (UWorld* W = GetWorld())
	{
		if (UDiplomacySubsystem* Dip = W->GetSubsystem<UDiplomacySubsystem>())
		{
			if (bAccepted)
			{
				Dip->AcceptAlly(Notice.Faction, EHexFaction::Player);
			}
			else
			{
				Dip->RejectAlly(Notice.Faction, EHexFaction::Player);
			}
		}
	}
}
