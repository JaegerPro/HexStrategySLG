// HexCommandPlayerSubsystem.h - 指令注入器（回放：把录好的指令按节拍重做一遍）
//
// 【做什么】读 commands_*.replay → 用文件头的种子起局 → 停钟 → 逐帧把"到点"的指令喂回它原本的收口。
// 【不做什么】不重算 AI 决策：AI 是游戏逻辑的一部分，重放时照样自己跑（同种子 → 同结果，
//   这条确定性已经用指纹验证过）。所以文件里 **AI 阵营的指令只作诊断，默认不注入** ——
//   否则同一条决策会被执行两次。（要"连 AI 也照谱重演"得先把 AI 自身决策关掉，见 bInjectAIFactions。）
//
// 【怎么支持新指令】本文件不认识任何指令种类：到点就一句 `Command->Execute(World)`，
//   挑哪个实现由虚函数表办（每个命令类自己重写）。加一种指令 = 加一个命令类文件，本文件一个字不动。
//
// 【节拍】与录制时同一套时间骨架：小回合由本驱动器手动推进（SkipSubTurn），AI 分帧没跑完就等。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tickable.h"          // FTickableGameObject：按帧推进（不能 while 死等 AI）
#include "HexCommandCall.h"
#include "HexCommandPlayerSubsystem.generated.h"

class UTurnSubsystem;   // IsDue 的形参类型（此处只需前向声明）

UCLASS()
class UHexCommandPlayerSubsystem : public UWorldSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	// 读文件并开始重演。false = 读不到 / 里没有可识别指令（日志会说明原因）。
	// StopTurn / StopSub 都给默认值（-1 = 不停），所以旧的调用点不用改。
	UFUNCTION(BlueprintCallable, Category = "Replay|Command")
	// FastUntilTurn：先全速跑到这一大回合（-1 = 不设），从它开始才慢放 + 切正常演出（有动画）。
	// 一条命令就能"跳到出问题那一回合的前一回合，放慢看一眼"。
	bool BeginPlayback(const FString& FilePath, int32 InStopTurn = -1, int32 InStopSub = -1,
		float InStepWaitSeconds = 0.f, bool bInForceNormalPresentation = false, int32 InFastUntilTurn = -1);

	UFUNCTION(BlueprintCallable, Category = "Replay|Command")
	void StopPlayback();

	UFUNCTION(BlueprintPure, Category = "Replay|Command")
	bool IsPlaying() const { return bPlaying; }

	// 一句话状态（跑完 / 卡住 / 正在跑第几条），无头跑时靠日志看它
	UFUNCTION(BlueprintPure, Category = "Replay|Command")
	FString GetStatusText() const { return StatusText; }

	// 连 AI 阵营的指令也照谱重演（默认关）。
	// 开之前必须让 AI 别再自己决策，否则同一条决策会被执行两次（谁负责关：见实现里的告警）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Replay|Command")
	bool bInjectAIFactions = false;

	// 进场时跑一次"命令往返自检"（写一行 → 读回来 → 逐字段比对）。
	// 为什么默认开：它只花几毫秒，却能把"字段漏标 UPROPERTY / 写读不对称"这类**静默失败**当场打成 Error，
	// 而那种错误不报错、只是文件里少一列 —— 靠人眼看日志永远发现不了。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Replay|Command")
	bool bSelfCheckCommands = true;

	// FTickableGameObject：只在重演中才被询问
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return bPlaying; }
	virtual TStatId GetStatId() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }

private:
	// 一帧推一次：到点的指令执行完 → 不够就推一个小回合（DeltaTime 供"两步之间至少等几秒"用）
	void StepTick(float DeltaTime);

	// 这条指令到点了吗：(turn, sub) 字典序比较 —— 录的时候是"第几回合的第几个小回合"
	static bool IsDue(const UHexCommandCall& Command, const UTurnSubsystem& TurnSys);

	void Finish(bool bSucceeded, const FString& Why);

	bool bPlaying = false;

	// 本局要重演的指令。必须是 UPROPERTY：这些对象由本子系统持有，否则会被 GC 回收。
	UPROPERTY()
	TArray<TObjectPtr<UHexCommandCall>> Commands;

	int32 PlayIndex = 0;
	int32 TargetTurn = 0;      // 文件里最后一条指令所在回合：跑到它就算跑完

	// 停在指定时刻（回放调试用，>=0 才生效）：跑到 TurnCount>=StopTurn 且 SubTurnIndex>=StopSub 就停手，
	// 世界保持在那一刻（PIE 里不停进程；无头跑才自动退）。分叉点常在第 10 回合附近，
	// 跑完整局反而把现场冲掉（后面全是连锁反应），所以要能"停在那一拍看"。
	int32 StopTurn = -1;
	int32 StopSub = -1;

	// 【对照实验旋钮 ①】两次小回合之间至少隔这么多**真实秒**（0 = 原回放行为，能多快多快）。
	// 原局是"时钟流式"（1 秒一拍、滑行演完才继续）；回放是"零秒一拍"。这个旋钮就是把这段差别补回来，
	// 用来回答："如果回放也按 1 秒一拍走，结果会不会和原局一致？"
	float StepWaitSeconds = 0.f;
	float StepWaitAccum = 0.f;

	// 【对照实验旋钮 ②】强制"正常演出"（默认 false = 回放走快进路径、兵瞬移吸附）。
	// 实际生效的是 TurnSubsystem::bForceNormalPresentation，这里只负责按参数设它。
	bool bForceNormalPresentation = false;

	// 【跳着看】先全速跑到 FastUntilTurn（-1 = 不设），从它开始才：① 切"正常演出"（有动画）
	// ② 按 StepWaitSeconds 慢放。这样"跳到出问题那一回合的前一回合、放慢看一眼"是一条命令的事。
	int32 FastUntilTurn = -1;
	bool bSwitchedToNormal = false;
	int32 InjectedCount = 0;
	int32 SkippedCount = 0;
	int32 FailedCount = 0;
	int32 StepCount = 0;
	FString FilePath;
	FString StatusText;
};
