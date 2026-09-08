// HexSoldier.h - 士兵（继承自 HexEntity，先空壳）

#pragma once

#include "CoreMinimal.h"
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

// 本小回合"行动就绪态"：把"现在该干嘛"讲清楚，取代单 bool CanActNow 把
// "还在赶路 / 已就位但距离不够 / 无路可走"压成同一个 false 的糊涂账。
// 蓝图可调用 GetActReadiness() 精确分支；CanActNow() 退化为 (== Ready) 的兼容壳。
// 注意"是否还在赶路"看 GetRemainingPath()(=PlannedPath)，不是 Waypoints——
// Waypoints 只装用户手写的纯中转点，直线移动恒为空，拿它当闸门会漏判直线赶路。
UENUM(BlueprintType)
enum class EHexActReadiness : uint8
{
	Ready      UMETA(DisplayName = "可执行"),   // 本小回合该执行任务了（Attack 进射程/其它到站）
	Moving     UMETA(DisplayName = "赶路中"),   // 还在走规划路径（直线/绕路都算），继续 MoveAlongPath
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

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mission")
	FHexCoord TargetCoord;             // 落点坐标（Construct 可能为空格；Gather/Capture 取实体所在格与 TargetEntity 同义）

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Mission")
	EBuildingType BuildType = EBuildingType::None; // 建造什么建筑类型（仅 Construct 用；取建造系统 EBuildingType 枚举）
};

UCLASS(Blueprintable)
class AHexSoldier : public AHexGarrisonEntity
{
	GENERATED_BODY()

public:
	AHexSoldier();

protected:
    virtual void BeginPlay() override;

    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
public:
    virtual void Tick(float DeltaTime) override;

    // ========== 基础属性 ==========
    // 注意：坐标唯一真相是基类 AHexEntity 的 CachedHexCoord（用 GetHexCoord() 读、
    //       SetCachedHexCoord() 写）；血量唯一真相是基类 Runtime.Health/MaxHealth
    //       （血条统一绑基类 GetHealthPercent()）。士兵不再自存 GridCoord / HP。

    /** 移动速度（世界单位/秒，恒定速度沿整段路径平推，越大越快） */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Soldier")
    float MoveSpeed = 400.0f;

    /** 自身行为状态机：待命/移动中/攻击中/死亡。替代原 bIsMoving，统一防重入与驱动表现。 */
    UPROPERTY(BlueprintReadOnly, Category = "Soldier")
    EHexSoldierState State = EHexSoldierState::Idle;

    // ========== 移动接口（蓝图调用）==========

    /**
     * 每小回合沿规划路径走 1 格：从已规划的路径(PlannedPath，由 AddPathPoint 累积)头部取出 1 格，
     * 沿这一格插值移动，已走过的部分从规划路径中移除（留到后续小回合继续走）。
     * 规划路径已空时直接返回（不移动）。本函数需由编排层（订阅 OnSubTurn）每小回合调用一次。
     *
     * ⚠️ 逻辑/表现分离：本函数先做「逻辑结算」（瞬间、原子化、不跟时间轴）——
     *   把格子占用一次性提交到终点、对经过格触发 OnEnterTile（踩雷等逻辑此刻定死）；
     *   随后只启动「视觉滑行」（纯动画，从当前视觉位置划到终点），不参与任何判定。
     *   本函数返回后，任何 GetHexCoord() / 占用查询读到的都是终点状态。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void MoveAlongPath();

    /** 读取尚未走完的规划路径（蓝图可用来判断"还有没走完的路"或做路径可视化） */
    UFUNCTION(BlueprintPure, Category = "Soldier|Move")
    TArray<FHexCoord> GetRemainingPath() const { return PlannedPath; }

    /** 立即停止移动 */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void StopMoving();

    /** 朝某个格子方向瞬间转身（纯表现，只改 Actor 旋转，不参任何判定；用于贴脸后面向敌人等非移动场景） */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Move")
    void FaceTo(const FHexCoord& Target);

