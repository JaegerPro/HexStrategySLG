// HexSoldier.cpp

#include "HexSoldier.h"
#include "TroopVisualComponent.h" // 军队视觉：自动按兵力生成小兵（独立组件）
#include "HexMapSubsystem.h"   // 移动后更新格子占用 / FindPath
#include "TurnSubsystem.h"     // 订阅 OnTurnAdvanced，每回合执行行动
#include "HexMathLibrary.h"    // IsInAttackRange 用 HexDistance
#include "ArmySubsystem.h"     // GetStandGoal 的 Attack 就位：ResolveMoveDestination / ResolveEnterCity
#include "DiplomacySubsystem.h" // 阵营敌对判定 IsHostileFaction
#include "VariantStrategyLog.h" // LogVariantStrategy 统一日志类别

	AHexSoldier::AHexSoldier()
{
	// 士兵每帧需要插值移动，必须开启 Tick（基类 AHexEntity 默认关掉了）
	PrimaryActorTick.bCanEverTick = true;
	// 默认不空转；调用 MoveAlongPath 时再 SetActorTickEnabled(true) 启动
	PrimaryActorTick.bStartWithTickEnabled = false;

	// 状态机初始为待命（可接收指令）
	State = EHexSoldierState::Idle;

	// 军队视觉组件由 C++ 创建并挂到根（保证每个兵——C++ 类或任意 BP 派生——都自带此组件，
	// 运行时 IssueUnit spawn 才不会缺视觉）。属性仍可在 BP 派生类的组件面板里配置。
	// 之前为避"改基类后 BP 继承节点过期"曾改由 BP 持有，但那会导致运行时 spawn 的兵缺失组件，
	// 故改回 C++ 创建；BP_Army 里若之前手动加过同名组件，请删掉改认此继承组件，否则会重名。
	//TroopVisual = CreateDefaultSubobject<UTroopVisualComponent>(TEXT("TroopVisual"));
	//TroopVisual->SetupAttachment(GetRootComponent());
}

void AHexSoldier::BeginPlay()
{
	Super::BeginPlay();

	// 兜底缓存视觉组件：构造函数已 CreateDefaultSubobject，这里再 FindComponentByClass 一次确保指针有效
	// （C++ 派生或 BP 派生都能取到；取不到则 TroopVisual 保持 null，运行时无预览但不崩）。
	TroopVisual = FindComponentByClass<UTroopVisualComponent>();


    // 订阅回合推进事件：每过一回合（时间流或手动跳过）都执行 OnNewTurn。
    if (UWorld* W = GetWorld())
    {
        if (UTurnSubsystem* TurnSys = W->GetSubsystem<UTurnSubsystem>())
        {
            TurnSys->OnTurnAdvanced.AddDynamic(this, &AHexSoldier::OnNewTurn);
            TurnSys->OnSubTurn.AddDynamic(this, &AHexSoldier::OnTacticalStep);
        }
    }

    // 军队视觉：兵力变化转发给 UTroopVisualComponent（组件自己按兵力生成小兵，本类不碰细节）
    OnTroopsChanged.AddDynamic(this, &AHexSoldier::OnTroopsChanged_Refresh);
}

void AHexSoldier::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    // 销毁时解绑，避免悬空委托
    if (UWorld* W = GetWorld())
    {
        if (UTurnSubsystem* TurnSys = W->GetSubsystem<UTurnSubsystem>())
        {
            TurnSys->OnTurnAdvanced.RemoveDynamic(this, &AHexSoldier::OnNewTurn);
            TurnSys->OnSubTurn.RemoveDynamic(this, &AHexSoldier::OnTacticalStep);
        }
    }

    // 解绑军队视觉的兵力订阅，避免悬空委托
    OnTroopsChanged.RemoveDynamic(this, &AHexSoldier::OnTroopsChanged_Refresh);

    Super::EndPlay(EndPlayReason);
}

void AHexSoldier::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);

    if (State != EHexSoldierState::Moving)
    {
        return;
    }

    AdvanceMoveVisual(DeltaTime);
}

void AHexSoldier::BeginMoveVisual()
{
    // 纯视觉：记录起点(当前视觉位置)与终点(终点格世界坐标)，沿直线线性插值。
    // 注意：逻辑坐标/占用已在 MoveAlongPath 结算阶段定死，这里只动眼睛。
    MoveStart = GetActorLocation();
    MoveEnd = (MovePath.Num() > 0) ? MovePath.Last() : MoveStart;
    MoveElapsed = 0.f;
    // 时长 = 距离 / 速度（速度作为平均速度基准）；距离为 0 或速度为 0 则瞬间到终点
    const float Dist = FVector::Dist(MoveStart, MoveEnd);
    MoveDuration = (MoveSpeed > KINDA_SMALL_NUMBER && Dist > KINDA_SMALL_NUMBER)
        ? (Dist / MoveSpeed) : 0.f;

    State = EHexSoldierState::Moving;
    SetActorTickEnabled(true);
    if (TroopVisual)
    {
        TroopVisual->PlayMove(); // 兵开始移动 → 切移动循环动画（未配则维持 idle）
    }
}

