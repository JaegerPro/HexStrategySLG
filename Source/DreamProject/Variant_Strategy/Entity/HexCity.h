// HexCity.h - 主城（继承自 HexEntity）
// 城市三件事：资源产出、出兵、易主。C++ 只给原子积木，节奏/总装在蓝图。
//
// 出兵设计决策（重要，半年后别骂自己）：
// - 需求来自三国志14"指令式出兵"，但本项目硬规则是"一格一 entity"，城格已被城池占，
//   不能在城格上再 SpawnEntity 一支军队（无论隐不隐形都会占格冲突）。
// - 因此出兵落点用"城外相邻空格"（HexMapSubsystem::GetFreeAdjacentCoord），兵是真 entity、
//   能用现有军队选中/SetMission/行军逻辑，城池不写任何行军逻辑（边界：城池只 spawn + 填 Troops）。
// - 这是"路2"方案（不碰地图占用规则），相对"路1（允许城格共存）"改动面最小。
//   将来若真要兵叠在城上，只改地图占用规则 + 把 GetFreeAdjacentCoord 换成城格即可，兵代码不变。

#pragma once

#include "CoreMinimal.h"
#include "HexEntity.h"
#include "HexGarrisonEntity.h" // AHexGarrisonEntity（城池继承自它，含 Troops/守军字段）
#include "HexSoldier.h"   // AHexSoldier* 返回类型（出兵）
#include "BuildingSubsystem.h" // FBuildableInfo（BuildBuilding 按引用取建造成本/产出）
#include "HexCity.generated.h"

class AHexBuilding;

UCLASS(Blueprintable)
class AHexCity : public AHexGarrisonEntity
{
	GENERATED_BODY()

public:
	AHexCity();

	virtual void BeginPlay() override;

	// 城池被攻破：不死亡，而是易主给攻击方阵营
	virtual void HandleDefeated(AHexEntity* Attacker) override;

	/**
	 * 是否失守（参考三国志14：城市有【城防耐久 Health】与【守军兵力 Troops】两条并行，任一归零即破城）。
	 * 覆写基类 IsDefeated（=Runtime.Health<=0）。任一归零即判败，都会触发易主，不无敌。
	 */
	virtual bool IsDefeated() const override { return Troops <= 0 || Runtime.Health <= 0; }

	/**
	 * 可否易主（攻城占领闸门）：城防耐久(Health)或守军兵力(Troops)任一归零即破城，直接入驻易主。
	 * 对齐三国志14"两条进度条消耗一个到0就算破城"。
	 */
	UFUNCTION(BlueprintPure, Category = "City|Siege")
	bool CanBeCaptured() const { return Troops <= 0 || Runtime.Health <= 0; }

	/**
	 * 破城占领后向周围扩散染色的半径（格）。默认 2：城周围 2 格地块归属同步易主。
	 * 0 = 只染城本格；大城可填更大值。多势力并存时这是"领土随破城扩张"的直观表现。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Siege")
	int32 CaptureSpreadRadius = 2;

	/** 破防标记：城防耐久(Health)已归零、但守军(Troops)仍在（仅用于蓝图表现区分，不再阻挡易主判定） */
	UPROPERTY(BlueprintReadOnly, Category = "City|Siege")
	bool bBreached = false;

	/**
	 * 城池易主（直接改 Info.OwnerFaction，阵营从 CapturingUnit 取）。
	 * 仅由"士兵攻下"触发：CapturingUnit 的阵营即新阵营，其兵力并入守军（进驻）。
	 * @param CapturingUnit 攻下此城的士兵（必非空；非士兵攻击则不触发易主）。
	 */
	UFUNCTION(BlueprintCallable, Category = "City|Siege")
	void CaptureCity(AHexSoldier* CapturingUnit);

	/** 城池被攻破易主时触发（蓝图放陷落/易帜/士兵入城表现） */
	UFUNCTION(BlueprintImplementableEvent, Category = "City|Siege")
	void OnCityCaptured(AHexSoldier* CapturingUnit);

