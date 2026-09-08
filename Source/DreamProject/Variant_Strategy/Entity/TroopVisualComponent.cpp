#include "TroopVisualComponent.h"

#include "UObject/UObjectIterator.h"   // DumpTroopStats 遍历全场 TroopVisualComponent（诊断用）
#include "Containers/Ticker.h"         // FTSTicker（TroopScreenDebug 屏幕常驻刷新）
#include "Engine/Engine.h"             // GEngine->AddOnScreenDebugMessage
#include "HexEntity.h"          // AHexEntity::ApplyFactionTint / GetFactionColorParamName（阵营染色复用基类体系）
#include "HexGarrisonEntity.h" // AHexGarrisonEntity::GetTroops
#include "HexSoldier.h"        // AHexSoldier::OnDeath（死亡动画播完后由 C++ 触发蓝图 OnDeath，避免蓝图立即 Destroy 抢跑动画）
#include "Animation/AnimMontage.h"  // 透传 UAnimationAsset（idle 循环 + 攻击/死亡一次性动画；统一走 Slot 蒙太奇，依赖 TroopAnimBlueprint）
#include "VariantStrategyLog.h"  // LogVariantStrategy 统一日志类别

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
    const int32 VisualCount = FMath::Clamp(
        FMath::CeilToInt(static_cast<float>(Troops) / FMath::Max(1, TroopsPerInstance)),
        0, FMath::Max(0, MaxVisualTroops));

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
        for (int32 i = Cur; i < VisualCount; ++i)
        {
            // RF_Transient：预览/运行时池组件不序列化进关卡，避免保存时把动态兵固化进 .umap
            USkeletalMeshComponent* Comp = NewObject<USkeletalMeshComponent>(Owner, NAME_None, RF_Transient);
            if (!Comp)
            {
            	continue;
            }
            Comp->SetSkeletalMesh(TroopSkeletalMesh);
            // 见 bTroopVisibleInRayTracing：开 Lumen HWRT 后大回合卡，这是第一个该关的选项。
            Comp->bVisibleInRayTracing = bTroopVisibleInRayTracing;

            // 小兵不参与碰撞/trace：否则鼠标每次移动的命中检测都要和几百个骨骼组件的物理形状
            // 求交（骨骼碰撞按物理资产逐 capsule 求交，比静态网格贵一个量级），Input 直接爆掉（真实踩坑）。
            Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Comp->SetGenerateOverlapEvents(false);

            // 动画降频两件套（属性可调，见头文件 Perf 分组）：屏幕外不 tick + URO 隔帧。
            Comp->VisibilityBasedAnimTickOption = bOnlyTickPoseWhenRendered
                ? EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered
                : EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            Comp->bEnableUpdateRateOptimizations = bEnableTroopURO;
            // 见 bCastTroopShadows：默认开。要压负载优先收方向光的阴影距离，别一刀切关这里。
            Comp->SetCastShadow(bCastTroopShadows);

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

int32 UTroopVisualComponent::GetOnScreenTroopMeshCount() const
{
    int32 OnScreen = 0;
    for (const TObjectPtr<USkeletalMeshComponent>& C : TroopMeshes)
    {
        // WasRecentlyRendered 由引擎按"本帧是否真进过渲染队列"维护（含视锥/遮挡剔除），
        // 比自己算视锥准。容差 0.1s 兼容低帧率（10fps 时上一帧仍在窗口内）。
        if (C && C->IsVisible() && C->WasRecentlyRendered(0.1f))
        {
            ++OnScreen;
        }
    }
    return OnScreen;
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

    // 死亡动画播完后，由 OnDeathAnimFinished 触发所属士兵的 OnDeath（蓝图里的销毁/掉落等）并整队摧毁。
    // 这样蓝图 OnDeath 里的 Destroy 会自然延后到动画播完，不再抢跑（无需改蓝图逻辑）。
    if (UWorld* W = GetWorld())
    {
        const float Len = TroopDeathMontage ? (TroopDeathMontage->GetPlayLength() + 0.1f) : 0.15f;
        FTimerHandle Handle;
        W->GetTimerManager().SetTimer(Handle, this, &UTroopVisualComponent::OnDeathAnimFinished, Len, false);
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
};

static FTroopScreenStats GatherTroopScreenStats()
{
    FTroopScreenStats S;
    for (TObjectIterator<UTroopVisualComponent> It; It; ++It)
    {
        const UTroopVisualComponent* VC = *It;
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
    }
    return S;
}

static FString FormatTroopScreenStats(const FTroopScreenStats& S)
{
    return FString::Printf(TEXT("[小兵Mesh] 全场=%d  屏内=%d  屏外=%d  (军队=%d, 单队最多=%d)"),
        S.Total, S.OnScreen, S.Total - S.OnScreen, S.ArmyCount, S.MaxPerArmy);
}

// [诊断] 控制台命令 DumpTroopStats：Output Log 打印全场/屏内小兵数（绕过 stat 叠层）。
static FAutoConsoleCommand CmdDumpTroopStats(
    TEXT("DumpTroopStats"),
    TEXT("打印全场小兵骨骼组件总数与其中屏内数量，定位组件爆炸/屏外白开销用。"),
    FConsoleCommandDelegate::CreateLambda([]()
    {
        UE_LOG(LogVariantStrategy, Log, TEXT("%s"), *FormatTroopScreenStats(GatherTroopScreenStats()));
    }));

// [诊断] 控制台命令 TroopScreenDebug：开关"屏幕常驻显示"小兵统计（再输一次关闭）。
// 每 0.5s 刷新，固定 Key 覆盖上一条，不刷屏。
static bool bTroopScreenDebug = false;
static bool bTroopScreenDebugTickerAdded = false;

static FAutoConsoleCommand CmdTroopScreenDebug(
    TEXT("TroopScreenDebug"),
    TEXT("开关：屏幕常驻显示小兵骨骼组件统计（全场/屏内/屏外）。"),
    FConsoleCommandDelegate::CreateLambda([]()
    {
        bTroopScreenDebug = !bTroopScreenDebug;

        if (bTroopScreenDebug && !bTroopScreenDebugTickerAdded)
        {
            bTroopScreenDebugTickerAdded = true;
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
            {
                if (bTroopScreenDebug && GEngine)
                {
                    GEngine->AddOnScreenDebugMessage(12345, 1.0f, FColor::Green,
                        FormatTroopScreenStats(GatherTroopScreenStats()));
                }
                return true; // 常驻 ticker，关闭时靠 bTroopScreenDebug 空转
            }), 0.5f);
        }

        UE_LOG(LogVariantStrategy, Log, TEXT("[TroopScreenDebug] %s；%s"),
            bTroopScreenDebug ? TEXT("开") : TEXT("关"), *FormatTroopScreenStats(GatherTroopScreenStats()));
    }));

void UTroopVisualComponent::OnDeathAnimFinished()
{
    // 死亡动画已播完：触发蓝图 OnDeath（用户在里面做销毁/掉落/音效等），此时 Destroy 不会再抢跑动画。
    if (AHexSoldier* Soldier = Cast<AHexSoldier>(GetOwner()))
    {
        Soldier->OnDeath();
    }
    // 整队交还对象池（复用而非销毁）：停用入池，下次 SpawnEntity 同类型优先复用，削大回合分配尖峰。
    if (AHexSoldier* Soldier = Cast<AHexSoldier>(GetOwner()))
    {
        Soldier->ReleaseToPool();
    }
    else if (AActor* Owner = GetOwner())
    {
        Owner->Destroy();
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
