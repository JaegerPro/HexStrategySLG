// HexCommandCall.h - 唯一的指令类型：一行记录，回放时照原样再调一次
//
// 结构就三块：信封（第几回合/谁驱动）+ 载荷（谁 / 做什么 / 参数）+ 一句 Execute。
// 2026-10-20：原 UHexCommand 基类已并入本类（只剩一种指令，那层继承没用了）。
//
// ★契约 1：参数只收"简单值"（整数 / 浮点 / 布尔 / 字符串 / 名字 / 坐标 / 纯数据 USTRUCT）。
//            指针、返回值、out 参数一律不记 —— 需要"决策结果"就把它做成入口参数。
// ★契约 2：回放靠 类路径 + 函数名 找目标与入口。**改函数名 = 改谱格式 = 旧谱作废**。
// ★契约 3：目标若是实体，身份用 (坐标, 阵营)；若是 World 子系统，用类路径。绝不存裸指针。
// ★契约 4：只记"入口调用的那一刻"。派生效果（AI 决策、结算、冷却推进）一律由重演自己再算一遍，
//            不记 —— 记了反而会和重演算出来的那份打架。
// ★契约 5：带 UObject* 成员的结构体不能直接当参数（存的是实例名，跨进程无意义）；
//            改成把"坐标 + 业务键"传进来，由业务入口自己反查。

#pragma once

#include "CoreMinimal.h"
#include "HexEntity.h"             // AHexEntity（主体身份：坐标 / 阵营 / 名字）
#include "JsonObjectConverter.h"   // 结构体参数按 JSON 存
#include <type_traits>
#include "HexCommandCall.generated.h"

// 一个参数值的类型标签（枚举与整数共用 Int：回放时按目标参数的真实类型塞回去）
UENUM()
enum class EHexArgType : uint8
{
	Int,
	Num,
	Bool,
	Str,
	Name,
	Coord,
	Struct
};

// 一个参数：类型标签 + 各类型各一个坑（一次只有一个是有效的）
USTRUCT()
struct FHexArg
{
	GENERATED_BODY()

	UPROPERTY()
	EHexArgType Type = EHexArgType::Int;

	UPROPERTY()
	int64 Int = 0;

	UPROPERTY()
	double Num = 0.0;

	UPROPERTY()
	bool Bool = false;

	UPROPERTY()
	FString Str;

	UPROPERTY()
	FName Name;

	UPROPERTY()
	FHexCoord Coord;

	// Struct 槽：结构体按 JSON 存（类路径 + 字段文本）。只收"纯数据 USTRUCT"（见 ★契约 5）。
	UPROPERTY()
	FString StructType;

	UPROPERTY()
	FString StructJson;
};

// 一条"调用了某函数"的记录。目标与入口都是名字，不含任何指针。
UCLASS()
class UHexCommandCall : public UObject
{
	GENERATED_BODY()

public:
	// ========== 信封：每条指令都有 ==========
	UPROPERTY()
	int32 Turn = 0;

	UPROPERTY()
	int32 SubTurn = 0;

	UPROPERTY()
	EHexFaction Faction = EHexFaction::None;

	UPROPERTY()
	FHexCoord ActorCoord;

	UPROPERTY()
	FString ActorName;        // 仅诊断可读（池化会复用名字，别拿它当身份）

	UPROPERTY()
	FString Driver;           // 谁发起的（"C++:SetMission" / "EnemyAI:…"）

	UPROPERTY()
	FString Detail;           // 人类可读的那句话（与操作谱同源，方便对着日志看）

	// ========== 载荷：谁 + 做什么 + 材料 ==========
	// 目标类路径（UClass::GetPathName，如 /Script/DreamProject.DiplomacySubsystem）
	UPROPERTY()
	FString TargetClass;

	// 入口函数名（就是 C++ 里的函数名；回放时 FindFunctionByName 找它）
	UPROPERTY()
	FString FunctionName;

	// 按函数声明顺序排的参数值（顺序由记录侧的成员指针推导，天然一致）
	UPROPERTY()
	TArray<FHexArg> Args;

	/** 到点喂回：找目标 → 找函数 → 填参 → 调一次。false = 喂不进去（已记一条 Warning）。 */
	bool Execute(UWorld* World);

private:
	// 找目标：World 子系统按类路径；实体按 (坐标, 阵营) 且类型要对得上
	UObject* ResolveTarget(UWorld* World) const;

	// 把参数袋按 UFunction 的参数元数据填进调用栈缓冲；对不上（个数/类型）返回 false
	bool FillParams(UFunction& Function, uint8* Buffer) const;

	// 喂不进去时统一记一条（含回合、原因）—— 只有这一处会拼这条日志
	bool FailFeed(const TCHAR* Why);

	// 该格上的实体（录制时的身份靠 坐标 找回）
	static AHexEntity* EntityAt(UWorld* World, const FHexCoord& Coord);
};

namespace HexReplay
{
	// 判断"这个类型带反射结构体"（FHexCoord / FHexArmyPolicy…）：有 StaticStruct() 才算。
	template <typename TValue, typename = void>
	struct THasStaticStruct : std::false_type {};

	template <typename TValue>
	struct THasStaticStruct<TValue, std::void_t<decltype(TValue::StaticStruct())>> : std::true_type {};

