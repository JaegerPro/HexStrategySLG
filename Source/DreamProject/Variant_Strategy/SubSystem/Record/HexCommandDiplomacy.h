// HexCommandDiplomacy.h - 外交答复：主体是**阵营**不是实体（ActorCoord 留空），对手与动作都在这里

#pragma once

#include "HexCommand.h"
#include "HexCommandDiplomacy.generated.h"

UCLASS()
class UHexCommandDiplomacy : public UHexCommand
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EHexFaction Counterpart = EHexFaction::None;   // 对手阵营

	// 记的是 "<事件类型>:<关系>"（如 RelationChanged:War）—— 一个 RelationChanged 可能是结盟/宣战/断交，
	// 光有事件类型分不出该调哪个函数，所以关系必须一起记。ActionName 这个字段只服务外交。
	UPROPERTY()
	FString ActionName;

	virtual bool Execute(UWorld* World) override;
};