    /**
     * 已下达任务的"任务路线"（committed 进行中路线）：兵正在执行中的纯中转点列表。
     * ★ 职责分离：规划期不写它，它由 SetMission 把规划草稿 preWaypoint 整组"下沉"(sink) 进来；
     * 移动期 RerouteToGoal 据此 + GetStandGoal() 的 Goal 重建完整执行路径，MoveAlongPath 逐点消费清空。
     * 单一真相约定仍成立：Waypoints 只装纯中转点——绝不含任务执行位置；执行位置永远是 GetStandGoal() 的 Goal。
     * 不变式：若 Waypoints 非空，则 PlannedPath 依次穿过各 Waypoints 后末段抵达 Goal（PlannedPath.Last()==Goal）。
     * 蓝图不应在规划期直接写本数组——规划请写 preWaypoint，下发任务时自动下沉。
     */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Soldier|Move")
    TArray<FHexCoord> Waypoints;

    /**
     * 规划草稿（draft）路点：用户点击地图、正在"画路线"时暂存的中转点。
     * 与已下发的 Waypoints 解耦：AddPathPoint 写入它并同步刷新预览路径 PlannedPath；
     * SetMission 时整组下沉进 Waypoints 成为当前任务路线，随后清空，下次点击军队重新规划又从空累积。
     * 这样规划草稿不会污染已进行中的任务路线，也保证"重新规划"从干净状态开始。
     */
    UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Soldier|Move")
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
     * PlannedPath（预览用，MoveAlongPath 每小回合消费），并把 Target 追加进 preWaypoint（规划草稿）。
     * 一次调用同时更新两处，保证"预览视图(PlannedPath)"与"草稿视图(preWaypoint)"始终一致——
     * 这正是之前"点一下就没了"的根因：那时把零散状态塞在局部变量里，函数返回即销毁。
     * 起点与 FindPathFromLastWaypoint 一致：preWaypoint 末点（无则当前格）。
     * ★ 本函数只加"中转点"，绝不写入执行位置；执行位置永远是 GetStandGoal() 的 Goal，
     *   由 RerouteToGoal 在末段补上（想直接规划到执行位置也调它）。
     * 需处于待命态（移动中/攻击中/死亡拒绝追加）。只登记不立即移动；确认行军后由 MoveAlongPath 执行。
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
     * 蓝图可在 OnTacticalStepEvent 里、每小回合 MoveAlongPath 之前（或检测到阻挡时）调用。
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
     * 占用登记与经过格事件均在「逻辑结算」阶段（MoveAlongPath 内、瞬间）一次性完成：
     * 调 HexMapSubsystem::UpdateEntityCell 把占用迁到终点并回填 CachedHexCoord，
     * 并对每个经过格触发 OnEnterTile。视觉滑行（AdvanceMoveVisual）只动眼睛，不碰逻辑。
     */

    // ========== 回合相关 ==========

    /** 新回合开始时调用（重置移动力等）。签名匹配 OnTurnAdvanced(int32)，可接收回合号。
     *  士兵 BeginPlay 会自动订阅 UTurnSubsystem::OnTurnAdvanced，无需手动绑。 */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Turn")
    void OnNewTurn(int32 NewTurn);

    /** 从对象池取出复用时重置为干净状态：清任务/路径/动画/血量/阵营色等。基类重设 Info+bInPool，此处清士兵特字段。 */
    virtual void ResetForReuse(const FHexEntityInfo& InInfo) override;

    /** 死亡/回收时交还对象池（不再 Destroy，改为停用入池由 HexMapSubsystem 管理）。 */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Pool")
    void ReleaseToPool();

    /** 小回合（战术步）开始时调用，重置本小回合攻击机会。
     *  C++ 只做两件事：重置攻击机会、拒绝死亡单位，随后调用 OnTacticalStepEvent 把编排交给蓝图。
     *  签名匹配 OnSubTurn(int32)，BeginPlay 自动订阅 UTurnSubsystem::OnSubTurn。 */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Turn")
    void OnTacticalStep(int32 SubTurnIndex);

