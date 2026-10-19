// HexCommand.h - 一条指令 = 一个对象
//
// 与另两本谱的关系（三本各管一层，别混）：
//   行动谱 UHexActionLogSubsystem：单位【已执行的动作】→ 供表现层播放。是"结果"。
//   操作谱 HexOperationLog    ：玩家/AI【下达的操作】的**文本**，只给人看。是"给人读的日志"。
//   指令谱（本文件这一族）：玩家/AI【下达的指令】，重放时喂回原收口。是"给机器读的输入"。
//
// ===========================================================================
// 【2026-09-21 第三次改形：从"数据 + 名单"改成"对象 + 重写"】
//   上一版：一条指令是一个纯数据结构（信封 + 参数盒），另外两处名单分别回答
//   "这种指令用哪个参数盒""这种指令怎么喂回"。于是加一种指令要动 4 个文件 —— 一件事的知识
//   散在四个地方（高耦合），而且"怎么喂回"全挤在放映员一个文件里（低内聚）。
//
//   现在：一条指令 = 一个 UObject 子类。信封在父类（本文件），字段与"怎么喂回"都在子类自己文件里。
//     · 放映员只调 `Cmd->Execute(World)` —— 挑哪个实现由虚函数表办，不再有名单、不再有 switch；
//     · 加一种指令 = **加一个文件**（子类），公共代码一个字不动；
//     · 落盘/读回仍由反射自动完成（字段名即键名），另加一个"类型名"字段用于读回时造对象。
//
//   ★契约 1：字段要落盘就必须是 UPROPERTY —— 不是 UPROPERTY 的字段会被**静默漏掉**
//            （不报错、只是文件里少一列，回放时那项永远是默认值）。
//   ★契约 2：类名进了文件格式（读回时要靠它造对象）。**改子类名 = 改格式 = 旧谱作废**，
//            要改名就得同时提供迁移或接受作废。
// ===========================================================================

#pragma once

#include "CoreMinimal.h"
#include "HexGridManager.h"    // EHexFaction
#include "HexMathLibrary.h"    // FHexCoord
#include "HexEntity.h"         // Make() 要读主体的阵营 / 坐标 / 名字
#include "HexCommand.generated.h"

class UWorld;

/**
 * 一条指令：信封（谁下的、第几回合、谁驱动的）+ 一句 Execute（子类各自实现）。
 * 主体用【坐标 + 阵营】标识，不用 Actor 指针：项目不变式是"一格一实体"，
 * (格坐标, 阵营) 在重放时能唯一找回同一个实体；而指针跨进程无意义、Actor 名字（池化复用）不稳定。
 */
UCLASS(Abstract)
class UHexCommand : public UObject
{
	GENERATED_BODY()

public:
	// —— 信封：每种指令都有 ——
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
	FString Driver;           // 谁发起的（"C++:RunMissionStep" / "EnemyAI:…"）

	UPROPERTY()
	FString Detail;           // 人类可读的那句话（与操作谱同源，方便对着日志看）

	/** 到点喂回：**子类各自实现**（把参数交还给当初下这道令的那个收口）。false = 喂不进去。 */
	virtual bool Execute(UWorld* World) { return true; }

	/** 类型短名（日志与自检用）。 */
	FString TypeName() const;

protected:
	/** 喂不进去时统一记一条（含回合、类型、原因）—— 所有子类共用这一处。 */
	bool FailFeed(const TCHAR* Why);

	/** 该格上的实体（录制时的身份靠 坐标 找回）。 */
	static AHexEntity* EntityAt(UWorld* World, const FHexCoord& Coord);
};

// 指令谱的入口。
//
// 用法：在【已有收口】里原地补一份结构化数据，例如出兵处：
//   UHexCommandIssueUnit* C = HexCommandLog::Make<UHexCommandIssueUnit>(this);
//   C->Amount = Amount;  C->SpawnAt = SpawnAt;
//   C->Detail = TEXT("...");
//   HexCommandLog::Record(this, C);
namespace HexCommandLog
{
	// 收一条指令：补时间锚（当前回合/小回合）与驱动者，然后追加进谱。
	// 只写数据、不参与任何判定：不落盘 / 没有子系统时静默跳过，玩法零影响。
	void Record(const UObject* WorldContext, UHexCommand* Command);

	// 起一条指令：按类型造对象并自动填主体（阵营 / 名字 / 坐标）。
	// Actor 允许为 nullptr（外交这类"阵营主体"没有实体）：这时 Faction 由调用方自己填。
	template <typename T>
	T* Make(const AHexEntity* Actor)
	{
		T* Command = NewObject<T>(GetTransientPackage());
		if (Actor)
		{
			Command->Faction = Actor->Info.OwnerFaction;
			Command->ActorName = Actor->GetName();
			Command->ActorCoord = Actor->GetHexCoord();
		}
		return Command;
	}

	// 枚举 → 短名（"Farm" 而不是 "EBuildingType::Farm"）。
	// 值 ↔ 名字的互翻只此一处，落盘、旧谱读取、日志共用它。
	template <typename TEnum>
	FString EnumName(TEnum Value)
	{
		if (const UEnum* E = StaticEnum<TEnum>())
		{
			return E->GetNameStringByValue(static_cast<int64>(Value));
		}
		return FString::FromInt(static_cast<int32>(Value));
	}

	// 名字 → 值：短名（"Farm"）与全名（"EBuildingType::Farm"）都认，认不出取默认。
	// 用自己遍历而不是 UEnum::GetValueByNameString，是因为后者对不同引擎版本的全名/短名支持不一致。
	template <typename TEnum>
	TEnum EnumFromName(const FString& Name, TEnum Default)
	{
		if (Name.IsEmpty())
		{
			return Default;
		}
		if (const UEnum* E = StaticEnum<TEnum>())
		{
			for (int32 i = 0; i < E->NumEnums(); ++i)
			{
				const int64 Value = E->GetValueByIndex(i);
				if (E->GetNameStringByValue(Value) == Name || E->GetNameStringByIndex(i) == Name)
				{
					return static_cast<TEnum>(Value);
				}
			}
		}
		return Default;
	}
}
