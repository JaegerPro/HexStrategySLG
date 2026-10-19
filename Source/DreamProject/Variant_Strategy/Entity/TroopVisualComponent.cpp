#include "TroopVisualComponent.h"

#include "UObject/UObjectIterator.h"   // DumpTroopStats 遍历全场 TroopVisualComponent（诊断用）
#include "Containers/Ticker.h"         // FTSTicker（TroopScreenDebug 屏幕常驻刷新）
#include "Engine/Engine.h"             // GEngine->AddOnScreenDebugMessage
#include "HexEntity.h"          // AHexEntity::ApplyFactionTint / GetFactionColorParamName（阵营染色复用基类体系）
#include "HexGarrisonEntity.h" // AHexGarrisonEntity::GetTroops
#include "HexSoldier.h"        // AHexSoldier::OnDeath（死亡动画播完后由 C++ 触发蓝图 OnDeath，避免蓝图立即 Destroy 抢跑动画）
#include "Animation/AnimMontage.h"  // 透传 UAnimationAsset（idle 循环 + 攻击/死亡一次性动画；统一走 Slot 蒙太奇，依赖 TroopAnimBlueprint）
#include "VariantStrategyLog.h"  // LogVariantStrategy 统一日志类别
#include "TurnSubsystem.h"   // [事件时刻] 诊断：取当前 T/S（与回放驱动器对齐）

UTroopVisualComponent::UTroopVisualComponent()
{
    // 视觉组件本身不需要 Tick，由所属单位在兵力变化时主动刷新。
    PrimaryComponentTick.bCanEverTick = false;
}

void UTroopVisualComponent::BeginPlay()
{
    Super::BeginPlay();
    // 强制重建：编辑器 OnRegister 里可能已在"根组件未就绪"时建过一批预览小兵（那时挂在 000）。
    // 进 PIE/运行时这些 Transient 组件会被原样带过来，所以这里必须全量重建，用已就绪的根组件重新挂一遍，
    // 否则小兵会留在世界原点、不随队长移动。运行时根组件一定已就绪，挂上即正确跟随。
    RefreshTroopMeshes(true);
}

void UTroopVisualComponent::OnRegister()
{
    Super::OnRegister();

#if WITH_EDITOR
    // 编辑器内放置/加载时即时预览小兵布局（CDO 上跳过，避免污染类默认组件模板）。
    // 直接重建即可：skmesh 挂在队长根组件下会自动跟随、能预览，不必搞延迟帧。
    if (!IsTemplate() && (!GetWorld() || !GetWorld()->IsGameWorld()))
    {
        const FString RootWorld = (GetOwner() && GetOwner()->GetRootComponent())
            ? *GetOwner()->GetRootComponent()->GetComponentLocation().ToString()
            : TEXT("NO_ROOT");
        const FString ActorLoc = GetOwner() ? *GetOwner()->GetActorLocation().ToString() : TEXT("NO_OWNER");
        UE_LOG(LogVariantStrategy, Log, TEXT("[%s] TroopVisual OnRegister; RootWorld=%s; ActorLoc=%s"),
            *GetName(), *RootWorld, *ActorLoc);
        RefreshTroopMeshes(true);
    }
#endif
}

#if WITH_EDITOR
void UTroopVisualComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
    Super::PostEditChangeProperty(PropertyChangedEvent);

    // 不在类默认对象(CDO)上创建预览组件（CDO 创建实例组件不安全，且会污染类默认模板）。
    if (IsTemplate())
    {
        return;
    }

    // 仅视觉相关属性变化才重建小兵预览，避免任何属性改动都重跑组件池。
    const FName Changed = PropertyChangedEvent.GetPropertyName();
    static const TArray<FName> VisualProps = {
        GET_MEMBER_NAME_CHECKED(UTroopVisualComponent, TroopSkeletalMesh),
        GET_MEMBER_NAME_CHECKED(UTroopVisualComponent, TroopSpacing),
        GET_MEMBER_NAME_CHECKED(UTroopVisualComponent, TroopsPerInstance),
        GET_MEMBER_NAME_CHECKED(UTroopVisualComponent, MaxVisualTroops),
        GET_MEMBER_NAME_CHECKED(UTroopVisualComponent, TroopAnimation),
    };
    for (const FName& N : VisualProps)
    {
        if (N == Changed)
        {
            RefreshTroopMeshes(true); // 强制全量重建以反映新网格/新间距
            break;
        }
    }
}
#endif

int32 UTroopVisualComponent::GetOwnerTroops() const
{
    if (const AHexGarrisonEntity* G = Cast<AHexGarrisonEntity>(GetOwner()))
    {
        return G->GetTroops();
    }
    return 0;
}

void UTroopVisualComponent::PlayCombatLossDeath(int32 NewTroops)
{
    // 战斗损失：把"兵力降到 NewTroops 时本应被移除的尾巴 mesh"逐个播死亡动画（逐 mesh 战死），
    // 并立即从管理数组移出（各 mesh 由自身定时器延时销毁，与减员同一套）。
    // 与 RefreshTroopMeshes 用完全相同的 ceil(NewTroops/TroopsPerInstance) 封顶 MaxVisualTroops 公式，
    // 故紧随其后的 SetTroops(NewTroops) 触发的通用刷新看到 TroopMeshes 已同步，不会产生二次增删。
    // 仅由 AHexSoldier::TakeDamageAmount 的非致命战斗减员调用；和平调动不调它，通用刷新静默销毁、不播死亡。
    const int32 Per = FMath::Max(1, TroopsPerInstance);
    const int32 NewVisual = FMath::Clamp(
        FMath::CeilToInt(static_cast<float>(FMath::Max(0, NewTroops)) / static_cast<float>(Per)),
        0, FMath::Max(0, MaxVisualTroops));
    const int32 Cur = TroopMeshes.Num();
    if (NewVisual >= Cur)
    {
        return; // 兵力未降（含向上取整边界）：无 mesh 需移除，不播死亡
    }
    for (int32 i = Cur - 1; i >= NewVisual; --i)
    {
        if (USkeletalMeshComponent* C = TroopMeshes[i])
        {
            KillMeshWithDeathAnim(C);
        }
        TroopMeshes.RemoveAt(i);
    }
}