    /** 每小回合（战术步）蓝图行动钩子：C++ 已重置本小回合攻击机会，蓝图在此自行拼装
     *  "读取/消费 Waypoints（纯中转）、RerouteToGoal 重路由、MoveAlongPath、CanActNow 到站后
     *   PlayAttack + ArmySubsystem::ResolveCombat / OnConstructRequested" 等逻辑。
     *  推荐范式见 RerouteToGoal 注释。移动系统不替你做编排，只提供原子接口。 */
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

    /** 被击败处理：士兵 = 置死亡 + OnDeath */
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

    /**
     * 总攻击力（与军队人数挂钩，浮点）：单兵基础 AttackPower × 兵力 Troops（至少 1 兵，避免 0 兵无输出）。
     * 蓝图/结算器一律用本函数取攻击力，而非直接读 AttackPower。
     */
    // 攻击力用软上限(Soft Cap)曲线：兵力低时近似线性、兵力高时饱和封顶，
    // 避免"兵力差等比放大成碾压"(线性律)也不至于开方后龟速。
    // Atk = AttackPower * Troops / (Troops + SoftCap)，SoftCap 取基准兵力(2000)。
    UFUNCTION(BlueprintPure, Category = "Soldier|Combat")
    float GetAttackPower() const
    {
        constexpr float SoftCap = 2000.f;
        const float T = FMath::Max(1.f, static_cast<float>(Troops));
        return AttackPower * T / (T + SoftCap);
    }

    /** 总破城攻击力（削城防）：同样软上限曲线 */
    UFUNCTION(BlueprintPure, Category = "Soldier|Combat")
    float GetBreakPower() const
    {
        constexpr float SoftCap = 2000.f;
        const float T = FMath::Max(1.f, static_cast<float>(Troops));
        return BreakPower * T / (T + SoftCap);
    }

    /** 总防御力（减伤）：目前直接取 Defense（如以后想挂兵力系数在此乘） */
    UFUNCTION(BlueprintPure, Category = "Soldier|Combat")
    float GetDefense() const { return Defense; }

    /**
     * 当前任务（唯一目标真相）：每兵自持，描述"最终要去哪、到站干嘛"。
     * 取代原单薄的 AttackTarget（只覆盖攻击一种语义）。蓝图读取 CurrentMission.Type
     * 决定到站行为；仅逻辑引用 TargetEntity，不持有所有权。
     */
    UPROPERTY(BlueprintReadWrite, Category = "Soldier|Mission")
    FHexMission CurrentMission;

    // 玩家命令书：记录本兵「上次扣书的回合号」（仅玩家阵营使用，敌方忽略）。
    // 同回合内反复改/撤/重下该兵的指令都免费（每兵每回合至多扣 1 本）；
    // 跨回合再改视为新指令、再扣 1 本。出兵(IssueUnit)本身免费，扣书发生在下达 mission。
    int32 LastMissionTurn = INDEX_NONE;

    /** 设定任务（点目标/下达指令时调用）。清空任务用 ClearMission */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Mission")
    void SetMission(const FHexMission& InMission);

    /** 清除任务（到站完成 / 取消时调用，重置回默认 Idle 待命） */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Mission")
    void ClearMission();

    /**
     * 取消当前任务并清空一切行军状态：停掉可能正在进行的视觉滑行、清空 PlannedPath 与 Waypoints、
     * 并把 CurrentMission 重置回默认 Idle 待命。等价于 StopMoving() + ClearPath() + ClearMission() 一次性调用，
     * 供"撤令 / 重新下令"场景使用——避免只清任务却残留路径（兵还会继续走）、或只清路径却残留任务
     * （下一回合又被重新规划）的半吊子状态。死亡单位拒绝（不复活）。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Mission")
    void AbortMission();

	/**
	 * 校验当前任务目标是否仍合法（每小回合入口由 OnTacticalStep 调用）：
	 *  - 无实体目标的任务（Idle / MoveTo）恒 Valid；
	 *  - 目标实体已销毁 → Gone；
	 *  - 目标阵营偏离任务预期 → FactionConflicts（Attack/Capture 预期敌对、EnterCity/Construct 预期友方）。
	 * 不修改任何状态，仅返回结果；处置（原地待命）由调用方决定。
	 */
	UFUNCTION(BlueprintPure, Category = "Soldier|Mission")
	EMissionTargetState ValidateMissionTarget() const;

