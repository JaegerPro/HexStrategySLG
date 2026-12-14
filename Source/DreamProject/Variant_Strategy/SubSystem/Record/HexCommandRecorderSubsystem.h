// HexCommandRecorderSubsystem.h - 指令谱落盘（回放文件 = 一局里所有阵营的指令序列）
//
// 职责只有两件：收指令（对象）、写文件（每大回合刷一次盘）。
// 不做任何判定、不驱动任何东西 —— 记不记，玩法完全一样。
//
// 输出：Saved/Replay/commands_<日期时间>.replay（纯文本，一行一条，JSON Lines；
//   行格式的读写**唯一实现**在 HexCommandIO，本文件只负责"什么时候写"）。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexCommandCall.h"
#include "HexCommandRecorderSubsystem.generated.h"

UCLASS()
class UHexCommandRecorderSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	// 逻辑侧唯一写入口。**别直接调它** —— 用 HexCommandLog::Record（它会补时间锚与驱动者）。
	void Record(UHexCommandCall* Command);

	UFUNCTION(BlueprintPure, Category = "Replay|Command")
	int32 GetCommandCount() const { return Commands.Num(); }

	UFUNCTION(BlueprintPure, Category = "Replay|Command")
	FString GetCurrentFilePath() const { return CurrentFilePath; }

	UFUNCTION(BlueprintPure, Category = "Replay|Command")
	bool IsRecording() const { return bRecording; }

	// 进场自动开始记（默认开）：每次玩都留一份指令流，出问题能重演。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Replay|Command")
	bool bAutoRecord = true;

private:
	// 每过一个大回合刷一次盘：崩溃/强退也只丢当前回合。
	// （回放的第一条指令永远在"回合推进"之后，所以这里刷盘不会漏掉跨回合指令。）
	UFUNCTION()
	void HandleTurnAdvanced(int32 NewTurn);

	void FlushToDisk();
	FString BuildHeaderLine() const;

	// 录制中的指令（内存里存对象，落盘时再渲染成文本行）。
	// 必须是 UPROPERTY：这些指令对象由本子系统持有，否则会被 GC 回收。
	UPROPERTY()
	TArray<TObjectPtr<UHexCommandCall>> Commands;

	// 已经渲染好的文本行（与 Commands 一一对应；只追加，刷盘直接拼，不重排）
	TArray<FString> Lines;

	FString CurrentFilePath;
	FString StartStamp;   // 开局时间：只在开始时取一次，文件头每次都写它（否则"开始时间"会变成最后一次刷盘时间）
	bool bRecording = false;
};
