// HexBillboardRenderer.cpp - 头顶血条渲染器实现（HUD Canvas 批量绘制，无 Widget / 无组件）

#include "HexBillboardRenderer.h"

#include "CanvasItem.h"                 // FCanvasTileItem（纯色矩形，可批处理的轻量绘制项）
#include "Engine/Canvas.h"               // UCanvas（ClipX/ClipY/Project）
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"

#include "HexMapSubsystem.h"             // 遍历场上全部实体
#include "HexEntity.h"                   // GetHealthPercent / FactionColors / Info
#include "HexSoldier.h"                  // 军队 -> 军粮条（GetFoodPercent）
#include "HexCity.h"                     // 城池 -> 城防条（GetHealthPercent）
#include "HexBuilding.h"                 // 建筑 -> 耐久条（GetHealthPercent）
#include "Engine/Engine.h"               // UEngine::GetSmallFont()

namespace
{
	/** 按类型决定该实体头顶条显示什么；不显示则返回负值。 */
	float ResolveBarRatio(const AHexEntity* Entity, bool bShowSoldier, bool bShowCity, bool bShowBuilding)
	{
		if (!Entity)
		{
			return -1.f;
		}

		// 判定顺序：士兵 -> 城池 -> 建筑（三者互斥，都派生自 AHexGarrisonEntity / AHexEntity）
		if (const AHexSoldier* Soldier = Cast<AHexSoldier>(Entity))
		{
			// 三国志14：部队头顶条 = 军粮剩余天数（不是兵力、不是血量）
			return bShowSoldier ? Soldier->GetFoodPercent() : -1.f;
		}
		if (const AHexCity* City = Cast<AHexCity>(Entity))
		{
			// 城池头顶条 = 城防耐久（被攻城时实时掉）
			return bShowCity ? City->GetHealthPercent() : -1.f;
		}
		if (const AHexBuilding* Building = Cast<AHexBuilding>(Entity))
		{
			return bShowBuilding ? Building->GetHealthPercent() : -1.f;
		}
		return -1.f;
		}

		/** 取引擎 Actor 名的尾部序号（BP_HexSoldier_C_3 -> "3"）——这就是"士兵后面那个序号"的来源。
 *  编辑器摆放的 Actor 尾部是 UAID 长串（..._1358819399），当序号太长且无意义，返回空交给调用方回退。 */
FString ExtractActorIndex(const AHexEntity* Entity)
{
	const FString ActorName = Entity->GetName();
	int32 LastUnderscore = INDEX_NONE;
	if (!ActorName.FindLastChar(TEXT('_'), LastUnderscore) || LastUnderscore == INDEX_NONE)
	{
		return FString();
	}

	const FString Tail = ActorName.Mid(LastUnderscore + 1);
	if (!Tail.IsNumeric() || Tail.Len() > 6)
	{
		return FString();
	}
	return Tail;
}

/** 紧凑 Actor 名：剥掉 UE5 给编辑器实例加的唯一段与蓝图前缀，得到可读短名。
 *  BP_City_C_UAID_FC4CEA1AAAA373F402_1358819399 -> City_1358819399
 *  BP_HexBuilding_C_2                            -> HexBuilding_2
 *  尾号与 log 里 GetName() 的尾号一致，仍可对账。 */
FString CompactActorName(const FString& Raw)
{
	FString Result = Raw;

	// 1) 去掉编辑器实例唯一段 "_UAID_<32位GUID>"，保留其后的尾号
	const int32 UaidIdx = Result.Find(TEXT("_UAID_"), ESearchCase::CaseSensitive);
	if (UaidIdx != INDEX_NONE)
	{
		const int32 TailStart = Result.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromStart, UaidIdx + 6);
		Result = (TailStart != INDEX_NONE) ? Result.Left(UaidIdx) + Result.Mid(TailStart) : Result.Left(UaidIdx);
	}

	// 2) 去掉蓝图前缀 BP_ 与类标记 _C
	Result.RemoveFromStart(TEXT("BP_"));
	Result.ReplaceInline(TEXT("_C_"), TEXT("_"));
	if (Result.EndsWith(TEXT("_C")))
	{
		Result.LeftChopInline(2);
	}
	return Result;
}