    /**
     * 是否到达"任务执行位置"判定（纯位置，与任务类型无关）：统一委托 GetStandGoal 求落点 Goal，
     * 站上 Goal 即"已到任务执行位置"。Goal 是目的地唯一真相（来自 CurrentMission，经
     * ArmySubsystem::ResolveMoveDestination 裁决），与 Waypoints 纯中转列表无关——Waypoints 不再承载执行位置。
     * 本函数只回答"到执行位置了吗"，不替你决定"是否执行任务"：
     *   - Idle            ：永远 true（原地不动，无需寻路/执行）；
     *   - 其它            ：GetHexCoord() == Goal（Construct/Capture/MoveTo/Attack 落点统一由
     *                      GetStandGoal 求，Attack 的 Goal 即就位邻格——任务执行位置）。
	 * 本函数有三件事它"不"负责、绝不该被误用为 gate：
	 *   ① 不是"是否该行动"的开关——是否行动由 GetActReadiness() 判定（CanActNow() 是其 Ready 兼容壳）。
	 *      对 Attack：先走到就位邻格（PlannedPath 走空）且目标进射程才 Ready，不在迎敌途中提前开火；
	 *      对 Construct/Capture/MoveTo：站上 Goal 才 Ready。行动条件统一由 GetActReadiness() 定义。
	 *   ② 不是"是否还在赶路"的开关——是否赶路看 GetRemainingPath().Num()>0（=PlannedPath 剩余段，
	 *      直线移动也非空），而非 Waypoints（Waypoints 只装手写纯中转点，直线时恒空，别拿它判赶路）。
	 *   ③ 落点唯一来源是 GetStandGoal（经 ArmySubsystem::ResolveMoveDestination 按 mission 类型裁决）。
	 * 返回 true 仅表示"已到任务执行位置"；是否按 CurrentMission.Type 执行由 GetActReadiness() 判定；返回 false 则继续赶路。
     */
    UFUNCTION(BlueprintPure, Category = "Soldier|Mission")
    bool IsAtMissionDestination() const;

    /**
     * 按 CurrentMission.Type 求解"本小回合中转目的地"（纯查询，不移动、不交互），供中转阶段统一调用。
     * 所有任务类型统一委托 ArmySubsystem::ResolveMoveDestination：终点从 mission 取，按 Type 分支——
     *   MoveTo          → TargetCoord（落点应空；被占即取消）
     *   Attack          → 就位"以敌格为心、半径 AttackRange 内最近空闲格"（AttackRange=1 等同敌邻格；
     *                       AttackRange>1 远程兵在射程内最近格就位，与 IsInAttackRange 同源）
     *   Capture         → 就位敌占结构邻格（回自己城池走 MoveTo，故此处必为敌占结构）
     *   Construct       → 落点应空（命令下达时保证可站）；被占即取消
     * 返回 false 表示无可达目的地（Idle 无 mission / 落点被占且 mission 不允许就位 / 四周均不可站），
     * 调用方应中止中转而非硬走。IsAtMissionDestination 的 Construct/Capture 分支同源调用本接口，
     * 保证"中转终点"与"到站判定"一致。
     */
    UFUNCTION(BlueprintPure, Category = "Soldier|Mission")
    bool GetStandGoal(FHexCoord& OutGoal) const;