	/** 把城周围 CaptureSpreadRadius 格的"势力圈底层归属"(SphereFaction) 染成本城阵营；建城/init 与破城易主共用。
	 *  只改底层归属，不占格（SetTileContent 才占格）；真正显示/补给用的有效领地由 MapSubsystem
	 *  RecomputeTerritory 按连通性推导：兵/建筑踩着取占用者阵营，否则取本势力圈或行军占领线。 */
	void SpreadTerritory();

	/** 覆写基类：城登记完成（坐标已就位）后，把周围半径染成自己阵营（与破城易主共用 SpreadTerritory）。 */
	virtual void OnGridRegistered() override;

	// ========== 资源（继承基类 HexGarrisonEntity 的 Stockpile / YieldPerTurn / GetResource 等）==========
	// 城池不再自己持有资源字段，统一走基类；此处只覆写 ProduceResources 追加建筑加成。

	/** 产出：先调基类累加裸 YieldPerTurn（基类自身已广播），再累加建筑加成（覆写基类；UFUNCTION 沿用基类声明） */
	virtual void ProduceResources() override;

	// ========== 建筑（产出单元：资源真相仍在城，建筑只贡献 YieldBonus）==========

	/** 本城名下已发起建造的建筑列表（含在建与已完工）。产出汇总 / 拆除都以此为准 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "City|Building")
	TArray<AHexBuilding*> OwnedBuildings;

	/** 建筑反向注册入口（AHexBuilding::SetupBuilding 调）：加入 OwnedBuildings（去重） */
	UFUNCTION(BlueprintCallable, Category = "City|Building")
	void RegisterBuilding(AHexBuilding* Building);

	/**
	 * 下单建造（本回合调用，玩家点"建造"指令时调）：立即扣建造成本，并在地图落子一个"在建建筑"。
	 * 与征兵同套路：本回合只"下单"，实际完工（bCompleted=true、开始产出）推迟到建造倒计时归零。
	 * - 实际接单：查 BuildRegistry 取该类型的 FBuildableInfo（成本/产出/建造回合），
	 *   校验目标格有效（存在+空闲+在范围内）且成本付得起（库存逐项足够）。
	 * - 扣成本成功才 spawn 建筑（SpawnEntity），否则整体放弃不动账本。
	 * - 建筑 spawn 后由自身 SetupBuilding 自动绑定本城并注册进 OwnedBuildings。
	 * @param Type     建筑类型枚举
	 * @param AtCoord  建造落点（需已是合法可建格；合法性由调用方 SnapToGrid 预检）
	 * @return 生成的建筑实体；下单失败（成本不足/落点非法/无该类）返 nullptr
	 */
	UFUNCTION(BlueprintCallable, Category = "City|Building")
	AHexBuilding* BuildBuilding(EBuildingType Type, const FHexCoord& AtCoord);

	/**
	 * 【历史接口，现已为空操作】原用于遍历 OwnedBuildings 对在建建筑 AdvanceBuild()。
	 * 建造进度推进已统一收口到 TurnSubsystem::AdvanceTurn -> HexMapSubsystem::AdvanceAllBuildings，
	 * 对登记表内【所有】建筑（含本城旗下与军队造的无主建筑）统一推进，避免双扣。
	 * 保留此函数仅为兼容蓝图调用位置；蓝图里 ProcessBuildings() 调用可保留也可删，不影响进度推进。
	 */
	UFUNCTION(BlueprintCallable, Category = "City|Building")
	void ProcessBuildings();

	/** 拆除某建筑：从 OwnedBuildings 移除并销毁实体（产出自动停止，无需回滚账本） */
	UFUNCTION(BlueprintCallable, Category = "City|Building")
	void RemoveBuilding(AHexBuilding* Building);

	/** 本城当前可贡献的"建筑总产出加成"（已完工建筑 YieldBonus 之和）。UI/调试用 */
	UFUNCTION(BlueprintPure, Category = "City|Building")
	TMap<EResourceType, int32> GetBuildingBonusYield() const;

