// HighlightSubsystem.h - 高光纯展示器（World 级子系统）
//
// 职责：整个游戏里「唯一」往 HISM 写高光的地方（原 UHighlightComponent 转成子系统）。
// 本类不订阅任何状态、不含任何高光规则、不自动刷新——
// 只暴露 SetHighlight / ClearSource / ClearAll 三个命令式 API 给「规则层」调用。
//
// 按来源记录、自算差量：每条规则源用 SourceId（如 "Selection"/"Build"/"March"）标识，
// 调用 SetHighlight(SourceId, Tiles, Color) 时只需传入"自己当前想要的格"和颜色；
// 子系统记住该源上一帧的集合、自行算出差量、维护每格的「高光栈」并改写 HISM。
// 调用方无需关心"先 Clear 再 Set"——旧集合由本类保管。
//
// 高光栈（后写覆盖）模型：
//   每格挂一个有序栈，元素为 (来源, 颜色)。栈顶颜色 = 该格显示的高光色；栈空 = 无高光。
//   某来源 SetHighlight 时把它的格压栈（成为新栈顶 → 它的颜色胜出）；
//   该来源撤掉某格时把它从栈里抽走，剩下的栈顶顶上。因此重新调用 SetHighlight 即：
//   用新颜色、且让自己重新成为胜出方（符合"最新操作优先"直觉）。
//   多态叠加时后写的来源颜色胜出，而不是计数合并。

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexMathLibrary.h"          // FHexCoord
#include "HexGridManager.h"          // EHexHighlightColor
#include "HighlightSubsystem.generated.h"

// 前向声明：具体类型在 .cpp 里 include，避免头文件互相牵连。
class UHexMapSubsystem;

// 高光栈的一个元素：记录是哪条来源压的、什么颜色。
USTRUCT(BlueprintType)
struct FHighlightEntry
{
	GENERATED_BODY()

	// 来源标识（如 "Selection" / "Build" / "March"）
	UPROPERTY(BlueprintReadWrite, Category = "Highlight")
	FName SourceId = NAME_None;

	// 该来源为此格指定的高光颜色（Off 仅表示栈空/关闭，调用方应用真实颜色）
	UPROPERTY(BlueprintReadWrite, Category = "Highlight")
	EHexHighlightColor Color = EHexHighlightColor::White;

	FHighlightEntry() = default;
	FHighlightEntry(FName InSource, EHexHighlightColor InColor)
		: SourceId(InSource), Color(InColor) {}

	bool operator==(const FHighlightEntry& Other) const
	{
		return SourceId == Other.SourceId;
	}
};

UCLASS(Blueprintable, Abstract)
class UHighlightSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	// 设置某规则源的期望高光集合 + 颜色：子系统记录该源旧集合、自行算差量并改 HISM。
	// 调用方无需先清后设——只需在状态变化时把"自己当前想要的格"传进来即可；同名覆盖、互不干扰。
	// Tiles 允许含重复项，内部会去重。Color 为该来源的高光颜色（默认白），仅在压栈时生效。
	// 重调同名源（即使格集合不变）会用新 Color 刷新栈顶并让自己重新成为胜出方。
	UFUNCTION(BlueprintCallable, Category = "Highlight")
	void SetHighlight(FName SourceId, const TArray<FHexCoord>& Tiles,
	                  EHexHighlightColor Color = EHexHighlightColor::White);

	// 单格重载：等价于把只含一个元素的数组传给上面的 SetHighlight。
	UFUNCTION(BlueprintCallable, Category = "Highlight")
	void SetHighlightSingle(FName SourceId, FHexCoord Tile,
	                        EHexHighlightColor Color = EHexHighlightColor::White);

	// 移除某规则源的全部贡献：该源不再点亮任何格；仍被其它源覆盖的格保持点亮（栈顶下探）。
	UFUNCTION(BlueprintCallable, Category = "Highlight")
	void ClearSource(FName SourceId);

	// 立刻移除所有规则源并关闭所有高光。
	UFUNCTION(BlueprintCallable, Category = "Highlight")
	void ClearAll();

private:
	// 每规则源当前贡献的格集合（按 SourceId 记录，调用方无需自管旧集合）。
	TMap<FName, TSet<FHexCoord>> SourceTiles;

	// 每格的高光栈（替代旧的整数引用计数）：栈顶元素 = 该格显示的高光色；栈空 = 无高光。
	// 后写覆盖：最后调用 SetHighlight 的来源处于栈顶，颜色胜出。
	TMap<FHexCoord, TArray<FHighlightEntry>> HighlightStack;

	// 取地图子系统句柄（挂在 World 上）。
	UHexMapSubsystem* GetMap() const;
};
