// HexCommandCall.cpp - 指令的记录入口 + 回放时的"喂回"
//
// 本文件是**通用机制**，不认识任何业务：新功能不在这里加任何分支。
// 唯一例外是文件末尾的 Hex.Replay.CallDemo —— 那是给用户看的示范块，整块可删。

#include "HexCommandCall.h"

#include "HexMapSubsystem.h"               // EntityAt（按坐标找回实体）
#include "TurnSubsystem.h"                 // 时间锚：大回合 / 小回合
#include "HexCommandRecorderSubsystem.h"   // 唯一写入口
#include "HexActionLogSubsystem.h"         // 驱动栈（"这条指令是谁驱动的"）
#include "HexCommandIO.h"                  // 示范块：把记录行打出来（正常回放不需要它）
#include "DiplomacySubsystem.h"            // 示范块：拿一个真实子系统当例子
#include "Subsystems/WorldSubsystem.h"
#include "UObject/UnrealType.h"            // FProperty 家族（按 UFunction 参数元数据填值）
#include "HAL/IConsoleManager.h"
#include "VariantStrategyLog.h"

namespace
{
	// 类路径 → UClass。原生类能直接找到；蓝图类走 LoadObject（回放时可能还没加载）。
	UClass* FindTargetClass(const FString& Path)
	{
		if (Path.IsEmpty())
		{
			return nullptr;
		}
		UClass* Class = FindObject<UClass>(nullptr, *Path);
		return Class ? Class : LoadObject<UClass>(nullptr, *Path);
	}
}

void HexReplay::RecordCommand(const UObject* WorldContext, UHexCommandCall* Command)
{
	if (!Command)
	{
		return;
	}

	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	UHexCommandRecorderSubsystem* Recorder = World ? World->GetSubsystem<UHexCommandRecorderSubsystem>() : nullptr;
	if (!Recorder)
	{
		return;   // 没有子系统（测试关卡 / 世界还没起）：静默跳过，玩法零影响
	}

	// 时间锚与驱动者由这里统一补：调用方只说"谁对谁做了什么"，少一个地方要传参，就少一个地方会传错。
	if (const UTurnSubsystem* TurnSys = World->GetSubsystem<UTurnSubsystem>())
	{
		Command->Turn = TurnSys->GetTurnCount();
		Command->SubTurn = TurnSys->GetSubTurnIndex();
	}
	if (const UHexActionLogSubsystem* LogSys = World->GetSubsystem<UHexActionLogSubsystem>())
	{
		Command->Driver = LogSys->GetDriverChain();
	}

	Recorder->Record(Command);
}

bool UHexCommandCall::FailFeed(const TCHAR* Why)
{
	UE_LOG(LogVariantStrategy, Warning, TEXT("[指令回放] t=%d sub=%d %s 喂不进去：%s"),
		Turn, SubTurn, *Detail, Why);
	return false;
}

AHexEntity* UHexCommandCall::EntityAt(UWorld* World, const FHexCoord& Coord)
{
	UHexMapSubsystem* MapSys = World ? World->GetSubsystem<UHexMapSubsystem>() : nullptr;
	return MapSys ? MapSys->GetEntityAt(Coord) : nullptr;
}

UObject* UHexCommandCall::ResolveTarget(UWorld* World) const
{
	UClass* Class = FindTargetClass(TargetClass);
	if (!Class)
	{
		return nullptr;
	}

	// 子系统：类路径就够了（唯一实例，按类取）
	if (Class->IsChildOf(UWorldSubsystem::StaticClass()))
	{
		return World->GetSubsystemBase(Class);
	}

	// 实体：靠信封里的 (坐标, 阵营) 找回 —— 一格一实体，重放时能对上同一个
	if (AHexEntity* Entity = EntityAt(World, ActorCoord))
	{
		return Entity->IsA(Class) ? Entity : nullptr;
	}
	return nullptr;
}

