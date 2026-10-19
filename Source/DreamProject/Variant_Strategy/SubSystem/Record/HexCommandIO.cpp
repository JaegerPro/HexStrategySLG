// HexCommandIO.cpp - 指令谱行格式的实现（改格式只改这一个文件）
//
// 【结构】两段式，见头文件：
//   写：一行一个 JSON 对象。字段由反射按 UPROPERTY 自动翻，另加 "type"（类路径）与 "seq"。
//   读：先看行首是不是 '{'，是则走 JSON（按 type 造对象），否则交给旧谱只读通道。
//
// ★ 本文件**不认识任何具体指令** —— 这不是风格，是判据："加一种指令 = 加一个文件"这条约束，
//   正因为这里一个类名都没有，才能被 Saved/runcmd/chk_cmdlayer.ps1 机械地判定（R1）。
//   旧格式那套"按 kind 建对象 / 按 kind 填字段"集中在 HexCommandLegacyRead.*（临时件，整份可删）。

#include "HexCommandIO.h"

#include "HexCommandLegacyRead.h"           // 旧谱（key=value）只读通道
#include "JsonObjectConverter.h"            // UStruct ↔ JSON：按 UPROPERTY 自动翻，本文件不认识任何字段
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/UObjectHash.h"            // GetDerivedClasses（自检要遍历所有命令类）
#include "UObject/UnrealType.h"             // TFieldIterator / FProperty（自检要逐字段比对）
#include "VariantStrategyLog.h"

namespace
{
	// "type" 是我们自己起的键（不是字段名）：一处字面量，读写共用。
	const TCHAR* TypeFieldName = TEXT("type");

	// =======================================================================
	// 新格式：一行一个 JSON 对象
	// =======================================================================
	UHexCommand* ParseJsonLine(const FString& Line)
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
		if (!Class || !Class->IsChildOf(UHexCommand::StaticClass()))
		{
			UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 认不出这条指令的类型：%s"), *TypePath);
			return nullptr;
		}

		UHexCommand* Command = NewObject<UHexCommand>(GetTransientPackage(), Class);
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

FString HexCommandIO::FormatLine(const UHexCommand& Command, int32 Seq)
{
	// 字段：反射按 UPROPERTY 自动翻（本文件不认识任何字段）
	TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
	if (!FJsonObjectConverter::UStructToJsonObject(Command.GetClass(), &Command, Obj))
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 这条指令转 JSON 失败：%s"), *Command.TypeName());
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
	// 不引通用分词器：那个分词器住在旧谱只读通道里，将来随它一起删；而头属于新格式，得自己活下来。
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

UHexCommand* HexCommandIO::ParseLine(const FString& Line)
{
	// 注释行 / 空行不是数据行（调用方按 nullptr 跳过）
	if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
	{
		return nullptr;
	}
	if (Line.StartsWith(TEXT("{")))
	{
		return ParseJsonLine(Line);                    // 新格式
	}
	return HexCommandLegacyRead::ParseLine(Line);      // 旧 key=value（基线谱，只读通道）
}

FString HexCommandIO::SelfCheckRoundTrip()
{
	FString Failures;

	// 遍历"所有命令子类"：不用维护清单 —— 加一种命令自动进检查（这一点和"加类型不改公共代码"是一体的）
	TArray<UClass*> CommandClasses;
	GetDerivedClasses(UHexCommand::StaticClass(), CommandClasses, /*bRecursive=*/true);

	for (UClass* Class : CommandClasses)
	{
		if (!Class || Class->HasAnyClassFlags(CLASS_Abstract))
		{
			continue;
		}

		UHexCommand* Original = NewObject<UHexCommand>(GetTransientPackage(), Class);

		// ① 写得出去吗
		const FString Line = FormatLine(*Original, 0);
		if (Line.IsEmpty())
		{
			Failures += FString::Printf(TEXT("%s:write-failed; "), *Class->GetName());
			continue;
		}

		// ② 读得回来吗（类型对不对）
		UHexCommand* Reloaded = ParseLine(Line);
		if (!Reloaded || Reloaded->GetClass() != Class)
		{
			Failures += FString::Printf(TEXT("%s:read-failed; "), *Class->GetName());
			continue;
		}

		// ③ 逐字段比对：反射列得出的字段，值必须一模一样
		int32 PropCount = 0;
		for (TFieldIterator<FProperty> Prop(Class); Prop; ++Prop)
		{
			++PropCount;
			if (!Prop->Identical_InContainer(Original, Reloaded))
			{
				Failures += FString::Printf(TEXT("%s.%s:mismatch; "), *Class->GetName(), *Prop->GetName());
			}
		}

		// ④ 写出几个键 vs 类里有几个字段：数量不等 = 有字段被静默漏掉（最危险的一类错，不报错只少一列）
		TSharedPtr<FJsonObject> Obj;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Line), Obj) && Obj.IsValid())
		{
			const int32 WrittenCount = Obj->Values.Num() - 2;   // 减掉 IO 自己加的 type 与 seq
			if (WrittenCount != PropCount)
			{
				Failures += FString::Printf(TEXT("%s:field-count %d-in-class %d-written; "),
					*Class->GetName(), PropCount, WrittenCount);
			}
		}
	}

	return Failures;
}