	// ========== 守军（GarrisonTroops = 城防兵力池）==========
	// 守军兵力(Troops)与上限(MaxTroops)都继承自中间基类 AHexGarrisonEntity：
	// 与士兵共用同一套"兵力"语义（建筑不含），City 不再另立第二套上限字段，
	// 避免"两个上限字段、谁才是真相"的浑浊。GetTroopsPercent()（兵条）也直接读 MaxTroops，自动正确。
	// 想改城池守军上限：填 Class Defaults 里的 MaxTroops 即可（与士兵同一字段）。

	/**
	 * 守军兵力池：城池的"战力来源"。出兵从继承来的 Troops 划拨一部分给部队，剩下继续守城。
	 * 注意：城池本身的"城防"耐久仍用基类 Runtime.Health，与守军兵力是两回事
	 * （出兵不扣 Health，攻城才扣 Health）。当前守军数即继承的 Troops，上限封顶 MaxTroops。
	 */

	/**
	 * 征兵（主动指令，三国志14风格，简化版）：玩家下令花【资金】征兵，本回合只"下单"，
	 * 下回合推进时兵才补进守军池（ProcessPendingConscript）。
	 * 为什么有"下回合到账"：避免"点一下粮/金瞬间全变兵"的无脑感，又不必像原版那样还要选武将训练。
	 * 花什么：资金（EResourceType::Gold，GoldPerTroop/兵）；粮只做养兵维持费（ConsumeUpkeep 每回合扣）。
	 * 约束：每回合下单量受 ConscriptPerTurn 上限 + MaxTroops 剩余容量 + 资金三重限制（都在下单时算）。
	 */

	/** 每兵耗金（征兵单价）：对标三国志14——"粮是养兵维持费，征兵花资金"。
	 *  下单 Amount 会尝试花 Amount * GoldPerTroop 资金并冻结（粮改由 ConsumeUpkeep 持续扣）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Garrison")
	int32 GoldPerTroop = 1;

	/** 每回合最多下单征兵量（三国志14"兵舍每月限额"的简化）。<=0 表示不限制 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Garrison")
	int32 ConscriptPerTurn = 500;

	/** 当前已下单、待下回合到账的兵数（UI 显示"征兵中：X"）。只读展示用 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "City|Garrison")
	int32 PendingConscript = 0;

	/** 取当前守军数（= 继承的 Troops） */
	UFUNCTION(BlueprintPure, Category = "City|Garrison")
	int32 GetGarrison() const { return GetTroops(); }

	/**
	 * 下单征兵（本回合调用，玩家点"征兵"指令时调）：立即扣粮并冻结为待到账兵，
	 * 实际补兵推迟到下回合 ProcessPendingConscript。
	 * - 实际接单量 = min(Amount, 本回合剩余可下单量, 剩余容量, 粮食可支撑量)。
	 * - 扣粮成功才入队（SpendResource 失败则整体放弃，不动账本不入账）。
	 * @return 本回合实际接单（入队）的兵数（0 表示没接成）
	 */
	UFUNCTION(BlueprintCallable, Category = "City|Garrison")
	int32 OrderConscript(int32 Amount);

	/**
	 * 处理待到账征兵（下回合推进时由蓝图调，与 ProduceResources 同级）：
	 * 把 PendingConscript 里能落进守军池的部分（受 MaxTroops 封顶）加进守军，触发 OnGarrisonTrained。
	 * 调用时机：蓝图在 TurnSubsystem::OnTurnAdvanced 里遍历城市，先 ProduceResources() 再 ProcessPendingConscript()。
	 * @return 本回合实际补入守军的兵数（0 表示无待处理或池满）
	 */
	UFUNCTION(BlueprintCallable, Category = "City|Garrison")
	int32 ProcessPendingConscript();

	/** 可否下单征兵：粮食够 + 守军未满 + 本回合还有可下单额度（Amount<=0 时按"至少能补1个"估算） */
	UFUNCTION(BlueprintPure, Category = "City|Garrison")
	bool CanConscript(int32 Amount) const;

