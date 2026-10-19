// HexCommandLegacyRead.cpp - 旧谱只读通道的实现（**整份临时**，见头文件）。
//
// 代码是从 HexCommandIO.cpp **原样搬过来**的（2026-09-21），行为一字未改：
//   当年它和 JSON 那套住在一起，于是 HexCommandIO 必须认得每一种指令 —— 约束就只剩人嘴上的。
//   搬出来之后 HexCommandIO 不认识任何具体指令，chk_cmdlayer.ps1 的 R1 才能机械判定。

#include "HexCommandLegacyRead.h"

#include "HexCommandOrder.h"        // ↓ 键 → 字段的翻译要认得每种指令（这就是"脏"集中的地方）
#include "HexCommandAbortMission.h"
#include "HexCommandIssueUnit.h"
#include "HexCommandConscript.h"
#include "HexCommandBuild.h"
#include "HexCommandDiplomacy.h"
#include "VariantStrategyLog.h"

namespace
{
	// —— 解析：`key=value` 序列；值可以是 "带 空格" 或裸串 ——
	void Tokenize(const FString& Line, TMap<FString, FString>& Out)
	{
		const int32 N = Line.Len();
		int32 i = 0;
		while (i < N)
		{
			while (i < N && FChar::IsWhitespace(Line[i]))
			{
				++i;
			}
			if (i >= N)
			{
				break;
			}

			const int32 KeyStart = i;
			while (i < N && Line[i] != TEXT('=') && !FChar::IsWhitespace(Line[i]))
			{
				++i;
			}
			const FString Key = Line.Mid(KeyStart, i - KeyStart);
			if (Key.IsEmpty())
			{
				++i;   // 防御：不认识的前缀，跳一格继续（绝不死循环）
				continue;
			}

			if (i >= N || Line[i] != TEXT('='))
			{
				Out.Add(Key, FString());   // 裸标记
				continue;
			}

			++i;   // 跳过 '='
			FString Value;
			if (i < N && Line[i] == TEXT('"'))
			{
				++i;
				while (i < N && Line[i] != TEXT('"'))
				{
					Value.AppendChar(Line[i]);
					++i;
				}
				++i;   // 跳过收尾引号
			}
			else
			{
				while (i < N && !FChar::IsWhitespace(Line[i]))
				{
					Value.AppendChar(Line[i]);
					++i;
				}
			}
			Out.Add(Key, Value);
		}
	}

	FString GetStr(const TMap<FString, FString>& KV, const TCHAR* Key)
	{
		if (const FString* Found = KV.Find(Key))
		{
			return *Found;
		}
		return FString();
	}

	int32 GetInt(const TMap<FString, FString>& KV, const TCHAR* Key, int32 Default = 0)
	{
		const FString* Found = KV.Find(Key);
		return (Found && !Found->IsEmpty()) ? FCString::Atoi(**Found) : Default;
	}

	FHexCoord GetCoord(const TMap<FString, FString>& KV, const TCHAR* Key)
	{
		FHexCoord C;
		FString S = GetStr(KV, Key);
		if (!S.IsEmpty())
		{
			FString Q, R;
			if (S.Split(TEXT(","), &Q, &R))
			{
				C.Q = FCString::Atoi(*Q);
				C.R = FCString::Atoi(*R);
			}
		}
		return C;
	}

	TArray<FHexCoord> GetWaypoints(const TMap<FString, FString>& KV, const TCHAR* Key)
	{
		TArray<FHexCoord> Out;
		FString S = GetStr(KV, Key);
		if (S.IsEmpty())
		{
			return Out;
		}
		TArray<FString> Parts;
		S.ParseIntoArray(Parts, TEXT(";"), /*InCullEmpty=*/true);
		for (const FString& P : Parts)
		{
			FString Q, R;
			if (P.Split(TEXT(","), &Q, &R))
			{
				FHexCoord C;
				C.Q = FCString::Atoi(*Q);
				C.R = FCString::Atoi(*R);
				Out.Add(C);
			}
		}
		return Out;
	}

	// 旧谱的短名（kind=Order 等）→ 命令类。只读通道专用。
	UClass* LegacyClassOf(const FString& KindName)
	{
		if (KindName == TEXT("Order"))        { return UHexCommandOrder::StaticClass(); }
		if (KindName == TEXT("AbortMission")) { return UHexCommandAbortMission::StaticClass(); }
		if (KindName == TEXT("IssueUnit"))    { return UHexCommandIssueUnit::StaticClass(); }
		if (KindName == TEXT("Conscript"))    { return UHexCommandConscript::StaticClass(); }
		if (KindName == TEXT("Build"))        { return UHexCommandBuild::StaticClass(); }
		if (KindName == TEXT("Diplomacy"))    { return UHexCommandDiplomacy::StaticClass(); }
		return nullptr;
	}

