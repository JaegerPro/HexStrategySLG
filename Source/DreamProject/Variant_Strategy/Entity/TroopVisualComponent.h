#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimInstance.h"
#include "TroopVisualComponent.generated.h"

/**
 * 军队视觉组件：自动按所属单位的兵力生成/管理一堆小兵骨骼网格（组件池）。
 * - 全部共用同一 TroopSkeletalMesh；所有动画（idle/攻击/死亡/移动）一律走"最小 Slot 动画蓝图 + 蒙太奇"：
 *   组件必须配一个只含单个 Slot 节点(连到 Output Pose、零状态机)的 AnimBlueprint（TroopAnimBlueprint），
 *   所有切换走 PlaySlotAnimationAsDynamicMontage 带 BlendIn/BlendOut 交叉淡化（不硬切）。
 *   最小 Slot ABP 零状态机、AnimGraph 评估成本几乎为零，军队人再多也不卡。身体同一套。C++ 只管显示几个兵。
 * - 视觉兵数 = ceil(Troops / TroopsPerInstance)，封顶 MaxVisualTroops。
 * - 编辑器内实时预览（OnRegister / PostEditChangeProperty），无需进 PIE 即可看到布局；预览组件标记 RF_Transient 不序列化。
 * 这套逻辑从 AHexSoldier 抽出，避免士兵类膨胀。
 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class UTroopVisualComponent : public USceneComponent
{
    GENERATED_BODY()

public:
    UTroopVisualComponent();

    // ---- 视觉参数（在组件上配，蓝图组件面板里可见）----
    /** 小兵共享的骨骼网格。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual")
    TObjectPtr<USkeletalMesh> TroopSkeletalMesh;

    /** 每个组件代表多少兵力（视觉兵数 = ceil(Troops / TroopsPerInstance)）。调小→同样兵力显更多兵、更密。
     *  现 25：配合 MaxVisualTroops=24，单队最多显 24 个小兵（覆盖约 600 兵），贴合三国志14 大军体量感。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual")
    int32 TroopsPerInstance = 25;

    /** 小兵在队长周围铺开的间距（世界单位）。越小越紧凑。
     *  现 20：24 人网格跨度≈90(宽)×80(高)，与旧 8 人(间距45)同 footprint，压在 1 格内。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual")
    float TroopSpacing = 20.f;

    /** 每个小兵的相对缩放（0~1）。间距收小后若不缩兵会互相穿插，故同步调小到 0.7 让 24 人密铺不重叠。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual")
    float TroopScale = 0.7f;

    /** 视觉小兵数量上限（实际生成的 mesh 数封顶，决定"军队看着有多大"）。
     *  ⚠️ 全图军队数 × 本值 = 全场骨骼组件总数，是 GPU 负载主来源。要压负载先看
     *  `TroopScreenDebug` 里"屏内"到底有多少——屏外那些才是纯白开销。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual")
    int32 MaxVisualTroops = 24;

    // ---- 性能开关（默认全开；多军队同屏时的动画降频两件套）----
    // 背景：每军队最多 MaxVisualTroops 个骨骼组件，10 军 = 240 个同时动画+绘制，
    // 不降频编辑器就掉帧。开关化便于按需回退（如做宣传视频要全质量时关闭）。

    /** 小兵动画只在"被渲染时" tick：屏幕外的军队完全不耗动画（策略俯视视角大头）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Perf")
    bool bOnlyTickPoseWhenRendered = true;

    /** URO 动画降频：远处小兵隔帧更新姿势、跳过骨骼刷新，近处全速（按屏幕占比自动）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Perf")
    bool bEnableTroopURO = true;

    /** 小兵投影：默认开——俯视视角下影子是唯一把单位"钉"在地面的东西，关掉画面会发飘。
     *  ⚠️ 数千骨骼网格投影 = 每帧多一遍阴影深度 pass + 一遍蒙皮，是最大单项 GPU 开销。
     *  要压负载优先收方向光的 Dynamic Shadow Distance（远处不投影、近处保留），别一刀切关这里。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Perf")
    bool bCastTroopShadows = true;

    /** 小兵参与 Lumen 硬件光追：默认开。
     *  ⚠️ 数千动态骨骼网格每帧重建/更新光追加速结构，代价极大而小兵观感收益很小；
     *  开 HWRT 后大回合卡就关它（第一个该砍的选项）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Perf")
    bool bTroopVisibleInRayTracing = true;

    /** 编辑器预览满编：纯编辑器视口（WorldType==Editor，非 PIE）下按 MaxVisualTroops 预览满编布局，
     *  便于设计师摆放时看队形；PIE/运行时忽略，严格按真实兵力显示。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Perf")
    bool bEditorPreviewFull = false;

    // ---- 染色 ----
    // 小兵颜色直接复用所属单位(AHexEntity)的阵营染色体系：FactionColors 配色表 + FactionColorParamName，
    // 与队长身体 Mesh 用同一套颜色，保证"一队一色、随阵营变"。无需在组件上单独配色。
    // 配色表在所属 Actor 类的 Class Defaults 里改（中立灰/玩家蓝/敌方红）。

    // ---- 播动画（统一走 Slot 蒙太奇，自带 BlendIn/BlendOut 交叉淡化，依赖 TroopAnimBlueprint）----
    /** 巡逻/idle 循环动画：所有小兵在 Slot 上循环播放(带 BlendIn 淡入)。不配则静止姿势。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Anim")
    TObjectPtr<UAnimationAsset> TroopAnimation = nullptr;

    // ---- 战斗表现（一次性动画；统一走 Slot 蒙太奇，带 BlendIn/Out 过渡）----
    // 资产填普通动画序列即可（PlaySlotAnimationAsDynamicMontage 会自动把序列包成 dynamic montage；也可直接填蒙太奇资产）。
    /** 攻击动画：所有小兵协调播一次，播完自动切回 idle。不配则不播。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Anim")
    TObjectPtr<UAnimationAsset> TroopAttackMontage = nullptr;

    /** 死亡动画：播一次后清掉全部小兵（军队覆灭表现）。不配则只清兵不播。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Anim")
    TObjectPtr<UAnimationAsset> TroopDeathMontage = nullptr;

    /** 移动（行走）循环动画：移动期间循环播放；不配则回退到通用 TroopAnimation（行为不退化，仍维持 idle 循环）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Anim")
    TObjectPtr<UAnimationAsset> TroopMoveMontage = nullptr;

    // ---- 平滑衔接（交叉淡化）：最小 Slot 动画蓝图，零状态机、几乎零开销；必须配置 ----
    /** 小兵的动画蓝图：必须配一个只含单个 Slot 节点（默认名 "DefaultSlot"）连到 Output Pose、无需状态机的最小 ABP。
     *  所有切换走 PlaySlotAnimationAsDynamicMontage（带 BlendIn/BlendOut 交叉淡化，不硬切）。
     *  不配则小兵动画无法显示（AnimGraph 无 Slot 节点取不到蒙太奇权重）。AnimGraph 评估成本几乎为零，不卡。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Anim")
    TSubclassOf<UAnimInstance> TroopAnimBlueprint;

    /** 切换 / 一次性动画的交叉淡入时长（秒）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Anim", meta = (ClampMin = "0"))
    float BlendInTime = 0.2f;

    /** 一次性动画（攻击/死亡）的交叉淡出时长（秒）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Anim", meta = (ClampMin = "0"))
    float BlendOutTime = 0.2f;

    /** 小兵动画所在的 Slot 节点名（需与 TroopAnimBlueprint 内的 Slot 节点名一致，默认 "DefaultSlot"）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Anim")
    FName SlotNodeName = TEXT("DefaultSlot");

    // ---- 受击反馈（不依赖动画，最稳）----
    /** 受击染色持续时长（秒）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Feedback")
    float HitFlashDuration = 0.15f;

    /** 受击染色颜色（默认红，与身体 FlashRed 一致）。 */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "TroopVisual|Feedback")
    FLinearColor HitFlashColor = FLinearColor::Red;

    /** 兵开始移动：切移动循环动画（配了 TroopMoveMontage 则播它，否则回退 idle 循环）。 */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual")
    void PlayMove();

    /** 兵停下：切回 idle 循环（由所属士兵 CompleteMove/StopMoving 转发）。 */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual")
    void PlayIdle();

    /** 播放攻击表现（由所属士兵 ExecuteAttack 转发；协调播攻击动画一次后回到 idle）。 */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual")
    void PlayAttack();

    /** 播放死亡表现（由所属士兵 HandleDefeated 转发；播死亡动画后清兵）。 */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual")
    void PlayDeath();

    /** 受击反馈（由所属士兵 TakeDamageAmount 转发；全体小兵染色闪红后恢复阵营色）。 */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual")
    void FlashHit();

    /** 诊断：当前小兵组件数（定位"几千组件"瓶颈用，配合控制台命令 DumpTroopStats）。 */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual|Diag")
    int32 GetTroopMeshCount() const { return TroopMeshes.Num(); }

    /** 诊断：其中"正在被渲染"（在屏幕内）的小兵组件数。与 GetTroopMeshCount 相减即屏外数量。 */
    UFUNCTION(BlueprintPure, Category = "TroopVisual|Diag")
    int32 GetOnScreenTroopMeshCount() const;

    /** 诊断：按当前 LOD 级别统计"屏内"小兵数量（下标=LOD 级别）；返回该网格的 LOD 总级数（<=1 即无可用 LOD）。
     *  用来确认 LOD 是"没配"还是"配了没生效"：级数>1 但分布全压在 0，说明切换距离设小了。 */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual|Diag")
    int32 GatherOnScreenTroopLODCounts(TArray<int32>& OutPerLODCount) const;

    /**
     * 【性能 · 2026-09-24】小兵轻量模式切换：把"阴影 / 光追"这套渲染开关按当前控制台变量
     * `Hex.TroopLight` 重新算一遍（**不动兵力、不删已在场的小兵**，只改渲染开关）。
     * 对**已存在**的军队立即生效；之后新建/补建的小兵在建兵时读同一个开关。
     *
     * 为什么要有它：录制长局时"一帧里新建上百个骨骼组件 + 数千骨骼网格的阴影/HWRT"会把 GPU 打到挂起
     * （实测 2026-09-24：`GPU crash detected` / `Device state: Hung` / `Adapter reset occurred`，
     * 显存只用了 3.78GB/7.04GB ⇒ 不是显存爆，是尖峰）。
     * 每队上限（轻量模式 8 个）**只影响之后补建的数量**，所以录长局请先开开关、再从 T0 放回放。
     */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual|Perf")
    void ApplyPerfSwitches();

    /** 按当前兵力刷新小兵组件数。bForceRebuild=true 先清空重建（换网格/间距用）。
     *  解耦约定：本函数只"增量补充"小兵，绝不在此销毁——兵力减少改由
     *  SilentlyRemoveTroops / PlayCombatLossDeath / PlayDeath 显式负责（带意图）。
     *  故 OnTroopsChanged 触发的通用刷新只增不删，永不误清正在播死亡动画的 mesh。 */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual")
    void RefreshTroopMeshes(bool bForceRebuild = false);

    /** 战斗损失：显式把"兵力降到 NewTroops 时本应被移除的尾巴 mesh"逐个播死亡动画（逐 mesh 战死），
     *  并立即从管理数组移出（各 mesh 由自身定时器延时销毁，与减员同一套）。仅由 AHexSoldier::TakeDamageAmount
     *  的非致命战斗减员调用；与 RefreshTroopMeshes 用同一套 ceil 公式，故随后 SetTroops 的通用刷新不会二次增删。
     *  和平调动（出兵/并队/补充）不调它，通用刷新静默销毁、不播死亡。 */
    void PlayCombatLossDeath(int32 NewTroops);

    /** 和平/断粮减员：静默销毁 RemoveCount 个尾部小兵 mesh（不播死亡动画）。
     *  仅由兵力减少的显式意图调用（如 AHexSoldier::OnTroopsSilentlyLost 饿死兵）；
     *  与战斗死亡路径（PlayCombatLossDeath / PlayDeath）互斥，且不被通用刷新调用。 */
    void SilentlyRemoveTroops(int32 RemoveCount);

    /**
     * 取消"待触发的死亡收尾"（清定时器 + 代数自增，双保险）。
     * 为什么需要：尸体现在**当帧就还池**（`UHexMapSubsystem::ReleaseEntity` 的逻辑与表现已拆开），
     * 而这具尸体可能在死亡动画演完前就被复用成新兵 —— 若不取消，旧尸体的收尾回调会打到新兵身上
     * （误隐藏 / 误收尾）。由 `AHexSoldier::ResetForReuse` 在视觉复位前调用。
     */
    UFUNCTION(BlueprintCallable, Category = "TroopVisual")
    void CancelPendingDeath();

