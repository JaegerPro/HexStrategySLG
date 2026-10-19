// HexGarrisonEntity.h - 驻军实体（继承自 HexEntity）
//
// 设计边界（重要）：
// - AHexEntity 是所有实体的通用基类，含"会被攻击/掉耐久"的接口（Runtime.Health、
//   TakeDamageAmount、IsDefeated(按血量)、HandleDefeated）。（原 OnDamageTaken/OnDefeated 蓝图事件已于 2026-09-18 清理）
//   这些接口连建筑也要用——建筑没有兵力，但会被攻击、会掉耐久、会被击毁。
// - 但"兵力(Troops)"不是所有实体都有：建筑不进驻士兵，没有 Troops 概念。
//   所以把 Troops / MaxTroops / 基于兵力的判定(IsDead) 单独抽到一个中间基类
//   AHexGarrisonEntity（"有驻军的实体"），只有士兵和城池继承它。
//   AHexBuilding 直接继承 AHexEntity，不带 Troops 字段。
// - 这样 AHexEntity 不再强迫建筑带用不到的兵力属性，符合"Entity 不该有 Troops 字段"。

#pragma once

#include "CoreMinimal.h"
#include "HexEntity.h"
#include "VariantStrategyLog.h"
#include "HexGarrisonEntity.generated.h"

// 兵力变化广播委托（蓝图绑 UI 刷新 / 飘字）。士兵与城池共用，统一在 SetTroops 写入口触发。
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTroopsChanged, int32, NewTroops);

UCLASS(Blueprintable)
class AHexGarrisonEntity : public AHexEntity
{
	GENERATED_BODY()

protected:
	// ========== 兵力（只有"有驻军的实体"才有）==========
	// Troops 受保护：所有写操作必须走 SetTroops 唯一入口（封顶 MaxTroops + 广播 OnTroopsChanged），
	// 避免"直接改 Troops 蓝图/UI 无从得知"这类漏刷。读走 GetTroops()（子类/外部统一入口）。

	/**
	 * 兵力：士兵=部队带兵；城池复用为守军(GarrisonTroops)。
	 * 写必须走 SetTroops（封顶/广播/日志），蓝图写也会自动路由到 SetTroops（BlueprintSetter）。
	 * 无 BlueprintReadWrite，防"蓝图静默改写 → 不知道值什么时候变了"这类 bug。
	 */
	UPROPERTY(EditAnywhere, BlueprintGetter=GetTroops, BlueprintSetter=SetTroops, Category = "HexEntity|Combat")
	int32 Troops = 0;

	// 战斗扣兵的小数累计：ModifyTroops 把每小回合的浮点伤害(如攻城 0.43 兵)累到这里，
	// 攒够 1 兵才并入 Troops，避免 RoundToInt 每回合把小数蒸发成 0（攻城/反击/战斗按比例扣兵用）。
	// Troops 本身仍为 int（展示/C++ 读全是整数），仅此处暂存小数；不动 Troops 类型、不动 100+ 调用点，也避开 UHT getter 冲突。
	float TroopsFraction = 0.f;

public:
	/** 兵力上限（守军营上限 / 部队带兵上限）。<=0 表示不限制。属配置字段，可直接设（不广播兵力变化） */
	// 阶段 2-C1：运行期只读（设计期仍可填）。蓝图直接改它 = 绕过 SetTroops 的封顶，兵力会失衡。
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HexEntity|Combat")
	int32 MaxTroops = 0;

	/** 读当前兵力（统一入口；写请走 SetTroops） */
	UFUNCTION(BlueprintPure, Category = "HexEntity|Combat")
	int32 GetTroops() const { return Troops; }

	/** 读"战斗扣兵的小数余数"（诊断 / 状态指纹用）。它不进 Troops，但决定下一笔伤害会不会多并入 1 兵。 */
	UFUNCTION(BlueprintPure, Category = "HexEntity|Combat")
	float GetTroopsFraction() const { return TroopsFraction; }

	/** 兵力变化广播（蓝图绑 UI 刷新 / 飘字）。士兵与城池共用，统一在 SetTroops 写入口触发 */
	UPROPERTY(BlueprintAssignable, Category = "HexEntity|Combat")
	FOnTroopsChanged OnTroopsChanged;

