// HexSoldier.h - 士兵（继承自 HexEntity，先空壳）

#pragma once

#include "CoreMinimal.h"
#include "HexAction.h"   // EHexActionType / FHexAction（棋谱数据，抽到独立头以便日志子系统共用）
#include "HexEntity.h"
#include "HexGarrisonEntity.h" // AHexGarrisonEntity（士兵继承自它，含 Troops/兵力字段）
class UTroopVisualComponent; // 军队视觉：小兵生成/预览抽成独立组件（见 TroopVisualComponent.h）
class AHexCity;               // 撤退目标城（仅作指针返回类型，前向声明即可，避免引入 HexCity.h）
#include "HexSoldier.generated.h"

// 士兵自身行为状态机：只描述"这单位自己处于什么阶段"，不描述战斗伤害数学。
// Idle=可接收移动/攻击指令；Moving=视觉滑行中（替代原 bIsMoving）；
// Attacking=攻击表现播放中；Dead=已死亡，拒绝一切新指令。供防重入与驱动表现动画。
UENUM(BlueprintType)
enum class EHexSoldierState : uint8
{
	Idle      UMETA(DisplayName = "待命"),
	Moving    UMETA(DisplayName = "移动中"),
	Attacking UMETA(DisplayName = "攻击中"),
	Dead      UMETA(DisplayName = "死亡"),
};

// 任务类型（最终目标语义）：描述"到站之后做什么"，与 EHexOrderMode（移动过程的避障策略，
// 即"怎么走到"）正交——两者解耦、互不替换。兵自持一个 FHexMission 作为唯一目标真相。
UENUM(BlueprintType)
enum class EHexMissionType : uint8
{
	MoveTo,    // 纯移动/赶路：到达目标坐标即完成（不触发任何交互，等同原 MarchAvoid 的终点语义）
	Attack,    // 迎敌：到达后对 TargetEntity 开火（原 Engage 的"到站"部分；需配合 EHexOrderMode::Engage 就位）
	Construct, // 去建造：到达 TargetCoord（或 TargetEntity 所在格）后建造 BuildType（建造系统的 EBuildingType 建筑类型枚举）
	Capture,   // 去占领：到达城池/建筑类 TargetEntity 后占领
	EnterCity, // 进军进城（友军补给）：开进己方城池，把部队兵力并入城池守军（Garrison）。仅友军城池，抵达城本格即结算；结算由 ArmySubsystem::ResolveEnterCity 封装
	Idle,      // 默认待命/原地不动：无明确目标，永远"已到站"；分派逻辑走此分支时什么都不做。ClearMission 重置回此状态。用任务类型本身区分"有没有目标"，无需单独的 active 标记。
};

// 兵种类型（2026-10-15 加）：决策方只说"要哪种兵"，具体是哪个蓝图类由表查出来
// （Config/GameConfig.ini 的 [SoldierTypes] 段，键=枚举短名，值=类路径）。
// 为什么不直接把 TSubclassOf 交给调用方：
//   · 决策代码不该写死资产路径 —— AI 该说"要远程兵"，而不是 "/Game/.../BP_Army_Ranged.BP_Army_Ranged_C"；
//   · 回放要记兵种，记路径的话**改名 / 挪目录即作废旧谱**（记类型名不会）。
UENUM(BlueprintType)
enum class EHexSoldierType : uint8
{
	Melee  UMETA(DisplayName = "近战"),
	Ranged UMETA(DisplayName = "远程"),
};

/**
 * 兵种的展示信息（出兵 UI 列兵种时用）。
 * 为什么要这个结构：UI 手上只有一个枚举值，而"攻/防/射程/带兵上限"这些数散在 AHexSoldier 的字段上；
 * 这里把"枚举 → 一组可显示数值"收成一份，UI 遍历一次就能把整排兵种按钮填满，且不需要 spawn 任何实例。
 */
USTRUCT(BlueprintType)
struct FArmyTypeInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Army|Type")
	EHexSoldierType Type = EHexSoldierType::Melee;

	/** 兵种显示名（取枚举 UMETA 的 DisplayName，如"近战"/"远程"）。想改名改枚举，别在 UI 里硬写。 */
	UPROPERTY(BlueprintReadOnly, Category = "Army|Type")
	FText DisplayName;

	/** 兵力上限（带兵上限） */
	UPROPERTY(BlueprintReadOnly, Category = "Army|Type")
	int32 MaxTroops = 0;

	/** 单兵基础攻击力 */
	UPROPERTY(BlueprintReadOnly, Category = "Army|Type")
	float AttackPower = 0.f;

	/** 防御（减伤） */
	UPROPERTY(BlueprintReadOnly, Category = "Army|Type")
	float Defense = 0.f;

	/** 攻击射程（格）：1 = 近战，>1 = 远程 */
	UPROPERTY(BlueprintReadOnly, Category = "Army|Type")
	int32 AttackRange = 1;

	/** 每大回合移动点 */
	UPROPERTY(BlueprintReadOnly, Category = "Army|Type")
	float MovePoints = 0.f;
};

// 【2026-09-17 迁移实验已回退】EHexOrderMode 仍在 ArmySubsystem.h（原位）。
// 尝试把它搬到这里 + 塞进 FHexMission 是为了让回放能注入，但那次迁移没做完就发现语义没对齐，先还原。

// 任务目标校验结果：OnTacticalStep 每小回合入口据此决定"是否还对该目标行动"。
UENUM(BlueprintType)
enum class EMissionTargetState : uint8
{
	Valid,            // 目标有效（存在且阵营符合任务预期），正常执行
	Gone,             // 目标实体已销毁（被击破/夷平），无实体可行动
	FactionConflicts  // 目标仍在，但阵营已不符合任务预期（如敌城易主归我、友城被敌占）
};

// 作战姿态（"打还是撤"的宏观策略层）：与 EHexOrderMode（"怎么走到"遇敌决策）正交。
// 决定单位处于劣势时的总体倾向：死战不撤 / 劣势撤往最近己城。
// 由蓝图/敌方 AI 在 OnTacticalStepEvent 里结合 ShouldRetreat() / FindRetreatCity() 消费。
UENUM(BlueprintType)
enum class EHexCombatStance : uint8
{
	FightToDeath, // 死战：兵力耗尽前不主动撤退，原地迎敌到底
	Retreat,      // 撤退：兵力低于 RetreatTroopRatio 即撤往最近己方城池
};

// 移动命令的"遇敌决策"层（与 EHexMissionType「到站干嘛」正交）。
// 【2026-09-18 从 ArmySubsystem.h 迁入】它现在要作为 FHexArmyPolicy 的一个维度（随命令进指令谱），
// 而 FHexMission/FHexArmyPolicy 在本文件、ArmySubsystem.h 又已 include 本文件，留原处会成环。
UENUM(BlueprintType)
enum class EHexOrderMode : uint8
{
	MarchAvoid, // 赶路避障：遇敌绕开/取消该段，不主动接战
	Engage,     // 迎敌：遇敌方士兵就位邻格并交战
};

// ★ 军队行军/战斗策略：**一个值**，不是散落的几个枚举。
// 为什么是结构体而不是"预设枚举"：策略维度会生长（以后可能加 目标优先级 / 阵型 / 掠夺…），
// 预设是封闭集合，加一维就组合爆炸；结构体加一维只是加一个字段。
// 也不用一堆 static 命名构造（那只是把"零碎"从枚举搬到函数）——就一个值，谁用谁读字段。
// 存放位置：FHexMission::Policy（随命令走 → 进指令谱 → 回放能注入 ✓；复用任务时自动清零 ✓）。
USTRUCT(BlueprintType)
struct FHexArmyPolicy
{
	GENERATED_BODY()