bool UHexCommandCall::FillParams(UFunction& Function, uint8* Buffer) const
{
	// 参数袋的顺序 = 记录时成员指针的参数顺序，所以这里只需按声明顺序逐个塞。
	// 类型对不上就整条作废（宁可不喂，也不要悄悄传错参数）。
	int32 Index = 0;
	for (TFieldIterator<FProperty> It(&Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		FProperty* Prop = *It;
		if (Prop->HasAnyPropertyFlags(CPF_ReturnParm))
		{
			continue;   // 返回值不记也不喂
		}
		if (!Args.IsValidIndex(Index))
		{
			return false;
		}
		const FHexArg& Arg = Args[Index++];

		if (FEnumProperty* EnumProp = CastField<FEnumProperty>(Prop))
		{
			EnumProp->GetUnderlyingProperty()->SetIntPropertyValue(Prop->ContainerPtrToValuePtr<void>(Buffer), Arg.Int);
		}
		else if (FNumericProperty* NumProp = CastField<FNumericProperty>(Prop))
		{
			if (NumProp->IsInteger())
			{
				NumProp->SetIntPropertyValue(Prop->ContainerPtrToValuePtr<void>(Buffer), Arg.Int);
			}
			else
			{
				if (Arg.Type != EHexArgType::Num)
				{
					return false;
				}
				NumProp->SetFloatingPointPropertyValue(Prop->ContainerPtrToValuePtr<void>(Buffer), Arg.Num);
			}
		}
		else if (FBoolProperty* BoolProp = CastField<FBoolProperty>(Prop))
		{
			BoolProp->SetPropertyValue_InContainer(Buffer, Arg.Bool);
		}
		else if (FStrProperty* StrProp = CastField<FStrProperty>(Prop))
		{
			StrProp->SetPropertyValue(Prop->ContainerPtrToValuePtr<void>(Buffer), Arg.Str);
		}
		else if (FNameProperty* NameProp = CastField<FNameProperty>(Prop))
		{
			NameProp->SetPropertyValue(Prop->ContainerPtrToValuePtr<void>(Buffer), Arg.Name);
		}
		else if (FStructProperty* StructProp = CastField<FStructProperty>(Prop))
		{
			if (StructProp->Struct == FHexCoord::StaticStruct())
			{
				*StructProp->ContainerPtrToValuePtr<FHexCoord>(Buffer) = Arg.Coord;
			}
			else if (Arg.Type == EHexArgType::Struct && Arg.StructType == StructProp->Struct->GetPathName())
			{
				// 结构体按 JSON 还原（字段名即键名）。用 UStruct* 版重载：这里只有运行时类型，没有编译期类型。
				TSharedPtr<FJsonObject> Obj;
				if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Arg.StructJson), Obj) || !Obj.IsValid())
				{
					return false;
				}
				void* Dest = StructProp->ContainerPtrToValuePtr<void>(Buffer);
				if (!FJsonObjectConverter::JsonObjectToUStruct(Obj.ToSharedRef(), StructProp->Struct, Dest, 0, 0))
				{
					return false;
				}
			}
			else
			{
				return false;
			}
		}
		else
		{
			return false;   // 指针 / 容器等：不是可回放的参数类型
		}
	}

	return Index == Args.Num();
}

bool UHexCommandCall::Execute(UWorld* World)
{
	if (!World)
	{
		return FailFeed(TEXT("没有 World"));
	}

	UObject* Target = ResolveTarget(World);
	if (!Target)
	{
		return FailFeed(TEXT("找不到目标（类路径没加载，或该格上没有这种实体）"));
	}

	UFunction* Function = Target->FindFunction(FName(*FunctionName));
	if (!Function)
	{
		return FailFeed(TEXT("目标上找不到这个函数（是不是改名了？改名等于旧谱作废）"));
	}

	// 参数缓冲：按 UFunction 声明的布局分配并初始化（FString 等参数需要构造）
	uint8* Buffer = static_cast<uint8*>(FMemory::Malloc(FMath::Max<int32>(Function->ParmsSize, 1)));
	Function->InitializeStruct(Buffer);

	const bool bFilled = FillParams(*Function, Buffer);
	if (bFilled)
	{
		Target->ProcessEvent(Function, Buffer);
	}

	Function->DestroyStruct(Buffer);
	FMemory::Free(Buffer);

	if (!bFilled)
	{
		return FailFeed(TEXT("参数对不上（个数或类型），这条指令没有喂回去"));
	}
	return true;
}

// ===========================================================================
// 示范块（可整块删除）：Hex.Replay.CallDemo
//   把"一行记录 → 落盘行 → 读回 → 喂回"整条链路当场走一遍，日志里打印前后关系。
//   只在手工敲命令时才执行，验收门不会碰它。
// ===========================================================================
#if !UE_BUILD_SHIPPING
namespace
{
	void RunCallDemo(UWorld* World)
	{
		UDiplomacySubsystem* Dip = World ? World->GetSubsystem<UDiplomacySubsystem>() : nullptr;
		if (!Dip)
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[演示] 没有外交子系统，先起一局再试"));
			return;
		}

		// 用一对"开局没被配置过"的阵营：没冷却、初始中立，变化一眼看得出
		const EHexFaction A = EHexFaction::Faction3;
		const EHexFaction B = EHexFaction::Faction4;
		const EHexRelation Before = Dip->GetRelation(A, B);

		// ① 记录侧的全部成本：这一行（函数名只写一次）
		UHexCommandCall* Cmd = HEX_REPLAY_CALL(World, Dip, A, SetAlly, A, B);
		if (!Cmd)
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[演示] 记录失败"));
			return;
		}

		// ② 回放侧：把刚记的那条走一遍 写行 → 读回 → 喂回（回放器平时做的就是这件事）
		const FString Line = HexCommandIO::FormatLine(*Cmd, 0);
		UE_LOG(LogVariantStrategy, Log, TEXT("[演示] 落盘行: %s"), *Line);

		UHexCommandCall* Reloaded = HexCommandIO::ParseLine(Line);
		const bool bFed = Reloaded ? Reloaded->Execute(World) : false;

		const EHexRelation After = Dip->GetRelation(A, B);
		UE_LOG(LogVariantStrategy, Log, TEXT("[演示] 读回=%s 喂回=%s 关系 %s<->%s: %s -> %s"),
			Reloaded ? TEXT("HexCommandCall") : TEXT("失败"),
			bFed ? TEXT("成功") : TEXT("失败"),
			*UEnum::GetValueAsString(A), *UEnum::GetValueAsString(B),
			*UEnum::GetValueAsString(Before), *UEnum::GetValueAsString(After));
	}

	FAutoConsoleCommand GCallDemo(
		TEXT("Hex.Replay.CallDemo"),
		TEXT("示范通用回放指令：记录一行 -> 落盘行 -> 读回 -> 喂回（会改 Faction3 与 Faction4 的外交关系）"),
		FConsoleCommandWithWorldDelegate::CreateStatic(&RunCallDemo));
}
#endif
