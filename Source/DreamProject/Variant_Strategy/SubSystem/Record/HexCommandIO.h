// HexCommandIO.h - 指令谱的行格式：写与读的**唯一实现**
//
// 【新格式（只写）】一行一个 JSON 对象（JSON Lines）：
//   {"type":"/Script/DreamProject.HexCommandOrder","turn":1,"subTurn":0,"faction":"Player",
//    "actorCoord":{"q":-1,"r":-1},"missionType":"Capture","targetCoord":{"q":4,"r":-1},"seq":1, ...}
//   字段名 = 类里 UPROPERTY 的名字，翻译由引擎的 JSON 转换器完成 ——
//   所以本文件**不认识任何字段**（加字段、加指令种类都不用改它）。
//   "type" 是类路径：读回时全靠它造对象。
//
// 【旧格式（只读）】2026-09 之前的 `key=value` 一行一条。验收用的基线谱就是它，必须一直读得回来。
//   实现**不在本文件**：整段关在 HexCommandLegacyRead.*（临时件，整份可删）。
//   搬出去的理由：留在本文件里，本文件就必然认得每一种指令 —— 而"加一种指令 = 加一个文件"
//   这条约束正是靠"本文件不认识任何具体指令"才能被 chk_cmdlayer.ps1 机械判定。
//
// ★契约 1：新写入一律走 JSON；旧 key=value 只作为"读旧文件"的通道存在，不许再往它上面加写侧代码。
//          （等基线谱换成新格式、且"行为未变"已用新谱证明过，HexCommandLegacyRead.* 整份删除。）
// ★契约 2：类名（type）是文件格式的一部分 —— **改子类名 = 改格式 = 旧谱作废**。
//
// 文件头：第一行 `# HexCommandReplay v1 start=... seed=... commands=...`（种子随文件走，回放第一步要用）。
//
// ===========================================================================

#pragma once

#include "CoreMinimal.h"
#include "HexCommand.h"

namespace HexCommandIO
{
	// —— 写 ——
	FString FormatHeader(const FString& StartStamp, int32 Seed, int32 Count);
	FString FormatLine(const UHexCommand& Command, int32 Seq);

	// —— 读 ——
	// 认不出/不是头/不是数据行时返回 nullptr（注释行、空行同样返回 nullptr，调用方跳过即可）。
	bool ParseHeader(const FString& Line, int32& OutSeed, FString& OutStartStamp);
	UHexCommand* ParseLine(const FString& Line);

	// —— 自检：往返一遍所有命令类型 ——
	// 每一种命令类各造一个：写一行 → 读回来 → 逐字段比对；另外比对"写了几个键"与"类里有几个 UPROPERTY"。
	// 为什么必须机械做：字段漏标 UPROPERTY、类型不被支持、写读不对称，症状都是**不报错、只是少一列**，
	// 人眼看不出来（而且绿得很一致）。返回空串 = 全过；否则是一行行失败明细。
	// 谁调用：UHexCommandPlayerSubsystem 进场时跑一次（骑在现有跑法上，不额外多跑一局）。
	FString SelfCheckRoundTrip();
}