/** 头顶名字文本：DisplayName + 可选唯一后缀。
 *  同类实体（多个"城池"/"农田"）DisplayName 完全相同，靠后缀才能分清个体、也对得上 log。 */
FString BuildNameText(const AHexEntity* Entity, EBillboardNameSource Source, EBillboardNameSuffix Mode, int32 IDLen)
{
	// 直接用引擎 Actor 名：与 UE_LOG 里 *GetName() 打出来的字符串一模一样，查 log 时一对一
	if (Source == EBillboardNameSource::ActorName)
	{
		return Entity->GetName();
	}

	// 紧凑 Actor 名：剥掉长串部分，保留尾号（尾号与 log 一致，仍可对账）
	if (Source == EBillboardNameSource::CompactActorName)
	{
		return CompactActorName(Entity->GetName());
	}

	// 短名：直接用实体自己算的 GetShortName()，与 UE_LOG / 战报打出来的字符串完全一致
	if (Source == EBillboardNameSource::ShortName)
	{
		return Entity->GetShortName();
	}

	const FString Name = Entity->GetDisplayName().ToString();
	if (Mode == EBillboardNameSuffix::None)
	{
		return Name;
	}

	FString Suffix;
	if (Mode == EBillboardNameSuffix::ActorIndex)
	{
		Suffix = ExtractActorIndex(Entity);
	}

	// 引擎序号取不到（编辑器摆放的实体）时，回退到实体 GUID 短码，保证后缀总有值
	if (Suffix.IsEmpty() && Entity->Runtime.EntityID.IsValid())
	{
		const FString FullID = Entity->GetEntityIDString();
		if (FullID.Len() >= IDLen)
		{
			Suffix = FullID.Left(IDLen);
		}
	}

	return Suffix.IsEmpty() ? Name : FString::Printf(TEXT("%s #%s"), *Name, *Suffix);
}

/** 该类型是否画头顶名字（按类型独立开关）。 */
		bool ShouldShowName(const AHexEntity* Entity, bool bCity, bool bBuilding, bool bSoldier)
		{
		if (Cast<AHexSoldier>(Entity))  { return bSoldier; }
		if (Cast<AHexCity>(Entity))     { return bCity; }
		if (Cast<AHexBuilding>(Entity)) { return bBuilding; }
		return false;
		}

/** 把建筑的产出加成拼成"金+50 粮+10"（无产出返回空串）。
 *  固定按 金→粮 输出而不是遍历 TMap：TMap 遍历顺序不保证，会让数字位置每帧乱跳。 */
FString FormatYieldBonus(const TMap<EResourceType, int32>& Bonus)
{
	FString Out;
	auto Append = [&](EResourceType Type, const TCHAR* Label)
	{
		if (const int32* Value = Bonus.Find(Type))
		{
			if (*Value != 0)
			{
				if (!Out.IsEmpty())
				{
					Out += TEXT(" ");
				}
				Out += FString::Printf(TEXT("%s%+d"), Label, *Value);
			}
		}
	};
	Append(EResourceType::Gold, TEXT("金"));
	Append(EResourceType::Food, TEXT("粮"));
	return Out;
}