void AHexSoldier::AdvanceMoveVisual(float DeltaTime)
{
    // 纯视觉：起点 -> 终点线性插值（匀速），不参任何判定。
    MoveElapsed += DeltaTime;
    const float t = (MoveDuration > KINDA_SMALL_NUMBER)
        ? FMath::Clamp(MoveElapsed / MoveDuration, 0.f, 1.f)
        : 1.f;

    FVector NewLoc = FMath::Lerp(MoveStart, MoveEnd, t);
    SetActorLocation(NewLoc);

    // 面向终点方向（瞬间对齐即可，无需平滑转身）
    FVector Dir = MoveEnd - MoveStart;
    if (Dir.SizeSquared2D() > KINDA_SMALL_NUMBER)
    {
        const float Yaw = FMath::Atan2(Dir.Y, Dir.X) * (180.f / PI);
        SetActorRotation(FRotator(0.f, Yaw, 0.f));
    }

    if (t >= 1.f)
    {
        SetActorLocation(MoveEnd);
        CompleteMove();
    }
}

void AHexSoldier::FaceTo(const FHexCoord& Target)
{
    // 纯表现：朝目标格方向瞬间转身（不参任何判定）。用于贴脸后面向敌人等非移动场景。
    FVector TargetLoc;
    UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>();
    if (!MapSys || !MapSys->GetTileWorldLocation(Target, TargetLoc)) return;

    const FVector Dir = TargetLoc - GetActorLocation();
    if (Dir.SizeSquared2D() < KINDA_SMALL_NUMBER) return;

    const float Yaw = FMath::Atan2(Dir.Y, Dir.X) * (180.f / PI);
    SetActorRotation(FRotator(0.f, Yaw, 0.f));
}

void AHexSoldier::CompleteMove()
{
    State = EHexSoldierState::Idle;
    SetActorTickEnabled(false);
    if (TroopVisual)
    {
        TroopVisual->PlayIdle(); // 兵停下 → 回 idle 循环
    }
    OnMoveFinished();
}



void AHexSoldier::MoveAlongPath()
{
    if (State != EHexSoldierState::Idle)
    {
        return;
    }
    if (PlannedPath.Num() == 0)
    {
        return;
    }

    // 每小回合只走 1 格（规划路径头部）
    const int32 SegmentLen = FMath::Min(1, PlannedPath.Num());

    // 取出本回合要走的这一段（规划路径头部）
    TArray<FHexCoord> Segment;
    Segment.Reserve(SegmentLen);
    Segment.Append(PlannedPath.GetData(), SegmentLen);

    UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>();

    // 先把这一段解析成世界坐标，确认全是有效格再消费规划路径
    TArray<FVector> PathWorldLocations;
    PathWorldLocations.Reserve(Segment.Num());
    for (const FHexCoord& Coord : Segment)
    {
        FVector Loc;
        if (!MapSys || !MapSys->GetTileWorldLocation(Coord, Loc))
        {
            UE_LOG(LogTemp, Warning, TEXT("HexSoldier::MoveAlongPath 含无效格，放弃本次移动"));
            return;
        }
        PathWorldLocations.Add(Loc);
    }

    // ========== 逻辑结算（瞬间、原子化，不跟时间轴）==========
    // 1) 消费规划路径（每小回合 1 格，不再扣移动力）
    PlannedPath.RemoveAt(0, SegmentLen);

    // 2) 格子占用一次性提交到终点（逻辑真相立即到终点；任何查询此刻起都认终点）
    const FHexCoord FinalCoord = Segment.Last();
    if (MapSys)
    {
        MapSys->UpdateEntityCell(this, FinalCoord);
    }

    // 3) 经过格事件：结算时一次性触发（踩雷/事件格逻辑此刻定死；
    //    若要让特效等视觉滑到再放，蓝图里对 OnEnterTile 做延迟播放即可）
    //    领地就是唯一系统：格子的有效归属 = 有兵/建筑踩着取占用者阵营，否则取「势力圈」归属。
    //    所以兵当下踩住的格是你的色（UpdateEntityCell 刷新），兵一离开那格就回弹到城势力圈
    //    （这正是你看到「敌城边格子突然变回敌方」的原因）；深入敌境要靠建陣/砦常驻钉住。
    //    补给线即这条「己方领地链」——兵身后若已回弹成敌方，链就断（与三国志14 一致）。
    for (const FHexCoord& C : Segment)
    {
        OnEnterTile(C);
        if (MapSys)
        {
            // 行军占领线：沿途格持久归己方（兵站）。归属是否保持由 RecomputeTerritory 的连通性判定——
            // 与本土(势力圈/己方占用)连得上就保持，被切断才回弹敌色。所以"走过去不会立刻回弹"。
            MapSys->SetTileClaim(C, Info.OwnerFaction);
        }
    }

    // 3.5) 行军沿途写下的占领线已落盘：统一重算领地（连通性），使补给线/显色立即反映本次行军。
    if (MapSys)
    {
        MapSys->RecomputeTerritory();
    }

    // 4) 移动后查一次补给线：领地已随行军扩展/被占，连通态可能翻转（连上母城 / 被敌切断）
    CheckSupply();

    // 5) 中转点清理：本回合落点恰为 Waypoints（纯中转列表）队头时，从 Waypoints 移除该"已抵达"中转点。
    //    Waypoints 只保留尚未抵达的中转点；蓝图在 OnTacticalStepEvent 里只读剩余点，不会再把兵
    //    重路由到已走过的点。路径线性、按序抵达，故只需比对队头（不会误删后续点）。
    //    执行位置 Goal 不在 Waypoints 中（来自 GetStandGoal），故抵达 Goal 不会误删中转点；
    //    不变式仍成立：PlannedPath 依次穿过各 Waypoints 后末段抵达 Goal。
    if (Waypoints.Num() > 0 && FinalCoord == Waypoints[0])
    {
        Waypoints.RemoveAt(0);
    }

    // ========== 表现（后行，纯视觉：从当前视觉位置滑到终点）==========
    MovePath = PathWorldLocations;
    BeginMoveVisual();
}