	/** 劣势处置：死战 / 撤退。替代原 AHexSoldier::CombatStance 裸字段。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Policy")
	EHexCombatStance OnWeak = EHexCombatStance::FightToDeath;

	/**
	 * 遇敌处置：行军途中遇到敌人是绕开(MarchAvoid)还是迎敌(Engage)。
	 * 【2026-09-18 接线】原本由蓝图持有（BP_Army 的 orderMode 变量）—— 资产扫描证实 BP_Army / UMG_March
	 * 都在用它（MarchAvoid/Engage 各出现多次）⇒ 它是**真实存在的策略维度**，不是凭空发明 ⇒ 并进来。
	 * ⚠ 默认值待定：等蓝图切换到读本字段时，必须与它当前那份变量的初值一致（否则改的是行为）。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Policy")
	EHexOrderMode Engage = EHexOrderMode::MarchAvoid;
};

// 本小回合"行动就绪态"：把"现在该干嘛"讲清楚，取代单 bool 把
// "还在赶路 / 已就位但距离不够 / 无路可走"压成同一个 false 的糊涂账。
// 蓝图可调用 GetActReadiness() 精确分支。
// 注意"是否还在赶路"看 GetRemainingPath()(=PlannedPath)，不是 Waypoints——
// Waypoints 只装用户手写的纯中转点，直线移动恒为空，拿它当闸门会漏判直线赶路。
UENUM(BlueprintType)
enum class EHexActReadiness : uint8
{
	Ready      UMETA(DisplayName = "可执行"),   // 本小回合该执行任务了（Attack 进射程/其它到站）
	Moving     UMETA(DisplayName = "赶路中"),   // 还在走规划路径（直线/绕路都算），继续 ExecuteMove
	OutOfRange UMETA(DisplayName = "距离不够"), // Attack 已就位但目标不在射程（敌漂移），需重新接敌
	NoPath     UMETA(DisplayName = "无路可达"), // 路走完仍未到执行位置，需 RerouteToGoal 重规划
	NoMission  UMETA(DisplayName = "无任务"),   // Idle，无目标
};

// 单项任务：兵自持的"最终目标"数据结构。C++ 只存数据，不做编排——
// 到站后的建造/采集/占领结算仍由蓝图（或未来的结算器）按 Type 分支处理。
USTRUCT(BlueprintType)
struct FHexMission
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mission")
	EHexMissionType Type = EHexMissionType::Idle; // 默认=Idle（原地待命，无明确目标）。用任务类型本身区分"有没有目标"，不另立 active 标记。

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mission")
	AHexEntity* TargetEntity = nullptr; // 攻击/采集/占领/建造指向的实体（纯 MoveTo 可为空）
	// ⚠ 以上这个裸字段是**输入面**（蓝图/AI 下单时填一次，SetMission 立刻转成下面两项），
	//   **内部不要再读它**：Actor 被销毁后它是悬空指针（实测：关池局读到已释放内存里残留的旧值，
	//   看起来"目标还活着"）。要读目标请用 GetLiveTargetEntity()。

	// 目标实体的**安全引用**：SetMission 时从 TargetEntity 抄一次，之后只读（别手填）。
	// 为什么要"弱引用 + 本世 GUID"两条（缺一都漏，两种失效实测都踩过）：
	//   ① TWeakObjectPtr 挡"Actor 被 Destroy"（引擎置空）—— 关池局走这条路；
	//   ② GUID 挡"Actor 被池复用给别人"（指针仍有效、对象还活着）—— 开池局走这条路。
	//   两条合起来：**入池 ≡ Destroy**（谁拿着旧引用都解析不到人）。
	// GUID 用**已有的** AHexEntity::Runtime.EntityID（复用那一刻换新，见 ResetForReuse），不另立新身份。
	TWeakObjectPtr<AHexEntity> TargetRef;
	UPROPERTY(BlueprintReadOnly, Category = "Mission")
	FGuid TargetEntityGuid;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mission")
	FHexCoord TargetCoord;             // 落点坐标（Construct 可能为空格；Gather/Capture 取实体所在格与 TargetEntity 同义）

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mission")
	EBuildingType BuildType = EBuildingType::None; // 建造什么建筑类型（仅 Construct 用；取建造系统 EBuildingType 枚举）

	// 军队行军/战斗策略（**一个值**，不是散落的枚举）：见 FHexArmyPolicy。
	// 为什么放这里：随命令走 → 进指令谱（回放能注入 ✓）、任务重置/池化复用时自动清零 ✓。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mission")
	FHexArmyPolicy Policy;

	// 目标实体 —— **只当它仍是"当初那条命"时才返回**（入池复用后返回 nullptr，与"已销毁"同一结果）。
	// ★契约：所有"读任务目标"的地方都必须走这里，**不要直接碰 TargetEntity 字段**。
	//   理由：入池复用让同一个 Actor 变成"下一条命"（指针有效、IsOnBoard 也为真），直接读字段就会把
	//   "复用出来的另一个人"当成目标 —— 落点、开火对象、进城/占领对象全跟着漂。
	AHexEntity* GetLiveTargetEntity() const
	{
		// 三条缺一不可（前两条各挡一种"已经不算目标了"，第三条挡"Actor 换了一条命"）：
		//   ① 弱引用为空 ⇒ Destroy/pending-kill（关池局走这条）；
		//   ② 不在场 ⇒ 已死、尸体还没被复用（开池局走这条：GUID 还没变，只靠 GUID 会骗过判定）；
		//   ③ GUID 不同 ⇒ 复用给别人了（开池局走这条）。
		AHexEntity* T = TargetRef.Get();
		return (T && T->IsOnBoard() && T->Runtime.EntityID == TargetEntityGuid) ? T : nullptr;
	}

	// 是否与另一条任务"实质相同"。
	// 用途：玩家命令书判费——重下一条和当前完全一样的命令是空操作，不该再收费。
	// 判据只看"玩家表达了什么"，不看派生出来的东西：
	//   - 有实体目标时【只比实体指针】，忽略 TargetCoord —— 实体任务的目标格是从实体身上解析出来的
	//     （见 SetMission 里"目标格必须解析后再记"那段），拿原始字段参与比较只会引入假差异；
	//   - 无实体目标（纯移动 / 建造）时才比 TargetCoord。
	// 刻意【不把路线 Waypoints 纳入判据】：重下同一条命令时部队已经挪过位置，重算出来的路线必然不同，
	// 一旦比它，"空操作"就永远判不出来，等于白改。
	bool IsSameAs(const FHexMission& Other) const
	{
		if (Type != Other.Type || BuildType != Other.BuildType)
		{
			return false; // 任务种类或要造的东西变了 → 新指令
		}
		if (TargetEntity != Other.TargetEntity)
		{
			return false; // 换了目标实体（含"从无到有/从有到无"）→ 新指令
		}
		// 双方都无实体目标时才需要比坐标；"一方有实体一方没有"已在上一行判掉。
		if (TargetEntity == nullptr && !(TargetCoord == Other.TargetCoord))
		{
			return false; // 纯移动/建造：换地方了 → 新指令
		}
		return true;
	}
};

// 行为谱（棋谱）的数据类型定义见 HexAction.h（EHexActionType / FHexAction）。
// 类内只保留士兵自己那本"表现队列" ActionLog，供表现层消费。

UCLASS(Blueprintable)
class AHexSoldier : public AHexGarrisonEntity
{
	GENERATED_BODY()

public:
	AHexSoldier();

protected:
    virtual void BeginPlay() override;

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    /**
     * 离场（含被回收进池）时退订回合事件 —— 与 ResetForReuse 的重新订阅成对。
     * 为什么必须做：池复用不会重跑 BeginPlay，于是 BeginPlay 里 AddDynamic 的**排位**会被带进下一世；
     * 而小回合就是按委托排位派发的 ⇒ "从池里出来"与"新建"不再等价（实测：池取法 LIFO→FIFO 即 T8/S2 起分叉）。
     * 退订 + 重新订阅后，复用者的排位永远等于"本次激活"的顺序，与新建语义一致。
     */
    virtual void OnReleased() override;
public:
    virtual void Tick(float DeltaTime) override;