/** 条下方数据行：士兵=兵力、城池=等级+守军、建筑=建造进度/耐久。 */
		FString BuildInfoText(const AHexEntity* Entity)
		{
		if (const AHexSoldier* Soldier = Cast<AHexSoldier>(Entity))
		{
			return FString::Printf(TEXT("兵 %d"), Soldier->GetTroops());
		}
		if (const AHexCity* City = Cast<AHexCity>(Entity))
		{
			// 文明6 式数据行：粮/金产出（带正负号，一眼看出在盈余还是在亏）+ 守军 + 人口增长倒计时。
			// 人口数本身画在名字旁（见 DrawHealthBars），这里不重复占位。
			// 缺粮时不再写字：人口条已变红、粮那栏本身就是负数，再打两个字是重复噪音。
			FString Text = FString::Printf(TEXT("粮%+d 金%+d 兵%d"),
				City->GetFoodPerTurn(), City->GetGoldPerTurn(), City->GetGarrison());

			const int32 Grow = City->GetTurnsToGrow();
			if (Grow == 0)
			{
				Text += TEXT(" 已满");
			}
			else if (Grow > 0)
			{
				Text += FString::Printf(TEXT(" %d回合"), Grow);
			}
			return Text;
		}
		if (const AHexBuilding* Building = Cast<AHexBuilding>(Entity))
		{
			if (!Building->bCompleted)
			{
				// 在建：只报进度。刻意不预告产出 —— 产出现在 = 在岗人数 × 每岗位产出，
				// 而在岗人数要等完工后由城分配，此刻报任何数字都是假的。
				return FString::Printf(TEXT("建造中 剩%d回合"), Building->BuildTurnsLeft);
			}

			// 完工：岗位情况（在岗/总岗位）+ 当前实际产出。
			// 岗位是这个模型的命门：产多少全看在岗几个人，所以"3/4"比光报产出更重要——
			// 它一眼说明这建筑是满负荷（4/4）还是没喂饱人（3/4 = 城里人口不够）。
			FString Text;
			if (Building->WorkSlots > 0)
			{
				Text = FString::Printf(TEXT("在岗%d/%d"),
					Building->GetAssignedWorkers(), Building->WorkSlots);
			}

			// GetCurrentYield 是在岗人数算出来的"实际产出"（无人上工为空，军事建筑岗位为 0 也为空）
			const FString YieldText = FormatYieldBonus(Building->GetCurrentYield());
			if (!YieldText.IsEmpty())
			{
				Text += Text.IsEmpty() ? YieldText : (TEXT(" ") + YieldText);
			}
			return Text;
		}
		return FString();
		}
		}

