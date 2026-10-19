// HexSoldier.cpp

#include "HexSoldier.h"
#include "TroopVisualComponent.h" // 军队视觉：自动按兵力生成小兵（独立组件）
#include "HexMapSubsystem.h"   // 移动后更新格子占用 / FindPath
#include "TurnSubsystem.h"     // 订阅 OnTurnAdvanced，每回合执行行动
#include "MissionRule.h"       // 按任务类型取规则（ValidateMissionTarget 不再自己 switch）
#include "HexMathLibrary.h"    // IsInAttackRange 用 HexDistance
#include "ArmySubsystem.h"     // GetStandGoal 的 Attack 就位：ResolveMoveDestination / ResolveEnterCity
#include "HexCity.h"           // AHexCity 完整定义（原靠 ArmySubsystem.h 透传；ArmySubsystem.h 改前向声明后显式声明）
#include "DiplomacySubsystem.h" // 阵营敌对判定 IsHostileFaction
#include "HexActionLogSubsystem.h" // 军队行动谱：写谱目标
#include "HexOperationLog.h" // 操作谱（纯 debug）：记录玩家/AI 下的令
#include "HexCommand.h" // 指令谱（回放用）：指令基类 + 谱入口 HexCommandLog
#include "HexCommandOrder.h" // 下令这一种指令（字段 + 它自己的"喂回"）
#include "HexCommandAbortMission.h" // 撤令清路这一种指令
#include "HexCommandSetPolicy.h" // 途中改军队策略（姿态 / 遇敌处置）这一种指令
#include "HexCommandOccupyRegion.h" // 占领脚下区域这一种指令
#include "MessageSubsystem.h" // 断粮战报（补给线被切断/恢复时提示玩家）
#include "ConfigInject.h"     // 兵种表（[SoldierTypes] 段）：兵种类型 → 蓝图类
#include "UObject/UObjectGlobals.h" // StaticLoadClass
#include "VariantStrategyLog.h" // LogVariantStrategy 统一日志类别

// 本次小回合是不是"手动步进"（回车 / 回放驱动器）—— 是的话跳过演出（滑行、死亡动画都不播）。
// 规则只有一条：**跳不跳演出，跟随推进方式**（手动步进=快速看结果；时钟流式=正常演）。
// 没有任何开关或配置项 —— 少一个状态就少一类"怎么又出表现 bug"。
static bool IsFastForwardPresentation(const UWorld* World)
{
	const UTurnSubsystem* TurnSys = World ? World->GetSubsystem<UTurnSubsystem>() : nullptr;
	return TurnSys && TurnSys->bSubTurnWasManualStep;
}