    // ========== 基础属性 ==========
    // 注意：坐标唯一真相是基类 AHexEntity 的 CachedHexCoord（用 GetHexCoord() 读、
    //       SetCachedHexCoord() 写）；血量唯一真相是基类 Runtime.Health/MaxHealth
    //       （血条统一绑基类 GetHealthPercent()）。士兵不再自存 GridCoord / HP。

    /** 移动速度（世界单位/秒，视觉上沿折线匀速滑行，越大越快） */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Soldier")
    float MoveSpeed = 400.0f;

    /**
     * 每大回合的移动值总额（点数）。★ 大回合开始时【一次性发满】，本回合内不再注入。
     * 用不完就作废（下回合重新发满），不跨回合累积 —— 对标三国志14：机动是"本旬的额度"。
     * ExecuteMove 沿规划路径逐格推进，每进入一格扣 AHexGridManager::GetEdgeCost(当前格→该格)
     * （= 地形代价 + 坡度加价，与 A* 同源）。
     *
     * 为什么不再是"按小回合逐次发放"（曾经实现）：那样"没移动的小回合"等于在存钱 ——
     * 部队打仗期间寸步不动，额度却一路累积，仗一打完一次性放出来（实测攒到 8.0、一步走 7 格）。
     * 现在拆成两件各管各的事：总额管"这回合最多走多远"，MaxTilesPerSubTurn 管"一步最多走几格"。
     */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Soldier", meta = (ClampMin = "0"))
    float MovePointsPerTurn = 8.0f;

    /**
     * 每小回合最多前进几格（"移动速度"上限）—— 这是"不能一步把整回合额度花光"的闸门。
     * 例：MovePointsPerTurn=8、本值=2 → 一步最多 2 格，走完 8 格要 4 个小回合。
     * 调大 = 部队更"猛"（一步位移更大）；调小 = 走得更匀更慢。
     */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Soldier", meta = (ClampMin = "1"))
    int32 MaxTilesPerSubTurn = 2;

    /** 当前可用移动值（大回合开始时发满 MovePointsPerTurn，逐格移动扣减；本回合结束作废）。只读，供 UI 显示。 */
    UPROPERTY(BlueprintReadOnly, Category = "Soldier")
    float MovePointsRemaining = 0.f;

    /** 自身行为状态机：待命/移动中/攻击中/死亡。替代原 bIsMoving，统一防重入与驱动表现。 */
    UPROPERTY(BlueprintReadOnly, Category = "Soldier")
    EHexSoldierState State = EHexSoldierState::Idle;

    // ========== 移动接口（蓝图调用）==========

    /**
     * 沿规划路径前进：按当前可用移动值逐格扣代价推进，走不动就停。
     * 规划路径已空、或移动值不足以进下一格时直接返回（不移动）。需由编排层每小回合调用一次。
     *
     * ⚠️ 逻辑/表现分离：本函数只做「逻辑结算」（瞬间、原子化、不跟时间轴）——
     *   把格子占用一次性提交到终点、沿途涂色（涂色即归属/兵站线本体）；
     *   随后把这段路径写进行为谱（棋谱），由表现层按自己的节奏消费并滑行。
     *   本函数返回后，任何 GetHexCoord() / 占用查询读到的都是终点状态。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void ExecuteMove();

    /** 读取尚未走完的规划路径（蓝图可用来判断"还有没走完的路"或做路径可视化） */
    UFUNCTION(BlueprintPure, Category = "Soldier|Move")
    TArray<FHexCoord> GetRemainingPath() const { return PlannedPath; }

    /** 朝某个格子方向瞬间转身（纯表现，只改 Actor 旋转，不参任何判定；用于贴脸后面向敌人等非移动场景） */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void FaceTo(const FHexCoord& Target);

    /** 已下达任务的路线（纯中转点，committed）。规划期不写它：SetMission 把 preWaypoint 整组下沉进来，ExecuteMove 逐点消费清空。 */
    // ★契约：只装纯中转点，绝不含执行位置（执行位置永远是 GetStandGoal 的 Goal）；
    //   不变式：Waypoints 非空时 PlannedPath 依次穿过各点、末段抵达 Goal。蓝图改路线走 AddPathPoint(写 preWaypoint)。
    UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Soldier|Move")
    TArray<FHexCoord> Waypoints;

    /**
     * 规划草稿（draft）路点：用户点击地图、正在"画路线"时暂存的中转点。
     * 与已下发的 Waypoints 解耦：AddPathPoint 写入它并同步刷新预览路径 PlannedPath；
     * SetMission 时整组下沉进 Waypoints 成为当前任务路线，随后清空，下次点击军队重新规划又从空累积。
     * 这样规划草稿不会污染已进行中的任务路线，也保证"重新规划"从干净状态开始。
     */
    // 阶段 2-C2：运行期只读（设计期仍可填）。蓝图规划请走 AddPathPoint / UndoLastWaypoint / ClearPlanning。
    UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Soldier|Move")
    TArray<FHexCoord> preWaypoint;

    /**
     * 计算"最后一个草稿中转点 → 目标点"的寻路结果，供蓝图在重规划 / 追加中转点时拼装路线。
     * 起点取 preWaypoint 最后一点（即最后一个草稿中转点）；若 preWaypoint 为空（尚未规划），回退到当前所在格。
     * 直接复用 HexMapSubsystem::FindPath，返回"目标格序列、不含起点"（与 preWaypoint/AddPathPoint 约定一致）。
     * 仅查询、不修改任何状态——蓝图拿到结果后配合 AddPathPoint 写入 preWaypoint（或自行累积）。
     * 注意：本函数只规划"到某中转点"的腿，不补末段到执行位置 Goal；末段由 RerouteToGoal 负责。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    TArray<FHexCoord> FindPathFromLastWaypoint(const FHexCoord& Target) const;

    /**
     * 追加一个"纯中转点"（它在序列中的位置只是插入顺序，不再决定"执行位置"角色）：
     * 从当前规划草稿末尾寻路到 Target，把该段 cell-by-cell 路径续接到
     * PlannedPath（预览用，ExecuteMove 每小回合消费），并把 Target 追加进 preWaypoint（规划草稿）。
     * 一次调用同时更新两处，保证"预览视图(PlannedPath)"与"草稿视图(preWaypoint)"始终一致——
     * 这正是之前"点一下就没了"的根因：那时把零散状态塞在局部变量里，函数返回即销毁。
     * 起点与 FindPathFromLastWaypoint 一致：preWaypoint 末点（无则当前格）。
     * ★ 本函数只加"中转点"，绝不写入执行位置；执行位置永远是 GetStandGoal() 的 Goal，
     *   由 RerouteToGoal 在末段补上（想直接规划到执行位置也调它）。
     * 需处于待命态（移动中/攻击中/死亡拒绝追加）。只登记不立即移动；确认行军后由 ExecuteMove 执行。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void AddPathPoint(const FHexCoord& Target);

    /**
     * 回退一个中转点（撤销最后一次 AddPathPoint / 已下达任务里最后一次追加的中转），两阶段都支持：
     *   - 规划草稿阶段（preWaypoint 非空）：弹出最后一个草稿中转点，并从当前所在格起按剩余草稿整体重算预览路径 PlannedPath；
     *   - 已下达任务阶段（Waypoints 非空）：弹出最后一个进行中中转点，并 RerouteToGoal() 重算到执行位置 Goal。
     * 两者皆空则无操作（无路可退）。死亡单位拒绝。
     * 重算采用与 AddPathPoint / RerouteToGoal 同款 all-or-nothing：任一段无路则放弃整次重建、保留原路线。
     * 蓝图想"撤掉刚才点的一个中转点"时调用，调用后自行重新读取 GetRemainingPath() 重绘路径即可。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void UndoLastWaypoint();

    /**
     * 重路由（也能从零规划）到"执行位置"：当规划路径前方出现阻挡（敌方/友方单位占据某格，或地形被改不可走）时——即使当前 PlannedPath 为空，也会从当前格直接规划到 Goal；
     * 重新寻路并就地修改 PlannedPath、绕开阻挡——终点固定为 GetStandGoal() 的 Goal（执行位置，
     * 唯一目的地真相），中途依次穿过 Waypoints 各纯中转点。从当前真实所在格(GetHexCoord())出发，
     * 按剩余 Waypoints 顺序逐段用 FindPath 重算（FindPath 对中间格自动跳过被单位/障碍占用的格，
     * 故天然绕开"有人阻挡"），最后一段补到 Goal；全部段成功才整体替换 PlannedPath，
     * 任一段被完全封死则放弃本次重路由、保留原路径，避免半截路径致兵卡死。
     * 蓝图可在 OnTacticalStepEvent 里、每小回合 ExecuteMove 之前（或检测到阻挡时）调用。
     * 死亡单位拒绝（防重入）。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void RerouteToGoal();

    /** 清空规划：同时清空 PlannedPath 与 Waypoints。用于取消行军规划/重新规划时调用（避免残留） */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void ClearPath();

