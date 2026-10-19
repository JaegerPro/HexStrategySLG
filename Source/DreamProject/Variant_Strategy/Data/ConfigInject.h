// ConfigInject.h - 通用配置注入：把 Config/GameConfig.ini 的段/键/值填进对象字段
//
// 数据格式（Config/GameConfig.ini，字段名 = 代码里的 UPROPERTY 名）：
//   [BP_Farm]              ← 段名 = 类名（BP 类写 BP_Farm，自动忽略 _C 后缀）
//   WorkSlots    = 50      # 顶层字段
//   Stockpile.Gold = 1000  # 带 . 就是往下钻一层：TMap 走键、结构体走成员
//   Pop.FoodPerPop = 1     # 如 Pop 是结构体字段
//   # 这行是注释（行尾也能写注释）
//
// 触发点在共享基类（AHexEntity::BeginPlay 的最前面）—— 各类零代码，字段像默认值一样被填上。
// ⚠️ 不能挂 PostInitProperties：那时"从 CDO / 蓝图默认值拷值"还没做完，灌进去会被盖掉。
#pragma once

#include "CoreMinimal.h"

class ConfigInject
{
public:
	/**
	 * 按对象的类名（沿父类链：基类先套、子类逐项覆盖）从配置表填字段。
	 * 表里没有它的类 → 空操作；对不上的段/键会打 Warning（同一条只打一次，避免刷屏）。
	 */
	static void ApplyTo(UObject* Object);

	/**
	 * 直接读表里的一个键（原样返回字符串，不解成具体类型）。表里没有 → 空串。
	 * 给"按名字查表"的场合用，例如兵种名 → 蓝图类路径（[SoldierTypes] 段）。
	 * 与 ApplyTo 共用同一份表、同一条"进程内只读一次"的规则 —— 改完 ini 一样要**重启编辑器**。
	 */
	static FString GetValue(const FString& Section, const FString& Key);
};
