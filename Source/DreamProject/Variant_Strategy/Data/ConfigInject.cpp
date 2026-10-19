// ConfigInject.cpp - 通用配置注入：读 Config/GameConfig.ini，按字段名反射填值

#include "ConfigInject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/UnrealType.h"
#include "VariantStrategyLog.h"

namespace
{
	// 段(类名) → (键 → 值)
	using FCfgSection = TMap<FString, FString>;
	using FCfgTable = TMap<FString, FCfgSection>;

	/** 去首尾空白，并去掉可能带的 UTF-8 BOM。 */
	FString Norm(const FString& In)
	{
		FString S = In;
		S.TrimStartAndEndInline();
		if (!S.IsEmpty() && S[0] == 0xFEFF)
		{
			S.RightChopInline(1);
		}
		return S;
	}

	// 自己解析（不走引擎 GConfig：它那套 + / - 数组语法会把我们的键值搅浑）。
	// 支持：[段] / 键 = 值 / # 注释（整行或行尾）。
	FCfgTable ParseIni(const FString& Text)
	{
		FCfgTable Out;
		FString Section;
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines, /*bCullEmpty=*/false);
		for (const FString& RawLine : Lines)
		{
			FString Line = RawLine;
			int32 HashIdx = INDEX_NONE;
			if (Line.FindChar(TEXT('#'), HashIdx))
			{
				Line.LeftInline(HashIdx);   // 砍掉行尾注释
			}
			Line = Norm(Line);
			if (Line.IsEmpty())
			{
				continue;
			}

			if (Line.StartsWith(TEXT("[")) && Line.EndsWith(TEXT("]")))
			{
				Section = Norm(Line.Mid(1, Line.Len() - 2));
				Out.FindOrAdd(Section);
				continue;
			}

			int32 EqIdx = INDEX_NONE;
			if (Section.IsEmpty() || !Line.FindChar(TEXT('='), EqIdx))
			{
				continue;
			}
			const FString Key = Norm(Line.Left(EqIdx));
			const FString Val = Norm(Line.Mid(EqIdx + 1));
			if (!Key.IsEmpty())
			{
				Out.FindOrAdd(Section).Add(Key, Val);
			}
		}
		return Out;
	}

	const FCfgTable& LoadTable()
	{
		static const FCfgTable Table = []() -> FCfgTable
		{
			const FString Path = FPaths::ProjectConfigDir() / TEXT("GameConfig.ini");
			FString Text;
			if (!FFileHelper::LoadFileToString(Text, *Path))
			{
				UE_LOG(LogVariantStrategy, Warning, TEXT("[配置] 配置表缺失：%s（本次不做注入，全用代码默认值）"), *Path);
				return FCfgTable();
			}
			FCfgTable Out = ParseIni(Text);
			UE_LOG(LogVariantStrategy, Log, TEXT("[配置] 配置表已载入 %s：%d 个类"), *Path, Out.Num());
			return Out;
		}();
		return Table;
	}

	// BP 类名带 _C 后缀，配置里写不带后缀的 → 两个都作为候选。
	void AddKeyCandidates(const UClass* Class, TArray<FString>& Out)
	{
		const FString Name = Class->GetName();
		Out.Add(Name);
		if (Name.EndsWith(TEXT("_C")))
		{
			Out.Add(Name.LeftChop(2));
		}
	}

	// 同一条"对不上/赋值失败"只报一次（否则每个实例刷一遍）。
	void WarnOnce(const FString& Id, const FString& Msg)
	{
		static TSet<FString> Warned;
		if (Warned.Contains(Id))
		{
			return;
		}
		Warned.Add(Id);
		UE_LOG(LogVariantStrategy, Warning, TEXT("%s"), *Msg);
	}

	/** 写一个 TMap 条目（键用 KeyProp 自己的 ImportText 解析，所以 EResourceType 写 Gold 即可）。 */
	bool SetMapEntry(UObject* Object, FMapProperty* MapProp, const FString& KeyText, const FString& ValueText)
	{
		FProperty* KeyProp = MapProp->KeyProp;
		FProperty* ValProp = MapProp->ValueProp;
		if (!KeyProp || !ValProp)
		{
			return false;
		}

		// 临时键值：布局交给 KeyProp 自己管
		uint8* KeyData = static_cast<uint8*>(FMemory::Malloc(KeyProp->GetSize(), KeyProp->GetMinAlignment()));
		KeyProp->InitializeValue(KeyData);
		const bool bKeyOk = KeyProp->ImportText_Direct(*KeyText, KeyData, Object, PPF_None, nullptr) != nullptr;

		bool bOk = false;
		if (bKeyOk)
		{
			void* MapAddr = MapProp->ContainerPtrToValuePtr<void>(Object);
			FScriptMapHelper Helper(MapProp, MapAddr);

			int32 Idx = Helper.FindMapIndexWithKey(KeyData);
			if (Idx == INDEX_NONE)
			{
				Idx = Helper.AddDefaultValue_Invalid_NeedsRehash();
				KeyProp->CopyCompleteValue(Helper.GetKeyPtr(Idx), KeyData);
				Helper.Rehash();
				Idx = Helper.FindMapIndexWithKey(KeyData);   // rehash 后旧下标可能失效，重新找
			}
			if (Idx != INDEX_NONE)
			{
				bOk = ValProp->ImportText_Direct(*ValueText, Helper.GetValuePtr(Idx), Object, PPF_None, nullptr) != nullptr;
			}
		}

		KeyProp->DestroyValue(KeyData);
		FMemory::Free(KeyData);
		return bOk;
	}
}