    /**
     * 清空规划草稿与预览路径（保留已下达的任务路线 Waypoints 与 CurrentMission）。
     * 下次点击军队"重新规划路线"时调用：清掉上一次未提交的草稿，从空 preWaypoint 重新累积。
     * 若连已下达的任务也要撤掉，用 AbortMission()。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void ClearPlanning();

    /**
     * 占用登记与经过格事件均在「逻辑结算」阶段（ExecuteMove 内、瞬间）一次性完成：
     * 调 HexMapSubsystem::UpdateEntityCell 把占用迁到终点并回填 CachedHexCoord，
     * 视觉滑行（AdvanceMoveVisual）只动眼睛，不碰逻辑。
     */

    // ========== 回合相关 ==========

    /** 新回合开始时调用（重置移动力等）。签名匹配 OnTurnAdvanced(int32)，可接收回合号。
     *  士兵 BeginPlay 会自动订阅 UTurnSubsystem::OnTurnAdvanced，无需手动绑。 */
    // 保留 UFUNCTION（BeginPlay 用 AddDynamic 动态绑定，动态委托必须是 UFUNCTION），
    // 但去掉 BlueprintCallable：蓝图不调它（全资产符号扫描 0 命中），暴露面无谓敞着。
    UFUNCTION()
    void OnNewTurn(int32 NewTurn);

    /** 从对象池取出复用时重置为干净状态：清任务/路径/动画/血量/阵营色等。基类重设 Info+Presence，此处清士兵特字段。 */
    virtual void ResetForReuse(const FHexEntityInfo& InInfo) override;

    /** 死亡/回收时交还对象池（不再 Destroy，改为停用入池由 HexMapSubsystem 管理）。 */
    // 只有 C++ 调用（MarkLeftBoard / CompleteMove / PendingDespawn 等），蓝图 0 命中 → 不暴露给蓝图。
    UFUNCTION()
    void ReleaseToPool();

    /**
     * 【逻辑侧离场】立刻摘登记表 + 清占格 —— 逻辑上单位已经不在场了
     * （不再占地、不再被选中/寻路/推演看到），但【不隐藏、不入池、不销毁】：
     * Actor 还要把最后一段表现演完（如走进城池）。
     * 表现层在棋谱播空后自动调 ReleaseToPool() 真正回收；调用时若已无戏可演则立刻回收。
     * 用于"逻辑上一瞬间完成、表现上还要走一段"的场景（进城并入等）。
     * 与死亡的区别：死亡走 HandleDefeated（要播死亡动画），这里只是"从棋盘上撤走"。
     */
    // 只有 C++ 调用（ArmySubsystem::ResolveEnterCity），蓝图 0 命中 → 不暴露给蓝图。
    UFUNCTION()
    void PendingDespawn();

    /** 【已收编进单一状态】"逻辑上是否已离场（摘了登记表，但还在演最后的戏）"现在是基类的
     *  AHexEntity::Presence == EHexPresence::Leaving。逻辑入口一律问 IsOnBoard()，不再各自读开关。 */

    /** 尸体是否还在"演最后一段"：已入池，但为了让死亡动画播完暂时保持可见。
     *  清它的地方：OnDeathAnimFinished（演完）/ CancelPendingDeath（中途复用）；VerifyPool 为它放宽"池中必须隐藏"这一条。 */
    // ★契约：别再"优化"掉它。换宿主（一次性尸体 Actor）试过、已整轮回退 —— 每次阵亡多 1 次 Actor 分配。
    //   技术原因：mesh 挂在本 Actor 名下 → 引擎可见性判定看宿主是否隐藏 → 本 Actor 必须等它演完。一个 bool 换零分配。
    //   （完整决策记录 → AI_GUIDELINES/contracts/Army.contract.md）
    UPROPERTY(BlueprintReadOnly, Category = "Soldier|Pool")
    bool bCorpsePerforming = false;

    /**
     * 【收尾 · 2026-09-20 收口】最后一幕演完：清掉"尸体还在演"标记 + 隐藏 Actor。
     * 两个入口都必须走这里：
     *   · AHexSoldier::CompleteMove                  —— 走到头（含进城并入后回收）那条；
     *   · UTroopVisualComponent::OnDeathAnimFinished —— 死亡动画播完那条。
     * 它们是**同一条规则**（"这个 Actor 的最后一幕结束了 → 收尾"），而 UHexMapSubsystem::VerifyPool
     * 正靠这条规则的结果检查"池中单位必须隐藏"（它给 bCorpsePerforming 放行）。
     * 以前两处各抄两行：改一处会静默漏掉另一处 —— 收成一个函数后，改规则只改这里。
     * （CancelPendingDeath 刻意不走本函数：它只清标记、**不隐藏**，因为复用者马上要重新显示。）
     */
    void FinishPresentationAndHide();

    /** 小回合（战术步）开始时调用：重置本小回合攻击机会 → 目标失效校验 → RunMissionStep（编排）。
     *  【2026-09-20】编排（重路由 / 就绪分支 / 到站执行 / 赶路 / 遇敌处置 / 撤退）已从蓝图收回 C++。
     *  签名匹配 OnSubTurn(int32)，BeginPlay 自动订阅 UTurnSubsystem::OnSubTurn。 */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Turn")
    void OnTacticalStep(int32 SubTurnIndex);

    /** 【2026-09-20 已退休 · 不再被调用】本钩子以前承担"每小回合编排"，现已整条搬进
     *  AHexSoldier::RunMissionStep（见定义处的顺序说明）。
     *  保留声明只是为了 BP_Army 里那份旧节点仍能编译 —— 它现在**是死代码**，请在编辑器里删掉；
     *  删除后全资产扫描应为 0 命中，那时连本声明一起删（与 2026-09-18 删 5 个空钩子同款做法）。 */
    UFUNCTION(BlueprintImplementableEvent, Category = "Soldier|Turn")
    void OnTacticalStepEvent(int32 SubTurnIndex);

