// HexCommandIO.cpp - 指令谱行格式的实现（改格式只改这一个文件）
//
// 【结构】写：一行一个 JSON 对象（字段由反射按 UPROPERTY 自动翻，另加 "type" 与 "seq"）。
//         读：只认 JSON 行；旧 key=value 谱随旧指令族一并删除（认不出就 Verbose 跳过）。
//
// ★ 本文件**不认识任何具体业务** —— 记录/回放机制与玩法之间的唯一接口是"类路径 + 函数名 + 参数袋"。

#include "HexCommandIO.h"

#include "JsonObjectConverter.h"            // UStruct ↔ JSON：按 UPROPERTY 自动翻，本文件不认识任何字段
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/UnrealType.h"             // TFieldIterator / FProperty（自检要逐字段比对）
#include "VariantStrategyLog.h"

namespace
{
	// "type" 是我们自己起的键（不是字段名）：一处字面量，读写共用。
	const TCHAR* TypeFieldName = TEXT("type");

	UHexCommandCall* ParseJsonLine(const FString& Line)
	{
		TSharedPtr<FJsonObject> Obj;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
		if (!FJsonSerializer::Deserialize(Reader, Obj) || !Obj.IsValid())
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 这一行不是合法 JSON，跳过：%s"), *Line.Left(120));
			return nullptr;
		}

		// 类型 → 类：靠类路径找（原生类，读得到）
		FString TypePath;
		if (!Obj->TryGetStringField(TypeFieldName, TypePath))
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 这行 JSON 没有 %s 字段，跳过"), TypeFieldName);
			return nullptr;
		}
		UClass* Class = FindObject<UClass>(nullptr, *TypePath);
		if (!Class)
		{
			Class = LoadObject<UClass>(nullptr, *TypePath);
		}
		if (!Class || !Class->IsChildOf(UHexCommandCall::StaticClass()))
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 认不出这条指令的类型：%s"), *TypePath);
			return nullptr;
		}

		UHexCommandCall* Command = NewObject<UHexCommandCall>(GetTransientPackage(), Class);
		if (!FJsonObjectConverter::JsonObjectToUStruct(Obj.ToSharedRef(), Class, Command))
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 字段没能填回对象：%s"), *TypePath);
			return nullptr;
		}
		return Command;
	}
}

FString HexCommandIO::FormatHeader(const FString& StartStamp, int32 Seed, int32 Count)
{
	return FString::Printf(TEXT("# HexCommandReplay v1 start=%s seed=%d commands=%d"),
		*StartStamp, Seed, Count);
}

FString HexCommandIO::FormatLine(const UHexCommandCall& Command, int32 Seq)
{
	// 字段：反射按 UPROPERTY 自动翻（本文件不认识任何字段）
	TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
	if (!FJsonObjectConverter::UStructToJsonObject(Command.GetClass(), &Command, Obj))
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 这条指令转 JSON 失败：%s"), *Command.Detail);
		return FString();
	}

	// 类型名（读回时要靠它造对象）与行号（只属于文件，不属于指令本身）
	Obj->SetStringField(TypeFieldName, Command.GetClass()->GetPathName());
	Obj->SetNumberField(TEXT("seq"), Seq);

	// ★契约：必须用 CondensedJsonPrintPolicy —— TJsonWriterFactory 的默认策略是 **Pretty**（缩进 + 换行），
	//   那样一条指令会摊成十几行，而读取是按行喂的（一行一条），整份谱当场读不回来。
	FString Out;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
	FJsonSerializer::Serialize(Obj, Writer);
	Writer->Close();   // 必须在返回前收尾：字符串是在收尾时落进 Out 的
	return Out;
}

bool HexCommandIO::ParseHeader(const FString& Line, int32& OutSeed, FString& OutStartStamp)
{
	if (!Line.StartsWith(TEXT("#")) || !Line.Contains(TEXT("HexCommandReplay")))
	{
		return false;
	}

	// 头是固定形状（见 FormatHeader），只抓两个值：seed= 与 start=。
	OutSeed = 0;
	OutStartStamp.Reset();

	int32 At = Line.Find(TEXT("seed="), ESearchCase::CaseSensitive);
	if (At != INDEX_NONE)
	{
		OutSeed = FCString::Atoi(*Line.Mid(At + 5));   // Atoi 读到第一个非数字为止
	}
	At = Line.Find(TEXT("start="), ESearchCase::CaseSensitive);
	if (At != INDEX_NONE)
	{
		const FString Rest = Line.Mid(At + 6);
		const int32 End = Rest.Find(TEXT(" seed="), ESearchCase::CaseSensitive);
		OutStartStamp = (End == INDEX_NONE) ? Rest : Rest.Left(End);
	}
	return true;
}

UHexCommandCall* HexCommandIO::ParseLine(const FString& Line)
{
	// 注释行 / 空行不是数据行（调用方按 nullptr 跳过）
	if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
	{
		return nullptr;
	}
	if (Line.StartsWith(TEXT("{")))
	{
		return ParseJsonLine(Line);
	}

	// 旧 key=value 谱（2026-09 之前）随旧指令族一起删除：这类行按 Verbose 跳过（老 fixture 会成片出现，不该刷 Warning）。
	// 只有"看起来是 JSON 却认不出类型"才是真问题（上面那两处 Warning）。
	UE_LOG(LogVariantStrategy, Verbose, TEXT("[指令谱] 跳过非 JSON 行：%s"), *Line.Left(120));
	return nullptr;
}

FString HexCommandIO::SelfCheckRoundTrip()
{
	FString Failures;

	// 只有一种指令了，所以不再遍历子类：造一条空指令走一趟 写 → 读 → 逐字段比对。
	UHexCommandCall* Original = NewObject<UHexCommandCall>(GetTransientPackage());

	const FString Line = FormatLine(*Original, 0);
	if (Line.IsEmpty())
	{
		return TEXT("write-failed; ");
	}

	UHexCommandCall* Reloaded = ParseLine(Line);
	if (!Reloaded)
	{
		return TEXT("read-failed; ");
	}

	// ④ 逐字段比对：反射列得出的字段，值必须一模一样
	int32 PropCount = 0;
	for (TFieldIterator<FProperty> Prop(UHexCommandCall::StaticClass()); Prop; ++Prop)
	{
		++PropCount;
		if (!Prop->Identical_InContainer(Original, Reloaded))
		{
			Failures += FString::Printf(TEXT("%s:mismatch; "), *Prop->GetName());
		}
	}

	// ⑤ 写出几个键 vs 类里有几个字段：数量不等 = 有字段被静默漏掉（最危险的一类错，不报错只少一列）
	TSharedPtr<FJsonObject> Obj;
	if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Obj) && Obj.IsValid())
	{
		const int32 WrittenCount = Obj->Values.Num() - 2;   // 减掉 IO 自己加的 type 与 seq
		if (WrittenCount != PropCount)
		{
			Failures += FString::Printf(TEXT("field-count %d-in-class %d-written; "), PropCount, WrittenCount);
		}
	}

	return Failures;
}