	// 值 → 参数袋。只收简单值；传别的类型（指针等）在这儿直接编译失败 —— 故意让它编译不过。
	template <typename TValue>
	FHexArg MakeArg(const TValue& Value)
	{
		FHexArg Arg;
		if constexpr (std::is_same_v<TValue, bool>)
		{
			Arg.Type = EHexArgType::Bool;
			Arg.Bool = Value;
		}
		else if constexpr (std::is_enum_v<TValue>)
		{
			Arg.Type = EHexArgType::Int;
			Arg.Int = static_cast<int64>(Value);
		}
		else if constexpr (std::is_integral_v<TValue>)
		{
			Arg.Type = EHexArgType::Int;
			Arg.Int = static_cast<int64>(Value);
		}
		else if constexpr (std::is_floating_point_v<TValue>)
		{
			Arg.Type = EHexArgType::Num;
			Arg.Num = static_cast<double>(Value);
		}
		else if constexpr (std::is_same_v<TValue, FString>)
		{
			Arg.Type = EHexArgType::Str;
			Arg.Str = Value;
		}
		else if constexpr (std::is_same_v<TValue, FName>)
		{
			Arg.Type = EHexArgType::Name;
			Arg.Name = Value;
		}
		else if constexpr (std::is_same_v<TValue, FHexCoord>)
		{
			Arg.Type = EHexArgType::Coord;
			Arg.Coord = Value;
		}
		else if constexpr (THasStaticStruct<TValue>::value)
		{
			Arg.Type = EHexArgType::Struct;
			Arg.StructType = TValue::StaticStruct()->GetPathName();
			FJsonObjectConverter::UStructToJsonObjectString(TValue::StaticStruct(), &Value, Arg.StructJson);
		}
		else
		{
			// 指针 / UObject* / TArray 等：不支持（回放重建不出来），在记录处就拦住
			static_assert(sizeof(TValue) == 0, "HexReplay::Call 只收简单值：整数/浮点/布尔/字符串/名字/坐标/纯数据 USTRUCT");
		}
		return Arg;
	}

	// 补时间锚（大回合 / 小回合）与驱动者，然后交给录制器。没有录制器（测试关卡）时静默跳过。
	void RecordCommand(const UObject* WorldContext, UHexCommandCall* Command);

	// 记录一次入口调用（这就是新功能在记录侧要写的全部）。
	// 成员函数指针只为**编译期核对参数个数与类型**；落盘的只有 类路径 + 函数名 + 参数值 + 发起阵营。
	// 函数签名与实参各用一个包：const 引用参数在两边会被推导成不同类型（FHexCoord 与 const FHexCoord&），
	// 共用一个包会"模板参数不明确"；分开后由下面两条 static_assert 保证个数与类型一致。
	// TRet 允许非 void 返回（如 IssueUnit 返回新兵）——返回值一律丢弃，不记。
	//
	// ★ Initiator 必须显式给：回放器只喂"玩家发起"的指令（AI 阵营由它自己推演，重复喂会双执行）。
	//   以前靠"目标是实体就从它身上取阵营"推断，子系统目标（外交/建造）因此拿不到阵营 → 玩家的
	//   外交/建造指令在回放里一条都没被喂回。现在没有默认值，漏了直接编译不过。
	template <typename T, typename TRet, typename... TFuncArgs, typename... TArgs>
	UHexCommandCall* Call(const UObject* WorldContext, T* Target, EHexFaction Initiator, const TCHAR* FuncName,
		TRet (T::*)(TFuncArgs...), const TArgs&... Args)
	{
		static_assert(std::is_base_of_v<UObject, T>, "HexReplay::Call 的 Target 必须是 UObject");
		static_assert(sizeof...(TFuncArgs) == sizeof...(TArgs), "参数个数与函数声明不一致");
		static_assert((std::is_convertible_v<const TArgs&, TFuncArgs> && ...), "参数类型与函数声明不一致");

		if (!Target || !FuncName)
		{
			return nullptr;
		}

		UHexCommandCall* Cmd = NewObject<UHexCommandCall>(GetTransientPackage());

		// 发起阵营：显式传入（回放器按它决定喂不喂）。不要从目标推断 —— 子系统目标没有阵营。
		Cmd->Faction = Initiator;

		// 实体目标额外带坐标/名字（回放靠坐标找回同一个实体；名字仅供诊断）
		if constexpr (std::is_base_of_v<AHexEntity, T>)
		{
			Cmd->ActorName = Target->GetName();
			Cmd->ActorCoord = Target->GetHexCoord();
		}

		Cmd->TargetClass = Target->GetClass()->GetPathName();
		Cmd->FunctionName = FuncName;
		(Cmd->Args.Add(MakeArg(Args)), ...);
		Cmd->Detail = FString::Printf(TEXT("%s::%s"), *Target->GetClass()->GetName(), FuncName);

		RecordCommand(WorldContext ? WorldContext : Target, Cmd);
		return Cmd;
	}
}

// 记录一行调用（推荐用法）：函数名只写一次。
// 展开后等价于 HexReplay::Call(World, Target, TEXT("Func"), &Class::Func, 参数...)：
//   Func 被同时变成字符串（进文件）与成员指针（只给编译器核对类型）。
// 为什么需要宏：C++ 无法从成员函数指针问出名字，而跨进程稳定的标识只有字符串 —— 两份只能各写一遍。
// 用法：HEX_REPLAY_CALL(World, Dip, From, SetAlly, A, B);   ← 第三个参数是"谁发起的"
#define HEX_REPLAY_CALL(WorldContext, Target, Initiator, Func, ...)                             \
	HexReplay::Call(WorldContext, Target, Initiator, TEXT(#Func),                               \
		&std::remove_cv_t<std::remove_pointer_t<std::decay_t<decltype(Target)>>>::Func          \
		__VA_OPT__(,) __VA_ARGS__)