    // ========== 兵力 ==========
    // Troops / MaxTroops / IsDead / GetTroopsPercent 已上移到中间基类 AHexGarrisonEntity
    // （士兵与城池共用，建筑不继承故不白带此字段）。本类只保留士兵特有的战斗覆写。

    // ========== 战斗相关 ==========

    /**
     * 受到伤害：军队以"兵力"为生命，不扣 HP——直接扣 Troops（兵力）。
     * 扣到 0 即全军覆没，走 HandleDefeated() 置死亡。Attacker 用于取阵营等表现用途。
     * 注意：传进来的 Damage 在这里语义是"损失的兵力数"（由 ArmySubsystem::ResolveCombat
     * 按攻击方总攻击力折算）。基类扣 Runtime.Health 的逻辑被本覆写绕过（军队不用血条）。
     */
    virtual void TakeDamageAmount(float Damage, AHexEntity* Attacker = nullptr) override;

    /** 被击败处理：士兵 = 置死亡（逻辑离场 + 还池 + 死亡演出） */
    virtual void HandleDefeated(AHexEntity* Attacker) override;

    /** 断粮等非战斗减员的视觉处理：转发给 TroopVisual 静默移除对应小兵 mesh（解耦：不依赖通用刷新销毁）。 */
    virtual void OnTroopsSilentlyLost(int32 LostCount) override;

    /**
     * 是否死亡（兵力 <= 0）。军队没有"血量"概念，兵力即生命，归零即灭。
     * 覆盖基类 IsDefeated()（=Runtime.Health<=0），统一以兵力为准；
     * ResolveCombat 的死者判定也据此生效。IsDead()（按 Troops）继承自 AHexGarrisonEntity。
     */
    virtual bool IsDefeated() const override { return Troops <= 0; }

    // ========== 攻击相关（配置 + 查询 + 目标）==========

    /** 攻击射程（格数，基于六边形距离）。近战=1（相邻），远程以后设 >1；IsInAttackRange 据此判断 */
    UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Soldier|Combat")
    int32 AttackRange = 1;

    /**
     * 单兵基础攻击力（每次攻击的基准输出，浮点，默认 0.5）。
     * 实际总攻击力 = GetAttackPower() = 单兵基础 × 兵力，即"攻击力与军队人数挂钩"：
     * 带兵越多，单次攻击造成的兵力杀伤越大。交给 ArmySubsystem::ResolveCombat 作结算输入。
     * 例：基础 0.5、带兵 100 → 总攻击力 50（一次攻击削对方约 50 兵力），战斗更耐打、渐进消耗。
     */
    UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Soldier|Combat")
    float AttackPower = 200.f;

    /**
     * 防御力（减伤值）：所有战斗通用。攻防差值结算时从对方攻击力里扣除，让战斗有攻有守。
     * 0 = 无防御（默认小兵裸奔），城防/精兵可配更高。
     */
    UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Soldier|Combat")
    float Defense = 0.f;

    /**
     * 破城攻击力（专削城防耐久 Health）：攻城时用于打城防条，区别于 AttackPower（削守军兵力）。
     * 默认与单兵攻击等同，配大一点可更快破墙。
     */
    UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Soldier|Combat")
    float BreakPower = 150.f;

    /** 总攻击力 = AttackPower·Troops/(Troops+2000)，断粮时 × StarveAttackMultiplier。结算器一律用它，别直接读 AttackPower。 */
    // ★契约：断粮降攻用实时 IsStarving()，兵员流失走大回合 —— 两条粒度不同是有意的，别统一。
    //   （为什么这么设计 → AI_GUIDELINES/contracts/Army.contract.md「断粮」一节）
    float GetAttackPower() const
    {
        constexpr float SoftCap = 2000.f;
        const float T = FMath::Max(1.f, static_cast<float>(Troops));
        const float Base = AttackPower * T / (T + SoftCap);
        return Base * (IsStarving() ? FMath::Clamp(StarveAttackMultiplier, 0.f, 1.f) : 1.f);
    }

    /** 总破城攻击力（削城防）：同样软上限曲线 */
    // [2026-09-20 收窄蓝图面] 蓝图 0 命中（ArmySubsystem 攻城结算调用）→ 非蓝图接口
    float GetBreakPower() const
    {
        constexpr float SoftCap = 2000.f;
        const float T = FMath::Max(1.f, static_cast<float>(Troops));
        return BreakPower * T / (T + SoftCap);
    }

    /** 总防御力（减伤）：目前直接取 Defense（如以后想挂兵力系数在此乘） */
    // [2026-09-20 收窄蓝图面] 蓝图 0 命中（ArmySubsystem 结算调用）→ 非蓝图接口
    float GetDefense() const { return Defense; }

    /**
     * 当前任务（唯一目标真相）：每兵自持，描述"最终要去哪、到站干嘛"。
     * 取代原单薄的 AttackTarget（只覆盖攻击一种语义）。蓝图读取 CurrentMission.Type
     * 决定到站行为；仅逻辑引用 TargetEntity，不持有所有权。
     */
    // 阶段 2-C2：运行期只读。改任务请走 SetMission / ClearMission / AbortMission（唯一收口，含扣书与路线下沉）。
    UPROPERTY(BlueprintReadOnly, Category = "Soldier|Mission")
    FHexMission CurrentMission;

    // 玩家命令书：记录本兵「上次扣书的回合号」（仅玩家阵营使用，敌方忽略）。
    // 同回合内反复改/撤/重下该兵的指令都免费（每兵每回合至多扣 1 本）；
    // 跨回合【命令内容确实变了】才算新指令、再扣 1 本——重下一条和当前完全相同的命令
    // 是空操作（玩家只是确认 / 让它重算路径），不收费。判据见 FHexMission::IsSameAs。
    // 出兵(IssueUnit)本身免费，扣书发生在下达 mission。
    int32 LastMissionTurn = INDEX_NONE;

    /** 设定任务（点目标/下达指令时调用）。清空任务用 ClearMission */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Mission")
    void SetMission(const FHexMission& InMission);

    /**
     * 回放入口：只收"事实"（任务类型 / 目标坐标 / 建筑类型 / 策略），目标实体按规则 + 目标坐标在内部反查。
     * 为什么不直接复用 SetMission：它收 FHexMission，里面的 TargetEntity 是对象指针，跨进程无法重建。
     */
    UFUNCTION()
    void ReplayOrder(EHexMissionType Type, const FHexCoord& TargetCoord, EBuildingType BuildType,
                     const FHexArmyPolicy& Policy);

    /** 清除任务（到站完成 / 取消时调用，重置回默认 Idle 待命） */
    // 只有 C++ 调用（ArmySubsystem 结算 / HexCity::CaptureCity），蓝图 0 命中 → 不暴露给蓝图。
    UFUNCTION()
    void ClearMission();

    /** 撤令：停滑行 + 清 PlannedPath/Waypoints + 任务复位 Idle（= StopMoving + ClearPath + ClearMission 一次做完）。
     *  为什么必须一次做完：只清任务会残留路径（兵还继续走），只清路径会残留任务（下回合又被规划）。死亡单位拒绝。 */
    // 只有 C++ 调用（HexCommandPlayerSubsystem 注入撤令 / 单位自撤），蓝图 0 命中 → 不暴露给蓝图。
    UFUNCTION()
    void AbortMission();

