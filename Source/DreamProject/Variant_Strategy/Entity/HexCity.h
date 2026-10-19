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
#include "BuildingSubsystem.h" // 建造下单（AHexCity::BuildBuilding 转交 UBuildingSubsystem::ExecuteBuild）
#include "HexCity.generated.h"

class AHexBuilding;

/**
 * 人口规则（一组）：土地承载力、口粮、增长门槛。打包成结构体，Details 面板折叠成一组。
 * 注：人口"有多少"不在这里 —— 它是资源，存在 Stockpile 里（见 EResourceType::Population）；
 *     产出也不在这里 —— 由建筑岗位决定（见 AHexBuilding 的 WorkSlots / FoodPerWorker / GoldPerWorker）。
 */
USTRUCT(BlueprintType)
struct FCityPopulationRule
{
	GENERATED_BODY()

	// 每格区域能住多少人 —— **人口上限由土地定**（上限 = 区域格数 × 此值，见 GetPopulationCap）。
	// 为什么按"区域格数"而不是"当前归属格数"：归属会随行军/占领翻色天天变，人口上限跟着抖就没法玩；
	// 区域是划地时定的，稳定。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Population", meta = (ClampMin = "0"))
	int32 PopPerTile = 1000;

	// 【派生镜像 · 只读】人口上限的缓存：每回合由土地承载力刷新（= GetPopulationCap()），供 UI/其它模块读。
	// 真身只有一个：区域格数 × PopPerTile。这里存一份是为了让"直接读字段"的既有消费方（UI 面板）拿到同一个数。
	// 想改上限请改 PopPerTile（或扩地盘），改这里无效。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Population", meta = (ClampMin = "0"))
	int32 MaxPopulation = 1000;

	// 每名人口每回合吃粮（所有人，不管上不上工）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Population", meta = (ClampMin = "0"))
	int32 FoodPerPop = 1;