FTransform UTroopVisualComponent::ComputeTroopTransform(int32 Index) const
{
    // 围绕队长铺成居中网格（六边形错位排布：相邻行错开半格，纵向更密）。
    // 跨度由 TroopSpacing / MaxVisualTroops / TroopScale 共同决定：现 24 人 @间距20@缩放0.7 ≈ 旧 8 人(间距45)的 footprint，压在 1 格内。
    const int32 Cols = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(static_cast<float>(MaxVisualTroops))));
    const int32 Rows = FMath::Max(1, FMath::CeilToInt(static_cast<float>(MaxVisualTroops) / Cols));

    const int32 Row = Index / Cols;
    const int32 Col = Index % Cols;

    const float RowOffset = (Row % 2) * 0.5f * TroopSpacing;                 // 奇数行横向错半格
    const float OffsetX = (Col - (Cols - 1) * 0.5f) * TroopSpacing + RowOffset;
    const float OffsetY = (Row - (Rows - 1) * 0.5f) * TroopSpacing;          // 以队长为中心对称铺开

    FTransform T;
    T.SetLocation(FVector(OffsetX, OffsetY, 0.f));
    // 小兵挂在队长根组件下，相对旋转即相对队长朝向；父级已继承队长世界朝向，故只叠加极轻的确定性抖动，
    // 让整队朝同一方向（队长的朝向）而不是各自乱转。
    const float YawJitter = FMath::Sin(static_cast<float>(Index) * 12.9898f) * 10.f;
    T.SetRotation(FRotator(0.f, YawJitter, 0.f).Quaternion());
    T.SetScale3D(FVector(TroopScale));
    return T;
}

namespace
{
    // ================= 【GPU 尖峰治理 · 2026-09-24】 =================
    // 实测事故（2026-09-24 15:40，编辑器 PIE 回放一份 119 回合的长局）：
    //   一帧里新建了 131 个骨骼组件（另一帧 101 个），紧接着 D3D12 报
    //   `Device->GetResidencyManager().ExecuteCommandLists(...) failed` → `GPU crash detected`，
    //   设备状态 **Hung**、`Adapter reset occurred` ⇒ GPU 挂起（TDR），整段录制被打断。
    //   显存不是瓶颈（当时 Local Used 3.78GB / 预算 7.04GB），所以矛头指向"少数帧里塞进太多
    //   资源创建与提交"。尖峰的成因：快进时 AI 一回合在多座城同时出兵，多支军队**同一帧**建兵。
    // 两条对策（都可运行时调、都不改玩法逻辑）：
    //   ① 每帧建兵预算：把 131/帧 摊成 8/帧（60fps 下同一批组件约 0.2 秒建完，观感无差别）；
    //   ② 小兵轻量模式：每队上限调小 + 关阴影 + 关光追 —— 头文件里自己标着"最大单项 GPU 开销"
    //      与"第一个该砍"的正是这两项（数千骨骼网格的阴影深度 pass + HWND 光追加速结构重建）。
    static TAutoConsoleVariable<int32> CVarTroopMeshBudget(
        TEXT("Hex.TroopMeshBudget"), 8,
        TEXT("每帧最多新建多少个小兵骨骼组件（0 = 不限）。压渲染尖峰、避免 GPU 挂起(TDR)用。"),
        ECVF_Default);

    // 轻量模式开关：用**普通静态量**而不是 CVar —— 因为同一个名字还要给控制台命令用，
    // 而 UE 不允许"同名控制台对象注册两次"（会 Fatal error 直接起不来，Development 下是硬错）。
    // 开关值由控制台命令 Hex.TroopLight 写，这里只读。
    int32 GTroopLightMode = 0;

    /** 轻量模式下每队小兵上限。8 个仍然看得出"这是一支部队"，但组件数少一半以上。 */
    static constexpr int32 TroopLightVisualCap = 8;

    bool IsTroopLightMode()
    {
        return GTroopLightMode != 0;
    }

    /** 每队小兵上限：轻量模式下再夹一道（只影响**之后**补建的数量，不主动删已在场的兵）。 */
    int32 ApplyTroopVisualCap(int32 InCap)
    {
        return IsTroopLightMode() ? FMath::Min(InCap, TroopLightVisualCap) : InCap;
    }

    bool ApplyTroopCastShadow(bool bIn)
    {
        return IsTroopLightMode() ? false : bIn;   // 见头文件：数千骨骼网格投影 = 最大单项 GPU 开销
    }

    bool ApplyTroopRayTracing(bool bIn)
    {
        return IsTroopLightMode() ? false : bIn;   // 见头文件：数千动态骨骼网格每帧重建加速结构，代价极大
    }

    // ---- 每帧建兵预算的计数器（**全局**：尖峰来自"同一帧里多支军队同时建兵"，额度必须跨军队共享）----
    uint64 GTroopMeshBudgetFrame = 0;
    int32 GTroopMeshSpawnedThisFrame = 0;

    /** 领一个"本帧建兵名额"；预算用完返回 false，调用方下一帧继续。 */
    bool TryConsumeTroopMeshBudget(int32 Budget)
    {
        const uint64 Frame = GFrameCounter;   // 引擎帧号：无需自己清计数器，换帧自动归零
        if (GTroopMeshBudgetFrame != Frame)
        {
            GTroopMeshBudgetFrame = Frame;
            GTroopMeshSpawnedThisFrame = 0;
        }
        if (Budget > 0 && GTroopMeshSpawnedThisFrame >= Budget)
        {
            return false;
        }
        ++GTroopMeshSpawnedThisFrame;
        return true;
    }
}