	/**
	 * 本次可下单征兵的实际上限（UI 拉条/显示用）：返回 min(本回合剩余额度, 剩余容量, 粮食可支撑量)。
	 * 与 OrderConscript 内部算法完全一致，UI 用它当 Slider 的 MaxValue，避免玩家拉到 ConscriptPerTurn(500)
	 * 却因池满/粮不够而下回合啥也没到账。返回 0 表示当前无法下单（满员/粮尽/额度用尽）。
	 */
	UFUNCTION(BlueprintPure, Category = "City|Garrison")
	int32 GetMaxConscript() const;

	/** 征兵后广播（蓝图可绑做飘字/UI 刷新） */
	UFUNCTION(BlueprintImplementableEvent, Category = "City|Garrison")
	void OnGarrisonTrained(int32 Amount);

	// ========== 出兵（原子积木：spawn 普通兵 = 从守军划拨 + 扣城池钱粮，行军交给军队自身引擎）==========
	// 征兵（补守军池）见上方 Conscript（花粮食），与"出兵 spawn 新兵"是两件事，已拆分清楚。
	// 出兵：项目只有一种兵（AHexSoldier 默认子类），不再设兵种白名单；出兵消耗由调用方显式传入的粮/金支付。

	/**
	 * 出兵默认兵种（本城 spawn 的兵实体类型，蓝图填 BP_HexSoldier 或其派生类；留空则退用 AHexSoldier）。
	 * 取代旧的 RecruitableSoldierClasses 白名单（实际只用一种兵）。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Recruit")
	TSubclassOf<AHexSoldier> DefaultSoldierClass;

	/**
	 * 出兵（一次性原子操作）：从守军兵力池划拨 Amount，立刻在城外相邻空格 spawn 一支普通兵，
	 * 并从城池库存【扣除调用方传入的粮 FoodToSpend 与金币 GoldToSpend】作为出征消耗（生成军队）。
	 * 兵 spawn 后处于 Idle，玩家像选中普通军队一样选中它、点目标、SetMission 下令 —— 行军全复用军队自身引擎。
	 * 城池不碰任何行军/路径逻辑（边界：城池只 spawn + 填 Troops + 扣钱粮）。
	 * 失败（守军不足 / 粮金库存不够扣 / 无相邻空格）返 nullptr，且不扣任何账本（兵力/钱粮原样）。
	 * @param Amount       出兵兵力（从守军池划拨）
	 * @param FoodToSpend  本次出兵要扣的粮草（库存不足则失败；>0 才算消耗）
	 * @param GoldToSpend  本次出兵要扣的金币（库存不足则失败；可传 0 表示不花金）
	 */
	UFUNCTION(BlueprintCallable, Category = "City|Recruit")
	AHexSoldier* IssueUnit(int32 Amount, int32 FoodToSpend = 0, int32 GoldToSpend = 0);

	/**
	 * 撤回预备队：销毁该部队（真 entity，直接 Destroy 即清除，无地图残留）并把兵力退回守军池。
	 * Unit 为空 / 不归本城阵营直接忽略。
	 */
	UFUNCTION(BlueprintCallable, Category = "City|Recruit")
	void CancelUnit(AHexSoldier* Unit);

	/** 守军是否够出该兵 + 粮/金库存是否付得起传入消耗（兵力不足 / 粮金不足 直接 false） */
	UFUNCTION(BlueprintPure, Category = "City|Recruit")
	bool CanRecruit(int32 Amount, int32 FoodToSpend = 0, int32 GoldToSpend = 0) const;

	/**
	 * 回城补员/解散：把一支部队的兵还回城市守军池。
	 * Amount<=0 表示全还（解散该部队），否则还 Amount 个（部队 Troops 相应扣除）。
	 * 还回的兵计入守军（封顶 MaxTroops）；部队兵归零则交由蓝图处理其去向。
	 * 对外公开（友军部队进军进城经 ArmySubsystem::ResolveEnterCity 调用）。
	 */
public:
	UFUNCTION(BlueprintCallable, Category = "City|Recruit")
	void Reinforce(AHexSoldier* Unit, int32 Amount = 0);
};