	/** 任务目标还合法吗（纯查询，不改状态；OnTacticalStep 每小回合入口调用）：Idle/MoveTo 恒 Valid；
	 *  目标已销毁 → Gone；阵营不符预期 → FactionConflicts（Attack/Capture 预期敌对，EnterCity/Construct 预期友方）。 */
	// [2026-09-20 收窄蓝图面] 蓝图 0 命中（OnTacticalStep 内部调用）→ 非蓝图接口
	EMissionTargetState ValidateMissionTarget() const;

    /** 是否已到"任务执行位置"：纯位置判定（站上 Goal 即 true；Idle 恒 true）。Goal 由 GetStandGoal 求，是唯一目的地真相。 */
    // ★契约：三者各管一段，别互相替代 —— 到没到位置 = 本函数；该不该行动 = GetActReadiness()；
    //   还在不在赶路 = GetRemainingPath().Num()>0（不是 Waypoints，它只装手写中转点，直线时恒空）。
    UFUNCTION(BlueprintPure, Category = "Soldier|Mission")
    bool IsAtMissionDestination() const;

    /** 求本小回合该走到哪个格（纯查询）：统一委托 ArmySubsystem::ResolveMoveDestination，按 mission 类型裁决。
     *  MoveTo→TargetCoord；Attack→敌格射程内最近空位；Capture→敌占结构邻格；Construct→落点（应空）。
     *  返回 false = 无可达目的地（无 mission / 落点被占且不许就位 / 四周不可站）——调用方应中止中转，别硬走。 */
    //   IsAtMissionDestination 的 Construct/Capture 分支同源调用本函数 ⇒ "中转终点"与"到站判定"必然一致。
    // [2026-09-20 收窄蓝图面] 蓝图 0 命中（RebuildPathThrough / IsAtMissionDestination 内部调用）→ 非蓝图接口
    bool GetStandGoal(FHexCoord& OutGoal) const;

	/** 本小回合"该干嘛"的唯一判据：Ready=可执行任务 / Moving=还在赶路 / OutOfRange=已就位但目标跑出射程 /
	 *  NoPath=路走完却没到执行位置 / NoMission=无任务。取代"单 bool 把多种状态压成 false"的糊涂账。 */
	// 蓝图范式：Ready→DoAction；Moving→ExecuteMove；OutOfRange/NoPath→RerouteToGoal 后 ExecuteMove；NoMission→不动。
    UFUNCTION(BlueprintPure, Category = "Soldier|Mission")
    EHexActReadiness GetActReadiness() const;



    /** 任务落点坐标：有 TargetEntity 取其实体所在格，否则取 TargetCoord。ArmySubsystem 就位/结算与任务行 hash 使用 */
    // [2026-09-20 收窄蓝图面] 蓝图 0 命中 → 非蓝图接口
    FHexCoord GetMissionDestinationCoord() const
    {
        // 走 GetLiveTargetEntity：目标已被池复用成别人时，视同没有实体目标（回落 TargetCoord）——
        // 否则落点会漂到"新住户"身上（2026-09-22 池对照就是这么暴露出来的）。
        if (AHexEntity* Live = CurrentMission.GetLiveTargetEntity()) return Live->GetHexCoord();
        return CurrentMission.TargetCoord;
    }

    /** 本小回合是否已攻击过：攻击后置 true、OnTacticalStep 重置；用于限制每小回合仅一次攻击（替代独立行动点） */
    UPROPERTY(BlueprintReadOnly, Category = "Soldier|Combat")
    bool bHasAttackedThisStep = false;

    /** 目标是否在射程内：HexDistance(自身, Target) <= AttackRange。射程外返回 false（远程单位天然支持） */
    // [2026-09-20 收窄蓝图面] 蓝图 0 命中（ArmySubsystem 结算 + 内部就绪判定）→ 非蓝图接口
    bool IsInAttackRange(AHexEntity* Target) const;

    /** 兵种类型 → 具体兵种类：查 Config/GameConfig.ini 的 [SoldierTypes] 段（键 = 枚举短名，值 = 类路径）。
     *  表里没有该兵种（或路径载入失败）→ 返回 nullptr，**由调用方决定兜底**，本函数不替你猜默认类。 */
    static TSubclassOf<AHexSoldier> ClassOfType(EHexSoldierType Type);

    /** 全部"可出兵种"：遍历 EHexSoldierType，只留配置表里真能查到类的。
     *  UI 用它生成兵种按钮 —— 加兵种只在枚举 + ini 各加一行，界面自动多一个按钮，不用改蓝图。
     *  自动跳过没配类的兵种，否则 UI 会出现"点了没反应"的死按钮。 */
    UFUNCTION(BlueprintPure, Category = "Soldier|Type")
    static TArray<EHexSoldierType> GetRecruitableTypes();

    /** 取某兵种的展示信息（读类默认对象 CDO，不 spawn 实例）。返回 false = 该兵种在配置表里没有类。
     *  UI 拿它填按钮上的"攻/防/射程/带兵数"。 */
    UFUNCTION(BlueprintPure, Category = "Soldier|Type")
    static bool GetTypeInfo(EHexSoldierType Type, FArmyTypeInfo& OutInfo);

    // 【2026-09-18】此处曾有一个 FindEngageTargetInRange() 便利函数（"我该打谁"），
    // 它只是转发 HexMapSubsystem 上的同名包装，而后者也只是筛选+取首 —— 两层包装都已删除。
    // 要"当前可交战目标"：调 HexMapSubsystem::FindHostileSoldiersInRange(自己所在格, 自己阵营, AttackRange)，
    // 取 [0]（已按距离升序、已排除已被击败者）。蓝图里那份"临时攻击目标"变量按同样做法改成每拍现算。

    /**
     * 播放攻击表现（纯表现，不扣血）：置 Attacking → 触发 OnAttack(Target) 蓝图事件 → 回 Idle。
     * 仅待命状态可发起（防重入），且每小回合只演一次。
     * ★契约：伤害结算由**调用方**显式调 ArmySubsystem::ResolveCombat（打兵）/ ResolveSiege（攻城）——
     *   见 EngageHostileInRange 与 MissionRule_Capture::Execute。OnAttack 蓝图事件**只做表现**：
     *   它以前也在那里结算，2026-09-20 已断开 —— 两处并存时一次攻击会结算两遍。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Combat")
    void ExecuteAttack(AHexEntity* Target);

    /** 攻击表现事件：ExecuteAttack 触发，供蓝图播攻击动画/特效（纯表现，不参判定） */
    UFUNCTION(BlueprintImplementableEvent, Category = "Soldier|Combat")
    void OnAttack(AHexEntity* Target);

    /**
     * 到站开火：打**本任务记的目标**（迎敌/占领等交互对象）。目标可能已经移动 ⇒ 用实体指针现取。
     * 由 MissionRule_<类型>::Execute 调用（规则的"到站执行"那一问）。
     * 伤害数学不在这里（归 ArmySubsystem::ResolveCombat），本函数只负责"打谁 + 什么时候打"。
     */
    bool AttackMissionTarget();

    /**
     * 行军遇敌处置（orderMode == Engage）：对"射程内最近的敌兵"打一下；射程内没有敌兵返回 false。
     * 打谁**每拍现算**（HexMapSubsystem::FindHostileSoldiersInRange 取首个，已按距离升序、已排除被击败者）
     * ——"遇敌"是当场遭遇，所以这里不读任务目标。由 RunMissionStep ⑤ 调用。
     * ★契约：与 AttackMissionTarget 是**两个判据**，别合并（合并过的后果见 MissionRule_Attack.cpp 注释）。
     */
    bool EngageHostileInRange();

    // ========== AI 策略（作战姿态）==========
    // 单位在战斗中的宏观倾向：死战不撤 / 劣势撤往最近己城。
    // 敌方 AI 与蓝图在 OnTacticalStepEvent 里读这些字段决定"是否撤、撤哪"。