	// 旧键 → 对象字段（只读；键名沿用 2026-09 的写法）
	void ReadLegacyFields(const TMap<FString, FString>& KV, UHexCommandOrder& C)
	{
		C.MissionType = HexCommandLog::EnumFromName<EHexMissionType>(GetStr(KV, TEXT("mission")), EHexMissionType::Idle);
		C.TargetCoord = GetCoord(KV, TEXT("target"));
		C.TargetName = GetStr(KV, TEXT("tname"));
		C.BuildType = HexCommandLog::EnumFromName<EBuildingType>(GetStr(KV, TEXT("build")), EBuildingType::None);
		C.Policy.OnWeak = HexCommandLog::EnumFromName<EHexCombatStance>(GetStr(KV, TEXT("onweak")), EHexCombatStance::FightToDeath);
		C.Policy.Engage = HexCommandLog::EnumFromName<EHexOrderMode>(GetStr(KV, TEXT("engage")), EHexOrderMode::MarchAvoid);
		C.Waypoints = GetWaypoints(KV, TEXT("waypoints"));
	}

	void ReadLegacyFields(const TMap<FString, FString>& /*KV*/, UHexCommandAbortMission& /*C*/)
	{
	}

	void ReadLegacyFields(const TMap<FString, FString>& KV, UHexCommandIssueUnit& C)
	{
		C.SpawnAt = GetCoord(KV, TEXT("target"));
		C.SoldierName = GetStr(KV, TEXT("tname"));
		C.Amount = GetInt(KV, TEXT("amount"));
		C.CostFood = GetInt(KV, TEXT("food"));
		C.CostGold = GetInt(KV, TEXT("gold"));
	}

	void ReadLegacyFields(const TMap<FString, FString>& KV, UHexCommandConscript& C)
	{
		C.Amount = GetInt(KV, TEXT("amount"));
		C.CostGold = GetInt(KV, TEXT("gold"));
	}

	void ReadLegacyFields(const TMap<FString, FString>& KV, UHexCommandBuild& C)
	{
		C.AtCoord = GetCoord(KV, TEXT("target"));
		C.BuildingName = GetStr(KV, TEXT("tname"));
		C.BuildType = HexCommandLog::EnumFromName<EBuildingType>(GetStr(KV, TEXT("build")), EBuildingType::None);
	}

	void ReadLegacyFields(const TMap<FString, FString>& KV, UHexCommandDiplomacy& C)
	{
		C.Counterpart = HexCommandLog::EnumFromName<EHexFaction>(GetStr(KV, TEXT("tname")), EHexFaction::None);
		C.ActionName = GetStr(KV, TEXT("action"));
	}
}

UHexCommand* HexCommandLegacyRead::ParseLine(const FString& Line)
{
	TMap<FString, FString> KV;
	Tokenize(Line, KV);
	if (!KV.Contains(TEXT("kind")))
	{
		return nullptr;   // 没有 kind 就不是指令行
	}

	UClass* Class = LegacyClassOf(GetStr(KV, TEXT("kind")));
	if (!Class)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[指令谱] 旧谱里的 kind 认不出来：%s"), *GetStr(KV, TEXT("kind")));
		return nullptr;
	}

	UHexCommand* Command = NewObject<UHexCommand>(GetTransientPackage(), Class);

	// —— 信封 ——
	Command->Turn = GetInt(KV, TEXT("t"));
	Command->SubTurn = GetInt(KV, TEXT("sub"));
	Command->Faction = HexCommandLog::EnumFromName<EHexFaction>(GetStr(KV, TEXT("faction")), EHexFaction::None);
	Command->ActorCoord = GetCoord(KV, TEXT("actor"));
	Command->ActorName = GetStr(KV, TEXT("name"));
	Command->Driver = GetStr(KV, TEXT("driver"));
	Command->Detail = GetStr(KV, TEXT("detail"));

	// —— 各类型的字段（缺字段 = 默认值）——
	if (UHexCommandOrder* AsOrder = Cast<UHexCommandOrder>(Command))                       { ReadLegacyFields(KV, *AsOrder); }
	else if (UHexCommandAbortMission* AsAbort = Cast<UHexCommandAbortMission>(Command))    { ReadLegacyFields(KV, *AsAbort); }
	else if (UHexCommandIssueUnit* AsIssueUnit = Cast<UHexCommandIssueUnit>(Command))      { ReadLegacyFields(KV, *AsIssueUnit); }
	else if (UHexCommandConscript* AsConscript = Cast<UHexCommandConscript>(Command))      { ReadLegacyFields(KV, *AsConscript); }
	else if (UHexCommandBuild* AsBuild = Cast<UHexCommandBuild>(Command))                  { ReadLegacyFields(KV, *AsBuild); }
	else if (UHexCommandDiplomacy* AsDiplomacy = Cast<UHexCommandDiplomacy>(Command))      { ReadLegacyFields(KV, *AsDiplomacy); }

	return Command;
}