FString ConfigInject::GetValue(const FString& Section, const FString& Key)
{
	// 复用同一份表（LoadTable 是函数内 static = "进程内只读一次"），不另写一遍 ini 解析。
	const FCfgTable& Table = LoadTable();
	const FCfgSection* Sec = Table.Find(Section);
	if (!Sec)
	{
		return FString();
	}
	const FString* Found = Sec->Find(Key);
	return Found ? *Found : FString();
}

void ConfigInject::ApplyTo(UObject* Object)
{
	if (!Object)
	{
		return;
	}
	// CDO 不注入：注到 CDO 等于改类默认值（会牵连所有实例），实例各自注入即可。
	if (Object->HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	const FCfgTable& Table = LoadTable();
	if (Table.Num() == 0)
	{
		return;
	}

	// 父类链按"基类 → 子类"排列：先套基类段，子类段逐项覆盖。
	TArray<const UClass*> Chain;
	for (const UClass* C = Object->GetClass(); C; C = C->GetSuperClass())
	{
		Chain.Insert(C, 0);
	}

	UClass* Class = Object->GetClass();
	for (const UClass* C : Chain)
	{
		TArray<FString> Sections;
		AddKeyCandidates(C, Sections);

		for (const FString& Section : Sections)
		{
			const FCfgSection* Sec = Table.Find(Section);
			if (!Sec)
			{
				continue;
			}

			for (const TPair<FString, FString>& Cell : *Sec)
			{
				const FString CellId = Section + TEXT(".") + Cell.Key;

				FString Head = Cell.Key;
				FString Sub;
				const bool bDotted = Cell.Key.Split(TEXT("."), &Head, &Sub) && !Sub.IsEmpty();

				FProperty* Prop = Class->FindPropertyByName(FName(*Head));
				// 只认设计期字段（EditAnywhere/EditDefaultsOnly）：运行时字段（如 AssignedWorkers）挡住，防被配置误写。
				if (!Prop || !Prop->HasAnyPropertyFlags(CPF_Edit))
				{
					WarnOnce(CellId, FString::Printf(TEXT("[配置] %s：没有可注入的字段 '%s'（须同名且带 EditAnywhere）"), *Section, *Head));
					continue;
				}

				if (!bDotted)
				{
					void* Addr = Prop->ContainerPtrToValuePtr<void>(Object);
					if (Prop->ImportText_Direct(*Cell.Value, Addr, Object, PPF_None, nullptr) == nullptr)
					{
						WarnOnce(CellId, FString::Printf(TEXT("[配置] %s 赋值失败：'%s'"), *CellId, *Cell.Value));
					}
					continue;
				}

				// 带 . → 往下钻一层
				if (FMapProperty* MapProp = CastField<FMapProperty>(Prop))
				{
					if (!SetMapEntry(Object, MapProp, Sub, Cell.Value))
					{
						WarnOnce(CellId, FString::Printf(TEXT("[配置] %s 赋值失败（键 '%s' 值 '%s'）"), *CellId, *Sub, *Cell.Value));
					}
					continue;
				}
				if (FStructProperty* StructProp = CastField<FStructProperty>(Prop))
				{
					FProperty* Member = StructProp->Struct ? StructProp->Struct->FindPropertyByName(FName(*Sub)) : nullptr;
					if (!Member)
					{
						WarnOnce(CellId, FString::Printf(TEXT("[配置] %s：结构体 %s 里没有字段 '%s'（跳过）"), *Section, *Head, *Sub));
						continue;
					}
					void* Base = StructProp->ContainerPtrToValuePtr<void>(Object);
					void* MemberAddr = Member->ContainerPtrToValuePtr<void>(Base);
					if (Member->ImportText_Direct(*Cell.Value, MemberAddr, Object, PPF_None, nullptr) == nullptr)
					{
						WarnOnce(CellId, FString::Printf(TEXT("[配置] %s 赋值失败：'%s'"), *CellId, *Cell.Value));
					}
					continue;
				}

				WarnOnce(CellId, FString::Printf(TEXT("[配置] %s：字段 '%s' 不是 TMap/结构体，写不了子键 '%s'（跳过）"), *Section, *Head, *Sub));
			}
		}
	}
}