void AHexSoldier::StopMoving()
{
    State = EHexSoldierState::Idle;
    SetActorTickEnabled(false);
    MovePath.Empty();
    if (TroopVisual)
    {
        TroopVisual->PlayIdle(); // 移动中断 → 回 idle 循环
    }
}

TArray<FHexCoord> AHexSoldier::FindPathFromLastWaypoint(const FHexCoord& Target) const
{
    // 起点：preWaypoint 最后一点；无草稿时回退到当前所在格（天然"最后一点"）
    const FHexCoord Start = (preWaypoint.Num() > 0) ? preWaypoint.Last() : GetHexCoord();
    // 复用地图层 A*，统一经 FindLeg 裁掉起点（"目标格序列、不含起点"）
    return FindLeg(Start, Target);
}

void AHexSoldier::AddPathPoint(const FHexCoord& Target)
{
    // 死亡/移动中/攻击中均不接受追加（保持现有行程，防重入）
    if (State != EHexSoldierState::Idle) return;

    // 起点：与 FindPathFromLastWaypoint 保持一致——preWaypoint 末点 > 当前所在格。
    // 每次成功追加后 preWaypoint.Last() == PlannedPath.Last()，故草稿与预览永不偏离。
    const FHexCoord Start = (preWaypoint.Num() > 0) ? preWaypoint.Last() : GetHexCoord();

    // 寻路到新中转点（统一经 FindLeg：裁掉起点、传入 this 使自身格不挡路）
    TArray<FHexCoord> Leg = FindLeg(Start, Target);
    if (Leg.Num() == 0) return; // 原地 / 无路可走，忽略本次点击

    PlannedPath.Append(Leg);  // 预览视图：cell-by-cell 续接
    preWaypoint.Add(Target);  // 草稿：追加该中转点（SetMission 时下沉进 Waypoints）
}

void AHexSoldier::UndoLastWaypoint()
{
    // 死亡单位拒绝一切回退（保持死亡态，与 AbortMission/ClearPath 一致）
    if (State == EHexSoldierState::Dead)
    {
        return;
    }

    // 阶段一：规划草稿阶段（点击累积、尚未下达任务）
    if (preWaypoint.Num() > 0)
    {
        if (State != EHexSoldierState::Idle)
        {
            return; // 移动/攻击中不接受改动草稿（与 AddPathPoint 一致，防重入）
        }
        preWaypoint.RemoveAt(preWaypoint.Num() - 1); // 弹掉最后一个草稿中转点
        RebuildPathThrough(preWaypoint, false);      // 按剩余草稿整体重算预览路径
        return;
    }

    // 阶段二：已下达任务、路线在 Waypoints 中（进行中也可回退一个中转点并重路由）
    if (Waypoints.Num() > 0)
    {
        Waypoints.RemoveAt(Waypoints.Num() - 1);
        RerouteToGoal(); // 从当前真实所在格经剩余中转点重算到 Goal（内部 all-or-nothing）
    }
    // 两者皆空：无中转点可退，无操作
}

TArray<FHexCoord> AHexSoldier::FindLeg(const FHexCoord& From, const FHexCoord& To) const
{
    // 从 From 寻路到 To，返回裁掉起点的 cell 序列（单段）。
    // 传入 this：移动方自己当前格对自己不挡路（避免"自己挡自己"绕路）。
    // 无路/起点即终点返回空数组。统一收敛各路径构建处的"裁起点"逻辑。
    UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>();
    if (!MapSys)
    {
        return {};
    }

    TArray<FHexCoord> Leg = MapSys->FindPath(From, To, this);
    while (Leg.Num() > 0 && Leg[0] == From)
    {
        Leg.RemoveAt(0);
    }
    return Leg;
}

