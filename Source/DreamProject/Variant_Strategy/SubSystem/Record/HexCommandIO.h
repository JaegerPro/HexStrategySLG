// HexCommandIO.h - 指令谱的行格式：写与读的**唯一实现**
//
// 一行一个 JSON 对象（JSON Lines）：
//   {"type":"/Script/DreamProject.HexCommandCall","turn":1,"subTurn":0,"faction":"Player",
//    "targetClass":".../BP_DiplomacySubsystem_C","functionName":"SetAlly",
//    "args":[{"type":"Int","int":1,...}],...}
//   字段名 = 类里 UPROPERTY 的名字，翻译由引擎的 JSON 转换器完成 ——
//   所以本文件**不认识任何字段、也不认识任何业务**。
//
// 【旧格式已删除（2026-10-19）】2026-09 之前的 `key=value` 谱随旧指令族一起删除：
//   那批老 .replay 里的指令读不回来（Verbose 跳过），要重演只能按新格式重录。
//
// ★契约 1：只写 JSON。没有第二种格式，也没有"按 kind 分派"的读侧代码。
// ★契约 2：type（类路径）是文件格式的一部分 —— 改类名 = 改格式 = 旧谱作废。
//
// 文件头：第一行 `# HexCommandReplay v1 start=... seed=... commands=...`（种子随文件走，回放第一步要用）。

#pragma once

#include "CoreMinimal.h"
#include "HexCommandCall.h"

namespace HexCommandIO
{
	// —— 写 ——
	FString FormatHeader(const FString& StartStamp, int32 Seed, int32 Count);
	FString FormatLine(const UHexCommandCall& Command, int32 Seq);

	// —— 读 ——
	// 认不出/不是头/不是数据行时返回 nullptr（注释行、空行同样返回 nullptr，调用方跳过即可）。
	bool ParseHeader(const FString& Line, int32& OutSeed, FString& OutStartStamp);
	UHexCommandCall* ParseLine(const FString& Line);

	// —— 自检：写一行 → 读回来 → 逐字段比对 ——
	// 为什么必须机械做：字段漏标 UPROPERTY、类型不被支持、写读不对称，症状都是**不报错、只是少一列**，
	// 人眼看不出来（而且绿得很一致）。返回空串 = 全过；否则是失败明细。
	// 谁调用：UHexCommandPlayerSubsystem 进场时跑一次（骑在现有跑法上，不额外多跑一局）。
	FString SelfCheckRoundTrip();
}
