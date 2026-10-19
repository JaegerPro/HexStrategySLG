// HexCommandLegacyRead.h - 旧谱（2026-09 之前的 `key=value` 一行一条）的**只读**通道。
//
// 【这一对文件整份都是临时的】什么时候可以整份删：
//   当"验收基线那份老谱"换成新 JSON 谱、且"行为未变"已用新谱证明过之后。
//   在那之前它必须留着 —— 因为"同一份基线谱还读得回来"正是"这次改动没改行为"的证明本身。
//
// 【为什么要单独一个文件，而不是留在 HexCommandIO 里】
//   约束是"加一种指令 = 加一个文件"（公共代码一个字不动）。留在 HexCommandIO 里，
//   那个文件就必然认得每一种具体指令（这里要按 kind 建对象、按 kind 填字段），
//   于是这条约束只能靠人眼记着 —— 而"靠人记"已经失效过一次（上一版就是 4 处名单）。
//   关进这个文件之后，HexCommandIO 里**一个具体指令类名都不出现**，
//   检查脚本（Saved/runcmd/chk_cmdlayer.ps1 的 R1）就能机械地判定，且不需要任何例外。
//   换句话说：这里的"脏"是**集中且可见**的，而且删它是一个文件的事。
//
// 里面的键名（mission/target/tname/build/…）是 2026-09 的历史写法，不跟字段名走 ——
//   那是当年格式的既成事实，不是现在设计的样板。新写侧一律走 HexCommandIO 的 JSON。

#pragma once

#include "CoreMinimal.h"

class UHexCommand;

namespace HexCommandLegacyRead
{
	// 旧格式一行 → 指令对象。不是指令行（没有 kind）时返回 nullptr。
	UHexCommand* ParseLine(const FString& Line);
}
