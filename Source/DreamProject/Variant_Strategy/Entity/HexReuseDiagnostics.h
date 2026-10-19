// HexReuseDiagnostics.h
// 【复用残留自检】"池复用 ≡ 新建"这份契约的验证方。
//
// 为什么放在 Entity 侧、而不是池/地图子系统里：
//   契约的宿主是 AHexEntity / AHexSoldier（ResetForReuse 与 BeginPlay 的成对关系），
//   验证方必须和契约同处 —— 否则改 ResetForReuse 的人不会知道别处有份断言在等他。
//   池（UHexMapSubsystem）只是"触发者"，它在完成一次复用后调用这里一次，仅此而已。
//
// 只读比较、只打日志，不修改任何状态。非 shipping 才编译；另可用 cvar 运行时关掉。
#pragma once

#include "CoreMinimal.h"

class UObject;

namespace HexReuseDiag
{
	// 在"复用的实体完成全部初始化之后"调用（即 Info / 落点 / Registry 都已写完的那一刻）。
	// 早于此时调用会把"本次出生由别处写入"的字段误判成残留。
	void CheckAfterFullInit(UObject* Reused);
}