AHexSoldier::AHexSoldier()
{
	// 士兵每帧需要插值移动，必须开启 Tick（基类 AHexEntity 默认关掉了）
	PrimaryActorTick.bCanEverTick = true;
	// 默认不空转；调用 ExecuteMove 时再 SetActorTickEnabled(true) 启动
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

	// 移动值：出生即发满本回合额度。
	// 为什么必须在这里发：本兵多半是在【回合中途】造出来的（玩家下令出兵 / AI 阶段出兵），
	// 而那时 OnTurnAdvanced 早就广播过了 —— 它这一整个大回合都收不到 OnNewTurn。
	// 若初值留 0，本回合下的移动令会因"余额不足"一格都走不动（要等下一回合才正常）。
	// 注意这里是【赋值】不是累加，所以回合开始时 OnNewTurn 再发一次也没有副作用。
	MovePointsRemaining = MovePointsPerTurn;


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
    // 销毁也算"演完"：Actor 都没了，演出项不能再压着钟（漏了这一步 = 回合永久卡死）。
    SetMovePresentationHold(false);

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

void AHexSoldier::AppendAction(EHexActionType Type, const FHexCoord& InFrom, const TArray<FHexCoord>& InWayCoords,
                               AHexEntity* Target, const FVector& Focus, const FString& Note)
{
    // 【逻辑侧】写谱：只追加、不通知任何人——表现层自己会来读，逻辑不等它。
    const UTurnSubsystem* TurnSys = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr;

    FHexAction Rec;
    Rec.Turn = TurnSys ? TurnSys->GetTurnCount() : 0;
    Rec.SubTurn = TurnSys ? TurnSys->GetSubTurnIndex() : 0;
    Rec.Type = Type;
    Rec.Actor = this;                 // 全局谱靠它筛出"哪一条是我做的"
    Rec.FromCoord = InFrom;           // 从哪出发（排查"谁抢了谁的格"必需）
    Rec.WayCoords = InWayCoords;
    Rec.TargetEntity = Target;
    Rec.FocusLocation = Focus;
    Rec.Note = Note;                  // 人类可读补充（兵力/任务描述），排查用

    // ① 写进全局棋谱（本大回合一副，所有单位的动作混在一条时间线上）
    if (UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr)
    {
        LogSys->Append(Rec);
    }

    // ② 过渡期：本地队列暂留，供现有表现层消费。
    //    下一步（S1b）会把表现层改成直接读全局棋谱（按 Actor 筛 + 游标），届时这段删掉。
    //
    // ★ 只放"有戏可演"的记录（当前仅 Move，它带路点要滑行）。
    //   Mission / Spawn / Damaged / Died 这些是纯事件、没有表现要播（AdvanceMoveVisual 本来就会
    //   丢弃无路点的队首记录），放进表现队列纯属有害：
    //   PendingDespawn 用 ActionLog.Num()==0 当"表现演完没有"的闸门来决定能否回收 Actor——
    //   队列里一旦留下永远不会被消费的记录，单位就会卡在场上不被回收。
    //   判据用"有路点"而不是只看类型：只按类型过滤会留下"空路径的 Move"这类永远不被消费的记录。
    if (Type == EHexActionType::Move && InWayCoords.Num() > 0)
    {
        ActionLog.Add(MoveTemp(Rec));
    }
}

void AHexSoldier::SetMovePresentationHold(bool bHold)
{
    // 幂等：只有状态真的翻转才去登记/交差。少了这道闸，重复 Add 会把回合永久压死。
    if (bMoveHoldActive == bHold)
    {
        return;
    }

    UWorld* W = GetWorld();
    UTurnSubsystem* TurnSys = W ? W->GetSubsystem<UTurnSubsystem>() : nullptr;
    if (!TurnSys)
    {
        return;   // 没有回合系统（测试关卡）：退化为原来的自由播放，不登记
    }

    // 带单位名，排查"回合不动了"时一眼看出是谁还没演完。
    const FName Reason(*FString::Printf(TEXT("移动:%s"), *GetName()));
    if (bHold)
    {
        TurnSys->AddSubTurnHold(Reason);
    }
    else
    {
        TurnSys->RemoveSubTurnHold(Reason);
    }
    bMoveHoldActive = bHold;
}

void AHexSoldier::BeginMoveVisual(const FHexCoord& InFrom, const TArray<FHexCoord>& InPath)
{
    // 【快进/回放】跳过演出：**不写棋谱、不开 Tick、不播滑行**，直接把 Actor 对齐到逻辑坐标，
    // 然后走 CompleteMove 这套正常收口（快进 / 正常两条路共用一份收尾，不会分歧）。
    // 为什么"吸附"是精确对齐而不是近似：逻辑坐标在 ExecuteMove 结算阶段就已经是终点真相
    // （见 ExecuteMove 注释），所以任何时刻都能直接对齐，不需要补播中间每一步。
    // 注意跳过的是"演出"，不是"显示"：经过格的颜色在这里一次性补齐（正常路径是走到那格时刷，结果相同）。
    if (IsFastForwardPresentation(GetWorld()))
    {
        if (UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr)
        {
            for (const FHexCoord& C : InPath)
            {
                MapSys->RefreshTileFactionVisual(C);
            }

            FVector Dest = GetActorLocation();
            MapSys->GetTileWorldLocation(GetHexCoord(), Dest);
            SetActorLocation(Dest);
        }
        CompleteMove();
        return;
    }

    // 【表现侧】开始播：把逻辑刚结算出的这一段路径写成一条棋谱记录，然后开 tick 让它自己播。
    // 注意：逻辑坐标/占用已在 ExecuteMove 结算阶段定死，这里只动眼睛，不参任何判定。
    AppendAction(EHexActionType::Move, InFrom, InPath, nullptr, FVector::ZeroVector);

    State = EHexSoldierState::Moving;
    SetActorTickEnabled(true);
    SetMovePresentationHold(true);   // 登记演出：播完前不进下一小回合
    if (TroopVisual)
    {
        TroopVisual->PlayMove(); // 兵开始移动 → 切移动循环动画（未配则维持 idle）
    }
}

void AHexSoldier::AdvanceMoveVisual(float DeltaTime)
{
    // 【表现侧】消费棋谱：朝队首记录的下一个路点匀速滑行，并在【真正走到该格时】刷该格底色。
    // 只读 ActionLog，不回写任何逻辑状态——唯一的例外是刷底色，那是显示不是归属。
    // 队首记录的路点走完就弹掉；整条走完就丢记录；谱空则收尾。

    // 防御：丢掉没有路点的记录（不该出现，但别让表现卡死在空记录上）
    while (ActionLog.Num() > 0 && ActionLog[0].WayCoords.Num() == 0)
    {
        ActionLog.RemoveAt(0);
    }
    if (ActionLog.Num() == 0)
    {
        CompleteMove();
        return;
    }

    UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;

    const FHexCoord NextCoord = ActionLog[0].WayCoords[0];
    FVector Target;
    if (!MapSys || !MapSys->GetTileWorldLocation(NextCoord, Target))
    {
        // 解析不出世界坐标（格被移除等）：丢掉这个路点，别让表现卡死
        ActionLog[0].WayCoords.RemoveAt(0);
        return;
    }

    const FVector Cur = GetActorLocation();
    const FVector Delta = Target - Cur;
    const float Dist = Delta.Size();

    // 速度为 0（或无效）= 瞬间到位
    const float Step = (MoveSpeed > KINDA_SMALL_NUMBER)
        ? (MoveSpeed * DeltaTime)
        : TNumericLimits<float>::Max();

    if (Dist <= Step + KINDA_SMALL_NUMBER)
    {
        // 走到了：吸附到格心 → 弹出该路点 → 【刷该格底色】
        // 染色必须在这里发生（而不是逻辑结算时），否则颜色会抢在军队移动表现前面。
        SetActorLocation(Target);
        MapSys->RefreshTileFactionVisual(NextCoord);

        ActionLog[0].WayCoords.RemoveAt(0);
        if (ActionLog[0].WayCoords.Num() == 0)
        {
            ActionLog.RemoveAt(0);
        }
        if (ActionLog.Num() == 0)
        {
            CompleteMove();
        }
        return;
    }

    // 还在半路：按速度前进一步，并面向前进方向（瞬间对齐即可，无需平滑转身）
    SetActorLocation(Cur + Delta / Dist * Step);
    if (Delta.SizeSquared2D() > KINDA_SMALL_NUMBER)
    {
        const float Yaw = FMath::Atan2(Delta.Y, Delta.X) * (180.f / PI);
        SetActorRotation(FRotator(0.f, Yaw, 0.f));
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

void AHexSoldier::FinishPresentationAndHide()
{
    bCorpsePerforming = false;
    SetActorHiddenInGame(true);
}

void AHexSoldier::CompleteMove()
{
    // 演出播完 = 交差。必须放在下面 !IsOnBoard() 的 return 之前，
    // 否则"进城并入后回收"这条路径会漏交，回合就被永久压住。
    SetMovePresentationHold(false);

    State = EHexSoldierState::Idle;
    SetActorTickEnabled(false);

    // 逻辑上已离场（如进城并入）：**入池已在逻辑离场那一刻做完了**（PendingDespawn → ReleaseToPool），
    // 这里只收表现 —— 走到头了就走统一收尾，恢复"池中兵应当隐藏"的不变量（VerifyPool 会查）。
    if (!IsOnBoard())
    {
        FinishPresentationAndHide();   // 收尾 = 清演出标记 + 隐藏（唯一写法）
        ReleaseToPool();   // 幂等兜底（例如蓝图直接叫了 CompleteMove）：已入池则空操作
        return;
    }

    if (TroopVisual)
    {
        TroopVisual->PlayIdle(); // 兵停下 → 回 idle 循环
    }

    // 【2026-09-18】原在此处的 OnMoveFinished（等滑行播完才通知）早已移走，钩子本身也已删除。
}



void AHexSoldier::ExecuteMove()
{
    if (!IsOnBoard()) return; // 池中 / 逻辑上已离场：不再行动

    // 【已删除】原来这里有 `if (State != Idle) return;`（滑行中整步跳过 + 记一条"移动未结算"）。
    // 为什么删：State 是**表现**状态（滑行中），拿它当逻辑闸门，等于让"这一步算不算数"取决于
    // 动画播没播完 —— 实测已复现：
    //   · 播动画 → 那一拍的行动被静默丢掉，兵少走一格、少打一次；
    //   · 不播动画（快进/回放）→ 兵瞬移、永远 Idle，从不丢步。
    // 同一份指令谱，只拨"播不播动画"，就能跑出两个不同的战场。
    // 本函数自身的把关已够：!IsOnBoard() + 路径空判 + 下面按 MovePointsRemaining 与
    // MaxTilesPerSubTurn 逐格扣额度（余额不足会自己停，并记"[寻路] 移动未结算 原因=余额不足"）。
    if (PlannedPath.Num() == 0)
    {
        return;
    }

    UHexMapSubsystem* MapSys = GetWorld()->GetSubsystem<UHexMapSubsystem>();
    AHexGridManager* Grid = MapSys ? MapSys->GetGridManager() : nullptr;

    // ========== 本回合走几格：按"进入格的代价"扣移动值 ==========
    // 移动值按大回合发放（MovePointsPerTurn，大回合开始回满）；每进入一格扣
    // GetEdgeCost(当前格→该格)（= 地形代价 + 坡度加价，与 A* 用同一套代价，不会"算路绕坡、走路直穿"）。
    // 剩余不足以进下一格就停：余量保留，本回合后续小回合接着用，下个大回合再补满。
    const FHexCoord StartCoord = GetHexCoord();   // 棋谱要记"从哪出发"，供事后排查
    FHexCoord Cursor = StartCoord;
    const float BalanceBefore = MovePointsRemaining;  // 结算前余额：回答"为什么这一步突然走了 6 格"的关键数

    TArray<FHexCoord> Segment;
    TArray<float> Costs;     // 逐格代价（进谱用，解释这次为什么只走得了这么多格）
    bool bBlocked = false;   // 是否因"下一格被别的实体占住"而停下
    bool bHitSpeedCap = false; // 是否因"本小回合格数已达上限"而停下
    while (PlannedPath.Num() > 0)
    {
        // ★ 速度上限：每小回合最多前进 MaxTilesPerSubTurn 格。
        //   机动总额是本回合一次性发满的（见 OnNewTurn），没有这道闸门就能一步把整回合额度花光 ——
        //   那正是玩家看到的"突然连跑 7 格"。总额管"这回合最多走多远"，这道闸门管"一步最多走几格"。
        if (Segment.Num() >= FMath::Max(1, MaxTilesPerSubTurn))
        {
            bHitSpeedCap = true;
            break;
        }

        const FHexCoord Next = PlannedPath[0];

        // ★ 逐格复查占用：规划路径是"下单那一刻"算的，执行时占用可能已经变了（别的兵先到了）。
        //   必须在这里截断——否则会长驱直入到别人占住的格子上：UpdateEntityCell 会静默拒绝迁移
        //   （逻辑坐标不动），但表现照常滑过去、涂色照常写 → "两个兵视觉上站在同一格"。
        if (MapSys)
        {
            if (AHexEntity* Blocker = MapSys->GetEntityAt(Next))
            {
                if (Blocker != this)
                {
                    bBlocked = true;
                    UE_LOG(LogVariantStrategy, Warning,
                        TEXT("[寻路] %s ExecuteMove: 下一格 (%d,%d) 已被 %s 占住，本小回合到此为止。"),
                        *GetName(), Next.Q, Next.R, *Blocker->GetName());
                    break;
                }
            }
        }

        const float Cost = Grid ? Grid->GetEdgeCost(Cursor, Next) : 1.f;

        if (Cost > MovePointsRemaining + KINDA_SMALL_NUMBER)
        {
            break; // 移动值不够进这一格 → 就地停下（余量保留）
        }

        MovePointsRemaining -= Cost;
        Segment.Add(Next);
        Costs.Add(Cost);
        PlannedPath.RemoveAt(0); // 逐格消费规划路径（走过的部分即时移除，续走余下）
        Cursor = Next;
    }

    if (Segment.Num() == 0)
    {
        // 被占住导致一格都走不动：就地重路由绕开（这正是 RerouteToGoal 的既有用途）。
        // 不重路由的话，规划路径头会被永久挡住 → 单位卡死在原地。
        if (bBlocked)
        {
            RerouteToGoal();
        }
        // 一格都没走成也要留痕：否则谱上只剩"余额一直在涨"，看不出是被占住还是余额真不够。
        AppendAction(EHexActionType::EnterTile, StartCoord, TArray<FHexCoord>(), nullptr, FVector::ZeroVector,
            FString::Printf(TEXT("[寻路] 移动未结算 原因=%s 余额=%.2f"),
                bBlocked ? TEXT("前路被占") : TEXT("余额不足"), MovePointsRemaining));
        return; // 本小回合原地待命
    }

    // 校验这一段格子都能解析出世界坐标（格不存在/无效则放弃本次移动）。
    // 这里只是校验：棋谱记的是【格子坐标】，世界位置由表现层自己解析。
    for (const FHexCoord& Coord : Segment)
    {
        FVector Loc;
        if (!MapSys || !MapSys->GetTileWorldLocation(Coord, Loc))
        {
            UE_LOG(LogTemp, Warning, TEXT("[寻路] %s ExecuteMove 含无效格 (%d,%d)，放弃本次移动"),
                *GetName(), Coord.Q, Coord.R);
            return;
        }
    }

    // ========== 逻辑结算（瞬间、原子化，不跟时间轴）==========
    // 1) 规划路径已在上面的移动力循环里逐格消费，这里不重复扣。

    // 2) 格子占用一次性提交到终点（逻辑真相立即到终点；任何查询此刻起都认终点）
    const FHexCoord FinalCoord = Segment.Last();
    if (MapSys)
    {
        MapSys->UpdateEntityCell(this, FinalCoord);
    }

    // 2.5) 移动结算进谱：回答"这一步为什么走了这么多格"。
    //   段长 = 本次消费的格数，正常应 ≤ MaxTilesPerSubTurn（超了说明速度上限没生效）。
    //   结算前余额 = 本回合剩余机动。额度一次性发满、用不完作废，所以它只会单调减少 ——
    //   若看到"结算前余额"比 MovePointsPerTurn 还大，说明有地方又在往回注入了。
    //   逐格代价用来排除"贵地形"这类正常原因；停因直接说明是被谁拦下的。
    //   注：本条 Type=EnterTile 且带路点，表现队列只收 Move（见 AppendAction），不会干扰滑行。
    {
        FString CostStr;
        for (const float C : Costs)
        {
            CostStr += FString::Printf(TEXT("%s%.1f"), CostStr.IsEmpty() ? TEXT("") : TEXT(","), C);
        }

        // 停因优先报"速度上限"：它是本次的主动刹车，比"余额不足"更能说明问题。
        const TCHAR* StopReason = bBlocked
            ? TEXT("前路被占")
            : (bHitSpeedCap ? TEXT("速度上限")
                : (PlannedPath.Num() == 0 ? TEXT("路径已尽") : TEXT("余额不足")));

        AppendAction(EHexActionType::EnterTile, StartCoord, Segment, nullptr, FVector::ZeroVector,
            FString::Printf(TEXT("移动结算 段长=%d(本步上限%d) 结算前余额=%.2f 结算后余额=%.2f 代价=[%s] 停因=%s"),
                Segment.Num(), MaxTilesPerSubTurn, BalanceBefore, MovePointsRemaining, *CostStr, StopReason));
    }

    // 3) 涂色即归属的唯一来源：本小回合踩过的每一格都涂成己方（兵站线本体，持久保存、不会回弹）。
    //    【2026-09-18】循环里原有的 OnEnterTile(C) 蓝图钩子已删（0 命中，无人消费）。
    if (MapSys)
    {
        // 【地块一致性 · 2026-09-24】行军涂色也要过"这一片格能不能涂"的**唯一判据**：
        //   别阵营设施（农田/市场/箭塔…）脚下的那格**不许涂**。
        // 为什么原来会错：城扩散与区域占领都有这条判据，唯独行军涂色逐格无条件刷 ⇒
        //   走过别人的农田就把那格刷成自己的色，于是"格是我的、房是别人的"（用户实测看到的错位）。
        // 行军**不接管**别人的设施（路过就抢房太野）：不涂它，也不动它 —— 地、房都保持原样即一致。
        // 注：不为涂色单独写谱——颜色是显示，能从本步已有的 Move 记录推出来。
        const TArray<FHexCoord> Pantable = MapSys->FilterPaintableTiles(Segment, Info.OwnerFaction);
        for (const FHexCoord& C : Pantable)
        {
            // 行军涂色：沿途格持久归己方——这就是兵站/补给线的本体。
            // 纯本地写入、不做全图重算：归属不会再因连通性变化而整片翻色；
            // 是否被"切断"由 IsUnitSupplied 只读判定（后果是部队 debuff，不是改颜色）。
            MapSys->SetTileFaction(C, Info.OwnerFaction, /*bRefreshVisual=*/false);
        }
    }

    // 4) 移动后查一次补给线：领地已随行军扩展/被占，连通态可能翻转（连上母城 / 被敌切断）
    CheckSupply();

    // 5) 中转点清理：本步【经过】的格命中 Waypoints 队头即视为已抵达，从队头顺序弹出。
    //    Waypoints 只保留尚未抵达的中转点（RunMissionStep 每小回合拿它重路由）。
    //
    //    ★ 为什么不能只比对落点（原写法 `FinalCoord == Waypoints[0]`）—— 已实测的"反复横跳"：
    //    一小回合最多走 MaxTilesPerSubTurn(2) 格，中转点若落在本步的【中间】格上，落点就不是它
    //    ⇒ 永远弹不掉 ⇒ Waypoints 里留下一个【已经在身后】的点；而 RunMissionStep 每个小回合都
    //    无条件 RerouteToGoal()，重建出的路是"先回头去那个中转点 → 再去目标" ⇒ 兵转身走回去，
    //    可能又跨过它、落点仍不是它 ⇒ 无限往返，机动额度全烧在这条回头路上。
    //    实测证据（Saved/Logs/DreamProject.log 2026-09-20 09:22 与 09:25 两次运行）：
    //      `EnterTile 起于(0,1) 路点=2 止于格(0,1) 余额=4.00→2.00 代价=[1.0,1.0]`
    //      —— 起=止、净位移 0，却扣掉 2 点；且实体指纹连续多个小回合完全相同。
    //
    //    按"经过"消费仍然守住原不变式：中转点是路径上的【顺序点】，本步经过它 = 已经过它，
    //    所以只要从队头顺序弹（走一步可能跨过多个），就不会误删还没走到的后续点。
    //    起点也要算进来：兵可能已经站在中转点上（例如下单时那一点就在脚下），
    //    此时 RebuildPathThrough 会跳过它（WP==From 不产生段），永远不"经过"它。
    if (Waypoints.Num() > 0 && StartCoord == Waypoints[0])
    {
        Waypoints.RemoveAt(0);
    }
    for (const FHexCoord& Passed : Segment)
    {
        if (Waypoints.Num() > 0 && Passed == Waypoints[0])
        {
            Waypoints.RemoveAt(0);
        }
    }

    // ========== 逻辑事件在此刻广播 ==========
    // 走到这里，本小回合的位移**逻辑**已全部结算完（占格、进格事件、扣额度、清中转点），
    // 所以"移动完成"就在这一刻通知 —— 与滑行播没播完无关。
    // 为什么不能放在 CompleteMove（表现收尾）：那边快进时同拍触发、有动画时等滑行播完，
    // 而且被 StopMoving 打断的那次**根本不触发**。实测同一份谱两趟：这条事件 1618 次 vs 1387 次、
    // 同一拍内先后次序还相反（一趟正序一趟倒序），状态随即从 T9/S2 起分叉。
    if (const UTurnSubsystem* EvTS = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr)
    {
        UE_LOG(LogVariantStrategy, Log, TEXT("[事件时刻] T%d/S%d 移动收尾→OnMoveFinished %s 演出=%s"),
            EvTS->GetTurnCount(), EvTS->GetSubTurnIndex(), *GetName(),
            EvTS->bSubTurnWasManualStep ? TEXT("快进") : TEXT("正常"));
    }
    // 【2026-09-18】原 OnMoveFinished() 蓝图钩子已删（全资产 0 命中）。

    // ========== 表现（后行）：把本小回合的路径写进行为谱，由表现层按自己的节奏消费 ==========
    // 只写格子坐标；底色刷新也交给表现层（AdvanceMoveVisual 走到该格时刷）。
    // 记上起点 StartCoord：棋谱要能回答"从哪到哪"，否则事后无法还原"谁在哪一步抢了谁的格"。
    BeginMoveVisual(StartCoord, Segment);
}

void AHexSoldier::StopMoving()
{
    // 中断也算"演完"：剧本作废不演了，照样要交差（死亡 / 撤令 / 换兵重建都会走这里）。
    SetMovePresentationHold(false);

    // 逻辑喊停：未播完的棋谱作废，不再继续摆。
    // 但【已经写进归属的格】必须补刷显示——否则那些格子会永远停在旧颜色（逻辑上已是己方）。
    if (UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr)
    {
        for (const FHexAction& A : ActionLog)
        {
            for (const FHexCoord& C : A.WayCoords)
            {
                MapSys->RefreshTileFactionVisual(C);
            }
        }

        // 表现吸附到逻辑所在格：逻辑是真相，不允许"停在格子中间"
        // （否则下次移动会从偏移位置起步，视觉与格子越走越偏）。
        FVector LogicalLoc;
        if (MapSys->GetTileWorldLocation(GetHexCoord(), LogicalLoc))
        {
            SetActorLocation(LogicalLoc);
        }
    }
    ActionLog.Empty();

    State = EHexSoldierState::Idle;
    SetActorTickEnabled(false);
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
    // 【已删除】原来这里有 `if (State != Idle) return;`（滑行中不接受追加）。
    // 为什么删：与 ExecuteMove 同因 —— State 是表现状态，拿它当逻辑闸门会让"路线能不能拼接"
    // 取决于动画播没播完。真正该拦的是"已死亡 / 已离场"（下面这道）。
    if (!IsOnBoard()) return;   // 池中 / 逻辑上已离场：不接受追加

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

bool AHexSoldier::IsGoalBoxedIn(const FHexCoord& Goal) const
{
    UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
    if (!MapSys)
    {
        return true;
    }
    for (const FHexCoord& N : UHexMathLibrary::GetHexNeighbors(Goal))
    {
        // 有可进的邻格（我自己站的格也算）→ 不算围死；一个都没有 = A* 连靠都靠不近。
        if (N == GetHexCoord() || (MapSys->IsCellFree(N) && !MapSys->GetEntityAt(N)))
        {
            return false;
        }
    }
    return true;
}

bool AHexSoldier::FindApproachStep(const FHexCoord& Goal, FHexCoord& OutStep) const
{
    UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
    if (!MapSys)
    {
        return false;
    }
    const FHexCoord From = GetHexCoord();
    int32 BestD = UHexMathLibrary::HexDistance(From, Goal);
    bool bFound = false;
    for (const FHexCoord& N : UHexMathLibrary::GetHexNeighbors(From))
    {
        if (!MapSys->IsCellFree(N) || MapSys->GetEntityAt(N))
        {
            continue;   // 不可站 / 被占
        }
        const int32 D = UHexMathLibrary::HexDistance(N, Goal);
        if (D < BestD)
        {
            BestD = D;
            OutStep = N;
            bFound = true;
        }
    }
    return bFound;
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
            UE_LOG(LogVariantStrategy, Warning,
                TEXT("[寻路] %s RebuildPathThrough 中转段 (%d,%d)->(%d,%d) 无路，放弃重建（PlannedPath 保持原样）"),
                *GetName(), From.Q, From.R, WP.Q, WP.R);
            return;
        }
        NewPlan.Append(Leg);
        From = WP;
    }

    if (bIncludeGoal)
    {
        // 末段补到执行位置 Goal（目的地唯一真相）。Goal==From 则不补末段；
        // GetStandGoal 失败也【不补】——但那通常是异常，必须留痕：
        // 不补末段时若 NewPlan 只有中转段（或为空），PlannedPath 就是空的，
        // 而 GetActReadiness 对"路径空 + 人没到 Goal"返回 NoPath → 单位原地卡死、每小回合重试无果。
        FHexCoord Goal;
        if (!GetStandGoal(Goal))
        {
            // Idle 无目标会走这里，属正常，不报。
            if (CurrentMission.Type != EHexMissionType::Idle)
            {
                UE_LOG(LogVariantStrategy, Warning,
                    TEXT("[寻路] %s 取执行位置失败（落点被占/任务已取消），不补末段；"
                         "若中转段也为空 → PlannedPath 为空 → 会一直 NoPath 卡死"),
                    *GetName());
            }
        }
        else if (Goal != From)
        {
            // 目标被围死 → A* 必不可达，先判掉（否则每小回合撞一次墙、刷一条"不可达"）。
            TArray<FHexCoord> Leg = IsGoalBoxedIn(Goal) ? TArray<FHexCoord>() : FindLeg(From, Goal);
            if (Leg.Num() == 0)
            {
                // 到不了目标：也要往目标附近靠 —— 朝目标方向走一格（贪心单步），别原地杵着。
                FHexCoord Step;
                if (FindApproachStep(Goal, Step))
                {
                    Leg = FindLeg(From, Step);
                }
            }
            if (Leg.Num() == 0)
            {
                UE_LOG(LogVariantStrategy, Log,
                    TEXT("[寻路] %s 末段到 Goal (%d,%d) 不可达且无法逼近，本轮原地不动（PlannedPath 保持原样）"),
                    *GetName(), Goal.Q, Goal.R);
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

void AHexSoldier::OnReleased()
{
	Super::OnReleased();

	// 【池化 ≡ 新建】离场即"不在场上"，与 EndPlay 同款收尾（EndPlay 里那句注释写着：
	// 漏了这一步 = 表现压钟的计数不回落 = 回合永久卡死）。复用复活时由 ResetForReuse 重新计。
	SetMovePresentationHold(false);

	// 【池化 ≡ 新建 · 第 1 半：离场退订】
	// 池复用**不会重跑 BeginPlay**，所以 BeginPlay 里那次 AddDynamic 在 OnSubTurn 委托数组里的
	// **排位**会被带进下一世；而小回合正是按这个排位派发的 ⇒ 复用兵可能排在"比它晚出生"的单位前面，
	// 两个单位争同一格时谁先谁后随之翻转 → 走向分叉。
	// 实测（只把池取法从后进先出改成先进先出，未改任何规则/数值）：30 回合长谱 T8/S2 起 262 条分叉。
	// 这里退订，ResetForReuse 里重新订阅 → 每次激活的排位都等同于"新建"（= 排到队尾）。
	if (UWorld* W = GetWorld())
	{
		if (UTurnSubsystem* TurnSys = W->GetSubsystem<UTurnSubsystem>())
		{
			TurnSys->OnTurnAdvanced.RemoveDynamic(this, &AHexSoldier::OnNewTurn);
			TurnSys->OnSubTurn.RemoveDynamic(this, &AHexSoldier::OnTacticalStep);
		}
	}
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
	MovePointsRemaining = MovePointsPerTurn;                  // 出生即发满（池复用=重新出生，理由同 BeginPlay）
	SetPresence(EHexPresence::OnBoard);                       // 复用者重新在场

	// 【实测漏点修复】补给状态必须显式复位。默认值是 true，而它只由 CheckSupply() 在**值发生翻转**时
	// 才写（并因此触发蓝图 OnSupplyChanged 施加/撤销 debuff）。上一世断粮阵亡 → 复用者带 false 出生
	// → 若新落点也断粮，值没有翻转 ⇒ 蓝图那条事件根本不触发，"新建时该施加的 debuff"在复用者身上
	// 被静默跳过 → 同一场战斗的伤害/结果不同 → 长谱首差恰好落在 trp(兵力) 通道。
	// 自检证据：LIFO / FIFO 两趟都打出 [复用自检] ... bSupplied=false(断粮状态被继承)。
	bSupplied = true;
	StopMoving();                                             // 内含棋谱清空 + 补刷显示 + 吸附逻辑位置

	// 视觉复位：按新兵力重建小兵（Info.InitialTroops 已由基类 Init 设好），回到 idle 循环
	if (UTroopVisualComponent* TV = TroopVisual)
	{
		// 先作废"上一具尸体的死亡收尾"：复用发生在旧尸体演出结束之前时，那条回调会打到这个新兵身上
		// （误隐藏 / 误收尾）。CancelPendingDeath 清定时器 + 翻代数，双保险。
		TV->CancelPendingDeath();
		TV->RefreshTroopMeshes(true);
		TV->PlayIdle();
	}
	// 重新触发蓝图上色（阵营可能变了），等价 BeginPlay 末尾的 OnEntityVisualReady
	OnEntityVisualReady();

	// 【池化 ≡ 新建 · 第 2 半：重新订阅（必须排在队尾）】
	// 与 BeginPlay 的订阅、OnReleased 的退订成对。放在最后是有意的：让"复用兵"的派发排位
	// 与"新建兵"完全一致 —— 即"当前这次激活"的顺序，而不是上一次出生时的旧排位。
	if (UWorld* W = GetWorld())
	{
		if (UTurnSubsystem* TurnSys = W->GetSubsystem<UTurnSubsystem>())
		{
			TurnSys->OnTurnAdvanced.AddDynamic(this, &AHexSoldier::OnNewTurn);
			TurnSys->OnSubTurn.AddDynamic(this, &AHexSoldier::OnTacticalStep);
		}
	}

	// 【复位覆盖度自检】上面这份清单 = "复用 ≡ 新建"的契约。它漏清任何一个字段，复用者就会带着
	// 上一世的值进入新生命 —— 而这类不等价会直接改走向（实测：只把池取法 LIFO→FIFO，长谱 T9/S2
	// 起 250 条分叉）。这里把契约里**只能靠人记**的部分变成机器断言：
	//   · 已知漏点：bSupplied（断粮标记，默认 true，由 CheckSupply 写）——本函数此前没复位它；
	//   · 观察窗口：ActionLog 靠 StopMoving() 间接清空（若哪天 StopMoving 改了实现，这里会报）；
	//   · 兜底：bCorpsePerforming 只在 TroopVisual 有效时才被 CancelPendingDeath 清掉。
	// 只读断言、不改任何状态：诊断与修复分开（先看清漏什么，再决定怎么补）。
	// 资源库存也必须等于"类默认"（新建 Actor 拿到的就是 CDO 的 Stockpile）——这是本轮抓到的**真凶**：
	// 上一世残余的粮草会让复用兵凭空多带粮，与"新建"不等价（实测：某兵多带 6 粮 → 那笔粮的分配错位
	// → 累积到 T8/S5 之后触发一次断粮，兵力 455→245，成为整局分叉的首差）。
	const AHexGarrisonEntity* StockCDO = GetClass() ? GetClass()->GetDefaultObject<AHexGarrisonEntity>() : nullptr;
	const bool bStockMismatch = StockCDO && !Stockpile.OrderIndependentCompareEqual(StockCDO->Stockpile);
	// 战斗扣兵的小数余数：新生的兵应为 0；非 0 说明继承了上一世的余数（会让相同伤害多/少扣 1 兵）。
	const bool bFractionLeftover = !FMath::IsNearlyZero(TroopsFraction);

	if (!bSupplied || bMoveHoldActive || ActionLog.Num() > 0 || bCorpsePerforming
		|| bStockMismatch || bFractionLeftover
		|| !FMath::IsNearlyEqual(Runtime.Health, Runtime.MaxHealth))
	{
		TArray<FString> Dirty;
		if (bStockMismatch)
		{
			Dirty.Add(TEXT("Stockpile != 类默认(残余钱粮被继承)"));
		}
		if (bFractionLeftover)
		{
			Dirty.Add(FString::Printf(TEXT("TroopsFraction=%.3f(小数余数被继承)"), TroopsFraction));
		}
		if (!bSupplied)
		{
			Dirty.Add(TEXT("bSupplied=false(断粮状态被继承)"));
		}
		if (bMoveHoldActive)
		{
			Dirty.Add(TEXT("bMoveHoldActive=true(表现压钟计数被继承)"));
		}
		if (bCorpsePerforming)
		{
			Dirty.Add(TEXT("bCorpsePerforming=true(旧尸体演出标记未清)"));
		}
		if (ActionLog.Num() > 0)
		{
			Dirty.Add(FString::Printf(TEXT("ActionLog=%d(表现队列残留)"), ActionLog.Num()));
		}
		if (!FMath::IsNearlyEqual(Runtime.Health, Runtime.MaxHealth))
		{
			Dirty.Add(FString::Printf(TEXT("Health=%.1f/%.1f(未满血出生)"), Runtime.Health, Runtime.MaxHealth));
		}
		UE_LOG(LogVariantStrategy, Error, TEXT("[复用自检] %s 复用后仍有 %d 项未回到出生值：%s"),
			*GetName(), Dirty.Num(), *FString::Join(Dirty, TEXT(" / ")));
	}
}

void AHexSoldier::ReleaseToPool()
{
	// 幂等护栏：回收是单向的（进了池/已销毁再调没有意义）。
	// 没有这道闸，第二次调用会**再写一条 Despawn 谱** —— 谱上凭空多一条"这兵退场"，比对就被污染。
	if (IsInPool())
	{
		return;
	}

	// [事件时刻] 还池发生在哪一拍（还池先后会决定后续 spawn 复用哪个 Actor → 连订阅/广播次序都会变）
	if (const UTurnSubsystem* EvTS = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr)
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[事件时刻] T%d/S%d ReleaseToPool(还池) %s 演出=%s"),
			EvTS->GetTurnCount(), EvTS->GetSubTurnIndex(), *GetName(),
			EvTS->bSubTurnWasManualStep ? TEXT("快进") : TEXT("正常"));
	}

	// 退场进谱：以自己为主体记一条 Despawn，带上消失前的兵力/任务，排查"这兵怎么没的"。
	// 之前这里打的是 UE_LOG([亡])——散落的 log 没有统一时间线、也没有统一的执行者字段，
	// 串不出"谁让它没的"，所以改为进谱。
	// 注意：正常路径已在 MarkLeftBoard（逻辑离场那一刻）记过，这里只兜"蓝图直接调 ReleaseToPool"的情况——
	// 否则谱上的退场时刻会跟着动画时长走。
	if (Presence == EHexPresence::OnBoard)
	{
		if (UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr)
		{
			LogSys->AppendEvent(EHexActionType::Despawn, this, GetHexCoord(), nullptr,
				FString::Printf(TEXT("兵力=%d 任务=%s"), GetTroops(),
					*UEnum::GetValueAsString(CurrentMission.Type)));
		}
	}

	if (UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr)
	{
		// 尸体还要不要"站在地图上演完最后一段"：正常演出要（死亡动画），快进不演（本来就不播）。
		// ⚠ 这只决定**看得见的部分**：入池 / Presence / 复用次序在任何模式都在这一刻定死，
		//    否则又会回到"复用出不同的兵"的老路上。
		bCorpsePerforming = !IsFastForwardPresentation(GetWorld());
		MapSys->ReleaseEntity(this, /*bDeactivateNow=*/!bCorpsePerforming);
	}
	else
	{
		Destroy();
	}
}

void AHexSoldier::MarkLeftBoard()
{
	// 【逻辑侧】立刻离场：摘登记表 + 清占格（不再占地、不再被选中/寻路/推演看到）。
	// 注意这里【不】隐藏 / 不入池 / 不销毁——Actor 还要把最后一段表现演完（死亡动画 / 走进城池）。
	if (UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr)
	{
		MapSys->UnregisterEntity(GetHexCoord(), this);
	}

	// 退场进谱记在【逻辑离场这一刻】，而不是"还池那一刻"：对死亡来说后者等于"动画播完"，
	// 会让谱上的退场时刻随帧率/动画资产漂移，两趟跑就对不上（这正是分叉的根因）。
	// 已记过（Presence 已非 OnBoard）就不再重复。
	if (Presence == EHexPresence::OnBoard)
	{
		if (UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr)
		{
			LogSys->AppendEvent(EHexActionType::Despawn, this, GetHexCoord(), nullptr,
				FString::Printf(TEXT("兵力=%d 任务=%s"), GetTroops(),
					*UEnum::GetValueAsString(CurrentMission.Type)));
		}
	}

	SetPresence(EHexPresence::Leaving);   // 逻辑已离场（还池/演出的收尾由 PendingDespawn 继续）
}

void AHexSoldier::PendingDespawn()
{
	// 通用出口：逻辑先离场（记谱），表现继续把最后一段演完。
	MarkLeftBoard();

	// 【还池同样在逻辑时刻做，不再看"棋谱播空了没"】
	// 原来这里是 `if (ActionLog.Num()==0) ReleaseToPool();` —— 棋谱只有"正常演出"才会写，
	// 于是正常演出要等滑完才还池、快进当帧还池：池里的可用 Actor 集合就又两样了
	// （实测残留：T17/S0 同一座城出兵，Army#37 vs Army#22）。
	// 现在一律当帧入池；Actor 要不要继续把"走进城池"演完，由表现侧接管
	// （ReleaseToPool 内的 bCorpsePerforming + CompleteMove 收尾时隐藏）。
	ReleaseToPool();
}

void AHexSoldier::OnNewTurn(int32 NewTurn)
{
	// 池中停用实体不响应大回合（防止回收后仍被 OnTurnAdvanced 驱动空转）
	// 逻辑上已离场（如进城并入、还在演最后一段）同样不响应——它已经不在棋盘上了。
	if (!IsOnBoard()) return;

	// 大回合（战略月）开始：移动值【一次性发满】本回合总额。
	// 用不完就作废（下回合重新发满），不跨回合累积 —— 对标三国志14：机动是"本旬的额度"。
	// 防"一步花光"由 ExecuteMove 的 MaxTilesPerSubTurn（速度上限）负责，不靠分期发放。
	MovePointsRemaining = MovePointsPerTurn;

	// 注意：攻击机会由 OnTacticalStep（小回合）重置，不在大回合重置，
	// 避免跨小回合丢失"已攻击"状态。

	// ① 先刷新补给线：把"上一回合以来领地变化"造成的连通性翻转落到 bSupplied。
	//    顺序要紧——必须排在断粮结算之前，否则结算读的是旧状态，会白送一个回合的宽限。
	//    （原实现把 CheckSupply 放在本函数最后；ConsumeUpkeep 不读 bSupplied，前移无副作用。）
	CheckSupply();

	// ② 断粮结算：补给断绝 → 按比例饿散兵员。
	//    只在大回合开始结算，所以"粮道被切断 → 下个大回合才掉兵"，天然对齐原作"下回合起"，
	//    不需要额外的宽限计数器（少一份每实例状态 = 少一个池复用的漏点）。
	ApplyStarvation();

	// ③ 每回合维持费：按兵力比例扣粮草，并广播扣减量供 UI 刷新（士兵只耗粮、不产资源）
	ConsumeUpkeep();
}

void AHexSoldier::CheckSupply()
{
	UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
	if (!MapSys) return;
	const bool bNow = MapSys->IsUnitSupplied(GetHexCoord(), Info.OwnerFaction);
	if (bNow != bSupplied)
	{
		bSupplied = bNow;   // 只留状态本身；【2026-09-18】原 OnSupplyChanged 蓝图钩子已删（0 命中）

		// 翻转时进谱：粮道断 / 恢复都是"改变局面的事实"，要能在谱上查到是哪一步发生的。
		// 只记翻转、不记每回合的持续状态——否则一支被围的部队会把整本谱刷满。
		if (UHexActionLogSubsystem* LogSys = GetWorld()->GetSubsystem<UHexActionLogSubsystem>())
		{
			LogSys->AppendEvent(bNow ? EHexActionType::Supplied : EHexActionType::Starved,
				this, GetHexCoord(), nullptr,
				bNow ? TEXT("补给线恢复（兵站重新连通）") : TEXT("补给线被切断（兵站断绝）"));
		}

		// 战报只在翻转时发一次（玩家自己的部队）。放这里而不是 ApplyStarvation：
		// 那个每回合都跑，放那儿等于每回合刷一条"断粮"。
		// 敌方断粮不播报——对玩家是情报，且会刷屏。
		if (Info.OwnerFaction == EHexFaction::Player)
		{
			if (UMessageSubsystem* Msg = GetWorld()->GetSubsystem<UMessageSubsystem>())
			{
				Msg->PostMessage(
					FText::FromString(bNow
						? FString::Printf(TEXT("%s 补给线已恢复，粮道重新打通"), *GetShortName())
						: FString::Printf(TEXT("%s 补给线被切断，断粮！不打通粮道将每回合流失兵员"), *GetShortName())),
					EHexMessageChannel::Battle,
					bNow ? EHexMessageSeverity::Info : EHexMessageSeverity::Warning,
					Info.OwnerFaction);
			}
		}
	}
}

void AHexSoldier::ApplyStarvation()
{
	// 补给正常，或已无兵可饿：无事发生。空队不"饿死"。
	if (bSupplied || GetTroops() <= 0)
	{
		return;
	}

	const int32 CurTroops = GetTroops();
	const float Rate = FMath::Clamp(StarveTroopLossRate, 0.f, 1.f);

	int32 Lost = 0;
	if (Rate > 0.f)
	{
		Lost = FMath::RoundToInt(static_cast<float>(CurTroops) * Rate);
		// 至少掉 1 兵：否则兵力少时取整恒为 0，"断粮"对小部队形同不存在。
		Lost = FMath::Max(Lost, 1);
		Lost = FMath::Min(Lost, CurTroops);
	}

	// 进谱：这是"这支部队的兵为什么凭空少了"的唯一答案（不是被打、也不是粮尽，是被围断了补给）。
	// 写在改兵力之前，让谱上的先后顺序与实际发生一致。
	AppendAction(EHexActionType::Starved, GetHexCoord(), TArray<FHexCoord>(), nullptr, FVector::ZeroVector,
		FString::Printf(TEXT("断粮 兵力 %d→%d 攻击力×%.2f（补给线断绝）"),
			CurTroops, CurTroops - Lost, FMath::Clamp(StarveAttackMultiplier, 0.f, 1.f)));

	UE_LOG(LogVariantStrategy, Warning, TEXT("[%s] 断粮减员！兵力 %d → %d（补给线断绝，攻击力×%.2f）"),
		*GetName(), CurTroops, CurTroops - Lost, FMath::Clamp(StarveAttackMultiplier, 0.f, 1.f));

	if (Lost > 0)
	{
		OnTroopsSilentlyLost(Lost);    // 显式静默移除对应小兵 mesh（非战斗减员，不播死亡动画）
		SetTroops(CurTroops - Lost);   // 唯一写入口：封顶 + 广播 OnTroopsChanged
	}
}

void AHexSoldier::OnTacticalStep(int32 SubTurnIndex)
{
    // 【曾在此处的临时探针 · 已撤除】这里打过 T14/S1 的"派发顺序"（[顺序] 行）。
    // 结论（保留供后人参考）：抹掉 Actor 名字后，两种池取法的派发顺序**完全一致** ⇒
    // "池取法改变派发顺序"这一假设被否证。真正的分叉来自"复用没复位状态"，
    // 见 HexGarrisonEntity::ResetForReuse 记的三处漏点（bSupplied / Stockpile / TroopsFraction）。

    // 池中停用实体不响应战术步（防止回收后仍被 OnSubTurn 驱动空转）
    // 逻辑上已离场（如进城并入、还在演最后一段）同样不响应——它已经不在棋盘上了。
    if (!IsOnBoard()) return;

    // 死亡单位拒绝一切后续行动（防重入 + 避免空转蓝图逻辑）
    if (State == EHexSoldierState::Dead) return;

    // 【已移除】这里原来每小回合注入 MovePointsPerTurn / 小回合数。
    // 那是"突然连跑好多格"的根源：注入与"本小回合有没有移动"无关，于是打仗期间寸步不动的部队
    // 额度一路累积，仗一打完一次性放出来（实测攒到 8.0、一步走 7 格）。
    // 现在改为：大回合开始一次性发满（见 OnNewTurn），"一步最多走几格"由 ExecuteMove 的
    // MaxTilesPerSubTurn 把关；用不完的额度本回合作废，不跨回合累积。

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
        && CurrentMission.GetLiveTargetEntity()
        && !IsInAttackRange(CurrentMission.GetLiveTargetEntity()))
    {
        if (AHexSoldier* Enemy = Cast<AHexSoldier>(CurrentMission.GetLiveTargetEntity()))
        {
            if (Enemy->ShouldRetreat() || Enemy->CurrentMission.Type == EHexMissionType::EnterCity)
            {
                AbortMission();
                return;
            }
        }
    }

    // 【2026-09-20 编排收口】以前这里调 OnTacticalStepEvent 把编排交给蓝图（BP_Army 里一坨连线）。
    // 现在整条链搬进 C++（RunMissionStep）：顺序读得出来、能 grep、能测，加新任务不用再追蓝图连线。
    // 驱动标注同步改成实话 —— 它是"这一步由谁驱动"的答案（谱上用来对账），
    // 说的和做的不一致就等于这条线索报废。（指纹只哈希状态通道，不含本字符串。）
    {
        UHexActionLogSubsystem* LogSys = GetWorld() ? GetWorld()->GetSubsystem<UHexActionLogSubsystem>() : nullptr;
        FScopedActionDriver Scope(LogSys, TEXT("C++:RunMissionStep"));
        RunMissionStep();
    }
}

// ===== 一个小回合的决策编排（全项目唯一一处）=====
// 顺序照抄原蓝图 OnTacticalStepEvent，逐条都影响"这一步兵做什么"，别随手重排。
void AHexSoldier::RunMissionStep()
{
    // ① 重路由：从当前真实所在格重算"经 Waypoints → 执行位置"的完整路径。
    //    一句担两职：下单后第一次建路、中途遇阻绕路。all-or-nothing —— 全段成功才替换原路径，
    //    任一段被封死就保留原路径（否则半截路径会把兵卡死）。
    RerouteToGoal();

    // ② 本小回合该干嘛：唯一判据（把"还在赶路 / 就位但距离不够 / 无路可达 / 无任务"分开，
    //    不再是"单 bool 把几种情况压成同一个 false"的糊涂账）。
    const EHexActReadiness Readiness = GetActReadiness();

    if (Readiness == EHexActReadiness::Ready)
    {
        // ③ 可执行：只有**确实站在执行位置上**才动手。
        //    第二道判断为什么不能删：Ready 在坐标型任务里已蕴含"到了"，但重路由失败时会出现
        //    "路径为空、却又不在执行位置上"（all-or-nothing 保留了旧路径）——它专门拦这种"在错的位置干活"。
        if (IsAtMissionDestination())
        {
            // 分派 = 查规则：一个任务一个文件回答"到站干什么"，这里**没有 switch**。
            // 它可能改了世界（开火 / 占领易主 / 并入 / 建造）。
            GetMissionRule(CurrentMission.Type).Execute(*this);
        }
    }
    else
    {
        // ④ 不可执行分支之一：赶路。
        //    Moving     = 路还没走完 → 走一格（ExecuteMove 自己按移动值余额、逐格占用、速度上限把关）
        //    OutOfRange = 已就位但目标跑出射程（敌漂移）→ 重新接敌
        //    NoPath     = 路走完却没到执行位置（中途被堵死）→ 重规划
        if (Readiness == EHexActReadiness::Moving)
        {
            ExecuteMove();
        }
        else if (Readiness == EHexActReadiness::OutOfRange || Readiness == EHexActReadiness::NoPath)
        {
            RerouteToGoal();
            ExecuteMove();
        }

        // ⑤ 不可执行分支之二：遇敌处置（orderMode）。
        //    Engage = 行军途中遇到射程内的敌兵就当场打一下，打完继续做任务；
        //    MarchAvoid = 不主动接战（"绕开"交给寻路：FindPath 天然跳过被占用的格）。
        //    射程内没敌兵 → 什么都不发生，任务照旧。
        if (GetOrderMode() == EHexOrderMode::Engage)
        {
            EngageHostileInRange();
        }
    }

    // ⑥ 撤退：**无条件**（不看上面走的是哪一支）+ **放最后**。
    //    姿态=撤退(OnWeak) 且兵力跌破阈值 → 改任务为"进城"，撤往最近己城
    //    （FindRetreatCity 优先挑还有空位的城，免得退进满员城把逃出来的兵蒸发掉）。
    // ★契约：这两点都别"顺手优化" ——
    //   · 放最后：放最前会让"改完任务当拍就生效"，实测把一次并入城池提前了一拍
    //     （旧行为 T7/S2 并、放最前 T7/S1 就并），整局从那一拍起分叉；
    //   · 无条件 + 不加"任务没变就不发"的闸门：旧行为在"兵已经并进城之后"那一拍仍会再发一次
    //     同样的令（内容相同 ⇒ 不扣书），这是原有行为，改了就是行为变更。
    if (ShouldRetreat())
    {
        // ★契约：FindRetreatCity() 返回空时**照样发**这条令，别加空判。
        //   依据（2026-09-20 逐行对照旧行为）：无己城可退时，旧行为发出的是一条**无目标**的 EnterCity
        //   （落点解析成 (0,0)）—— 那支兵就这样被从原任务上摘下来。加空判会让它留在原任务
        //   （实测：它继续攻城），整局从那一拍（T14/S3）起分叉。
        //   Policy 随新的 FHexMission 回到默认值（OnWeak=死战）—— 也与旧行为一致，别改成复制当前任务。
        FHexMission Retreat;
        Retreat.Type = EHexMissionType::EnterCity;
        Retreat.TargetEntity = FindRetreatCity();   // 允许为空：这正是旧行为
        SetMission(Retreat);   // 内容与当前任务一样时 = "重下同一道令"：不扣书，但照跑重路由
    }
}

bool AHexSoldier::AttackMissionTarget()
{
    AHexEntity* Target = CurrentMission.GetLiveTargetEntity();
    if (!Target)
    {
        return false;
    }
    ExecuteAttack(Target);   // 表现：朝向 + 动画 + "每小回合只打一次"闸门 + 友军判定兜底

    // 结算：伤害数学归 ArmySubsystem（本函数只管"打谁、什么时候打"）。
    // ★契约：结算只能有这一处。蓝图 BP_Army 的 OnAttack 事件里原本也结算（ExecuteAttack 会同步触发它），
    //   已断开并收口到这里 —— 那两份并存时一次攻击会结算两遍（第二次动画被"本拍已打过"闸门挡掉、
    //   伤害照扣，整局从那一拍起分叉）。别把结算搬回蓝图事件里。
    if (UArmySubsystem* Army = GetWorld()->GetSubsystem<UArmySubsystem>())
    {
        Army->ResolveCombat(this, Target);
    }
    return true;
}

bool AHexSoldier::EngageHostileInRange()
{
    UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
    if (!MapSys)
    {
        return false;
    }

    // 打谁：射程内**最近的敌兵**，每拍现算（查询已按距离升序、已排除已被击败者 —— 判据一处）。
    // 与 AttackMissionTarget 的区别：这里问的是"我旁边现在有谁"，不是"我的任务目标"。
    const TArray<AHexSoldier*> Hostiles =
        MapSys->FindHostileSoldiersInRange(GetHexCoord(), Info.OwnerFaction, AttackRange);
    if (Hostiles.Num() == 0)
    {
        return false;   // 射程内没有敌兵（已被同袍打掉 / 已跑出射程）→ 调用方继续做自己的事
    }

    AHexEntity* Target = Hostiles[0];
    ExecuteAttack(Target);   // 表现 + "每小回合只打一次"闸门

    // 结算同 AttackMissionTarget（归这里，蓝图事件那一份已断开）。
    if (UArmySubsystem* Army = GetWorld()->GetSubsystem<UArmySubsystem>())
    {
        Army->ResolveCombat(this, Target);
    }
    return true;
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
		// KillMeshWithDeathAnim（播完各自延时销毁，与减员同一套），最后一个兵也有死亡动画。
		// （原"动画播完触发蓝图 OnDeath"已于 2026-09-18 删除；收尾现在只是隐藏 + 还池。）
		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] TakeDamageAmount: 致命 受损=%f 剩余兵力=%d → 先播死亡动画"),
			*GetName(), Damage, NewTroops);
		FlashRed();
		if (TroopVisual)
		{
			TroopVisual->FlashHit();
		}
		// 受击进谱：赶在 HandleDefeated 写 Died 之前写，让谱上的顺序与实际发生一致（先受击、后阵亡）。
		AppendAction(EHexActionType::Damaged, GetHexCoord(), TArray<FHexCoord>(), Attacker, FVector::ZeroVector,
			FString::Printf(TEXT("致命 受损=%.1f 剩余=%d 来自=%s"), Damage, NewTroops,
				Attacker ? *Attacker->GetShortName() : TEXT("(未知)")));
		HandleDefeated(Attacker); // → TroopVisual->PlayDeath()（mesh 仍在，逐个播动画）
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
		if (TroopVisual)
		{
			TroopVisual->FlashHit();
		}
		// 受击进谱：非致命战损减员也要留痕——"尾巴兵为什么掉"往往就藏在这几步里。
		AppendAction(EHexActionType::Damaged, GetHexCoord(), TArray<FHexCoord>(), Attacker, FVector::ZeroVector,
			FString::Printf(TEXT("受损=%.1f 剩余=%d 来自=%s"), Damage, NewTroops,
				Attacker ? *Attacker->GetShortName() : TEXT("(未知)")));

		UE_LOG(LogVariantStrategy, Log, TEXT("[%s] TakeDamageAmount: 受损=%f 剩余兵力=%d"),
			*GetName(), Damage, NewTroops);
	}
}