	/**
	 * 本小回合"行动就绪态"：把"现在该干嘛"讲清楚，取代单 bool 把多种状态压成 false 的糊涂账。
	 *   - Ready      → 本小回合该执行任务（Attack=已走到就位邻格且目标进射程才打；
	 *                  Construct/Capture/MoveTo=已站上执行位置 Goal）；
	 *   - Moving     → 还在走规划路径（GetRemainingPath().Num()>0，直线/绕路都算），
	 *                  继续 MoveAlongPath 走完，别开火也别交互；
	 *   - OutOfRange → Attack 已就位（路走完）但目标不在射程（敌漂移/移动），需 RerouteToGoal 重新接敌；
	 *   - NoPath     → Construct/Capture/MoveTo 路走完却没到执行位置（落点被占/无路），需 RerouteToGoal 重规划；
	 *   - NoMission  → Idle 无任务，什么都不做。
	 * 蓝图推荐范式（现在能区分中转/距离不够了）：
	 *   R = GetActReadiness();
	 *   Ready      → DoAction(); return;
	 *   Moving     → MoveAlongPath(); return;               // 还在赶路
	 *   OutOfRange → RerouteToGoal(); MoveAlongPath(); return; // 距离不够，重新接敌
	 *   NoPath     → RerouteToGoal(); MoveAlongPath();      // 无路，重规划（RerouteToGoal 现在也能从零建路径）
	 *   NoMission  → 什么都不做
	 * 注意"是否还在赶路"看 GetRemainingPath()(=PlannedPath)，而非 Waypoints——
	 * Waypoints 只装手写纯中转点，直线移动恒为空，拿它当闸门会漏判直线赶路。
	 */
    UFUNCTION(BlueprintPure, Category = "Soldier|Mission")
    EHexActReadiness GetActReadiness() const;

	/**
	 * 兼容壳：等价于 GetActReadiness() == Ready。老蓝图 if (CanActNow()) 不炸，
	 * 但分不清"赶路中/距离不够"，建议新代码改用 GetActReadiness() 精确分支。
	 */
    UFUNCTION(BlueprintPure, Category = "Soldier|Mission")
    bool CanActNow() const;

    /** 任务落点坐标：有 TargetEntity 取其实体所在格，否则取 TargetCoord。蓝图寻路 / 建造落点通用取值 */
    UFUNCTION(BlueprintPure, Category = "Soldier|Mission")
    FHexCoord GetMissionDestinationCoord() const
    {
        if (CurrentMission.TargetEntity) return CurrentMission.TargetEntity->GetHexCoord();
        return CurrentMission.TargetCoord;
    }

    /**
     * 便捷入口：设定"攻击某实体"任务（构造一个 Attack 类型 Mission 并委托 SetMission）。
     * 保留以兼容既有蓝图交互；新代码建议直接用 SetMission 构造完整任务。
     * 传空等同于 ClearMission。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Mission")
    void SetAttackTarget(AHexEntity* Target);

    /** 本小回合是否已攻击过：攻击后置 true、OnTacticalStep 重置；用于限制每小回合仅一次攻击（替代独立行动点） */
    UPROPERTY(BlueprintReadOnly, Category = "Soldier|Combat")
    bool bHasAttackedThisStep = false;

    /** 本小回合是否还能发起攻击（未攻击过且处于待命态）；蓝图用于点亮/置灰攻击按钮 */
    UFUNCTION(BlueprintPure, Category = "Soldier|Combat")
    bool CanAttack() const { return !bHasAttackedThisStep && State == EHexSoldierState::Idle; }

    /** 目标是否在射程内：HexDistance(自身, Target) <= AttackRange。射程外返回 false（远程单位天然支持） */
    UFUNCTION(BlueprintPure, Category = "Soldier|Combat")
    bool IsInAttackRange(AHexEntity* Target) const;

    /**
     * 播放攻击表现（纯表现，不扣血）：置 Attacking → 触发 OnAttack(Target) 蓝图事件 → 回 Idle。
     * 伤害结算由 ArmySubsystem::ResolveCombat 负责，本函数只负责"演"。仅待命状态可发起（防重入）。
     */
    UFUNCTION(BlueprintCallable, Category = "Soldier|Combat")
    void PlayAttack(AHexEntity* Target);

    /** 攻击表现事件：PlayAttack 触发，供蓝图播攻击动画/特效（纯表现，不参判定） */
    UFUNCTION(BlueprintImplementableEvent, Category = "Soldier|Combat")
    void OnAttack(AHexEntity* Target);

