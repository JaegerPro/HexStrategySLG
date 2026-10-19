// MessageLogWidget.h - 右下角消息播报条（几行滚动文字，帮你看清"现在在发生什么"）
//
// 订阅 UMessageSubsystem::OnMessageAdded：新消息从底部推入，最多 MaxLines 行，
// 普通行 LineLifeTime 秒后淡出，需拍板的行（如结盟请求）常驻到被移除。
// 用法：建 WBP 继承本类（蓝图里**不必摆任何控件**，C++ 自建），
//       再把 MessageSubsystem 的 MessageLogWidgetClass 指过去即自动显示；
//       也可自己在蓝图里 Create + AddToViewport，构造时一样会自动绑消息中心。

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Widgets/SWidget.h"       // RebuildWidget 返回 TSharedRef<SWidget>
#include "TimerManager.h"          // FTimerHandle
#include "MessageSubsystem.h"
#include "MessageLogWidget.generated.h"

class UTextBlock;
class UVerticalBox;

UCLASS(Blueprintable)
class UMessageLogWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	// 手动加一行（蓝图可用来补一条不经过消息中心的提示）。
	UFUNCTION(BlueprintCallable, Category = "Message|UI")
	void ShowMessage(const FHexMessage& Msg);

protected:
	// 同屏最多显示几行（超出移除最旧的）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	int32 MaxLines = 5;

	// 普通行停留秒数（到点淡出）；0 = 常驻不消失。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	float LineLifeTime = 8.0f;

	// 淡出时长（秒）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	float FadeTime = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	int32 FontSize = 14;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	FLinearColor InfoColor = FLinearColor(0.85f, 0.85f, 0.85f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	FLinearColor WarningColor = FLinearColor(1.0f, 0.85f, 0.25f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	FLinearColor CriticalColor = FLinearColor(1.0f, 0.35f, 0.3f);

	// 显示消息中心拼好的 DisplayText（含回合戳与频道前缀）；关掉则只显示正文。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Message|UI")
	bool bUseDisplayText = true;

	// 自建布局必须发生在 RebuildWidget 阶段（Slate 在此按 WidgetTree 生成），晚于它就画不出来。
	virtual TSharedRef<SWidget> RebuildWidget() override;

	virtual void NativeConstruct() override;
	virtual void NativeDestruct() override;

private:
	struct FMessageLine
	{
		TWeakObjectPtr<UTextBlock> Text;
		float Remain = 0.0f;      // 剩余寿命（秒）；0 = 常驻
	};

	UPROPERTY()
	TObjectPtr<UVerticalBox> LineBox;

	TArray<FMessageLine> Lines;
	FTimerHandle TickTimerHandle;

	// 是否已因"所在位置尺寸为 0"而自动改挂到视口（只做一次）。
	bool bEscapedToViewport = false;

	// 定时器驱动的"心跳"：递减寿命 → 淡出 → 移除（不用 NativeTick，避免受 TickFrequency 影响）。
	void TickLines();

	void BuildLayout();
	void RemoveLine(int32 Index);

	UFUNCTION()
	void HandleMessageAdded(FHexMessage Msg);

	FLinearColor ColorFor(const FHexMessage& Msg) const;
	UMessageSubsystem* GetMessageSubsystem() const;
};