void AHexSoldier::HandleDefeated(AHexEntity* Attacker)
{
	StopMoving();                       // 停掉可能还在进行的视觉滑行
	State = EHexSoldierState::Dead;     // 置死亡，拒绝一切后续移动/攻击指令

	// 阵亡进谱：与 Despawn（回收）分开记——Despawn 是"从棋盘上撤走"（含进城并入），
	// Died 才是"被打死"。两者混在一起时，谱上根本分不清这个单位是战死的还是进城了。
	// 位置必须放在 StopMoving 之后：StopMoving 会清空本地表现队列，写早了会被它清掉。
	AppendAction(EHexActionType::Died, GetHexCoord(), TArray<FHexCoord>(), Attacker, FVector::ZeroVector,
		FString::Printf(TEXT("战死 来自=%s"), Attacker ? *Attacker->GetShortName() : TEXT("(未知)")));

	// 【2026-09-18】原此处的 OnUnitRemoved()（"动画起点关 UI"的蓝图钩子）已删（全资产 0 命中）。

	// 【逻辑离场】必须在死亡这一帧就完成（摘表 + 清占格 + 记 Despawn 谱）——
	// 不能等动画播完：那样"何时离场"就成了「动画时长 × 帧率」的函数，同一局换个节奏跑结果就不同，
	// 回放永远对不上（真实踩过的坑）。
	// Actor 仍然留着把死亡动画演完；演完由 TroopVisual 的回调负责还池。
	MarkLeftBoard();

	// [事件时刻] OnDeath 的触发时机：快进=立刻；正常=延后到死亡动画播完（定时器）。
	if (const UTurnSubsystem* EvTS2 = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr)
	{
		UE_LOG(LogVariantStrategy, Log, TEXT("[事件时刻] T%d/S%d HandleDefeated→OnDeath 走%s路径 %s"),
			EvTS2->GetTurnCount(), EvTS2->GetSubTurnIndex(),
			IsFastForwardPresentation(GetWorld()) ? TEXT("立刻(快进)") : TEXT("延后到动画播完(正常)"), *GetName());
	}

	// 【还池 = 逻辑事件，必须在逻辑时刻、两种跑法一致地做】
	// 池里"有哪些 Actor 可用"决定后续 spawn 复用谁，而 Actor 身份决定 OnSubTurn 的注册（订阅）顺序
	// → 直接改同一小回合内的执行次序。以前"入池"和死亡动画时长绑死（正常演出等动画播完才还、
	// 快进当帧就还），30 回合长谱实测：同一座城、同样兵力的一次出兵，两趟复用出了不同的兵
	// （Army#14 vs Army#8），后面全线分叉 —— 根因就在这里。
	// 所以现在两种模式一律**当帧入池**；尸体要不要继续把死亡动画演完，交给表现侧（下面 PlayDeath
	// 与动画结束回调），逻辑侧不再等演出。
	ReleaseToPool();

	// 【快进/回放】不播死亡演出：直接收口，与动画时长彻底脱钩。
	if (IsFastForwardPresentation(GetWorld()))
	{
		return;   // 【2026-09-18】原此处调 OnDeath()（蓝图事件，已删）；收口已在上面 ReleaseToPool() 完成
	}

	// 军队小兵播死亡表现（逐 mesh 死亡动画，播完各自延时销毁）；收尾（隐藏 + 还池）由
	// TroopVisual::OnDeathAnimFinished 在动画播完后做。
	if (TroopVisual)
	{
		TroopVisual->PlayDeath();
	}
}