void AHexSoldier::RebuildPathThrough(const TArray<FHexCoord>& ViaPoints, bool bIncludeGoal)
{
    // 统一重建：从当前所在格起，逐段经 ViaPoints 各点；bIncludeGoal 时再补一段到 GetStandGoal 的 Goal。
    // all-or-nothing：某段真实无路则放弃整次、保留原 PlannedPath，避免半截路径致兵卡死；
    // 同格(via==From)视为已在该点、不算失败、不产生段（修掉原 RebuildPlannedPath 漏判同格的 bug）。
    // 仅查询、不修改任何状态——失败时 PlannedPath 原样保留。
    FHexCoord From = GetHexCoord();
    TArray<FHexCoord> NewPlan;
    for (const FHexCoord& WP : ViaPoints)
    {
        if (WP == From)
        {
            continue; // 同格无需段，不算失败
        }
        TArray<FHexCoord> Leg = FindLeg(From, WP);
        if (Leg.Num() == 0)
        {
            UE_LOG(LogTemp, Warning,
                TEXT("HexSoldier::RebuildPathThrough 中转段 (%d,%d)->(%d,%d) 无路，放弃重建"),
                From.Q, From.R, WP.Q, WP.R);
            return;
        }
        NewPlan.Append(Leg);
        From = WP;
    }

    if (bIncludeGoal)
    {
        // 末段补到执行位置 Goal（目的地唯一真相）。GetStandGoal 失败或 Goal==From 则不补末段，
        // 但仍整体替换（与 RerouteToGoal 原行为一致：仅中转点路线也合法生效）。
        FHexCoord Goal;
        if (GetStandGoal(Goal) && Goal != From)
        {
            TArray<FHexCoord> Leg = FindLeg(From, Goal);
            if (Leg.Num() == 0)
            {
                UE_LOG(LogTemp, Warning,
                    TEXT("HexSoldier::RebuildPathThrough 末段到 Goal (%d,%d) 无路，放弃重建"),
                    From.Q, From.R, Goal.Q, Goal.R);
                return;
            }
            NewPlan.Append(Leg);
        }
    }

    PlannedPath = NewPlan;
}

void AHexSoldier::RerouteToGoal()
{
    // 死亡单位拒绝重路由（防重入）
    if (State == EHexSoldierState::Dead)
    {
        return;
    }

    // 统一委托 RebuildPathThrough：从当前真实所在格出发，依次经 Waypoints 各纯中转点，
    // 末段补到执行位置 Goal（GetStandGoal 单一真相）。内部 all-or-nothing 一致。
    // 即使 PlannedPath 与 Waypoints 当前皆空（刚下命令、尚无任何路径），也照常从当前格规划到 Goal，
    // 因此本函数同时承担"从零建路径"与"重路由绕障"两种职责。
    RebuildPathThrough(Waypoints, true);
}

void AHexSoldier::ClearPath()
{
    PlannedPath.Empty();
    Waypoints.Empty();
}

void AHexSoldier::ClearPlanning()
{
    // 只清规划草稿与预览：保留已下达的任务路线 Waypoints 与 CurrentMission。
    // 重新规划路线（点击军队再画一次）时先调它，从空 preWaypoint 重新累积，
    // 不会污染已进行中的任务路线。
    preWaypoint.Empty();
    PlannedPath.Empty();
}

void AHexSoldier::ResetForReuse(const FHexEntityInfo& InInfo)
{
	Super::ResetForReuse(InInfo);

	// 清士兵特有状态，回到干净待命态，准备被新阵营/新任务复用
	State = EHexSoldierState::Idle;
	CurrentMission = FHexMission{};
	PlannedPath.Empty();
	Waypoints.Empty();
	preWaypoint.Empty();
	bHasAttackedThisStep = false;
	LastMissionTurn = INDEX_NONE;
	MoveStart = MoveEnd = FVector::ZeroVector;
	MoveElapsed = 0.f;
	MoveDuration = 0.f;
	StopMoving();

	// 视觉复位：按新兵力重建小兵（Info.InitialTroops 已由基类 Init 设好），回到 idle 循环
	if (UTroopVisualComponent* TV = TroopVisual)
	{
		TV->RefreshTroopMeshes(true);
		TV->PlayIdle();
	}
	// 重新触发蓝图上色（阵营可能变了），等价 BeginPlay 末尾的 OnEntityVisualReady
	OnEntityVisualReady();
}

void AHexSoldier::ReleaseToPool()
{
	if (UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr)
	{
		MapSys->ReleaseEntity(this);
	}
	else
	{
		Destroy();
	}
}

void AHexSoldier::OnNewTurn(int32 NewTurn)
{
	// 池中停用实体不响应大回合（防止回收后仍被 OnTurnAdvanced 驱动空转）
	if (bInPool) return;

	// 大回合（战略月）开始：这里做大回合级的战略重置占位（撤退/buff 等以后加）。
	// 注意：移动力已移除（每小回合固定走 1 格）；攻击机会由 OnTacticalStep（小回合）重置，
	// 不在大回合重置，避免跨小回合丢失"已攻击"状态。

	// 每回合维持费：按兵力比例扣粮草，并广播扣减量供 UI 刷新（士兵只耗粮、不产资源）
	ConsumeUpkeep();

	// 每个大回合查一次补给线：静止单位也能察觉「敌方在背后切断领地」导致兵站断绝
	CheckSupply();
}

void AHexSoldier::CheckSupply()
{
	UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
	if (!MapSys) return;
	const bool bNow = MapSys->IsUnitSupplied(GetHexCoord(), Info.OwnerFaction);
	if (bNow != bSupplied)
	{
		bSupplied = bNow;
		OnSupplyChanged(bSupplied);
	}
}