    // ========== AI 策略（作战姿态）==========
    // 单位在战斗中的宏观倾向：死战不撤 / 劣势撤往最近己城。
    // 敌方 AI 与蓝图在 OnTacticalStepEvent 里读这些字段决定"是否撤、撤哪"。

    /** 作战姿态：死战(FightToDeath) 或 撤退(Retreat)。决定兵力劣势时是否撤往己城。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Soldier|AI")
    EHexCombatStance CombatStance = EHexCombatStance::FightToDeath;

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

    // ========== 事件（蓝图里实现，用来播特效/音效/逻辑）==========

    /** 到达路径终点时触发 */
    UFUNCTION(BlueprintImplementableEvent, Category = "Soldier|Move")
    void OnMoveFinished();

    /** 每走到一个新格子时触发（可用来触发踩地雷、事件格等） */
    UFUNCTION(BlueprintImplementableEvent, Category = "Soldier|Move")
    void OnEnterTile(FHexCoord NewCoord);

    // ========== 补给线（兵站）状态 ==========
    /** 是否处于己方补给线连通状态（由 CheckSupply 维护；false = 兵站断绝）。
     *  行军沿途占领的领地连回母城即 true；链路被敌方切断即 false。 */
    UPROPERTY(BlueprintReadOnly, Category = "Soldier|Supply")
    bool bSupplied = true;

    /** 补给状态翻转时广播：bNowSupplied=false 表示兵站断绝（应削状态），true 表示恢复。
     *  具体 debuff（士气↓/减速/减攻）由蓝图/AI 层在本事件里施加，C++ 不硬编码战斗数值。 */
    UFUNCTION(BlueprintImplementableEvent, Category = "Soldier|Supply")
    void OnSupplyChanged(bool bNowSupplied);

    /** 查一次补给状态（BFS 己方领地能否连回母城）；状态翻转则广播 OnSupplyChanged。
     *  移动每步与每个大回合都调用，确保"敌人背后切断"也能被静止单位察觉。 */
    void CheckSupply();

    /** 单位即将从战场移除时触发：早于销毁/死亡动画结束，用于即时关闭其详情 UI（死亡动画起点、主动进城并入都会触发）。
     *  与 OnDeath（死亡动画播完后的销毁逻辑）区分：这里要的是"动画一开始就把 UI 清掉"。 */
    UFUNCTION(BlueprintImplementableEvent, Category = "Soldier|Combat")
    void OnUnitRemoved();

    /** 死亡时触发 */
    UFUNCTION(BlueprintImplementableEvent, Category = "Soldier|Combat")
    void OnDeath();

private:
    // 内部移动状态
    TArray<FHexCoord> PlannedPath; // 整条规划路径（跨回合保留，MoveAlongPath 每回合消费一段）

    TArray<FVector> MovePath;      // 本回合视觉要走的路径点（目前每小回合仅 1 段，仅视觉用）

    // 视觉插值状态（纯视觉：起点 -> 终点线性插值，不参任何判定）
    FVector MoveStart = FVector::ZeroVector; // 本次插值起点（移动前视觉位置）
    FVector MoveEnd   = FVector::ZeroVector; // 本次插值终点（终点格世界坐标）
    float MoveElapsed = 0.f;   // 本次移动已用时间（秒）
    float MoveDuration = 0.f;  // 本次移动总时长（秒，由距离/速度推导；速度 0 则瞬间到终点）

    void BeginMoveVisual();               // 记录起终点并启动 tick（仅视觉）
    void AdvanceMoveVisual(float DeltaTime); // 纯视觉推进：线性插值位置 + 面向终点
    void CompleteMove();                   // 视觉结束：关 tick、广播 OnMoveFinished（表现完成事件）

    // 内部：从 From 寻路到 To，返回"裁掉起点的 cell 序列"（单段）。无路/同格返回空数组。
    // 统一收敛 AddPathPoint / FindPathFromLastWaypoint / RebuildPathThrough 三处内联的"裁起点"逻辑。
    TArray<FHexCoord> FindLeg(const FHexCoord& From, const FHexCoord& To) const;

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
