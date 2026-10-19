// HexReuseDiagnostics.cpp
#include "HexReuseDiagnostics.h"
#include "VariantStrategyLog.h"

#include "UObject/UnrealType.h"   // 反射属性遍历

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
// 运行时开关：出问题时可以只关掉这条诊断本身（隔离"是游戏在变，还是诊断在吵"），不必重编译。
static TAutoConsoleVariable<int32> CVarReuseResidualCheck(
	TEXT("Hex.ReuseResidualCheck"), 1,
	TEXT("复用残留自检：1=启用（默认，非 shipping）0=关闭。用于把这条诊断自身当成可排除的变量。"));
#endif

// 【复用残留自检 · 反射版】把复用后实例的**所有反射属性**与类默认对象（CDO）逐个比。
//
// 为什么用反射，而不是在 ResetForReuse 里手写清单：
//   手写清单要靠人记得维护 —— 新增一个字段（不管 C++ 还是蓝图变量）就会静默逃过检查，
//   而"复用者带着上一世的值出生"正是反复踩的那一类（实测三处：bSupplied / Stockpile / TroopsFraction）。
//   反射版把"该复位什么"变成"默认该等于类默认"：新增字段自动进入检查，不需要任何人记得加进来。
//   蓝图变量也是 UPROPERTY ⇒ 本检查**同时覆盖蓝图侧**（那是最看不见的区域）。
//
// 判据的边界（必须写明，否则会被误读成"全能"）：
//   ① 只看 UPROPERTY。普通 C++ 成员（如 TroopsFraction）反射看不见 —— 那类字段要么标 UPROPERTY()，
//      要么靠实体侧的手写断言。**规则：凡是"每实例一份、应当回到出生值"的字段，就标 UPROPERTY()。**
//   ② 只在"发生复用"时验。一整局没有复用的局面 = 没验（不是通过）。
//   ③ 靠下方 Exempt 清单定义"什么算正常差异" —— 见该清单上方的审计警告。
//
// 只读比较、只打日志，不修改任何状态；命中即 Warning，列字段名（蓝图变量会以变量名出现）。
void HexReuseDiag::CheckAfterFullInit(UObject* Obj)
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	if (!CVarReuseResidualCheck.GetValueOnGameThread())
	{
		return;
	}
	if (!Obj)
	{
		return;
	}
	UClass* Cls = Obj->GetClass();
	UObject* CDO = Cls ? Cls->GetDefaultObject() : nullptr;
	if (!CDO)
	{
		return;
	}

	// 豁免：**有意**与类默认不同的字段（身份 / 本次出生由别处写入的值 / 实例独有的组件指针）。
	// 注意这与"复位清单"是两件事：豁免清单小且稳定；复位清单是我们想消灭的东西。
	// 这里的清单只收"引擎/框架层面必然不同"和"本次出生按规格写入"的项；其余游戏字段一律不豁免
	// —— 只有这样才能把"漏复位"暴露出来。
	//
	// ★ 审计警告：往这份清单里加一个名字 = **放宽判据**（可能把真漏点掩盖成假绿灯）。
	//   它的两种失效模式代价不对称：误豁免 → 真漏点被掩盖（危险）；漏豁免 → 假警报（吵但安全）。
	//   因此任何新增名字的改动，都应当被当成"修改验收标准"来对待，而不是当成一行格式调整。
	//
	// 为什么"用首次出生快照当基线"这种更彻底的形状在这里不成立：出生状态是**由生成规格参数化**的
	// （同一类兵，A 城出兵 800、B 城出兵 500，两个"正确的出生状态"本就不同），快照基线会把它误报成残留。
	// 所以"对照 CDO + 豁免规格派生字段"是这个判据的正确形状，豁免清单是它的固有成本，压不到零。
	static const TSet<FName> Exempt =
	{
		FName(TEXT("Info")),                // 本次生成的规格，由 SpawnEntity 写入
		FName(TEXT("Runtime")),             // 含 EntityID（身份，每次复用重新生成）与 Health
		FName(TEXT("Troops")),              // 由 Init(Info.InitialTroops) 写入
		FName(TEXT("MaxTroops")),           // 同上
		FName(TEXT("MovePointsRemaining")), // 出生即发满（= MovePointsPerTurn），类默认是 0
		FName(TEXT("CachedHexCoord")),      // 本次落点，由 InitEntity 反算
		FName(TEXT("bHasCachedCoord")),     // 同上
		// 以下为引擎/框架层的实例独有项（任何 Actor 都会与 CDO 不同，与复用无关）：
		FName(TEXT("TroopVisual")),
		FName(TEXT("EntityRoot")),
		FName(TEXT("RootComponent")),
		FName(TEXT("Sphere")),
		FName(TEXT("TroopVisualComponent")),
		FName(TEXT("ActorGuid")),
		FName(TEXT("BlueprintCreatedComponents")),
		FName(TEXT("bExchangedRoles")),      // 引擎 AActor 的网络换角色标记（Transient），与复用无关
	};

	TArray<FString> Diffs;
	TArray<FString> ClassOwnedNames;   // 定义在该类自身的属性名（≈ 蓝图变量），逐次记下便于核对
	TArray<FString> CountedNames;      // 实际计入比对的属性名（= 分母的明细，供审计）
	int32 TotalProps = 0;
	int32 ClassOwnedProps = 0;
	for (TFieldIterator<FProperty> It(Cls); It; ++It)
	{
		FProperty* P = *It;
		if (!P || Exempt.Contains(P->GetFName()))
		{
			continue;
		}
		// 委托属性一律跳过：它们记录的是"本实例订阅了谁"，复用后本就该与 CDO（空订阅）不同。
		if (CastField<FDelegateProperty>(P) || CastField<FMulticastDelegateProperty>(P)
			|| CastField<FMulticastInlineDelegateProperty>(P) || CastField<FMulticastSparseDelegateProperty>(P))
		{
			continue;
		}
		// Transient 属性一律跳过 —— 它的语义就是"运行期状态，不参与默认值/存档"，天然与 CDO 不同。
		// （实测例：引擎 AActor 的 bExchangedRoles，由 ExchangeNetRoles() 写，引擎自己保证 CDO 上为 false。）
		if (P->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient))
		{
			continue;
		}
		const void* A = P->ContainerPtrToValuePtr<void>(Obj);
		const void* B = P->ContainerPtrToValuePtr<void>(CDO);
		++TotalProps;
		CountedNames.Add(P->GetName());
		if (P->GetOwnerStruct() == Cls)
		{
			++ClassOwnedProps;
			ClassOwnedNames.Add(P->GetName());
		}
		if (A && B && !P->Identical(A, B, PPF_None))
		{
			Diffs.Add(P->GetName());
		}
	}

	// 正向回执（每个进程只打一次）：**"判据没跑"和"判据通过"必须能被区分开**。
	// 血泪教训：本项目出过一次"提取到 0 行 → 0 vs 0 判为 IDENTICAL"的假绿灯，比红灯危险得多。
	static bool bLoggedOnce = false;
	if (!bLoggedOnce)
	{
		bLoggedOnce = true;
		UE_LOG(LogVariantStrategy, Log,
			TEXT("[PoolResidual] 自检已启用（首个复用者 %s）：比对属性 %d 个（其中定义在该类自身/蓝图 %d 个：%s）；")
			TEXT("与类默认不一致的字段会逐次以 Warning 列出，无 Warning 即为通过。"),
			*Obj->GetName(), TotalProps, ClassOwnedProps,
			ClassOwnedNames.Num() > 0 ? *FString::Join(ClassOwnedNames, TEXT(", ")) : TEXT("(无)"));

		// 分母也要可审计：把"这次到底比了哪 104 项"列出来。单列一行，因为总数变化时（如 103→104）
		// 只有明细能回答"多出来的是哪一个" —— 光看总数只能靠猜，而"靠猜"正是本诊断要消灭的东西。
		UE_LOG(LogVariantStrategy, Log, TEXT("[PoolResidual] 计入比对的属性 %d 项：%s"),
			TotalProps, *FString::Join(CountedNames, TEXT(", ")));
	}

	if (Diffs.Num() > 0)
	{
		UE_LOG(LogVariantStrategy, Warning,
			TEXT("[PoolResidual] %s 复用后与类默认不同 %d 个字段（漏复位，或蓝图变量残留）：%s"),
			*Obj->GetName(), Diffs.Num(), *FString::Join(Diffs, TEXT(", ")));
	}
#endif
}