void UTroopVisualComponent::RefreshTroopMeshes(bool bForceRebuild)
{
    // [Profiler 埋点] 让 Unreal Insights / CPU Profiler 能精确看到本函数及其子步骤的耗时。
    TRACE_CPUPROFILER_EVENT_SCOPE(RefreshTroopMeshes);
    AActor* Owner = GetOwner();
    if (!Owner)
    {
        return;
    }

    // 挂接目标：本组件自身（已注册好的 SceneComponent，自动跟随 Actor 根）。
    // 子兵挂到 this 而非直接够 RootComponent，避免"根未就绪"空窗导致子兵裸建/被提拔成根。
    USceneComponent* AttachTarget = this;

    int32 Troops = GetOwnerTroops();
    // 编辑器预览与运行时一致：严格按"初始人数"(Troops)生成小兵，兵力=0 就显示 0 个，
    // 不再在兵力为 0 时强制拉满（那会不反映真实兵力，纯属误导预览）。
    // 设计师想预览满编布局：勾 bEditorPreviewFull（仅纯编辑器视口 WorldType==Editor 生效，PIE/运行时忽略）。
#if WITH_EDITOR
    if (bEditorPreviewFull && GetWorld() && GetWorld()->WorldType == EWorldType::Editor)
    {
        Troops = FMath::Max(Troops, MaxVisualTroops);
    }
#endif

    // 视觉兵数 = ceil(Troops / TroopsPerInstance)，封顶 MaxVisualTroops、下限 0
    // 【轻量模式】再夹一道每队上限（只影响之后补建的数量，不主动删已在场的兵 —— 减员是显式方法的事）。
    const int32 VisualCount = ApplyTroopVisualCap(FMath::Clamp(
        FMath::CeilToInt(static_cast<float>(Troops) / FMath::Max(1, TroopsPerInstance)),
        0, FMath::Max(0, MaxVisualTroops)));

    // [诊断] 每次刷新打印真实输入，定位"默认满编"：到底是 Troops 大 / Per 小 / 还是别处填的。
    UE_LOG(LogVariantStrategy, Log,
        TEXT("[%s] RefreshTroopMeshes: Troops=%d Per=%d Max=%d -> VisualCount=%d (已有 Cur=%d, Force=%d)"),
        Owner ? *Owner->GetName() : TEXT("?"),
        Troops, TroopsPerInstance, MaxVisualTroops, VisualCount, TroopMeshes.Num(), bForceRebuild ? 1 : 0);

    // 强制重建（编辑器改网格/间距/动画后需整体刷新以反映新资源）
    if (bForceRebuild)
    {
        for (TObjectPtr<USkeletalMeshComponent>& C : TroopMeshes)
        {
            // 关键护栏：绝不能销毁 actor 的"真根组件"。若某个小兵曾被错误提拔为 RootComponent，
            // 这里把它 Destroy 掉会让 GetActorLocation() 对空根返回 (0,0,0)，actor 被拽到世界原点，
            // 并与 SnapToGrid 互相打架。真根必须留下。
            if (C && C != Owner->GetRootComponent())
            {
                C->DestroyComponent();
            }
        }
        TroopMeshes.Empty();
    }

    const int32 Cur = TroopMeshes.Num();

    // 解耦关键：本函数只"增量补充"小兵（兵力增加时补建），绝不在此销毁小兵。
    // 任何"兵力减少"的视觉处理交由带明确意图的显式方法负责：
    //   - 和平/断粮减员：SilentlyRemoveTroops（静默销毁，不播死亡）
    //   - 战斗减员：PlayCombatLossDeath（逐 mesh 播死亡动画后延时销毁）
    //   - 覆灭：PlayDeath→PlayDeathOnAllMeshes（整队死亡）
    // 这样 SetTroops 经 OnTroopsChanged 触发的通用刷新永远不会误删正在播放死亡动画的 mesh。
    // 兵力增加：在队尾补建新小兵组件，全部共用同一骨骼网格 + 同一 AnimBP（动画一致）
    if (VisualCount > Cur)
    {
        const int32 MeshBudget = CVarTroopMeshBudget.GetValueOnGameThread();
        for (int32 i = Cur; i < VisualCount; ++i)
        {
            // 【每帧建兵预算】本帧额度用完就停手，剩下的下一帧接着建（见本文件上方那段事故说明）：
            // 不再出现"一帧建上百个骨骼组件"⇒ 不再把帧拉到超过 TDR 阈值。
            if (!TryConsumeTroopMeshBudget(MeshBudget))
            {
                ScheduleMeshCatchUp();
                break;
            }

            // RF_Transient：预览/运行时池组件不序列化进关卡，避免保存时把动态兵固化进 .umap
            USkeletalMeshComponent* Comp = NewObject<USkeletalMeshComponent>(Owner, NAME_None, RF_Transient);
            if (!Comp)
            {
            	continue;
            }
            Comp->SetSkeletalMesh(TroopSkeletalMesh);
            // 见 bTroopVisibleInRayTracing：开 Lumen HWRT 后大回合卡，这是第一个该关的选项。
            Comp->bVisibleInRayTracing = ApplyTroopRayTracing(bTroopVisibleInRayTracing);

            // 小兵不参与碰撞/trace：否则鼠标每次移动的命中检测都要和几百个骨骼组件的物理形状
            // 求交（骨骼碰撞按物理资产逐 capsule 求交，比静态网格贵一个量级），Input 直接爆掉（真实踩坑）。
            Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Comp->SetGenerateOverlapEvents(false);

            // 动画降频两件套（属性可调，见头文件 Perf 分组）：屏幕外不 tick + URO 隔帧。
            Comp->VisibilityBasedAnimTickOption = bOnlyTickPoseWhenRendered
                ? EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered
                : EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            Comp->bEnableUpdateRateOptimizations = bEnableTroopURO;
            // 见 bCastTroopShadows：默认开。要压负载优先收方向光的阴影距离，别一刀切关这里；
            // 【轻量模式】下这里会强制关掉（数千骨骼网格投影 = 最大单项 GPU 开销）。
            Comp->SetCastShadow(ApplyTroopCastShadow(bCastTroopShadows));

            // 必须挂 TroopAnimBlueprint（最小 Slot ABP，零状态机）：所有切换走 Slot 蒙太奇带 BlendIn/BlendOut。
            // 未配置则动画无法显示（基础实例无 Slot 节点取不到蒙太奇权重）。需在 RegisterComponent 之前设置才生效。
            if (TroopAnimBlueprint)
            {
                Comp->SetAnimInstanceClass(TroopAnimBlueprint);
            }
            else
            {
                UE_LOG(LogVariantStrategy, Warning,
                    TEXT("UTroopVisualComponent::RefreshTroopMeshes: 未配置 TroopAnimBlueprint，小兵动画将无法显示（需配一个最小 Slot ABP）。"));
            }

            // 关键：必须"先挂到合法父组件、再 Register"。若 AttachTarget 为空（父还没存在）则【绝不 Register】——
            // 否则该组件会被 UE 自动提拔为 actor 的 RootComponent；之后 bForceRebuild 销毁它时会把真根干掉、
            // GetActorLocation() 塌成 (0,0,0)，并与 SnapToGrid 互相打架。没有父就直接丢弃临时组件。
            // 顺序：先 SetupAttachment 建立父子关系，再设相对 Transform（相对新父），最后 Register。
            Comp->SetupAttachment(AttachTarget);
            Comp->SetRelativeTransform(ComputeTroopTransform(i));
            // [Profiler 埋点] 把"新建骨骼组件 + 注册"单独标记，便于区分是 GameThread 建组件慢、还是别处慢。
            TRACE_CPUPROFILER_EVENT_SCOPE(RegisterTroopMesh);
#if WITH_EDITOR
            // 调试：记录首个小兵被建出时，挂接目标是否就是根、以及 actor 当前位置（应为格心，而非 000）。
            if (i == Cur)
            {
                UE_LOG(LogVariantStrategy, Log, TEXT("[%s] TroopVisual 建兵#%d; AttachTargetIsRoot=%s; ActorLoc=%s"),
                    Owner ? *Owner->GetName() : TEXT("?"), i,
                    (AttachTarget == Owner->GetRootComponent()) ? TEXT("YES") : TEXT("no"),
                    Owner ? *Owner->GetActorLocation().ToString() : TEXT("NO_OWNER"));
            }
#endif
            Comp->RegisterComponent();
            ApplyTroopVisual(Comp, i); // 注册后统一上色 + 播动画（见函数）
#if !UE_BUILD_SHIPPING
            // [诊断] 每帧新建 mesh 计数：定位"同帧 spawn 太多 mesh"导致的 GPU/GameThread 尖峰。
            // 用 #if !UE_BUILD_SHIPPING 隔离，发布包不编译；确认后删除。
            {
                const uint64 CurFrame = GFrameCounter;
                static uint64 LastMeshFrame = 0;
                static int32 MeshSpawnedThisFrame = 0;
                if (LastMeshFrame != CurFrame)
                {
                    if (MeshSpawnedThisFrame > 0)
                    {
                        UE_LOG(LogVariantStrategy, Log, TEXT("[MeshSpawn] Frame=%llu NewMeshes=%d"), LastMeshFrame, MeshSpawnedThisFrame);
                    }
                    MeshSpawnedThisFrame = 0;
                    LastMeshFrame = CurFrame;
                }
                ++MeshSpawnedThisFrame;
            }
#endif
            TroopMeshes.Add(Comp);
        }
    }
}

