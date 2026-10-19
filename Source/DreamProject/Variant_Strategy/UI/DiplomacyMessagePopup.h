// DiplomacyMessagePopup.h - 外交消息弹窗基类（C++ 内封装"按消息类型决定弹什么/点按钮调什么"）。
// 蓝图只需继承它、按命名摆好 MessageText / AcceptButton / RejectButton / CloseButton 即可，无需写任何类型分支。

#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "DiplomacySubsystem.h"   // FDiplomacyMessage / UDiplomacySubsystem
#include "DiplomacyMessagePopup.generated.h"

UCLASS(Blueprintable)
class UDiplomacyMessagePopup : public UUserWidget
{
	GENERATED_BODY()

public:
	/** 只弹"发给玩家、需玩家决策"的结盟提议；其余外交消息（我方发出 / 被接受 / 未达成 / 关系变化）
	 *  调 InitMessage 后会自动关闭不显示 —— 那些是情报，交给消息中心播报，
	 *  逐个弹到屏幕中央只会打断操作。蓝图若不想过滤，把本项关掉即可。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Diplomacy|UI")
	bool bOnlyShowIncomingProposals = true;

	// 外部（关系面板）收到消息后：spawn 本控件 → AddToViewport → 调此函数喂入消息。
	UFUNCTION(BlueprintCallable, Category = "Diplomacy|UI")
	void InitMessage(const FDiplomacyMessage& InMessage);

protected:
	// —— 蓝图按以下命名放置控件（BindWidget：同名即自动绑定）——
	UPROPERTY(meta = (BindWidget))
	class UTextBlock* MessageText = nullptr;

	// 仅"收到结盟提议"类型显示（接受 / 拒绝）。
	UPROPERTY(meta = (BindWidget))
	class UButton* AcceptButton = nullptr;

	UPROPERTY(meta = (BindWidget))
	class UButton* RejectButton = nullptr;

	// 其余类型只显示关闭按钮。
	UPROPERTY(meta = (BindWidget))
	class UButton* CloseButton = nullptr;

	virtual void NativeOnInitialized() override;

private:
	UFUNCTION()
	void HandleAcceptClicked();

	UFUNCTION()
	void HandleRejectClicked();

	UFUNCTION()
	void HandleCloseClicked();

	FDiplomacyMessage CurrentMessage;

	UDiplomacySubsystem* GetDiplomacy() const;

	// 按消息类型填充文本 + 显隐按钮（"判断什么样的消息"集中在这里）。
	void ConfigureForType();

	void ClosePopup();
};