	/**
	 * 写兵力（唯一整量写入口）：封顶 MaxTroops（<=0 不限制）、底线 0。
	 * 写后广播 OnTroopsChanged，UI/飘字才能即时刷新。所有改动 Troops 的地方都必须走这里，
	 * 而不是写 Troops——这是之前 UI 不刷新的根因。
	 */
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Combat")
	void SetTroops(int32 NewValue);

	/** 覆写：把 SpawnInfo.InitialTroops（出兵量）在 BeginPlay 前落地，使视觉组件按"初始人数"建小兵，
	 *  而非先用类默认 Troops（常为 1000）渲染满编——那样通用刷新只增不删会永远收不回多余 mesh。 */
	virtual void Init(const FHexEntityInfo& InInfo) override;

	/** 以浮点增量修改兵力（正=增、负=扣）：小数累到 TroopsFraction，攒够 1 兵再并入 Troops。
	 *  避免每小回合 RoundToInt 把 0.43 等小数蒸发成 0（攻城/反击/战斗按比例扣兵）。供战斗伤害等需保留小数的扣兵场景。 */
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Combat")
	void ModifyTroops(float Delta);

	/** 兵力百分比（0~1），UI 进度条用 */
	UFUNCTION(BlueprintPure, Category = "HexEntity|Combat")
	float GetTroopsPercent() const
	{
		return MaxTroops > 0 ? FMath::Clamp(static_cast<float>(Troops) / static_cast<float>(MaxTroops), 0.f, 1.f) : 0.f;
	}

	/** 是否阵亡：兵力 <= 0（士兵=兵没了；城池=守军没了仍可凭城防耐久续命，故城池通常不单独用此判定陷落） */
	UFUNCTION(BlueprintPure, Category = "HexEntity|Combat")
	bool IsDead() const { return Troops <= 0; }

	/** 增/减兵力（负数即扣除；底层走 SetTroops 统一封顶/广播） */
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Combat")
	void AddGarrison(int32 Amount);

	/** 花费兵力：够则扣并返回 true，不够不动返回 false */
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Combat")
	bool SpendGarrison(int32 Amount);

	/**
	 * 复用复位：资源库存必须回到"类默认"。
	 * 为什么必须覆盖（2026-09-18 实测的真凶）：池复用不会重跑 BeginPlay，而钱粮库存**每个实例一份**；
	 * 旧实现里 ResetForReuse 只清了任务/路点/状态/补给/血量，没清 Stockpile ⇒ 复用兵带上上一世没花完的粮。
	 * 后果不是"多几粒粮"这么轻：那笔粮参与出兵携带与按比例分配，会让分配错位（实测两支军队各差 6 粮、
	 * 总量守恒），一路累积到某回合触发一次断粮饥荒（亏 210 兵），成为整局分叉的首差。
	 * 回到的是**类默认**（不是空仓）：新建 Actor 拿到的就是 CDO 的 Stockpile，这样"复用 ≡ 新建"才成立。
	 */
	virtual void ResetForReuse(const FHexEntityInfo& InInfo) override
	{
		Super::ResetForReuse(InInfo);
		if (const AHexGarrisonEntity* CDO = GetClass() ? GetClass()->GetDefaultObject<AHexGarrisonEntity>() : nullptr)
		{
			Stockpile = CDO->Stockpile;
		}
		// 【实测漏点 · 战斗扣兵的小数余数】必须清零（新建 Actor 的 CDO 默认即 0）。
		// `TroopsFraction` 每实例一份，此前不在任何复位清单里 —— 后果实测：两局整数兵力完全一致
		// （指纹逐行相同），但某兵的余数一个残留 ≈0.99、一个是 0，于是一笔**完全相同**的 1.780884
		// 伤害一个只并入 1 兵、另一个并入 2 兵（首差 T15/S4，差 ±1 兵）。
		// 教训：凡"每实例一份、且参与取整"的量，不进复位清单 + 不进指纹，就等于隐身。
		TroopsFraction = 0.f;
	}