void UTroopVisualComponent::ScheduleMeshCatchUp()
{
    // 本帧预算用尽 → 下一帧接着建。
    // 为什么复用 RefreshTroopMeshes 而不是自己写续建循环：本函数**幂等**（只按目标数增量补充），
    // 重入一次就是"接着建"，续建逻辑不必第二份；兵力在这期间变了也自然跟上。
    // 只登记一个（bMeshCatchUpScheduled）：一次刷新里循环多次调用本函数也不会排出一堆同帧回调。
    if (bMeshCatchUpScheduled || !GetWorld())
    {
        return;
    }
    bMeshCatchUpScheduled = true;

    // 弱引用绑定：组件若在这一帧内被销毁/还池，回调直接失效，不会打到残余对象上。
    GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
    {
        bMeshCatchUpScheduled = false;
        if (IsValid(this))
        {
            RefreshTroopMeshes(false);
        }
    }));
}

void UTroopVisualComponent::ApplyPerfSwitches()
{
    // 把"阴影 / 光追"这套渲染开关按当前 Hex.TroopLight 重算一遍（不动兵力、不动上限里的已有小兵）。
    // 只对**已存在**的小兵生效；之后补建的走 RefreshTroopMeshes 里同一组判据。
    for (const TObjectPtr<USkeletalMeshComponent>& Comp : TroopMeshes)
    {
        if (!Comp)
        {
            continue;
        }
        Comp->SetCastShadow(ApplyTroopCastShadow(bCastTroopShadows));
        Comp->bVisibleInRayTracing = ApplyTroopRayTracing(bTroopVisibleInRayTracing);
    }
}

// LastRenderTime 是引擎每帧给"进了渲染队列且确定未被遮挡"的图元打的时间戳，本身就随镜头变化
// （视锥 + 遮挡剔除之后才打）。
// 刻意不用 WasRecentlyRendered：它的窗口是 max(容差, 上一帧时长)，帧率越低窗口越宽——
// 卡到 0.5s/帧时会把半秒前还在屏幕里的也算成"屏内"，数字直接失真。改用固定窗口，与帧率无关。
static bool IsTroopMeshOnScreen(const USkeletalMeshComponent* Comp, float NowSeconds)
{
    return Comp && Comp->IsVisible() && (NowSeconds - Comp->GetLastRenderTime()) <= 0.05f;
}

int32 UTroopVisualComponent::GetOnScreenTroopMeshCount() const
{
    const UWorld* World = GetWorld();
    if (!World)
    {
        return 0;
    }
    const float Now = World->GetTimeSeconds();
    int32 OnScreen = 0;
    for (const TObjectPtr<USkeletalMeshComponent>& C : TroopMeshes)
    {
        if (IsTroopMeshOnScreen(C, Now))
        {
            ++OnScreen;
        }
    }
    return OnScreen;
}

int32 UTroopVisualComponent::GatherOnScreenTroopLODCounts(TArray<int32>& OutPerLODCount) const
{
    const UWorld* World = GetWorld();
    if (!World)
    {
        return 0;
    }
    const float Now = World->GetTimeSeconds();
    int32 NumLODs = 0;
    for (const TObjectPtr<USkeletalMeshComponent>& C : TroopMeshes)
    {
        if (!C)
        {
            continue;
        }
        // GetNumLODs 来自网格资产：<=1 说明根本没配 LOD，后面再调切换距离也是白搭。
        NumLODs = FMath::Max(NumLODs, C->GetNumLODs());
        if (!IsTroopMeshOnScreen(C, Now))
        {
            continue;
        }
        const int32 LOD = C->GetPredictedLODLevel();
        if (!OutPerLODCount.IsValidIndex(LOD))
        {
            OutPerLODCount.SetNum(LOD + 1);
        }
        ++OutPerLODCount[LOD];
    }
    return NumLODs;
}