void UHexBillboardRenderer::DrawHealthBars(UWorld* World, APlayerController* PC, UCanvas* Canvas)
{
	if (!World || !Canvas || !PC)
	{
		return;
	}

	UHexMapSubsystem* MapSys = World->GetSubsystem<UHexMapSubsystem>();
	if (!MapSys)
	{
		return;
	}

	// 视点位置（距离剔除用）：优先相机，回退视目标
	FVector ViewLoc = FVector::ZeroVector;
	if (PC->PlayerCameraManager)
	{
		ViewLoc = PC->PlayerCameraManager->GetCameraLocation();
	}
	else if (AActor* ViewTarget = PC->GetViewTarget())
	{
		ViewLoc = ViewTarget->GetActorLocation();
	}

	const float SizeX = Canvas->ClipX;
	const float SizeY = Canvas->ClipY;
	const float MaxDistSq = MaxDrawDistance > 0.f ? MaxDrawDistance * MaxDrawDistance : -1.f;

	// 字体取一次复用（避免每个实体重复取）。默认用 MediumFont 而非 SmallFont：
	// SmallFont 是引擎最小号字，远处几乎不可读，这也是"字太小"的直接原因。
	UFont* NameFnt = bShowNameText ? (NameFont ? NameFont.Get() : UEngine::GetMediumFont()) : nullptr;
	UFont* LabelFnt = bShowTroopText ? (TextFont ? TextFont.Get() : UEngine::GetMediumFont()) : nullptr;
	// 断粮标记字体：跟数据行用同一份 TextFont（中文），否则"断粮"两个字会显示成方块。
	UFont* BadgeFnt = bShowStarveBadge ? (TextFont ? TextFont.Get() : UEngine::GetMediumFont()) : nullptr;

	int32 Drawn = 0;

	// 注：GetAllEntities() 每帧构造一次数组（几百个指针，开销远小于任何 Widget 方案）；
	// 若将来实体数上万需要极致优化，可改为复用成员缓冲的 Collect 版本。
	for (AHexEntity* Entity : MapSys->GetAllEntities())
	{
		// 隐藏实体不画（含对象池中停用待复用的兵）
		if (!Entity || Entity->IsHidden())
		{
			continue;
		}
		if (Drawn >= MaxBarsPerFrame)
		{
			break;
		}

		const float Ratio = ResolveBarRatio(Entity, bShowSoldierBars, bShowCityBars, bShowBuildingBars);
		if (Ratio < 0.f)
		{
			continue;
		}
		if (bHideWhenFull && Ratio >= 1.f)
		{
			continue;
		}

		const FVector WorldPos = Entity->GetActorLocation() + FVector(0.f, 0.f, WorldOffsetZ);

		// 距离剔除
		const float DistSq = FVector::DistSquared(WorldPos, ViewLoc);
		if (MaxDistSq > 0.f && DistSq > MaxDistSq)
		{
			continue;
		}
		// 名字的距离门限（比条更近才画，避免远景名字糊成一片）
		const bool bNameInRange = NameDrawDistance <= 0.f
			|| DistSq <= NameDrawDistance * NameDrawDistance;

		// 投影到屏幕：Z <= 0 表示在相机背后
		const FVector Proj = Canvas->Project(WorldPos);
		if (Proj.Z <= 0.f)
		{
			continue;
		}

		const FVector2D ScreenPos(Proj.X, Proj.Y);
		if (ScreenPos.X < -ScreenMargin || ScreenPos.X > SizeX + ScreenMargin ||
			ScreenPos.Y < -ScreenMargin || ScreenPos.Y > SizeY + ScreenMargin)
		{
			continue;
		}

		// 前景条颜色：阵营色 或 按剩余量渐变
		FLinearColor BarColor = FallbackFactionColor;
		if (bUseFactionColor)
		{
			// 必须走实体统一的 GetFactionColor()（内部 = ResolveFactionColor）：
			// 它优先取外交子系统的 FactionPalette —— 与地板材质、单位本体染色同一份来源。
			// 早先这里直接查 FactionColors 表，那只是一张"无子系统时的回退表"，
			// 两份色源不一致 → HUD 颜色与阵营实际颜色对不上。
			BarColor = Entity->GetFactionColor();
		}
		else
		{
			BarColor = FMath::Lerp(LowColor, HighColor, FMath::Clamp(Ratio, 0.f, 1.f));
		}
		BarColor.A = 1.f;

		const float X = ScreenPos.X - BarWidth * 0.5f;
		const float Y = ScreenPos.Y;

		// 底条（半透明黑底，保证前景在任何背景上可读）
		FCanvasTileItem Bg(FVector2D(X, Y), FVector2D(BarWidth, BarHeight), BackgroundColor);
		Bg.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Bg);

		// 填充条（按比例）
		const float FillW = BarWidth * FMath::Clamp(Ratio, 0.f, 1.f);
		if (FillW > 0.f)
		{
			FCanvasTileItem Fg(FVector2D(X, Y), FVector2D(FillW, BarHeight), BarColor);
			Fg.BlendMode = SE_BLEND_Translucent;
			Canvas->DrawItem(Fg);
		}

		// 头顶名字（条上方，居中）：城池/建筑/军队都显示，阵营色 + 描边 + 底衬
		if (NameFnt && bNameInRange && ShouldShowName(Entity, bShowCityName, bShowBuildingName, bShowSoldierName))
		{
			FString NameStr = BuildNameText(Entity, NameSource, SuffixMode, UniqueIDSuffixLength);
			// 文明6：人口数挂在城市名右边，一眼看到城市规模（"洛阳 [5]"）
			if (bShowCityPopulation)
			{
				if (const AHexCity* NameCity = Cast<AHexCity>(Entity))
				{
					NameStr = FString::Printf(TEXT("%s [%d]"), *NameStr, NameCity->GetPopulation());
				}
			}
			if (!NameStr.IsEmpty())
			{
				float NameW = 0.f, NameH = 0.f;
				Canvas->StrLen(NameFnt, NameStr, NameW, NameH);
				NameH *= NameTextScale;
				FLinearColor NameCol = bUseFactionColorForName ? BarColor : NameColor;
				NameCol.A = 1.f;
				DrawTextLine(Canvas, NameFnt, NameStr,
					FVector2D(ScreenPos.X, Y - NameH - 3.f), NameTextScale, NameCol);
			}
		}

		// 城池人口增长条（文明6 风格城市条的核心）：
		// 进度 = 净粮累积 / 每次增长所需；颜色回答"在长人还是在饿死人"——
		// 绿=有盈余在长、黄=停滞、红=缺粮（人口要吃不住了）。
		float ExtraBelowY = 0.f;
		if (bShowCityPopulation)
		{
			if (const AHexCity* City = Cast<AHexCity>(Entity))
			{
				const int32 Need = FMath::Max(1, City->Pop.FoodToGrowPerPop);
				const float PopRatio = FMath::Clamp(
					static_cast<float>(City->FoodGrowthProgress) / static_cast<float>(Need), 0.f, 1.f);
				const int32 NetFood = City->GetFoodPerTurn();

				FLinearColor PopCol = PopulationStallColor;
				if (NetFood > 0)
				{
					PopCol = PopulationGrowColor;
				}
				else if (NetFood < 0)
				{
					PopCol = PopulationStarveColor;
				}
				PopCol.A = 1.f;

				const float PopY = Y + BarHeight + PopulationBarGap;

				FCanvasTileItem PopBg(FVector2D(X, PopY), FVector2D(BarWidth, PopulationBarHeight), BackgroundColor);
				PopBg.BlendMode = SE_BLEND_Translucent;
				Canvas->DrawItem(PopBg);

				const float PopFillW = BarWidth * PopRatio;
				if (PopFillW > 0.f)
				{
					FCanvasTileItem PopFg(FVector2D(X, PopY), FVector2D(PopFillW, PopulationBarHeight), PopCol);
					PopFg.BlendMode = SE_BLEND_Translucent;
					Canvas->DrawItem(PopFg);
				}

				// 数据行整体下移，避免压住人口条
				ExtraBelowY = PopulationBarGap + PopulationBarHeight;
			}
		}

		// 条下方一行数据：士兵=兵力、城池=粮金+守军+增长、建筑=建造进度/耐久
		if (LabelFnt)
		{
			const FString Label = BuildInfoText(Entity);
			if (!Label.IsEmpty())
			{
				DrawTextLine(Canvas, LabelFnt, Label,
					FVector2D(ScreenPos.X, Y + BarHeight + ExtraBelowY + 3.f), TextScale, TextColor);
			}
		}

		// 断粮标记：补给线被切断的部队，在条右端外侧打一个红底"断粮"徽标。
		// 必须单独标——断粮时部队自带粮可能还是满的，军粮条上看不出任何异常，
		// 玩家只会看到部队莫名掉兵（ApplyStarvation 每大回合饿散兵员）而无从解释。
		// 放条外侧而不是压在条上：军粮条本身是有效信息，不该被标记盖住。
		if (BadgeFnt)
		{
			if (const AHexSoldier* StarvingSoldier = Cast<AHexSoldier>(Entity))
			{
				if (StarvingSoldier->IsStarving())
				{
					float BadgeW = 0.f, BadgeH = 0.f;
					Canvas->StrLen(BadgeFnt, StarveBadgeText, BadgeW, BadgeH);
					BadgeH *= StarveBadgeTextScale;
					DrawBadge(Canvas, BadgeFnt, StarveBadgeText,
						FVector2D(ScreenPos.X + BarWidth * 0.5f + StarveBadgeGap,
							Y + (BarHeight - BadgeH) * 0.5f),   // 与军粮条垂直居中对齐
						StarveBadgeTextScale, StarveBadgeColor, StarveBadgeTextColor);
				}
			}
		}

		++Drawn;
	}
}