	// ========== 资源（城池与军队共用：携带 + 消耗）==========
	// 基类只管"带资源"（Stockpile 库存）与"花资源"（Get/Add/Spend/ConsumeUpkeep）。
	// "每回合产资源"是城池（AHexCity）独有的事——军队带粮、吃粮，但不生产，
	// 故 YieldPerTurn 与 ProduceResources 都不在这一层（见 AHexCity）。

	/** 资源库存：Gold=金币、Food=粮草（城池=国库；军队=随军携带，进城按比例交回） */
	// 阶段 2-C1：运行期只读（设计期仍可填作初始库存）。写请走 AddResource / SpendResource，
	// 蓝图直接改它会绕过账本，凭空造/销毁钱粮。
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HexEntity|Resource")
	TMap<EResourceType, int32> Stockpile;

	/** 读库存快照（蓝图 UI 刷新用） */
	UFUNCTION(BlueprintPure, Category = "HexEntity|Resource")
	const TMap<EResourceType, int32>& GetStockpile() const { return Stockpile; }

	/** 读单种资源存量（缺省 0） */
	UFUNCTION(BlueprintPure, Category = "HexEntity|Resource")
	int32 GetResource(EResourceType Type) const { return Stockpile.Contains(Type) ? Stockpile[Type] : 0; }

	/** 增/减资源（负数即扣除；不校验是否够，调用方按需先用 SpendResource 判断） */
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Resource")
	void AddResource(EResourceType Type, int32 Amount)
	{
		Stockpile.FindOrAdd(Type) += Amount;
		if (Stockpile[Type] < 0) Stockpile[Type] = 0;
	}

	/** 花费资源：够则扣并返回 true，不够不动返回 false */
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Resource")
	bool SpendResource(EResourceType Type, int32 Amount)
	{
		if (Amount <= 0) return true;
		const int32 Cur = GetResource(Type);
		if (Cur < Amount) return false;
		Stockpile[Type] = Cur - Amount;
		return true;
	}

	/** 军粮满条参考天数：满粮=可撑此天数。对标三国志14——军粮条显示"剩多少天粮"。
	 *  GetFoodPercent = 剩余回合数 / FoodMaxDays，默认 30 = 30回合满条。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexEntity|Resource")
	int32 FoodMaxDays = 30;

	/** 军粮剩余百分比（0~1，对标三国志14 部队血条=军粮剩余天数）。
	 *  实际消耗率 = FoodUpkeepPerTroop/100（默认3/100=0.03粮/兵·回合）。
	 *  百分比 = Clamp(剩余粮/(兵力×消耗率×FoodMaxDays), 0, 1) */
	UFUNCTION(BlueprintPure, Category = "HexEntity|Resource")
	float GetFoodPercent() const
	{
		const int32 CurTroops = FMath::Max(1, MaxTroops);
		const float UpkeepPerTroop = static_cast<float>(FMath::Max(0, FoodUpkeepPerTroop)) / 100.f;
		const float DailyNeed = static_cast<float>(CurTroops) * UpkeepPerTroop;
		if (DailyNeed <= 0.f || FoodMaxDays <= 0)
		{
			return 0.f;
		}
		const float DaysRemaining = static_cast<float>(GetResource(EResourceType::Food)) / DailyNeed;
		const float MaxRef = static_cast<float>(FoodMaxDays);
		return FMath::Clamp(DaysRemaining / MaxRef, 0.f, 1.f);
	}

	// 【2026-09-18 清理】原 OnResourceProduced 蓝图事件已删（全资产 0 命中）。

	// ========== 每回合维持费（upkeep）==========
	// 设计对标三国志14：兵粮是"养兵维持费"而非"买兵成本"。原作城市内每 10000 兵 / 旬耗 333 粮，
	// 即每兵每旬 0.0333 粮。此处用整数缩放避免浮点字段：实际扣粮 = Troops * FoodUpkeepPerTroop / 100，
	// 默认 FoodUpkeepPerTroop=3 → 每兵每回合 0.03 粮（贴近原作）。士兵行军更贵（出阵耗粮翻倍）由子类/蓝图叠加。