protected:
    // 【每帧建兵预算】本帧额度用尽时登记"下一帧继续建"（只登记一次；RefreshTroopMeshes 幂等，重入即接着建）。
    void ScheduleMeshCatchUp();

    // 是否已排过"下一帧继续建"的回调（防止一次刷新排出多个同帧回调）。
    bool bMeshCatchUpScheduled = false;

    virtual void BeginPlay() override;
    virtual void OnRegister() override;

#if WITH_EDITOR
    virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
    UPROPERTY()
    TArray<TObjectPtr<USkeletalMeshComponent>> TroopMeshes;

    /** 按序号算单个小兵的局部 Transform（围绕队长铺开 + 轻微朝向差异）。 */
    FTransform ComputeTroopTransform(int32 Index) const;

    /** 对一个已建好的小兵组件应用阵营染色 + 播动画（在 Register 之后调用）。 */
    void ApplyTroopVisual(USkeletalMeshComponent* Comp, int32 Index);

    /** 在所有小兵上播放一次性动画（攻击/死亡）：Slot 蒙太奇带 BlendIn/Out 过渡。 */
    void PlayOneShotOnAll(UAnimationAsset* Anim);

    /** 在所有小兵上循环播放动画（Idle/Move）：Slot 蒙太奇带 BlendIn 淡入。 */
    void PlayLoopOnAll(UAnimationAsset* Anim);

    /** 在所有小兵上恢复 idle 循环（循环 TroopAnimation）。 */
    void PlayIdleOnAll();

    /** 在 Slot 上播放资产（基础 AnimInstance 上的蒙太奇，自带 BlendIn/BlendOut）。
     *  bLoop=true 为基础循环(Idle/Move)，切之前先淡出旧基础；
     *  bLoop=false 为一次性(攻击/死亡)，替换当前 Slot 内容、播完带 BlendOut 淡出。 */
    void PlaySlotOnAll(UAnimSequenceBase* Asset, bool bLoop);

    /** 从 UAnimationAsset（序列或蒙太奇）解析出可喂给 Slot 的序列资产（蒙太奇取首个 Slot track 序列；序列原样返回）。 */
    UAnimSequenceBase* ResolveSlotAsset(UAnimationAsset* Asset) const;

    /** 受击染色计时结束：恢复所有小兵的阵营色。 */
    void RestoreFactionTint();

    /** 让一个被移除的小兵播死亡动画，动画播完再由定时器销毁组件（普通减员/覆灭都走它，避免瞬删）。 */
    void KillMeshWithDeathAnim(USkeletalMeshComponent* Comp);

    /** 定时器回调：销毁一个正在播死亡动画的小兵组件（KillMeshWithDeathAnim 延时调用）。 */
    void DestroyDyingMesh(USkeletalMeshComponent* Comp);

    /** 定时器回调：冻结一个小兵的姿势（bPauseAnims），停在死亡末帧，避免 Slot 回退到 idle 造成"回到原位"闪烁。 */
    void FreezeMeshPose(USkeletalMeshComponent* Comp);

    /** 覆灭：把当前全部在场小兵逐个走 KillMeshWithDeathAnim，随后移出管理数组由各自定时器销毁。 */
    void PlayDeathOnAllMeshes();

    /** 定时器回调：死亡动画播完后的收尾（隐藏尸体 + 整队还池）。原"触发蓝图 OnDeath"已于 2026-09-18 删除。 */
    void OnDeathAnimFinished();

    FTimerHandle HitFlashTimerHandle;
    FTimerHandle AttackReturnTimerHandle;
    FTimerHandle DeathFinishTimerHandle;   // 死亡收尾定时器（可被 CancelPendingDeath 清掉）

    /** 死亡演出代数：PlayDeath / CancelPendingDeath 各自增；回调只在代数未变时生效。 */
    int32 DeathGeneration = 0;

    /** 从所属单位(AHexGarrisonEntity)读当前兵力。 */
    int32 GetOwnerTroops() const;
};