float UHexBillboardRenderer::DrawTextLine(UCanvas* Canvas, UFont* Font, const FString& Text,
	const FVector2D& TopCenter, float Scale, const FLinearColor& Color) const
{
	if (!Canvas || !Font || Text.IsEmpty())
	{
		return 0.f;
	}

	float BaseW = 0.f, BaseH = 0.f;
	Canvas->StrLen(Font, Text, BaseW, BaseH);
	const float W = BaseW * Scale;
	const float H = BaseH * Scale;

	// 底衬：先垫一层半透明底板，保证在亮天空/雪地/浅色地形上也读得清
	if (bTextBackplate)
	{
		const float P = BackplatePadding;
		FCanvasTileItem Bg(FVector2D(TopCenter.X - W * 0.5f - P, TopCenter.Y - P * 0.5f),
			FVector2D(W + P * 2.f, H + P), BackplateColor);
		Bg.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Bg);
	}

	auto MakeItem = [&](float OffX, float OffY, const FLinearColor& Col)
	{
		FCanvasTextItem Item(FVector2D(TopCenter.X + OffX, TopCenter.Y + OffY), FText::FromString(Text), Font, Col);
		Item.Scale = FVector2D(Scale, Scale);
		Item.bCentreX = true;
		Item.ShadowColor = FLinearColor(0.f, 0.f, 0.f, 0.f);
		Item.ShadowOffset = FVector2D::ZeroVector;
		return Item;
	};

	// 描边：四向各偏移画一次暗色底字，比单阴影更扛杂乱背景
	if (bTextOutline)
	{
		// DrawItem 取非常量左值引用，临时对象绑不上，必须先落到具名变量
		const float S = OutlineSpread;
		FCanvasTextItem OutL = MakeItem(-S, 0.f, OutlineColor);
		FCanvasTextItem OutR = MakeItem( S, 0.f, OutlineColor);
		FCanvasTextItem OutT = MakeItem(0.f, -S, OutlineColor);
		FCanvasTextItem OutB = MakeItem(0.f,  S, OutlineColor);
		Canvas->DrawItem(OutL);
		Canvas->DrawItem(OutR);
		Canvas->DrawItem(OutT);
		Canvas->DrawItem(OutB);
	}

	FCanvasTextItem Main = MakeItem(0.f, 0.f, Color);
	Main.ShadowColor = TextShadowColor;
	Main.ShadowOffset = FVector2D(1.f, 1.f);
	Canvas->DrawItem(Main);

	return H;
}