void UTroopVisualComponent::ApplyTroopVisual(USkeletalMeshComponent* Comp, int32 Index)
{
    if (!Comp)
    {
        return;
    }

    // ---- 阵营染色 ----
    // 复用所属单位(AHexEntity)的阵营染色体系：和身体 Mesh 用同一张 FactionColors 配色表 +
    // 同一个 FactionColorParamName，保证小兵与队长同色、随阵营变。
    if (AHexEntity* Entity = Cast<AHexEntity>(GetOwner()))
    {
        Entity->ApplyFactionTint(Comp);
    }

    // ---- 播动画（Slot 蒙太奇，自带过渡，依赖 TroopAnimBlueprint）----
    if (TroopAnimation)
    {
        // 基础 Idle 循环（Slot 上持续播放，带淡入；LoopCount=-1 不自然结束）。
        if (UAnimInstance* AI = Comp->GetAnimInstance())
        {
            AI->StopSlotAnimation(BlendOutTime, SlotNodeName);
            AI->PlaySlotAnimationAsDynamicMontage(ResolveSlotAsset(TroopAnimation), SlotNodeName, BlendInTime, 0.f, 1.f, -1);
        }
    }
}

void UTroopVisualComponent::PlayOneShotOnAll(UAnimationAsset* Anim)
{
    if (!Anim)
    {
        return;
    }
    // 一次性动画（攻击/死亡）：Slot 蒙太奇（带 BlendIn/Out 过渡，替换当前 Slot 内容）。
    // 蒙太奇播完带 BlendOut 淡出回默认姿势，攻击后由 PlayAttack 的定时器把 Idle 重新顶上，死亡后由定时器销毁。
    UE_LOG(LogVariantStrategy, Log,
        TEXT("UTroopVisualComponent::PlayOneShotOnAll: 播放 '%s' 小兵数=%d"),
        *Anim->GetName(), TroopMeshes.Num());
    PlaySlotOnAll(ResolveSlotAsset(Anim), false);
}

void UTroopVisualComponent::PlayLoopOnAll(UAnimationAsset* Anim)
{
    if (!Anim)
    {
        return;
    }
    // 基础循环（Idle/Move）：Slot 蒙太奇（带 BlendIn 淡入）；自然不结束（bLoop=true）。
    PlaySlotOnAll(ResolveSlotAsset(Anim), true);
}

void UTroopVisualComponent::PlayIdleOnAll()
{
    PlayLoopOnAll(TroopAnimation);
}

void UTroopVisualComponent::PlayMove()
{
    // 移动循环：配了专用移动（行走）动画就播它，否则回退到通用 idle 循环（行为不退化）。
    // 停止时由 PlayIdle() 切回 TroopAnimation。
    PlayLoopOnAll(TroopMoveMontage ? TroopMoveMontage : TroopAnimation);
}

void UTroopVisualComponent::PlayIdle()
{
    PlayIdleOnAll();
}

UAnimSequenceBase* UTroopVisualComponent::ResolveSlotAsset(UAnimationAsset* Asset) const
{
    if (!Asset)
    {
        return nullptr;
    }
    // 蒙太奇资产：Slot 路径只认其首个 Slot track 里的序列；序列资产直接返回。
    if (UAnimMontage* Montage = Cast<UAnimMontage>(Asset))
    {
        if (Montage->SlotAnimTracks.Num() > 0
            && Montage->SlotAnimTracks[0].AnimTrack.AnimSegments.Num() > 0)
        {
            return Montage->SlotAnimTracks[0].AnimTrack.AnimSegments[0].GetAnimReference();
        }
        return nullptr;
    }
    return Cast<UAnimSequenceBase>(Asset);
}

void UTroopVisualComponent::PlaySlotOnAll(UAnimSequenceBase* Asset, bool bLoop)
{
    if (!Asset)
    {
        return;
    }
    const int32 LoopCount = bLoop ? -1 : 1;
    for (USkeletalMeshComponent* Comp : TroopMeshes)
    {
        if (!Comp)
        {
            continue;
        }
        UAnimInstance* AI = Comp->GetAnimInstance();
        if (!AI)
        {
            continue;
        }
        if (bLoop)
        {
            // 基础循环（Idle/Move）切换：先停掉 Slot 上的旧基础（带淡出），再播新基础（带淡入，不自然结束）。
            AI->StopSlotAnimation(BlendOutTime, SlotNodeName);
            AI->PlaySlotAnimationAsDynamicMontage(Asset, SlotNodeName, BlendInTime, 0.f, 1.f, LoopCount);
        }
        else
        {
            // 一次性（攻击/死亡）：替换当前 Slot 内容，播完带 BlendOut 自动淡出。
            AI->PlaySlotAnimationAsDynamicMontage(Asset, SlotNodeName, BlendInTime, BlendOutTime, 1.f, LoopCount);
        }
    }
}

void UTroopVisualComponent::PlayAttack()
{
    UE_LOG(LogVariantStrategy, Log,
        TEXT("UTroopVisualComponent::PlayAttack: 调用 TroopAttackMontage=%s 小兵数=%d"),
        TroopAttackMontage ? *TroopAttackMontage->GetName() : TEXT("(空)"), TroopMeshes.Num());
    // 攻击一次：Slot 蒙太奇（替换当前 Slot 内容上、带 BlendIn/Out 过渡）。
    // 攻击播完停在末帧 / 蒙太奇淡出回默认姿势，故用定时器把 Idle 循环重新顶上。
    PlayOneShotOnAll(TroopAttackMontage);
    if (TroopAttackMontage && TroopAnimation)
    {
        const float Len = TroopAttackMontage->GetPlayLength() / 0.9f + 0.1f;
        if (UWorld* W = GetWorld())
        {
            W->GetTimerManager().SetTimer(AttackReturnTimerHandle, this, &UTroopVisualComponent::PlayIdleOnAll, Len, false);
        }
    }
}

void UTroopVisualComponent::PlayDeath()
{
    UE_LOG(LogVariantStrategy, Log,
        TEXT("UTroopVisualComponent::PlayDeath: 覆灭，逐个播 TroopDeathMontage=%s 后销毁；当前小兵数=%d"),
        TroopDeathMontage ? *TroopDeathMontage->GetName() : TEXT("(空)"), TroopMeshes.Num());
    PlayDeathOnAllMeshes();
}