void AHexSoldier::SetMission(const FHexMission& InMission)
{
	// 玩家命令书（按回合 + 按内容判定）：每兵每回合至多扣 1 本——
	// 本回合首次对该兵下【真实指令】(非撤令) 扣书；同回合内反复修改/撤令/重下都免费；
	// 跨回合【命令内容确实变了】才视为新指令、再扣 1 本。出兵(IssueUnit)本身免费，扣书只发生在下达 mission。
	// 敌方部队阵营非玩家、不在此扣书。
	//
	// ★ 为什么还要比内容：光看回合，会把"重下一条一模一样的命令"也当成新指令收一本。
	//   命令书该约束的是"你下了几个新决定"，不是"你点了几次确认"——部队还在路上，
	//   玩家下回合把同一个进军令再说一遍（什么都没变）是空操作，不该收费。
	//   注意"不扣书"≠"什么都不做"：函数末尾的 RerouteToGoal 照跑，路径该重算还重算。
	if (Info.OwnerFaction == EHexFaction::Player && InMission.Type != EHexMissionType::Idle)
	{
		UTurnSubsystem* TS = GetWorld() ? GetWorld()->GetSubsystem<UTurnSubsystem>() : nullptr;
		const int32 CurTurn = TS ? TS->GetTurnCount() : 0;

		// CurrentMission 此刻还是【旧任务】（本函数末尾才赋值），正好拿来比对内容变没变。
		const bool bChanged = !CurrentMission.IsSameAs(InMission);

		if (LastMissionTurn != CurTurn && bChanged) // 本回合没下过令 且 命令真的变了 → 新指令，扣书
		{
			// 阶段 3-1：扣费走唯一收口（策略不再散落在各入口）。
			if (!TS || !TS->TryChargePlayerCommand(TEXT("SetMission")))
			{
				return; // 命令书耗尽，拒绝下达
			}
			LastMissionTurn = CurTurn;
		}
	}
	CurrentMission = InMission;
	// 目标引用在这里"换形状"：裸指针（输入面）→ 弱引用 + 本世 GUID（内部只认这两项）。
	// 一个家：这里抄一次、GetLiveTargetEntity 解析一次；重下任务整体覆盖 ⇒ 不会残留上一条的身份。
	CurrentMission.TargetRef = CurrentMission.TargetEntity;
	CurrentMission.TargetEntityGuid = CurrentMission.TargetEntity ? CurrentMission.TargetEntity->Runtime.EntityID : FGuid();

	// 【指令谱】回放用的结构化记一条（与下面那句操作谱同源，但这份是给机器读的）。
	// 三个要点：
	//   ① 覆盖 Idle —— 撤令也是指令！只记"真下令"的话，回放看不到撤令，兵会继续走上一次那条路，后面全歪；
	//   ② Waypoints 取 preWaypoint：此刻草稿还没下沉进 Waypoints，它就是本条的路线。
	//      回放按"逐个 AddPathPoint + SetMission"重演，即可复现同一条路线；
	//   ③ 位置在扣书之后：命令书耗尽被拒的指令不会进谱，保证"进谱的指令 = 真的生效过的指令"。
	{
		UHexCommandOrder* Cmd = HexCommandLog::Make<UHexCommandOrder>(this);
		Cmd->MissionType = InMission.Type;
		// 目标格记**解析后**的那个：★ 理由见 UHexCommandOrder::TargetCoord 的注释（写错这一格，回放会去错地方）。
		Cmd->TargetCoord = InMission.TargetEntity ? InMission.TargetEntity->GetHexCoord() : InMission.TargetCoord;
		Cmd->TargetName = InMission.TargetEntity ? InMission.TargetEntity->GetShortName() : FString();
		Cmd->BuildType = InMission.BuildType;
		Cmd->Waypoints = preWaypoint;
		// 军队策略：随命令落盘 → 回放才能注入（蓝图/单位上的状态回放拿不到，这条是 2026-09-17 的教训）
		Cmd->Policy = InMission.Policy;
		// Detail 与上面的操作谱同源，但枚举用短名（"EnterCity"而非"EHexMissionType::EnterCity"）：
		// 两边写法一致才不会看串。
		Cmd->Detail = FString::Printf(TEXT("任务=%s 目标=(%d,%d)%s"),
			*HexCommandLog::EnumName(InMission.Type), Cmd->TargetCoord.Q, Cmd->TargetCoord.R,
			InMission.TargetEntity ? *FString::Printf(TEXT(" 目标实体=%s"), *Cmd->TargetName) : TEXT(""));
		HexCommandLog::Record(this, Cmd);
	}

	// 下令进谱：只记真实指令（Idle = 撤令，不占谱，否则每回合刷屏）。
	// 有了这条，"谁在哪个回合被派去哪儿"在谱里一眼可查，不用去翻别处 log。
	// 注意：写进本地 ActionLog 的这条没有 WayCoords，表现层的队首清理会直接丢掉它，不影响滑行。
	if (InMission.Type != EHexMissionType::Idle)
	{
		AppendAction(EHexActionType::Mission, GetHexCoord(), TArray<FHexCoord>(),
			InMission.TargetEntity, FVector::ZeroVector,
			FString::Printf(TEXT("任务=%s 目标=(%d,%d)"),
				*UEnum::GetValueAsString(InMission.Type),
				InMission.TargetCoord.Q, InMission.TargetCoord.R));

		// 【操作谱】纯 debug：玩家/AI 对这支兵下的令。
		// 埋在这里而不是调用方：SetMission 是唯一收口，玩家和 AI 都走它，不会漏。
		HexOperationLog::RecordFrom(this, this, TEXT("下令"),
			FString::Printf(TEXT("%s 任务=%s 目标=%s"),
				*GetName(),
				*UEnum::GetValueAsString(InMission.Type),
				InMission.TargetEntity ? *InMission.TargetEntity->GetShortName() : TEXT("-")));
	}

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

    // 1) 停掉可能正在进行的视觉滑行（内含：State 回 Idle、棋谱作废、补刷显示、吸附逻辑位置）
    StopMoving();
    // 2) 清空规划路径与纯中转点（执行视图 + 指令视图一起清）
    ClearPath();
    // 3) 清空任务，回到默认 Idle 待命（GetActReadiness 将返回 NoMission，兵原地不动）
    ClearMission();

	// 【指令谱】撤令也是一条指令：回放若不重演它，兵会继续走上次那条路，后面全歪。
	// 自动触发的撤令（目标失效 / 防追击）也记在这里 —— 它们是状态的确定性函数，重放会同样触发，
	// 多喂一次是无害的幂等操作；Driver 栏能区分"玩家撤令"还是"自动撤令"。
	{
		UHexCommandAbortMission* Cmd = HexCommandLog::Make<UHexCommandAbortMission>(this);
		Cmd->Detail = TEXT("撤令并清空路线");
		HexCommandLog::Record(this, Cmd);
	}
}