float UHexBillboardRenderer::DrawBadge(UCanvas* Canvas, UFont* Font, const FString& Text,
	const FVector2D& TopLeft, float Scale, const FLinearColor& BgColor, const FLinearColor& BadgeTextColor) const
{
	if (!Canvas || !Font || Text.IsEmpty())
	{
		return 0.f;
	}

	float BaseW = 0.f, BaseH = 0.f;
	Canvas->StrLen(Font, Text, BaseW, BaseH);
	const float W = BaseW * Scale;
	const float H = BaseH * Scale;

	// 底色：向外扩一圈内边距，让它像个"徽标"而不是"文字压色块"
	constexpr float PadX = 4.f;
	constexpr float PadY = 1.f;
	FCanvasTileItem Bg(FVector2D(TopLeft.X - PadX, TopLeft.Y - PadY),
		FVector2D(W + PadX * 2.f, H + PadY * 2.f), BgColor);
	Bg.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Bg);

	// 文字：底色已是实色，只要一圈细描边压住边缘即可。
	// 这里刻意不复用 DrawTextLine：它会给文字垫一层配置色底衬（半透明黑），压在红标上会把红底弄脏；
	// 而复用它的代价是再加一个"关掉底衬"的参数——两处布局逻辑耦合，不值得。
	auto MakeItem = [&](float OffX, float OffY, const FLinearColor& Col)
	{
		FCanvasTextItem Item(FVector2D(TopLeft.X + OffX, TopLeft.Y + OffY), FText::FromString(Text), Font, Col);
		Item.Scale = FVector2D(Scale, Scale);
		Item.ShadowColor = FLinearColor(0.f, 0.f, 0.f, 0.f);
		Item.ShadowOffset = FVector2D::ZeroVector;
		return Item;
	};

	// DrawItem 取非常量左值引用，临时对象绑不上，必须先落到具名变量（同 DrawTextLine 里的处理）
	const FLinearColor Dark(0.f, 0.f, 0.f, 0.9f);
	FCanvasTextItem O0 = MakeItem(-1.f, 0.f, Dark);
	FCanvasTextItem O1 = MakeItem( 1.f, 0.f, Dark);
	FCanvasTextItem O2 = MakeItem(0.f, -1.f, Dark);
	FCanvasTextItem O3 = MakeItem(0.f,  1.f, Dark);
	Canvas->DrawItem(O0);
	Canvas->DrawItem(O1);
	Canvas->DrawItem(O2);
	Canvas->DrawItem(O3);

	FCanvasTextItem Main = MakeItem(0.f, 0.f, BadgeTextColor);
	Canvas->DrawItem(Main);

	return W;
}