void UTroopVisualComponent::SilentlyRemoveTroops(int32 RemoveCount)
{
    if (RemoveCount <= 0)
    {
        return;
    }
    const int32 Cur = TroopMeshes.Num();
    const int32 RemoveN = FMath::Min(RemoveCount, Cur);
    for (int32 i = Cur - 1; i >= Cur - RemoveN; --i)
    {
        if (USkeletalMeshComponent* C = TroopMeshes[i])
        {
            C->DestroyComponent();
        }
        TroopMeshes.RemoveAt(i);
    }
}

void UTroopVisualComponent::PlayDeathOnAllMeshes()
{
    // 覆灭 = 把在场全部小兵都走一遍逐 mesh 死亡（与减员同一套 KillMeshWithDeathAnim），
    // 每个 mesh 各自播完动画再销毁，最后一个兵也有死亡动画。
    for (USkeletalMeshComponent* C : TroopMeshes)
    {
        if (C)
        {
            KillMeshWithDeathAnim(C);
        }
    }
    // 移出管理数组：由各 mesh 自己的定时器销毁，避免后续 RefreshTroopMeshes 再次管理或误销毁正在播动画的 mesh。
    TroopMeshes.Empty();

    // 死亡动画播完后，由 OnDeathAnimFinished 做收尾：隐藏尸体 + 整队还池。
    // （原"触发蓝图 OnDeath 以便蓝图延后 Destroy"已于 2026-09-18 删除 —— 该事件 0 命中，无人接。）
    if (UWorld* W = GetWorld())
    {
        const float Len = TroopDeathMontage ? (TroopDeathMontage->GetPlayLength() + 0.1f) : 0.15f;
        // 记下句柄与代数：尸体在演出结束前被对象池复用时，CancelPendingDeath 会把它作废
        // （清句柄 + 代数自增，双保险），避免旧尸体的收尾打到刚复用的新兵身上。
        const int32 Gen = ++DeathGeneration;
        W->GetTimerManager().SetTimer(DeathFinishTimerHandle,
            FTimerDelegate::CreateWeakLambda(this, [this, Gen]()
            {
                if (Gen != DeathGeneration)
                {
                    return;   // 已被复用 / 已取消：本次收尾作废
                }
                OnDeathAnimFinished();
            }), Len, false);
    }
}

void UTroopVisualComponent::KillMeshWithDeathAnim(USkeletalMeshComponent* Comp)
{
    if (!Comp)
    {
        return;
    }
    // 护栏：理论上被移除的小兵不会是 actor 真根，但沿用销毁护栏避免误删真根把单位拽到世界原点。
    if (AActor* Owner = GetOwner())
    {
        if (Comp == Owner->GetRootComponent())
        {
            Comp->DestroyComponent();
            return;
        }
    }

    // 关键：阵亡小兵在播死亡动画、等定时器销毁期间，必须先 detach 下来（KeepWorldTransform 把世界位姿
    // 钉死在"阵亡那一刻所在的世界位置"），否则它仍是 actor 的子组件——
    //   - 战损减员(PlayCombatLossDeath)：所属单位还活着、正往目标移动，阵亡的尾巴兵会作为子组件被活着的
    //     队伍一路拖着跑，而不是倒在原地中弹处；
    //   - 全灭(PlayDeath)：虽停了自身移动，但死亡动画窗口内若 actor 被任何系统挪动，尸体也会跟跑。
    // detach 后 mesh 仍为 actor 所有组件，actor 销毁/销毁定时器到期时照常清理，不会泄漏。
    //
    // 【2026-09-20 决策记录 · 别再"优化"这里】试过把 mesh 交给一个一次性尸体 Actor（换宿主）来彻底脱钩，
    // 效果是能删掉 bCorpsePerforming 那个演出账，**但代价更大**：每次阵亡新增 1 个 Actor 的分配、
    // 回放快进时尸体会批量生成。已整轮回退。要动它必须先看这条：一个 bool 换来的是零分配。
    Comp->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);

    // 死亡：Slot 蒙太奇（带 BlendIn 淡入，占位整个身体）。由定时器延时销毁组件。
    if (TroopDeathMontage)
    {
        if (UAnimInstance* AI = Comp->GetAnimInstance())
        {
            AI->StopSlotAnimation(BlendOutTime, SlotNodeName);
            AI->PlaySlotAnimationAsDynamicMontage(ResolveSlotAsset(TroopDeathMontage), SlotNodeName, BlendInTime, 0.f, 1.f, 1);
        }
    }

    if (TroopDeathMontage && GetWorld())
    {
        const float PlayLen = TroopDeathMontage->GetPlayLength();
        // 死亡蒙太奇播完的瞬间 Slot 会瞬间回退到源(idle)姿势，看着像"回到原位再销毁"。
        // 故在蒙太奇将结束前先冻结该 mesh 的姿势(bPauseAnims)，停在死亡末帧，彻底消除回退闪烁。
        // 冻结/销毁都把 Comp 烤进委托 payload，组件销毁时定时器自动失效，无悬空销毁风险。
        const float FreezeAt = FMath::Max(0.f, PlayLen - 0.05f);
        FTimerDelegate FreezeDel = FTimerDelegate::CreateUObject(this, &UTroopVisualComponent::FreezeMeshPose, Comp);
        FTimerHandle FreezeHandle;
        GetWorld()->GetTimerManager().SetTimer(FreezeHandle, FreezeDel, FreezeAt, false);

        FTimerDelegate Del = FTimerDelegate::CreateUObject(this, &UTroopVisualComponent::DestroyDyingMesh, Comp);
        FTimerHandle Handle;
        GetWorld()->GetTimerManager().SetTimer(Handle, Del, PlayLen + 0.1f, false);
    }
    else
    {
        // 未配死亡动画或无法定时：直接销毁（行为等同"只清兵不播"）。
        Comp->DestroyComponent();
    }
}

void UTroopVisualComponent::DestroyDyingMesh(USkeletalMeshComponent* Comp)
{
    if (Comp)
    {
        Comp->DestroyComponent();
    }
}

void UTroopVisualComponent::FreezeMeshPose(USkeletalMeshComponent* Comp)
{
    // 死亡蒙太奇即将结束前调用：冻结姿势，停在死亡末帧，避免 Slot 回退到 idle 造成"回到原位"闪烁。
    if (Comp)
    {
        Comp->bPauseAnims = true;
    }
}