EMissionTargetState AHexSoldier::ValidateMissionTarget() const
{
	// 规则化：本类型"目标是否有效"写在 MissionRule_<类型>.cpp 里；这里只负责把事实查好传进去。
	const FMissionRule& Rule = GetMissionRule(CurrentMission.Type);

	// 坐标型任务（Idle / MoveTo / Construct）没有实体目标 ⇒ 不存在"目标消失/易主"，恒合法。
	// ⚠ Construct 必须免检：它的目标实体要等建造完成才存在，
	//   一旦掉进下面的 IsValid(TargetEntity) 判定就会恒判 Gone → 每小回合 AbortMission → 建造永远发不出去。
	if (!Rule.HasEntityTarget())
	{
		return EMissionTargetState::Valid;
	}

	// 目标实体已销毁（被击破/夷平），或已回收复用（仍存活但隐藏）→ 失效。
	// ★契约：判据只能用 IsOnBoard()（逻辑离场那一刻置位），绝不能用"动画播完没"——
	//   否则"什么时候算没了"变成动画时长的函数，同一份指令谱会跑出两个战场（已实测复现）。
	AHexEntity* T = CurrentMission.TargetEntity;
	// 第三条：**它还得是当初那条命**（2026-09-22 补）。入池复用会让同一个 Actor 变成"下一条命"：
	//   指针仍有效、IsOnBoard() 也为真，光看前两条会把"复用出来的另一个人"当成原目标 ——
	//   实测症状就是任务落点悄悄漂移到新住户身上。比对身份 ⇒ 复用 == 已销毁（入池 ≡ Destroy）。
	const bool bTargetRecycled = (T && CurrentMission.GetLiveTargetEntity() != T);
	if (!IsValid(T) || !T->IsOnBoard() || bTargetRecycled)
	{
		return EMissionTargetState::Gone;
	}

	// 阵营校验：从外交子系统取敌对判定（中立被动、同阵营非敌），再交给规则判"是否符合本类型的预期阵营"。
	UDiplomacySubsystem* Dip = GetWorld() ? GetWorld()->GetSubsystem<UDiplomacySubsystem>() : nullptr;
	const bool bHostile = Dip ? Dip->IsHostileFaction(Info.OwnerFaction, T->Info.OwnerFaction) : true;

	return Rule.ValidateTarget(bHostile);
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

// 把"我现在的状况"拍成只读快照，交给任务规则（规则不改世界，只读它）。
// 注意：这里只做便宜的查询（当前格 / 阵营 / 射程 / 路还有没有 / 目标在不在射程）；
// 地图查询**不在这里做** —— 规则按需自己去取，于是"攻击"不会为了一句"到了没"白跑一趟就位格搜索。
static FMissionContext MakeMissionContext(const AHexSoldier& S)
{
	FMissionContext C(S.CurrentMission);
	C.SelfCoord = S.GetHexCoord();
	C.SelfFaction = S.Info.OwnerFaction;
	C.AttackRange = S.AttackRange;
	C.MoverEntityType = S.Info.EntityType;
	C.bPathNotEmpty = S.GetRemainingPath().Num() > 0;
	C.bTargetInRange = S.CurrentMission.TargetEntity && S.IsInAttackRange(S.CurrentMission.TargetEntity);
	C.World = S.GetWorld();
	return C;
}

TSubclassOf<AHexSoldier> AHexSoldier::ClassOfType(EHexSoldierType Type)
{
	// 键 = 枚举短名（"Melee" / "Ranged"，不是 UMETA 的显示名）——
	// 与 HexCommandLog::EnumName 同一口径，所以"回放里记的名字"和"表里的键"天然一致。
	const UEnum* Enum = StaticEnum<EHexSoldierType>();
	const FString Key = Enum ? Enum->GetNameStringByValue(static_cast<int64>(Type)) : FString();
	if (Key.IsEmpty())
	{
		return nullptr;
	}

	const FString Path = ConfigInject::GetValue(TEXT("SoldierTypes"), Key);
	if (Path.IsEmpty())
	{
		// 只报一次。没配不是错误（有 DefaultSoldierClass → C++ 两级兜底），但必须留痕 ——
		// 否则"表写错了键名"和"表里压根没配"在日志里长得一模一样，查不出来。
		static TSet<FString> ReportedMissing;
		if (!ReportedMissing.Contains(Key))
		{
			ReportedMissing.Add(Key);
			UE_LOG(LogVariantStrategy, Log, TEXT("[兵种] [SoldierTypes] 未配 %s → 退回城的兜底兵种"), *Key);
		}
		return nullptr;
	}

	UClass* Loaded = StaticLoadClass(AHexSoldier::StaticClass(), nullptr, *Path);
	if (!Loaded)
	{
		UE_LOG(LogVariantStrategy, Warning, TEXT("[兵种] [SoldierTypes] %s = %s 载入失败（按未配置处理）"), *Key, *Path);
		return nullptr;
	}

	// 每个兵种只报一次成功路径：这是"表真的被读到并翻成了类"的唯一正面证据
	// （没有它，配错了和没配都是静默的 —— 见上面那条）。
	static TSet<FString> ReportedOk;
	if (!ReportedOk.Contains(Key))
	{
		ReportedOk.Add(Key);
		UE_LOG(LogVariantStrategy, Log, TEXT("[兵种] [SoldierTypes] %s → %s"), *Key, *Loaded->GetName());
	}
	return Loaded;
}

TArray<EHexSoldierType> AHexSoldier::GetRecruitableTypes()
{
	TArray<EHexSoldierType> Out;

	const UEnum* Enum = StaticEnum<EHexSoldierType>();
	if (!Enum)
	{
		return Out;
	}

	// NumEnums() 含 UHT 自动生成的 _MAX 哨兵项，所以遍历到它之前为止
	for (int32 Index = 0; Index < Enum->NumEnums() - 1; ++Index)
	{
		const EHexSoldierType Type = static_cast<EHexSoldierType>(Enum->GetValueByIndex(Index));

		// 只收"配置表里真能查到类"的兵种：否则 UI 会生成一个点了没反应的死按钮
		if (ClassOfType(Type))
		{
			Out.Add(Type);
		}
	}
	return Out;
}

bool AHexSoldier::GetTypeInfo(EHexSoldierType Type, FArmyTypeInfo& OutInfo)
{
	const TSubclassOf<AHexSoldier> SoldierClass = ClassOfType(Type);
	if (!SoldierClass)
	{
		return false;
	}

	// 读类默认对象（CDO）：拿一个兵种的配置数值不需要真的 spawn 一支部队出来
	const AHexSoldier* Defaults = SoldierClass->GetDefaultObject<AHexSoldier>();
	if (!Defaults)
	{
		return false;
	}

	// 显示名取枚举自带的 UMETA(DisplayName=...)：改名只改枚举，UI 不会留一份过期的硬编码文案
	const UEnum* Enum = StaticEnum<EHexSoldierType>();
	OutInfo.DisplayName = Enum ? Enum->GetDisplayValueAsText(Type) : FText::GetEmpty();

	OutInfo.Type = Type;
	OutInfo.MaxTroops = Defaults->MaxTroops;
	OutInfo.AttackPower = Defaults->AttackPower;
	OutInfo.Defense = Defaults->Defense;
	OutInfo.AttackRange = Defaults->AttackRange;
	OutInfo.MovePoints = Defaults->MovePointsPerTurn;
	return true;
}

bool AHexSoldier::IsAtMissionDestination() const
{
	// 待命无目标：永远"已到站"（分派走此分支什么都不做）。
	if (CurrentMission.Type == EHexMissionType::Idle) return true;

	// "我站在执行位置上了吗" = 公共派生，写在规则基类里（只有一份，不按类型复制）。
	return GetMissionRule(CurrentMission.Type).IsAtDestination(MakeMissionContext(*this));
}

bool AHexSoldier::GetStandGoal(FHexCoord& OutGoal) const
{
	// 待命无中转目的地。
	if (CurrentMission.Type == EHexMissionType::Idle) return false;

	// 落点的唯一家 = 该任务的规则（MissionRule_<类型>.cpp）。
	return GetMissionRule(CurrentMission.Type).ResolveGoal(MakeMissionContext(*this), OutGoal);
}


EHexActReadiness AHexSoldier::GetActReadiness() const
{
	// 无任务：原地待命，什么都不做。
	if (CurrentMission.Type == EHexMissionType::Idle)
		return EHexActReadiness::NoMission;

	// 按任务类型的一切判断都在 MissionRule_<类型>.cpp 里；这里只拍快照、问一句。
	return GetMissionRule(CurrentMission.Type).Readiness(MakeMissionContext(*this));
}

void AHexSoldier::ExecuteAttack(AHexEntity* Target)
{
    // 【已删除】原来这里还有一道 `if (State != Idle) return;`（滑行中不许开火）。
    // 为什么删：BP 的编排是"走 1 格 → 到点开火"，而滑行没播完时 State 还是 Moving →
    // 这一炮被静默丢掉。下面这道"本小回合只能打一次"才是真正该管的闸门。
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

void AHexSoldier::ApplyPolicy(const FHexArmyPolicy& NewPolicy)
{
    // 唯一写口：整套策略一次写进当前命令（只改策略，不动任务/路线——它只影响 ShouldRetreat 与遇敌处置）。
    CurrentMission.Policy = NewPolicy;

    // 【指令谱 · 2026-09-21】策略必须进谱，理由不是"顺手记一下"：
    //   Order 记的是 SetMission **那一刻**的 Policy，而 AI 的调用点都是"先 SetMission、再改策略"
    //   （EnemyAIAction_CaptureCity / _Reinforce / _HuntArmy），玩家也可以在回合内随时改
    //   ⇒ 之后改的那部分，谱里从来没有 → 回放与原局不是同一局。
    //   记**整份快照**而不是"改了哪一项"：回放端只认结果；加一维（阵型/掠夺…）这里也不用动。
    //   位置在赋值之后：没生效的调用不进谱（与 Order 那条"进谱的指令 = 真生效过的指令"同规矩）。
    {
        UHexCommandSetPolicy* Cmd = HexCommandLog::Make<UHexCommandSetPolicy>(this);
        Cmd->Policy = NewPolicy;
        Cmd->Detail = FString::Printf(TEXT("策略：弱=%s 遇敌=%s"),
            *HexCommandLog::EnumName(NewPolicy.OnWeak), *HexCommandLog::EnumName(NewPolicy.Engage));
        HexCommandLog::Record(this, Cmd);
    }
}

void AHexSoldier::SetCombatStance(EHexCombatStance NewStance)
{
    // 只改一个维度、其余保持：从当前策略取其余字段，所以 SetOrderMode 改过的项不会被这里抹掉。
    FHexArmyPolicy P = CurrentMission.Policy;
    P.OnWeak = NewStance;
    ApplyPolicy(P);
}

void AHexSoldier::SetOrderMode(EHexOrderMode NewMode)
{
    FHexArmyPolicy P = CurrentMission.Policy;
    P.Engage = NewMode;
    ApplyPolicy(P);
}

void AHexSoldier::OccupyRegion(int32 RegionId)
{
    // "我要占这块区域"是**输入** ⇒ 进谱；"哪些格子变色"是**结果** ⇒ 只执行、不记谱
    //（与行军涂色同规矩：颜色是显示，不是"要演的动作"）。
    if (RegionId == 0)
    {
        return;   // 0 = 未划区（保留值），不是区域
    }

    UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;
    if (!MapSys)
    {
        return;
    }

    // 判据 1：只能实地占 —— 我脚下的格必须属于这个区域，否则等于隔着半张地图"宣布"它是我的。
    const int32 MyRegion = MapSys->GetRegionIdAt(GetHexCoord());
    if (MyRegion != RegionId)
    {
        UE_LOG(LogVariantStrategy, Warning, TEXT("[占领] %s 拒绝：不在区域 %d 内（脚下属于区域 %d）"),
            *GetShortName(), RegionId, MyRegion);
        return;
    }

    // 执行（唯一效果实现：读区域 → 剔除别阵营设施脚下 → 走已有归属写口）；返回实际改了几格。
    const int32 Changed = MapSys->OccupyRegionTiles(RegionId, Info.OwnerFaction);

    // 判据 2：一格没变就不进谱（与 Order 那条"进谱的指令 = 真生效过的指令"同规矩）。
    if (Changed == 0)
    {
        return;
    }

    // 记谱：唯一记录点就在这个收口里（玩家 UI / 以后的 AI 都走它）。
    UHexCommandOccupyRegion* Cmd = HexCommandLog::Make<UHexCommandOccupyRegion>(this);
    Cmd->RegionId = RegionId;
    Cmd->Detail = FString::Printf(TEXT("占领区域 %d（%d 格）"), RegionId, Changed);
    HexCommandLog::Record(this, Cmd);
}

bool AHexSoldier::ShouldRetreat() const
{
    // 仅 Retreat 姿态、且兵力比例跌破阈值才撤；FightToDeath 永远不撤。
    // 姿态读自当前命令的策略（2026-09-18 从单位裸字段并入 FHexMission::Policy）。
    return CurrentMission.Policy.OnWeak == EHexCombatStance::Retreat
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