void AHexSoldier::OnTacticalStep(int32 SubTurnIndex)
{
    // 池中停用实体不响应战术步（防止回收后仍被 OnSubTurn 驱动空转）
    if (bInPool) return;

    // 死亡单位拒绝一切后续行动（防重入 + 避免空转蓝图逻辑）
    if (State == EHexSoldierState::Dead) return;

    // 每小回合（战术步）重置攻击机会：恢复本小回合可发起一次攻击
    bHasAttackedThisStep = false;

    // 目标失效校验：目标消失或易主导致任务不合法 → 原地待命，不让兵继续对失效目标行动/崩溃。
    const EMissionTargetState TargetState = ValidateMissionTarget();
    if (TargetState != EMissionTargetState::Valid)
    {
    	UE_LOG(LogVariantStrategy, Log, TEXT("[%s] 任务目标%s，原地待命（%s）"),
    		*GetName(),
    		TargetState == EMissionTargetState::Gone ? TEXT("已消失") : TEXT("阵营冲突/已易主"),
    		*UEnum::GetValueAsString(CurrentMission.Type));
    	AbortMission();
    	return;
    }

    // AI 军队不追逃兵：Attack 任务的目标正在撤退且不在射程内时，放弃追击，
    // 避免"一边跑一边追"的死循环（玩家军队不受影响，由玩家自行决定是否追击）。
    if (Info.OwnerFaction != EHexFaction::Player
        && CurrentMission.Type == EHexMissionType::Attack
        && CurrentMission.TargetEntity
        && !IsInAttackRange(CurrentMission.TargetEntity))
    {
        if (AHexSoldier* Enemy = Cast<AHexSoldier>(CurrentMission.TargetEntity))
        {
            if (Enemy->ShouldRetreat() || Enemy->CurrentMission.Type == EHexMissionType::EnterCity)
            {
                AbortMission();
                return;
            }
        }
    }

    // 编排交给蓝图：每小回合的"读/消费 Waypoints（纯中转）、RerouteToGoal 重路由、走 1 格、
    // 以及 CanActNow() 到达执行位置 Goal（来自 GetStandGoal）后按类型执行交互（开火/建造/占领等）"
    // 由蓝图在 OnTacticalStepEvent 里自行拼装——行动统一走 CanActNow()（Attack 用 IsInAttackRange、其它用 IsAtMissionDestination），
    // 与是否中转正交。移动系统只提供原子接口，不替你做编排。
    OnTacticalStepEvent(SubTurnIndex);
}

void AHexSoldier::TakeDamageAmount(float Damage, AHexEntity* Attacker)
{
	// 已死亡（State==Dead，含正在播死亡动画/已覆灭的单位）不再响应任何伤害：
	// 防止建筑等每小回合仍锁定尸体并对其 TakeDamageAmount，导致死亡动画/受击表现被反复触发。
	// 首次致命命中时 State 仍是 Idle/Moving，正常进入致命分支；此处只拦截"已死后再被打"。
	if (State == EHexSoldierState::Dead)
	{
		return;
	}

	// 军队不扣 HP：Damage(浮点=损失的兵力数)直接以浮点累计扣 Troops（走 ModifyTroops 保留小数，
	// 避免每小回合 RoundToInt 把 0.43 等小数蒸发成 0）。不调基类（基类扣 Runtime.Health 触发城池易主，军队用不上）。
	ModifyTroops(-Damage);
	const int32 NewTroops = GetTroops(); // 展示/逻辑用 int（存活至少 1，阵亡为 0）

	if (NewTroops <= 0)
	{
		// 致命：先播死亡动画（此时小兵 mesh 仍在）。HandleDefeated→PlayDeath 把所有在场小兵逐个走
		// KillMeshWithDeathAnim（播完各自延时销毁，与减员同一套），最后一个兵也有死亡动画；
		// 动画播完后由 TroopVisual::OnDeathAnimFinished 触发 OnDeath（蓝图销毁等）并整队摧毁，
		// 故蓝图 OnDeath 里的 Destroy 不会抢跑动画。
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] TakeDamageAmount: 致命 受损=%f 剩余兵力=%d → 先播死亡动画"),
			*GetName(), Damage, NewTroops);
		FlashRed();
		OnDamageTaken(Damage);
		if (TroopVisual)
		{
			TroopVisual->FlashHit();
		}
		HandleDefeated(Attacker); // → TroopVisual->PlayDeath()（mesh 仍在，逐个播动画；OnDeath 延后到动画结束）
		OnDefeated();
		SetTroops(0);             // 逻辑置 0；此时小兵已由 PlayDeath 移交各自动画定时器，刷新不再误清
	}
	else
	{
		// 普通战斗减员：把"要损失的尾巴 mesh"显式播死亡动画（逐 mesh 战死）。
		// 上文 ModifyTroops 触发的通用刷新只增不删，不会误清这些 mesh；随后 PlayCombatLossDeath
		// 自行把对应 mesh 移出数组并延时销毁。和平调动（出兵/并队/补充）不进此分支。覆灭走 HandleDefeated→PlayDeath。
		if (TroopVisual)
		{
			TroopVisual->PlayCombatLossDeath(NewTroops);
		}
		FlashRed();
		OnDamageTaken(Damage);
		if (TroopVisual)
		{
			TroopVisual->FlashHit();
		}
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] TakeDamageAmount: 受损=%f 剩余兵力=%d"),
			*GetName(), Damage, NewTroops);
	}
}