    // 【2026-09-18 属性已删除】作战姿态并入 FHexMission::Policy.OnWeak（见 FHexArmyPolicy）。
    // 蓝图里直读/直写本属性的节点会失效 —— 这是**有意的**：留一个没人读的死属性 = 静默失败。
    //   写 → 改调 SetCombatStance()；读 → 改调 GetCombatStance()。
    // 不变量：策略**只有一个存放处**（当前命令的策略），没有第二份可以走偏。

    // 【2026-09-17 迁移实验已回退】下面 4 行是当时"迁进 FHexMission"留下的说明，保留作记录：
    // 本字段原是 AHexSoldier 上的 UPROPERTY，
    // 现在随命令一起存在 CurrentMission 里 —— 理由：**回放拿不到散落在单位/蓝图上的状态**。
    // 指令谱按"命令参数"落盘，只有放进 FHexMission 才能被记录、被回放注入。
    // ⚠ 蓝图里原来直写本字段的节点（UMG_March 的 "Set CombatStance"）会失效 ——
    //   请改用下面的 SetCombatStance()，或在下单时把值填进 mission 里一次性 SetMission。

    /**
     * ★策略的唯一写口，也是**唯一记录点**：整套策略一次性写进当前命令，并记进指令谱。
     * 为什么收成一个口：策略是一个值（FHexArmyPolicy），维度会生长；每维各写一处 = 每维各有一个
     *   "忘了记进谱"的机会（姿态就这么丢过一次，2026-09-21 查出）。收成一个口后，加一维只是加一个字段。
     * ⚠ 必须在 SetMission 之后调用（SetMission 会用新 mission 整体覆盖）。
     */
    UFUNCTION()
    void ApplyPolicy(const FHexArmyPolicy& NewPolicy);

    /** 设置作战姿态（ApplyPolicy 的薄封装）。C++ 侧敌方 AI 行动、蓝图侧 UI 都走这里。 */
    UFUNCTION(BlueprintCallable, Category = "Soldier|AI")
    void SetCombatStance(EHexCombatStance NewStance);

    /** 读当前命令的作战姿态（旧字段 Getter 的替代）。蓝图读值请改调本函数。 */
    UFUNCTION(BlueprintPure, Category = "Soldier|AI")
    EHexCombatStance GetCombatStance() const { return CurrentMission.Policy.OnWeak; }

    /** 写当前命令的遇敌处置（绕开 / 迎敌）。ApplyPolicy 的薄封装：⚠ 必须在 SetMission 之后写。 */
    UFUNCTION(BlueprintCallable, Category = "Soldier|AI")
    void SetOrderMode(EHexOrderMode NewMode);

    /**
     * 【占领 · 2026-09-22】占领**脚下的区域**（"我要占这块区域"是**输入** ⇒ 进指令谱）。
     * 判据（任一不满足 = 拒绝 + **不进谱**）：RegionId 有效、且**我正站在该区域内**（占领只能实地占，不能隔着半张地图宣布）。
     * 效果：区域内**除别阵营设施脚下**的格全部改归我方 —— 只走已有归属写口 SetTileFaction，**不动区域划分本身**。
     * 分界线：区域是"要抢的单元"（这条令），城池是另一条路（破城易主整区换色）—— 两条都只改 OwnerFaction。
     * 蓝图侧（UI 加个"占领"按钮）也调这里：写谱的唯一记录点就在本收口里，别处不得自己记。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Region")
    void OccupyRegion(int32 RegionId);

    /** 读当前命令的遇敌处置。蓝图读值请改调本函数（替代自己那份 orderMode 变量）。 */
    UFUNCTION(BlueprintPure, Category = "Soldier|AI")
    EHexOrderMode GetOrderMode() const { return CurrentMission.Policy.Engage; }

    /** 撤退阈值：姿态为 Retreat 且兵力低于此比例（占最大兵力）时触发撤退。可调，默认 0.3。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soldier|AI", meta = (ClampMin = "0.05", ClampMax = "1.0"))
    float RetreatTroopRatio = 0.3f;

    /**
     * 是否应撤退（纯查询）：CombatStance==Retreat 且兵力比例 < RetreatTroopRatio 时返回 true。
     * 供蓝图/敌方 AI 在 OnTacticalStepEvent 里一行判断："若 ShouldRetreat() 则撤"。
     */
    UFUNCTION(BlueprintPure, Category = "Soldier|AI")
    bool ShouldRetreat() const;

    /**
     * 求撤退目标城：返回本兵阵营(Info.OwnerFaction)离当前格最近、且仍属该阵营的城池；
     * 无己城可退时返回 nullptr。内部委托 ArmySubsystem::FindNearestOwnCity。
     * 配合 ShouldRetreat() 使用：撤退时 SetMission(EnterCity, FindRetreatCity())。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|AI")
    AHexCity* FindRetreatCity() const;

    // ========== 军队视觉（小兵由独立组件 UTroopVisualComponent 自动按兵力生成）==========
    // 一支军队 = 1 个 TroopVisual 组件，它内部按兵力生成/管理一堆小兵骨骼网格
    // （全部共用 TroopSkeletalMesh，idle/攻击/死亡动画走 Slot 蒙太奇、须配 TroopAnimBlueprint 最小 Slot ABP）。生成与编辑器预览逻辑全在组件里，
    // HexSoldier 不碰视觉细节——主类不因此膨胀。
    // 组件由 C++ 在构造函数 CreateDefaultSubobject 创建（保证运行时 IssueUnit spawn 的兵也自带视觉），
    // 在 BP 派生类的组件面板里仍可配置其属性。

    /** 军队视觉组件（构造函数创建并挂到根，BeginPlay 里 FindComponentByClass 兜底缓存）。 */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Soldier|Visual")
    TObjectPtr<UTroopVisualComponent> TroopVisual = nullptr;

    // ========== 事件 ==========
    // 【2026-09-18 清理】本区块原有 5 个 BlueprintImplementableEvent 空钩子，已全部删除：
    //   OnMoveFinished / OnEnterTile / OnSupplyChanged / OnUnitRemoved / OnDeath
    // 依据：407 个资产（uasset+uexp）扫描全部 0 命中 ⇒ 没有任何实现者；改名/再加随时可做。
    // 全项目现在活着的蓝图事件只剩 OnAttack（攻击演出）。

    // ========== 补给线（兵站）/ 断粮 ==========
    /** 是否处于己方补给线连通状态（由 CheckSupply 维护；false = 兵站断绝）。
     *  行军沿途占领的领地连回母城即 true；链路被敌方切断即 false。 */
    UPROPERTY(BlueprintReadOnly, Category = "Soldier|Supply")
    bool bSupplied = true;

    // —— 断粮惩罚（对标三国志14"粮道被切断 → 下回合起混乱 + 兵力下降"）——
    // 映射：降攻 = StarveAttackMultiplier（实时，见 GetAttackPower）；减员 = StarveTroopLossRate（大回合）。
    // ★契约：不加"连续断粮回合数"这类计数器 —— 大回合结算本身就给出"下回合起"。

