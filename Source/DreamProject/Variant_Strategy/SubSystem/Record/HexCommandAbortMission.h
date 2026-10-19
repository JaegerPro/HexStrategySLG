// HexCommandAbortMission.h - 撤令清路：没有参数（主体、时间锚、说明都在信封里）
//
// 没有字段的命令类也照样子建一个：这样"每种指令都有主"这句话在结构上成立 ——
// 放映员不需要知道"哪些种类是有参数的、哪些没有"。

#pragma once

#include "HexCommand.h"
#include "HexCommandAbortMission.generated.h"

UCLASS()
class UHexCommandAbortMission : public UHexCommand
{
	GENERATED_BODY()

public:
	virtual bool Execute(UWorld* World) override;
};