void AHexSoldier::HandleDefeated(AHexEntity* Attacker)
{
	StopMoving();                       // 停掉可能还在进行的视觉滑行
	State = EHexSoldierState::Dead;     // 置死亡，拒绝一切后续移动/攻击指令

	// 死亡动画起点即通知蓝图：单位即将消失，可在动画一开始就把其详情 UI 关掉（避免动画播着面板还挂着）。
	OnUnitRemoved();

	// 军队小兵播死亡表现（逐 mesh 死亡动画，播完各自延时销毁），随后把 OnDeath（蓝图销毁等）
	// 交由 TroopVisual 在死亡动画播完后再触发——这样蓝图里的 Destroy 不会抢跑死亡动画。
	if (TroopVisual)
	{
		TroopVisual->PlayDeath();
	}
	// 注意：不再在此立即调用 OnDeath()。OnDeath 改由 TroopVisual::OnDeathAnimFinished 在动画播完后触发。
}

void AHexSoldier::SetMission(const FHexMission& InMission)
{
	// 玩家命令书（按回合判定）：每兵每回合至多扣 1 本——
	// 本回合首次对该兵下【真实指令】(非撤令) 扣书；同回合内反复修改/撤令/重下都免费；
	// 跨回合再改则视为新指令、再扣 1 本。出兵(IssueUnit)本身免费，扣书只发生在下达 mission。
	// 敌方部队阵营非玩家、不在此扣书。
	if (Info.OwnerFaction == EHexFaction::Player && InMission.Type != EHexMissionType::Idle)
	{
		UTurnSubsystem* TS = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr;
		const int32 CurTurn = TS ? TS->GetTurnCount() : 0;
		if (LastMissionTurn != CurTurn) // 本回合尚未为该兵下过令 → 新指令，扣书
		{
			if (!TS || !TS->TrySpendPlayerCommand())
			{
				return; // 命令书耗尽，拒绝下达
			}
			LastMissionTurn = CurTurn;
		}
	}
	CurrentMission = InMission;

    // Idle（撤令/无目标）：不必下沉草稿，直接清掉规划，原地待命即可。
    if (InMission.Type == EHexMissionType::Idle)
    {
        preWaypoint.Empty();
        ClearPath();
        return;
    }

    // 下发任务：把规划草稿 preWaypoint 整组"下沉"(sink) 进任务路线 Waypoints，
    // 随后清空草稿，使 Waypoints 成为当前任务唯一进行中的路线。
    Waypoints = preWaypoint;
    preWaypoint.Empty();

    // 立即按"当前位置 → 各 Waypoints → Goal"重建完整执行路径，
    // 保证从下达那一刻起 PlannedPath 就是含末段到 Goal 的完整路线
    // （避免仅预览到末个中转点、而兵越过折线末端继续折返 Goal 的"路径慢一格"）。
    RerouteToGoal();
}

void AHexSoldier::ClearMission()
{
    CurrentMission = FHexMission{};
}

void AHexSoldier::AbortMission()
{
    // 死亡单位拒绝取消（保持死亡态，不能靠撤令复活）
    if (State == EHexSoldierState::Dead) return;

    // 1) 停掉可能正在进行的视觉滑行（同时把 State 重置回 Idle、清空 MovePath）
    StopMoving();
    // 2) 清空规划路径与纯中转点（执行视图 + 指令视图一起清）
    ClearPath();
    // 3) 清空任务，回到默认 Idle 待命（GetActReadiness 将返回 NoMission，兵原地不动）
    ClearMission();
}

EMissionTargetState AHexSoldier::ValidateMissionTarget() const
{
	const EHexMissionType MT = CurrentMission.Type;
	// 无实体目标的任务：Idle 无目标、MoveTo 只认坐标 → 不存在"目标消失/易主"，恒合法。
	if (MT == EHexMissionType::Idle || MT == EHexMissionType::MoveTo)
	{
		return EMissionTargetState::Valid;
	}

	// 目标实体已销毁（被击破/夷平）：UPROPERTY 指针在 GC 后会被置空，PendingKill 期间 IsValid 亦返 false。
	// 池中停用实体（已回收复用，仍存活但隐藏）亦判失效，避免其他兵继续攻击/追向隐藏的复用兵。
	AHexEntity* T = CurrentMission.TargetEntity;
	if (!IsValid(T) || T->bInPool)
	{
		return EMissionTargetState::Gone;
	}

	// 阵营校验：从外交子系统取敌对判定（中立被动、同阵营非敌）。
	UDiplomacySubsystem* Dip = GetWorld() ? GetWorld()->GetSubsystem<UDiplomacySubsystem>() : nullptr;
	const bool bHostile = Dip ? Dip->IsHostileFaction(Info.OwnerFaction, T->Info.OwnerFaction) : true;
	switch (MT)
	{
	case EHexMissionType::Attack:
	case EHexMissionType::Capture:
		// 预期敌对：目标不再是敌对（已变友军/中立）→ 失效
		return bHostile ? EMissionTargetState::Valid : EMissionTargetState::FactionConflicts;
	case EHexMissionType::EnterCity:
	case EHexMissionType::Construct:
		// 预期友方：目标不再是友方（被敌占）→ 失效
		return !bHostile ? EMissionTargetState::Valid : EMissionTargetState::FactionConflicts;
	default:
		return EMissionTargetState::Valid;
	}
}

