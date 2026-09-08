// HighlightSubsystem.cpp

#include "HighlightSubsystem.h"

#include "HexMapSubsystem.h"        // UHexMapSubsystem（HighlightTile 门面）

UHexMapSubsystem* UHighlightSubsystem::GetMap() const
{
	if (UWorld* W = GetWorld()) return W->GetSubsystem<UHexMapSubsystem>();
	return nullptr;
}

// 从某格高光栈里抽走指定来源的条目（若有）。返回抽走前它是否处于栈顶。
static bool PopSourceFromStack(TArray<FHighlightEntry>& Stack, FName SourceId)
{
	for (int32 i = 0; i < Stack.Num(); ++i)
	{
		if (Stack[i].SourceId == SourceId)
		{
			const bool bWasTop = (i == Stack.Num() - 1);
			Stack.RemoveAt(i);
			return bWasTop;
		}
	}
	return false;
}

// 把某格当前应显示的高光色写进 HISM（栈空 → 关闭）。
static void ApplyStackTop(UHexMapSubsystem* Map, const FHexCoord& C, const TArray<FHighlightEntry>& Stack)
{
	if (Map)
	{
		Map->HighlightTile(C, Stack.Num() > 0 ? Stack.Last().Color : EHexHighlightColor::Off);
	}
}

void UHighlightSubsystem::SetHighlight(FName SourceId, const TArray<FHexCoord>& Tiles, EHexHighlightColor Color)
{
	UHexMapSubsystem* Map = GetMap();

	// 数组转集合去重，作为该源本帧的期望集合。
	// Off 表示"该来源不想高亮"：若不特殊处理，会在栈顶压一条 Off 条目，
	// 掩盖下层来源（表现为清掉高光后没有栈的下探效果）。故 Off 等价于此来源清空，
	// 走正常 diff 把该来源从各格栈里 pop 掉，栈空才真正 Off、非空则显示下一层。
	const TSet<FHexCoord> NewTiles = (Color == EHexHighlightColor::Off)
		? TSet<FHexCoord>()
		: TSet<FHexCoord>(Tiles);

	// 取出该源上一帧的集合（首次为空的引用）。
	TSet<FHexCoord>& Old = SourceTiles.FindOrAdd(SourceId);

	// 算差量：Added = 新有旧无，Removed = 旧有新无，Same = 交集（集合未变但可能换色/需重新胜出）。
	TSet<FHexCoord> Added   = NewTiles.Difference(Old);
	TSet<FHexCoord> Removed = Old.Difference(NewTiles);
	TSet<FHexCoord> Same    = NewTiles.Intersect(Old);

	// 1) 撤掉的格：把该来源从对应栈里抽走，栈顶下探或熄灭。
	for (const FHexCoord& C : Removed)
	{
		if (TArray<FHighlightEntry>* Stack = HighlightStack.Find(C))
		{
			PopSourceFromStack(*Stack, SourceId);
			if (Stack->Num() == 0)
			{
				HighlightStack.Remove(C);
				if (Map) Map->HighlightTile(C, EHexHighlightColor::Off);
			}
			else
			{
				ApplyStackTop(Map, C, *Stack);
			}
		}
	}

	// 2) 新增的格：压入该来源 → 成为新栈顶，颜色胜出。
	for (const FHexCoord& C : Added)
	{
		TArray<FHighlightEntry>& Stack = HighlightStack.FindOrAdd(C);
		PopSourceFromStack(Stack, SourceId); // 防御性清掉可能残留的同源旧条目
		Stack.Add(FHighlightEntry(SourceId, Color));
		if (Map) Map->HighlightTile(C, Color);
	}

	// 3) 集合未变的格：更新颜色并把该来源顶到栈顶（重调即重新胜出）。
	for (const FHexCoord& C : Same)
	{
		TArray<FHighlightEntry>& Stack = HighlightStack.FindOrAdd(C);
		PopSourceFromStack(Stack, SourceId);
		Stack.Add(FHighlightEntry(SourceId, Color));
		if (Map) Map->HighlightTile(C, Color);
	}


	// 记录该源本帧集合，供下次 diff。
	Old = NewTiles;
}

void UHighlightSubsystem::SetHighlightSingle(FName SourceId, FHexCoord Tile, EHexHighlightColor Color)
{
	TArray<FHexCoord> Single;
	Single.Add(Tile);
	SetHighlight(SourceId, Single, Color);
}

void UHighlightSubsystem::ClearSource(FName SourceId)
{
	if (!SourceTiles.Contains(SourceId)) return;

	// 设为空即移除该源全部贡献（其余来源若仍覆盖则栈顶下探、保持点亮）。
	SetHighlight(SourceId, TArray<FHexCoord>());
	SourceTiles.Remove(SourceId);
}

void UHighlightSubsystem::ClearAll()
{
	UHexMapSubsystem* Map = GetMap();
	if (Map)
	{
		for (const TPair<FHexCoord, TArray<FHighlightEntry>>& Pair : HighlightStack)
		{
			Map->HighlightTile(Pair.Key, EHexHighlightColor::Off);
		}
	}
	HighlightStack.Empty();
	SourceTiles.Empty();
}