	/** 维持费缩放系数：实际每兵每回合耗粮 = FoodUpkeepPerTroop / 100（整数缩放，避免 float 字段）。
	 *  默认 3 = 每兵 0.03 粮/回合，对标三国志14（333 粮 / 万兵·旬）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexEntity|Resource")
	int32 FoodUpkeepPerTroop = 3;

	/** 完全断粮时的饥荒减员比例（每回合掉兵百分比，0~1）。粮=0 时每回合按此比例饿死兵，逼玩家经营农业。
	 *  默认 0.05 = 每回合掉 5% 兵（对标三国志14 粮尽溃散）。缺口部分饿死见 ConsumeUpkeep。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexEntity|Resource")
	float FamineStarveRate = 0.05f;

	// 【2026-09-18 清理】原 OnStarved 蓝图事件已删（全资产 0 命中）；断粮减员仍有 Warning 日志。

	/** 兵力以非战斗方式静默减少时的视觉通知（断粮饿死兵等）。默认空实现；
	 *  AHexSoldier 覆写以调 TroopVisual->SilentlyRemoveTroops。逻辑层在 SetTroops 前显式调用，
	 *  使 mesh 销毁走带意图的显式路径，而非 OnTroopsChanged 委托的通用刷新（只增不删）。 */
	virtual void OnTroopsSilentlyLost(int32 LostCount) {}

	/** 每回合维持费：按兵力比例扣粮草（实际 = Troops * FoodUpkeepPerTroop / 100），并广播扣减量供 UI 刷新。
	 *  士兵在 OnNewTurn 自动调；城池由 ProduceResources 内部自动调（蓝图别再单独调，否则双重扣）。
	 *  注：粮只做"养兵维持费"，征兵/出兵的一次性成本走资金（见 HexCity::GoldPerTroop / IssueUnit 金参数）。
	 *  断粮惩罚（对标三国志14 粮尽溃散）：粮不够全额扣时，按"缺口/应扣"比例折算饿死兵数；
	 *  完全无粮（应扣>0 但库存=0）则按 FamineStarveRate 每回合掉兵。减员走 SetTroops 统一广播。 */
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Resource")
	virtual void ConsumeUpkeep()
	{
		const int32 CurTroops = FMath::Max(0, GetTroops());
		if (CurTroops <= 0)
		{
			return; // 没兵可养，也不存在断粮减员
		}
		const int32 Upkeep = (CurTroops * FoodUpkeepPerTroop) / 100; // 整数缩放：/100 还原 0.03/兵
		if (Upkeep <= 0)
		{
			return; // 兵力极少(缩放后应扣=0)，免维持费
		}

		// 实际能付的粮（封顶到库存，绝不为负）
		const int32 Have = GetResource(EResourceType::Food);
		const int32 Paid = FMath::Min(Upkeep, Have);
		if (Paid > 0)
		{
			SpendResource(EResourceType::Food, Paid);
		}

		// 缺口折算饿死兵数：缺口占应扣的比例，作用在现有兵力上
		const int32 Shortfall = Upkeep - Paid;
		if (Shortfall > 0)
		{
			int32 Starve = 0;
			if (Paid > 0)
			{
				// 部分断粮：按比例饿死（缺口/应扣 比例的兵没饭吃）
				Starve = static_cast<int32>(FMath::RoundToFloat(
					static_cast<float>(CurTroops) * static_cast<float>(Shortfall) / static_cast<float>(Upkeep)));
			}
			else
			{
				// 完全断粮：按饥荒比例掉兵
				Starve = static_cast<int32>(FMath::RoundToFloat(static_cast<float>(CurTroops) * FamineStarveRate));
			}
			Starve = FMath::Min(Starve, CurTroops); // 不会饿到负
			if (Starve > 0)
			{
				UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] 断粮饥荒！Troops: %d → %d (缺粮%d/%d)"),
					*GetName(), CurTroops, CurTroops - Starve, Shortfall, Upkeep);
				OnTroopsSilentlyLost(Starve);  // 显式静默移除对应小兵 mesh（解耦：不依赖通用刷新销毁）
				SetTroops(CurTroops - Starve); // 唯一写入口：封顶/广播 OnTroopsChanged（通用刷新只增不删）
			}
		}
	}
};