void AHexSoldier::SetAttackTarget(AHexEntity* Target)
{
    if (Target == nullptr)
    {
        ClearMission();
        return;
    }
    FHexMission Mission;
    Mission.Type = EHexMissionType::Attack;
    Mission.TargetEntity = Target;
    Mission.TargetCoord = Target->GetHexCoord();
    SetMission(Mission);
}

bool AHexSoldier::IsInAttackRange(AHexEntity* Target) const
{
    if (!Target) return false;
    // 六边形距离 <= 射程即算在攻击范围内（近战=相邻，远程天然支持）
    const int32 Dist = UHexMathLibrary::HexDistance(GetHexCoord(), Target->GetHexCoord());
    return Dist <= AttackRange;
}

bool AHexSoldier::IsAtMissionDestination() const
{
	// 待命无目标：原地不动，永远"已到站"（分派走此分支什么都不做）
	if (CurrentMission.Type == EHexMissionType::Idle) return true;

	// 是否到达"任务执行位置"判定：纯位置判定，与任务类型无关——统一委托 GetStandGoal 求落点 Goal
	//（目的地唯一真相，绝不来自 Waypoints；Waypoints 只装纯中转点）。站上 Goal 即"已到任务执行位置"。
	// 本函数只回答"到执行位置了吗"，不替你决定"是否执行任务"：
	// ① 不是"是否该行动"的 gate——是否行动由 GetActReadiness() 判定（CanActNow() 是其 Ready 兼容壳）；
	//    Attack 先走到就位邻格（PlannedPath 走空）、进站且进射程才 Ready，不在迎敌途中提前开火；
	// ② 不是"是否还在赶路"的 gate——赶路看 GetRemainingPath().Num()>0（=PlannedPath，直线移动也非空），
	//    而非 Waypoints（只装手写纯中转点，直线时恒空）；本函数只判位置，区分不了"在起点/赶路中/某中转点"；
	// 是否开火/建造/占领由 GetActReadiness() 统一定义，C++ 不做任务执行编排。
	FHexCoord Goal;
	if (!GetStandGoal(Goal)) return false;

	return GetHexCoord() == Goal;
}

bool AHexSoldier::GetStandGoal(FHexCoord& OutGoal) const
{
	// 待命无中转目的地
	if (CurrentMission.Type == EHexMissionType::Idle) return false;

	// 所有任务类型统一走 ResolveMoveDestination：终点从 mission 取，按 Type 决定被占时策略
	// （Attack 就位敌邻格 / Capture 就位结构邻格 / Construct·MoveTo 落点应空，被占即取消）。
	// 与 IsAtMissionDestination 同源，保证"中转终点"与"到站判定"一致。
	UArmySubsystem* ArmySys = GetWorld()->GetSubsystem<UArmySubsystem>();
	if (!ArmySys) return false;

	AHexEntity* DestEntity = nullptr;
	FHexCoord Goal;
	const EHexMoveResolution Res = ArmySys->ResolveMoveDestination(
		const_cast<AHexSoldier*>(this), Goal, DestEntity);
	if (Res == EHexMoveResolution::BlockedAbort) return false;
	OutGoal = Goal;
	return true;
}


EHexActReadiness AHexSoldier::GetActReadiness() const
{
	// 无任务：原地待命，什么都不做。
	if (CurrentMission.Type == EHexMissionType::Idle)
		return EHexActReadiness::NoMission;

	switch (CurrentMission.Type)
	{
		case EHexMissionType::Attack:
			// 先走完规划路径（迎敌途中、路径未空一律 Moving），到站且进射程才开火——
			// 不再用"进射程即 return Ready"的 early return，否则会跳过 GetRemainingPath 判定，
			// 导致 PlannedPath 残留、敌漂走后被拉回旧路径而非重新接敌。
			if (GetRemainingPath().Num() > 0)
				return EHexActReadiness::Moving;
			// 已到站（路径空）且目标进射程 → 开火
			if (CurrentMission.TargetEntity && IsInAttackRange(CurrentMission.TargetEntity))
				return EHexActReadiness::Ready;
		// 路径走空却不在射程：刚下单未规划 或 敌漂走，都需重新接敌。
		// RerouteToGoal 会按当前敌位重算就位格并重路由（刚下单时 Waypoints/Path 皆空也能直接建路径）。
		return EHexActReadiness::OutOfRange;

		case EHexMissionType::Construct:
		case EHexMissionType::MoveTo:
		case EHexMissionType::EnterCity:
		case EHexMissionType::Capture:
		// 非攻击任务：必须先到执行位置 Goal。还在走 → Moving；路走完未到 → 无路，需重规划。
		//   EnterCity 与 Capture 的落点均由 ResolveMoveDestination 统一求"城外/结构外空闲邻格"
		//   （StopAdjacent，永不踏入被占中心格），故到位判定与 MoveTo 一致：站上 Goal 即 Ready，
		//   不再依赖"路空即到位"的特判，也不会因中心格被占而坐标判等失败。
		//   破城入驻（CaptureCity）/ 友军并入（ResolveEnterCity）由蓝图在 Ready 分支按各自语义处理。
			if (GetRemainingPath().Num() > 0)
				return EHexActReadiness::Moving;
			if (!IsAtMissionDestination())
				return EHexActReadiness::NoPath;
			return EHexActReadiness::Ready;

		default:
			return EHexActReadiness::NoMission;
	}
}