    /** 断粮时的攻击力系数（0~1）。默认 0.5 = 攻击力减半（对应原作"混乱 / 作战效率降低"）。
     *  设 1.0 可单独关掉降攻，只保留减员。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soldier|Supply", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StarveAttackMultiplier = 0.5f;

    /** 断粮时每大回合的兵员流失比例（0~1）。默认 0.05 = 每回合掉 5% 兵
     *  （对应原作"部队兵力持续下降"，与粮尽的 FamineStarveRate 同源）。
     *  设 0 可单独关掉减员，只保留降攻。注意：只要 >0，每回合至少掉 1 兵。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soldier|Supply", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float StarveTroopLossRate = 0.05f;

    /** 是否正处于"断粮"（补给线断绝且还有兵）。HUD 头顶徽标 / 攻击力折算走这个。
     *  ⚠ 与"粮尽"是两回事：粮尽是库存=0（军粮条空了），断粮是粮道被切断——
     *  部队自带粮可能还是满的，光看军粮条完全看不出来，所以 HUD 必须单独标记。 */
    // [2026-09-20 收窄蓝图面] 蓝图 0 命中（HexBillboardRenderer 徽标 + GetAttackPower 调用）→ 非蓝图接口
    bool IsStarving() const { return !bSupplied && GetTroops() > 0; }

    /** 查一次补给状态（BFS 己方领地能否连回母城）。
     *  移动每步与每个大回合都调用，确保"敌人背后切断"也能被静止单位察觉。
     *  状态翻转时写谱，并对玩家阵营发一条战报（切断/恢复各一次，不会每回合刷屏）。 */
    void CheckSupply();

    /** 每大回合结算断粮：按 StarveTroopLossRate 流失兵员（写谱 + 日志）。
     *  由 OnNewTurn 调用；补给正常或无兵时是空操作。 */
    void ApplyStarvation();

private:
    // —— 阶段 1-B 打扫：从 public 收进来的内部实现（全资产扫描 0 蓝图命中，且只有本类内部调用）——
    /** 立即停止移动（停滑行 / 清棋谱 / 吸附到逻辑位置）。 */
    void StopMoving();

    // ===== 一个小回合的决策编排（全项目唯一一处）=====
    // 2026-09-20：这整条链以前散在 BP_Army 的 OnTacticalStepEvent 里，现在按原顺序逐条搬进来，
    // 于是"这一步兵为什么没动 / 为什么开火"能在 C++ 里读出来，而不是去蓝图里追连线。
    /**
     * 本小回合这个兵要做什么，一条链走完（顺序照抄原蓝图，逐条都影响结果，别随手重排）：
     *   ① RerouteToGoal   从当前格重算到执行位置的路径（下单后建路 / 遇阻绕路，同一句）
     *   ② GetActReadiness 本小回合该干嘛（Ready / Moving / OutOfRange / NoPath / NoMission）
     *   ③ Ready 且站在执行位置上 → 查该任务类型的规则，让它执行"到站动作"
     *                     （开火 / 占领 / 进城 / 建造；查规则=分派，**没有 switch**）
     *   ④ 否则赶路：Moving 走一格；OutOfRange / NoPath 先重路由再走
     *   ⑤ 遇敌处置（orderMode）：Engage = 射程内有敌兵就当场打一下；MarchAvoid 不接战
     *                     （绕开交给寻路：FindPath 天然跳过被占用的格）
     *   ⑥ 撤退             姿态=撤退且兵力跌破阈值 → 改任务为"进城"（撤往最近己城）。
     *                     ★无条件（不看上面走了哪一支）+ **放最后** —— 顺序见定义处的 ★契约。
     */
    void RunMissionStep();

    /**
     * 便捷入口：设定"攻击某实体"任务（构造一个 Attack 类型 Mission 并委托 SetMission）。
     * 保留以兼容既有蓝图交互；新代码建议直接用 SetMission 构造完整任务。
     * 传空等同于 ClearMission。
     */
    void SetAttackTarget(AHexEntity* Target);

    // 内部移动状态
    TArray<FHexCoord> PlannedPath; // 整条规划路径（跨回合保留，ExecuteMove 每回合消费一段）

    // ===== 行为谱（逻辑侧写）=====
    // 逻辑结算完就追加，然后立刻返回；表现层自己来读，逻辑不等它。
    UPROPERTY()
    TArray<FHexAction> ActionLog;

    // 追加一条动作（C++ 内部用；蓝图请用 RecordAction）。
    // InFrom 传【发起时所在格】，InWayCoords 传【经过的格子坐标】——世界位置由表现层解析。
    void AppendAction(EHexActionType Type, const FHexCoord& InFrom, const TArray<FHexCoord>& InWayCoords,
                      AHexEntity* Target, const FVector& Focus, const FString& Note = FString());

    // ===== 表现消费（表现侧读）=====
    // 只消费 ActionLog，不写任何逻辑状态（唯一的例外：走到某格时刷该格底色——那是显示，不是归属）。
    void BeginMoveVisual(const FHexCoord& InFrom, const TArray<FHexCoord>& InPath); // 写谱 + 打开 tick
    void AdvanceMoveVisual(float DeltaTime); // 消费棋谱：朝队首路点匀速滑行，到达时刷该格底色
    void CompleteMove();                     // 棋谱播空：关 tick、收口（原广播 OnMoveFinished，已删）

    // 移动演出的"压钟"登记（交给 UTurnSubsystem 的表现门）：演出没播完就不进下一小回合。
    // 契约：演员拿到剧本就演到死 —— 登记了必须有且仅有一次交差。正常播完 / 被中断 / 销毁 /
    // 回收入池 / 换兵重建，全都算"演完"，一律走本函数交差；幂等，重复调用无害。
    void SetMovePresentationHold(bool bHold);
    bool bMoveHoldActive = false;   // 当前是否压着钟（唯一真相，防重复登记/重复交差）

    // 【逻辑离场】从棋盘上撤走：摘登记表 + 清占格 + 写一条 Despawn 谱 + 置 Presence = Leaving。
    // 之后 Actor 可以继续演（死亡动画 / 走进城池），但**逻辑上已经不在场**。
    // ★ 必须在"死 / 撤"的那一帧就调，不能等演出播完 —— 否则"何时离场"就变成动画时长的函数
    //   （帧率或动画资产一改，同一局跑出不同结果，回放永远对不上。真实踩过的坑）。
    // 幂等：重复调用无害（UnregisterEntity 按身份校验；谱只在首次记）。
    void MarkLeftBoard();

    // 内部：从 From 寻路到 To，返回"裁掉起点的 cell 序列"（单段）。无路/同格返回空数组。
    // 统一收敛 AddPathPoint / FindPathFromLastWaypoint / RebuildPathThrough 三处内联的"裁起点"逻辑。
    TArray<FHexCoord> FindLeg(const FHexCoord& From, const FHexCoord& To) const;

    // 目标格是否被"人堆"围死（六邻格无一可进）：此时 A* 必然不可达，先判掉省一次撞墙。
    bool IsGoalBoxedIn(const FHexCoord& Goal) const;

    // 朝 Goal 逼近一格（贪心单步，挑更近且可走的邻格）：到不了目标时也往目标附近靠，而不是原地杵着。
    bool FindApproachStep(const FHexCoord& Goal, FHexCoord& OutStep) const;

    // 内部：从当前所在格起，逐段经 ViaPoints 各点重建完整规划路径；
    // bIncludeGoal 时再补一段到 GetStandGoal 的执行位置 Goal。
    // all-or-nothing：某段真实无路则放弃整次、保留原 PlannedPath；同格(via==From)视为成功但不产生段。
    // 原 RebuildPlannedPath 与 RerouteToGoal 收敛为同一实现——前者 ViaPoints=preWaypoint、bIncludeGoal=false；
    // 后者 ViaPoints=Waypoints、bIncludeGoal=true，顺手修掉原 RebuildPlannedPath 漏掉的同格误判 bug。
    void RebuildPathThrough(const TArray<FHexCoord>& ViaPoints, bool bIncludeGoal);

    // 内部：兵力变化时转发给视觉组件刷新小兵（订阅 OnTroopsChanged 回调，忽略参数）。
    UFUNCTION()
    void OnTroopsChanged_Refresh(int32 NewTroops);
};