	// 增长 1 人口所需的净粮累积量
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Population", meta = (ClampMin = "1"))
	int32 FoodToGrowPerPop = 500;
};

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
	 * 【2026-09-22 语义变更】区域之外的**额外**涂色半径（格），默认 0 = 只涂本城区域。
	 * 以前它就是"涂色半径"（默认 2）—— 区域之前没有"城的地盘"这层概念；现在地盘 = 本城区域
	 * （建城/易主时整个区域一起换色），这个字段降级成"想在区域外再多染一圈"的例外旋钮。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Siege")
	int32 CaptureSpreadRadius = 0;

	/**
	 * 破城易主后，城防恢复到上限的**比例**。**默认 1.0 = 原行为"接手即满墙"**。
	 *
	 * 调低（如 0.5）= 残墙接手，赢家能乘势再推一座 —— 但那属于**放宽玩法难度**，不是让 AI 变强。
	 * （2026-09-24 试过：放宽三处规则 + 让命令书随城数涨，确实能从"打不死"变成 T214 天下已定；
	 *   但那是改玩法，不是 AI 的功劳 ⇒ 默认全部退回原行为，规则类改动只作为**可选的难度旋钮**留着。）
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Siege", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float CaptureHealthRestoreFraction = 1.0f;

	/**
	 * 破城时，攻城兵**并入守军的比例**。**默认 1.0 = 原行为"整支并入 + 部队销毁"**。
	 * 调低（如 0.3）= 主力留在野战继续推进（同样是难度旋钮，不是 AI 能力）。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Siege", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float CaptureGarrisonKeepFraction = 1.0f;

	/**
	 * 围城封锁总开关。**默认关 = 原行为**（被围不影响补兵与产出）。
	 *
	 * 打开后：被围的城**补兵停摆 + 粮产减半**（见 ProcessPendingConscript / ProduceResources）。
	 * 这是"让围城有意义"的玩法旋钮：守军每回合能补 ConscriptPerTurn(500)，而单支军队攻城每回合只削 ~18%
	 * （2000 守军 ≈ 360）⇒ 不封锁就是"补得比削得快"。**但请记住：这是放宽难度，不是 AI 变强** ——
	 * 聪明的 AI 应该靠**集火/打弱城/断补**来破局，而不是靠这条规则帮忙。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Siege")
	bool bEnableSiegeBlockade = false;

	/** 遭围判定半径（格）：城心这么远内有**与我交战**的敌军即视为被围。仅在 bEnableSiegeBlockade 打开时生效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Siege", meta = (ClampMin = "1", ClampMax = "8"))
	int32 BesiegeRadius = 1;

	/** 是否被围（唯一判据：城心 BesiegeRadius 内有交战敌军；结盟/中立不算，与自动索敌同一口径）。 */
	UFUNCTION(BlueprintPure, Category = "City|Siege")
	bool IsBesieged() const;

	/** 上一大回合是否被围（只用于"状态变化时才打日志"，不参与任何判定）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "City|Siege")
	bool bWasBesiegedLastTurn = false;

	/**
	 * 区域半径（格）：建城时把周围这么远的格划成本城的区域（先到先得，跳过别人的区域与水面）。
	 * 与 CaptureSpreadRadius 是两件事：那个是"领土涂色"（随易主变），这个是"区域划分"（划完就固定）。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Region")
	int32 RegionRadius = 3;

	/** 本城所属区域 id（0 = 还没划；建城时申请一个）。区域不随城易主/被毁而变（见 FHexTile::RegionId 的 ★契约）。 */
	UPROPERTY(BlueprintReadOnly, Category = "City|Region")
	int32 RegionId = 0;

	// ========== 人口与产出（钱粮基于建筑与人口）==========
	// 模型（对齐文明6）：建筑提供【岗位 + 每岗位产出】，人口【上工】才产出；
	//   粮 = Σ 建筑(在岗 × FoodPerWorker) + 城心保底(YieldPerTurn 的粮)；金同理。
	//   净粮 = 粮 − 人口×每人吃粮 − 军队维持费 → 累积涨人 / 无粮饿死。
	//   分配见 AssignWorkersToBuildings()（默认"农田优先"）；产出数值在配置表里按建筑类给（Config/GameConfig.ini）。

	/** 人口规则（一组，调平衡改这里） */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Population")
	FCityPopulationRule Pop;

	/** 净粮累积器（运行期状态）：每回合净粮累加于此，够 Pop.FoodToGrowPerPop 则人口+1 并扣减；缺粮可为负 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "City|Population")
	int32 FoodGrowthProgress = 0;

	/** 读当前人口（人口是资源，存 Stockpile 里 —— 与金/粮同一套读写接口） */
	UFUNCTION(BlueprintPure, Category = "City|Population")
	int32 GetPopulation() const { return GetResource(EResourceType::Population); }

	/** 本城区域内的农田建筑数（信息展示用；产出已归建筑岗位，不再由它算） */
	UFUNCTION(BlueprintPure, Category = "City|Population")
	int32 GetFarmlandCount() const;

	/** 本回合净粮（可为负）：建筑在岗产粮 + 城心保底 − 人口吃粮 − 军队维持费。纯预览 */
	UFUNCTION(BlueprintPure, Category = "City|Population")
	int32 GetFoodPerTurn() const;

	/** 本回合金产出：建筑在岗产金 + 城心保底。纯预览 */
	UFUNCTION(BlueprintPure, Category = "City|Population")
	int32 GetGoldPerTurn() const;

	/** 人口上限（= 土地承载力）：本城区域格数 × Pop.PopPerTile。人口超过岗位数即为"无业游民"（只吃粮、不产出） */
	UFUNCTION(BlueprintPure, Category = "City|Population")
	int32 GetPopulationCap() const;

	/** 本城区域的格数（划地时定，不随归属翻色变；没划区按 1 格兜底 —— 圈地失败 ≠ 人口归零） */
	UFUNCTION(BlueprintPure, Category = "City|Population")
	int32 GetRegionTileCount() const;

	/** 距下次人口增长还有几回合：净粮≤0 返回 -1（永远长不了）；已封顶返回 0；否则按当前净粮估算 */
	UFUNCTION(BlueprintPure, Category = "City|Population")
	int32 GetTurnsToGrow() const;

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

	/** 把城周围 CaptureSpreadRadius 格涂成本城阵营（直接写 OwnerFaction）；建城/init 与破城易主共用。
	 *  只涂色，不占格（SetTileContent 才占格）。涂色即归属的唯一来源，补给是否连通由
	 *  MapSubsystem::IsUnitSupplied 只读 BFS 判定，不再有全图连通性重算。 */
	void SpreadTerritory();

	/** 建城时划一块区域给自己（区域半径 RegionRadius，先到先得）。与涂色无关：区域是"以后做占领"的单元。 */
	void ClaimRegion();

	/** 覆写基类：城登记完成（坐标已就位）后，把周围半径染成自己阵营（与破城易主共用 SpreadTerritory）。 */
	virtual void OnGridRegistered() override;

	// ========== 资源（库存继承基类 Stockpile / GetResource 等；"每回合产出"是城自己的事）==========
	// 军队带资源、消耗资源但不生产，故 YieldPerTurn 与 ProduceResources 都落在城，不占基类。

	/** 城心保底裸产出（不依赖建筑/人口，如金 200）：保证新城能起步，不至于因没建筑就停摆 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Economy")
	TMap<EResourceType, int32> YieldPerTurn;

	/** 每回合结算总入口（蓝图在 TurnSubsystem::OnTurnAdvanced 里遍历城调它）：
	 *  产粮（土地与人口）→ 累加裸 YieldPerTurn → 累加已完工建筑加成（跳过农田的粮）→
	 *  守军吃粮（ConsumeUpkeep）→ 人口吃粮/增长或饿死。 */
	UFUNCTION(BlueprintCallable, Category = "City|Economy")
	void ProduceResources();

	// ========== 建筑（产出与岗位的载体：数值在配置表，产出记在本城的账本上）==========

	/** 本城名下已发起建造的建筑列表（含在建与已完工）。产出汇总 / 拆除都以此为准 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "City|Building")
	TArray<AHexBuilding*> OwnedBuildings;

	/** 建筑反向注册入口（AHexBuilding::SetupBuilding 调）：加入 OwnedBuildings（去重） */
	// 只有 C++ 调用（HexBuilding::SetupBuilding），蓝图 0 命中 → 不暴露给蓝图。
	UFUNCTION()
	void RegisterBuilding(AHexBuilding* Building);

	/** 只把建筑从本城名下**摘出**（不销毁、不改它的阵营）—— 与 RemoveBuilding（拆除=销毁）区分开。
	 * 用途（2026-09-24 地块一致性）：设施随**地块**易主时，原归属城必须立刻把它移出名单，
	 *  否则它会继续占本城的人口岗位、产出记在旧城头上。调用方：UHexMapSubsystem::TakeOverStructuresInTiles。 */
	UFUNCTION()
	void UnregisterBuilding(AHexBuilding* Building);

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

	/** 每 1 人口能出的兵（**兵源来自人口**）：征兵 Amount 兵要抽 ceil(Amount / 此值) 人口。
	 *  默认 20 ⇒ 人口 100 的城最多凑 2000 兵（≈ 守军上限）——"人口 = 战争潜力"。
	 *  抽丁抽到只剩 1 人为止（抽空 = 城死，故留 1）。想让人口更金贵就调小。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "City|Garrison")
	int32 TroopsPerCitizen = 20;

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
	 * 把 PendingConscript 里能落进守军池的部分（受 MaxTroops 封顶）加进守军。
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

	// 【2026-09-18 清理】原 OnGarrisonTrained 蓝图事件已删（全资产 0 命中）；
	// 征兵结果由 ProcessPendingConscript() 的返回值 + 日志给出，UI 需要时由调用方自己取。

	// ========== 出兵（原子积木：spawn 普通兵 = 从守军划拨 + 扣城池钱粮，行军交给军队自身引擎）==========
	// 征兵（补守军池）见上方 Conscript（花粮食），与"出兵 spawn 新兵"是两件事，已拆分清楚。
	// 出兵：兵种可"按次指定"（见 IssueUnit 的 SoldierClass 参数）；不指定时退用下面的本城默认。
	// 出兵消耗由调用方显式传入的粮/金支付。

	/**
	 * 本城**兜底**兵种：只有当 [SoldierTypes] 表里没配这个兵种时才用它（再留空则退用 AHexSoldier）。
	 * ⚠ 正常路径是"表 + IssueUnit 的 Type 参数"；这个字段只是"表没配"时的安全网，
	 *   不是"这座城出什么兵"的答案（那是 Type 参数的事）。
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
	 * @param Type         这一支出兵的**兵种**（默认近战）。具体是哪个蓝图类由表查出来 ——
	 *                     Config/GameConfig.ini 的 [SoldierTypes] 段，见 AHexSoldier::ClassOfType。
	 *                     【2026-10-15 加】原先兵种只是"城的属性"（DefaultSoldierClass），
	 *                     同一座城永远出同一种兵，"这次该派远程还是近战"在调用方无法表达。
	 *                     加的是**带默认值的尾参**，所以旧调用点一个都不用改。
	 */
	/** 本城可出兵的兵种列表（转发 AHexSoldier::GetRecruitableTypes）。
	 *  出兵 UI 遍历它生成兵种按钮 —— 加兵种只改枚举 + ini 各一行，界面自动多一个按钮，不用动蓝图。
	 *  放在城上是为了蓝图顺手：UI 本来就持有城引用，不必再去搜静态节点。 */
	UFUNCTION(BlueprintPure, Category = "City|Recruit")
	TArray<EHexSoldierType> GetRecruitableSoldierTypes() const;

	UFUNCTION(BlueprintCallable, Category = "City|Recruit")
	AHexSoldier* IssueUnit(int32 Amount, int32 FoodToSpend = 0, int32 GoldToSpend = 0,
	                       EHexSoldierType Type = EHexSoldierType::Melee);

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
	// 只有 C++ 调用（ArmySubsystem::ResolveEnterCity），蓝图 0 命中 → 不暴露给蓝图。
	UFUNCTION()
	void Reinforce(AHexSoldier* Unit, int32 Amount = 0);

private:
	/** 把人口按"农田优先"分配到本城各建筑的岗位（产出前重算一次，全局重排、不残留上回合） */
	void AssignWorkersToBuildings();

	/** 本回合粮产出 = Σ 建筑(在岗 × FoodPerWorker) + 城心保底，含围城减半。ProduceResources 与 GetFoodPerTurn 共用同一口径 */
	int32 ComputeFoodYield() const;

	/** 人口吃粮 + 增长/饿死（ProduceResources 的私有步骤，不单独暴露）：
	 *  从库存扣人口吃粮；缺粮按缺口比例饿死人口（完全断粮按 FamineStarveRate）；
	 *  吃饱则按净粮（GrossFoodYield − 人口吃 − 军队维持费）累进成长进度，够一级即 +1 人（封顶）。
	 *  @param GrossFoodYield 本回合已算好的产粮（避免再算一遍）
	 *  @return 本回合净粮（供日志） */
	int32 SettlePopulationFood(int32 GrossFoodYield);
};