// [诊断] 全场小兵骨骼组件统计：Total=所有军队的小兵总数，OnScreen=其中本帧真在屏幕内被渲染的。
// 两者差值即"屏外白开销"——屏外小兵照样吃内存与动画注册，可降 MaxVisualTroops 或加屏幕外剔除消掉。
struct FTroopScreenStats
{
    int32 Total = 0;
    int32 OnScreen = 0;
    int32 ArmyCount = 0;
    int32 MaxPerArmy = 0;
    int32 NumLODs = 0;          // 网格的 LOD 总级数；<=1 即没有可用 LOD
    TArray<int32> PerLODCount;  // 屏内小兵按 LOD 级别的分布（下标=LOD 级别）
};

static FTroopScreenStats GatherTroopScreenStats()
{
    FTroopScreenStats S;
    TArray<int32> PerLOD;
    for (TObjectIterator<UTroopVisualComponent> It; It; ++It)
    {
        UTroopVisualComponent* VC = *It;
        if (!VC || VC->IsTemplate() || !VC->GetWorld())
        {
            continue;
        }
        const EWorldType::Type WT = VC->GetWorld()->WorldType;
        if (WT != EWorldType::PIE && WT != EWorldType::Game)
        {
            continue;
        }
        const int32 N = VC->GetTroopMeshCount();
        S.Total += N;
        S.OnScreen += VC->GetOnScreenTroopMeshCount();
        S.MaxPerArmy = FMath::Max(S.MaxPerArmy, N);
        ++S.ArmyCount;

        PerLOD.Reset();
        S.NumLODs = FMath::Max(S.NumLODs, VC->GatherOnScreenTroopLODCounts(PerLOD));
        for (int32 i = 0; i < PerLOD.Num(); ++i)
        {
            if (!S.PerLODCount.IsValidIndex(i))
            {
                S.PerLODCount.SetNum(i + 1);
            }
            S.PerLODCount[i] += PerLOD[i];
        }
    }
    return S;
}

// LOD 是否真的在起作用：有 LOD 层级、且屏内至少有一个小兵降到了 LOD1+。
static bool IsTroopLODEffective(const FTroopScreenStats& S)
{
    if (S.NumLODs <= 1)
    {
        return false;
    }
    for (int32 i = 1; i < S.PerLODCount.Num(); ++i)
    {
        if (S.PerLODCount[i] > 0)
        {
            return true;
        }
    }
    return false;
}

// 直接说人话结论，别让用户自己从数字里推。
static FString FormatTroopLODVerdict(const FTroopScreenStats& S)
{
    if (S.NumLODs <= 1)
    {
        return TEXT("【结论】LOD 无效：小兵网格只有 LOD0，没有低模可用。"
            "SkeletalMeshLODSettings 只填削减规则，不会凭空造出 LOD 层级——得先到骨骼网格资产上生成 LOD。");
    }

    int32 HighLOD = 0;
    for (int32 i = 1; i < S.PerLODCount.Num(); ++i)
    {
        HighLOD += S.PerLODCount[i];
    }

    if (HighLOD == 0)
    {
        return FString::Printf(TEXT("【结论】LOD 无效：网格有 %d 级，但屏内小兵全停在 LOD0。"
            "层级是有的，是切换距离(Screen Size)设得太小没触发——把 LODSettings 里各层的 Screen Size 调大。"),
            S.NumLODs);
    }

    return FString::Printf(TEXT("【结论】LOD 生效：屏内 %d 个小兵里有 %d 个已降到 LOD1+。"),
        S.OnScreen, HighLOD);
}

static FString FormatTroopScreenStats(const FTroopScreenStats& S)
{
    FString Text = FString::Printf(TEXT("[小兵Mesh] 全场=%d  屏内=%d  屏外=%d  (军队=%d, 单队最多=%d)\n"),
        S.Total, S.OnScreen, S.Total - S.OnScreen, S.ArmyCount, S.MaxPerArmy);

    if (S.NumLODs <= 1)
    {
        Text += TEXT("[小兵LOD] 无可用 LOD（网格只有 LOD0）\n");
    }
    else
    {
        Text += FString::Printf(TEXT("[小兵LOD] 级数=%d  屏内分布["), S.NumLODs);
        for (int32 i = 0; i < S.NumLODs; ++i)
        {
            Text += FString::Printf(TEXT("%s%d:%d"), i ? TEXT(" ") : TEXT(""), i,
                S.PerLODCount.IsValidIndex(i) ? S.PerLODCount[i] : 0);
        }
        Text += TEXT("]\n");
    }

    Text += FormatTroopLODVerdict(S);
    return Text;
}

// [诊断] 控制台命令 DumpTroopStats：Output Log 打印全场/屏内小兵数（绕过 stat 叠层）。
static FAutoConsoleCommand CmdDumpTroopStats(
    TEXT("DumpTroopStats"),
    TEXT("打印全场小兵骨骼组件总数与其中屏内数量，定位组件爆炸/屏外白开销用。"),
    FConsoleCommandDelegate::CreateLambda([]()
    {
        UE_LOG(LogVariantStrategy, Log, TEXT("%s"), *FormatTroopScreenStats(GatherTroopScreenStats()));
    }));

// 控制台命令：Hex.TroopLight <0|1> —— 小兵轻量模式（每队最多 8 个 + 关阴影 + 关光追）。
// 为什么给控制台：录制/长局要的是"不改蓝图、当场生效"，而关阴影/光追这两项正是头文件里
//   标为"最大单项 GPU 开销 / 第一个该砍"的东西；建兵预算同理（Hex.TroopMeshBudget <N>）。
static FAutoConsoleCommandWithWorldAndArgs GHexTroopLightCmd(
    TEXT("Hex.TroopLight"),
    TEXT("小兵轻量模式：1=开（每队最多 8 个、关阴影、关光追），0=关。立即作用于已存在的军队；新建军队自动生效。"),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
        [](const TArray<FString>& Args, UWorld* World)
        {
            const int32 On = Args.IsValidIndex(0) ? (FCString::Atoi(*Args[0]) != 0) : 1;
            GTroopLightMode = On;

            // 立即作用于已存在的军队（只改渲染开关，不动兵力；每队上限只影响之后补建的数量）。
            int32 Touched = 0;
            for (TObjectIterator<UTroopVisualComponent> It; It; ++It)
            {
                UTroopVisualComponent* Comp = *It;
                if (!Comp || (World && Comp->GetWorld() != World))
                {
                    continue;
                }
                Comp->ApplyPerfSwitches();
                ++Touched;
            }

            UE_LOG(LogVariantStrategy, Log,
                TEXT("[TroopLight] 小兵轻量模式 = %s（已作用于 %d 支军队；建兵预算=%s）"),
                On != 0 ? TEXT("开") : TEXT("关"), Touched,
                *IConsoleManager::Get().FindConsoleVariable(TEXT("Hex.TroopMeshBudget"))->GetString());
        }));