bool AHexSoldier::CanActNow() const
{
	// 兼容壳：等价于 GetActReadiness() == Ready。分不清"赶路中/距离不够"，新代码建议用 GetActReadiness()。
	return GetActReadiness() == EHexActReadiness::Ready;
}

void AHexSoldier::PlayAttack(AHexEntity* Target)
{
    // 仅待命状态、且本小回合尚未攻击过，才可发起攻击表现，避免重入/同小回合重复攻击
    if (State != EHexSoldierState::Idle) return;
    if (bHasAttackedThisStep) return;

    // 敌对判定兜底：非交战阵营（同阵营/盟友/和平）不发起攻击表现，杜绝友军自相残杀。
    // 中立沿用旧意"中立军队也算敌"放行；外交子系统缺失时不拦截。
    if (Target)
    {
        const EHexFaction TF = Target->Info.OwnerFaction;
        if (TF != EHexFaction::Neutral)
        {
            if (UDiplomacySubsystem* Dip = GetWorld()->GetSubsystem<UDiplomacySubsystem>())
            {
                if (!Dip->IsHostileFaction(Info.OwnerFaction, TF))
                {
                    return;
                }
            }
        }
    }

    // 攻击前先面向目标（纯表现，不参任何判定）：保证 OnAttack 触发时朝向正确，
    // 蓝图攻击动画可在此基础上加平滑转身/前冲等表现
    if (Target)
    {
        const FVector Dir = Target->GetActorLocation() - GetActorLocation();
        if (Dir.SizeSquared2D() > KINDA_SMALL_NUMBER)
        {
            const float Yaw = FMath::Atan2(Dir.Y, Dir.X) * (180.f / PI);
            SetActorRotation(FRotator(0.f, Yaw, 0.f));
        }
    }

    // 纯表现：置攻击中 → 消耗本小回合攻击机会 → 通知蓝图播动画/特效 → 回待命（不扣血、不参判定）
    State = EHexSoldierState::Attacking;
    bHasAttackedThisStep = true;
    if (TroopVisual)
    {
        // C++ 自动转发小兵攻击动画（无需蓝图在 OnAttack 里手动连 TroopVisual->PlayAttack）
        TroopVisual->PlayAttack();
    }
    OnAttack(Target);
    State = EHexSoldierState::Idle;
}

// ========== AI 策略（作战姿态）==========

bool AHexSoldier::ShouldRetreat() const
{
    // 仅 Retreat 姿态、且兵力比例跌破阈值才撤；FightToDeath 永远不撤
    return CombatStance == EHexCombatStance::Retreat
        && GetTroopsPercent() < RetreatTroopRatio;
}

AHexCity* AHexSoldier::FindRetreatCity() const
{
    // 退到最近己城；但优先选"有空位"的城，避免退进满员城被 SetTroops 封顶、把逃出来的兵白白蒸发。
    // 实在没有空位城时，退回最近城（好歹撤下来，不在原地送死）。
    UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
    if (!MapSys)
    {
        return nullptr;
    }
    AHexCity* BestWithRoom = nullptr;
    float BestRoomDist = TNumericLimits<float>::Max();
    AHexCity* BestAny = nullptr;
    float BestAnyDist = TNumericLimits<float>::Max();
    for (AHexCity* City : MapSys->GetCitiesOfFaction(Info.OwnerFaction))
    {
        if (!City)
        {
            continue;
        }
        const float D = static_cast<float>(UHexMathLibrary::HexDistance(GetHexCoord(), City->GetHexCoord()));
        if (D < BestAnyDist)
        {
            BestAnyDist = D;
            BestAny = City;
        }
        const bool bHasRoom = (City->MaxTroops <= 0) || (City->GetTroops() < City->MaxTroops);
        if (bHasRoom && D < BestRoomDist)
        {
            BestRoomDist = D;
            BestWithRoom = City;
        }
    }
    return BestWithRoom ? BestWithRoom : BestAny;
}

// ========== 军队视觉（转发给 UTroopVisualComponent）==========

void AHexSoldier::OnTroopsSilentlyLost(int32 LostCount)
{
    if (TroopVisual)
    {
        TroopVisual->SilentlyRemoveTroops(LostCount);
    }
}

void AHexSoldier::OnTroopsChanged_Refresh(int32 NewTroops)
{
    // 兵力变化 -> 转发给视觉组件刷新小兵（参数未用，仅用于匹配委托签名）
    if (TroopVisual)
    {
        TroopVisual->RefreshTroopMeshes();
    }
}

