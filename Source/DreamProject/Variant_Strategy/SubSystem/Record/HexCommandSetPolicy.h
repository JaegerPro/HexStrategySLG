// HexCommandSetPolicy.h - 军队策略快照：把"弱了怎么办 / 遇敌怎么办"这一整套记进谱。
//
// 为什么是**一个**指令，不是每维一个（2026-09-21 合并）：
//   FHexArmyPolicy 在 HexSoldier.h 里已经定过性 ——"军队策略：**一个值**，不是散落的几个枚举；
//   维度会生长（以后可能加 目标优先级 / 阵型 / 掠夺…）"。按维度拆指令，就是每加一维加一种指令 + 一个文件；
//   合成一个之后：**加一维 = 策略结构体加一个字段**，这里、IO、放映员、检查脚本一律不动
//   （IO 走反射自动带上新字段，自检会自动比对字段数 —— 少一个都会报）。
//
// 载荷记的是"此刻的**整套**策略"，不是"改了哪一项"：回放端只认结果，不关心是谁、按什么顺序改的。
// 好处之一：万一有个调用点顺序不对（先改、后 SetMission 覆盖），回放照样与原局一致 —— 忠实，不美化。

#pragma once

#include "HexCommand.h"
#include "HexSoldier.h"        // FHexArmyPolicy + AHexSoldier（喂回时的落点）
#include "HexCommandSetPolicy.generated.h"

UCLASS()
class UHexCommandSetPolicy : public UHexCommand
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FHexArmyPolicy Policy;

	virtual bool Execute(UWorld* World) override;
};