// [诊断] 控制台命令 TroopScreenDebug：开关"屏幕常驻显示"小兵统计与 LOD 结论（每 0.5s 刷新，不打 log）。
static bool bTroopScreenDebug = false;
static bool bTroopScreenDebugTickerAdded = false;

static void UpdateTroopScreenDebug()
{
    if (!GEngine)
    {
        return;
    }

    const FTroopScreenStats S = GatherTroopScreenStats();
    GEngine->AddOnScreenDebugMessage(12345, 1.0f,
        IsTroopLODEffective(S) ? FColor::Green : FColor::Yellow, FormatTroopScreenStats(S));
}

static FAutoConsoleCommand CmdTroopScreenDebug(
    TEXT("TroopScreenDebug"),
    TEXT("开关：屏幕常驻显示小兵统计与 LOD 结论（不打 log）。"),
    FConsoleCommandDelegate::CreateLambda([]()
    {
        bTroopScreenDebug = !bTroopScreenDebug;

        if (bTroopScreenDebug && !bTroopScreenDebugTickerAdded)
        {
            bTroopScreenDebugTickerAdded = true;
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
            {
                if (bTroopScreenDebug)
                {
                    UpdateTroopScreenDebug();
                }
                return true; // 常驻 ticker，关闭时靠 bTroopScreenDebug 空转
            }), 0.5f);
        }

        UpdateTroopScreenDebug();
    }));

void UTroopVisualComponent::OnDeathAnimFinished()
{
    // [事件时刻] 这条是"延后路径"：只有播了死亡动画才走这里（时刻由动画时长决定）。
    if (const AHexSoldier* S = Cast<AHexSoldier>(GetOwner()))
    {
        if (const UWorld* W = GetWorld())
        {
            if (const UTurnSubsystem* EvTS = W->GetSubsystem<UTurnSubsystem>())
            {
                UE_LOG(LogVariantStrategy, Log, TEXT("[事件时刻] T%d/S%d 死亡动画播完 %s（延后路径）"),
                    EvTS->GetTurnCount(), EvTS->GetSubTurnIndex(), *S->GetName());
            }
        }
    }

    // 整队交还对象池（复用而非销毁）：停用入池，下次 SpawnEntity 同类型优先复用，削大回合分配尖峰。
    // 注意：现在 HandleDefeated 已经**当帧还池**，这一步通常是幂等空操作；留着兜"蓝图直接调"的老路径。
    if (AHexSoldier* Soldier = Cast<AHexSoldier>(GetOwner()))
    {
        Soldier->ReleaseToPool();
    }
    else if (AActor* Owner = GetOwner())
    {
        Owner->Destroy();
    }

    // 演出结束：走士兵自己的统一收尾（清"尸体还在演"标记 + 隐藏），恢复"池中兵应当是隐藏的"这条不变量。
    // 若这具尸体中途被复用，CancelPendingDeath 已把代数翻掉，本回调根本走不到这里。
    if (AHexSoldier* Soldier = Cast<AHexSoldier>(GetOwner()))
    {
        Soldier->FinishPresentationAndHide();
    }
}

void UTroopVisualComponent::CancelPendingDeath()
{
    ++DeathGeneration;   // 代数自增：任何已排队的收尾回调立即作废
    if (UWorld* W = GetWorld())
    {
        W->GetTimerManager().ClearTimer(DeathFinishTimerHandle);
    }
    if (AHexSoldier* Soldier = Cast<AHexSoldier>(GetOwner()))
    {
        Soldier->bCorpsePerforming = false;
    }
}

void UTroopVisualComponent::FlashHit()
{
    // 与身体 AHexEntity::FlashRed 完全一致的染色机制：显式克隆 MID 并写红色参数，
    // 再延迟调 RestoreFactionTint 复原阵营色。
    // 之前用 SetVectorParameterValueOnMaterials 只改"已存在的 MID"，行为不稳，受击染色时好时坏。
    AHexEntity* Entity = Cast<AHexEntity>(GetOwner());
    if (!Entity)
    {
        return;
    }
    const FName Param = Entity->GetFactionColorParamName();
    const FLinearColor Flash = HitFlashColor;

    // 复用建兵时已创建的阵营 MID（ApplyTroopVisual→ApplyFactionTint 在建兵时克隆了一份），
    // 不再每次受击新建 CreateDynamicMaterialInstance——大回合里成千上万次分配/GC 抖动是长时间运行卡死的根因之一。
    for (USkeletalMeshComponent* Comp : TroopMeshes)
    {
        if (!Comp)
        {
            continue;
        }
        if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Comp->GetMaterial(0)))
        {
            MID->SetVectorParameterValue(Param, Flash);
        }
    }

    // 延迟恢复阵营色（复用 owner 的染色体系，保证与身体一致）
    if (UWorld* W = GetWorld())
    {
        W->GetTimerManager().SetTimer(HitFlashTimerHandle, this, &UTroopVisualComponent::RestoreFactionTint, HitFlashDuration, false);
    }
}

void UTroopVisualComponent::RestoreFactionTint()
{
    AHexEntity* Entity = Cast<AHexEntity>(GetOwner());
    if (!Entity)
    {
        return;
    }
    const FLinearColor FactionColor = Entity->GetFactionColor();
    const FName Param = Entity->GetFactionColorParamName();
    // 直接在原 MID 上写回阵营色（不再经 ApplyFactionTint 重建 MID），消除受击/恢复每次的分配。
    for (USkeletalMeshComponent* Comp : TroopMeshes)
    {
        if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Comp->GetMaterial(0)))
        {
            MID->SetVectorParameterValue(Param, FactionColor);
        }
    }
}
