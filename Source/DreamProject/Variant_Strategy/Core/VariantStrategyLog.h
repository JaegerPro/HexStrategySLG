// VariantStrategyLog.h - 本模块统一日志分类
// 所有项目自身日志都用 LogVariantStrategy，方便运行时按分类筛选、与引擎噪音隔离。
// 用法：#include "VariantStrategyLog.h" 后 UE_LOG(LogVariantStrategy, Log, TEXT("..."));
#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogVariantStrategy, Log, All);
