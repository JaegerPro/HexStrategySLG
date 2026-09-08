#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HexGridManager.h"   // 复用格子的枚举：EHexContentType / EHexFaction，以及 HexSize
#include "HexEntity.generated.h"

// 资源类型：城池库存/产出用。定义在实体模块共有头，便于城市与未来资源实体复用。
UENUM(BlueprintType)
enum class EResourceType : uint8
{
	Gold  UMETA(DisplayName = "金币"),
	Food  UMETA(DisplayName = "粮草"),
};

// 运行期状态：每个实例各一份，构造/游戏过程中变化（ID、血量）
USTRUCT(BlueprintType)
struct FHexEntityRuntimeState
{
	GENERATED_BODY()

	// 唯一 ID：构造时生成一次，运行期稳定。用于登记表反查 / 存档 主键
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Runtime")
	FGuid EntityID;

	// 当前血量
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Runtime")
	float Health = 100.f;

	// 最大血量
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Runtime")
	float MaxHealth = 100.f;
};

// 展示信息：编辑期填一次，菜单/信息面板/血条用
USTRUCT(BlueprintType)
struct FHexEntityInfo
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	EHexContentType EntityType;
	// 显示名：菜单、信息面板、头顶牌用的标题（蓝图可覆盖，留空则回退到 Actor 名）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	FText DisplayName;

	// 简述：详情面板 / 悬停提示里展示的一句话说明
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	FText Description;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	EHexFaction OwnerFaction;
	// 等级：排序、战力展示用
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	int32 Level = 1;

	// 初始兵力：SpawnEntity 动态生成时经此传入，由 AHexGarrisonEntity::Init 在 BeginPlay 前落地。
	// INDEX_NONE 表示"沿用类默认/实例填写的 Troops"，不强制覆盖（城池等不传即不受影响）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	int32 InitialTroops = INDEX_NONE;
};

// 所有"占格子"实体的统一基类（城池 / 资源 / 建筑都继承它）
// 蓝图里建 BP_HexCity、BP_Resource 之类，拖进场景就自动对齐格子。
// 它只负责：长什么样由蓝图定；位置自动吸到格子中心；属性暴露给面板。
UCLASS(Blueprintable)
class AHexEntity : public AActor
{
	GENERATED_BODY()

public:
	// 稳定根组件：构造函数里建好，actor 永远有合法 RootComponent（蓝图身体 Mesh / 小兵都挂它下面）。
	// 解决编辑器拖动重建瞬间"无根"导致的 000 与 Mesh 丢失。
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexEntity")
	TObjectPtr<USceneComponent> EntityRoot;
	AHexEntity();
	// 动态生成时调用：把传入的 Info 写入实体（覆盖编辑期填写的内容）。
	// 坐标唯一真相在 Map/Grid，由 Map 的 InitEntity 算好后回填，这里不碰坐标。
	// 改为 virtual：AHexGarrisonEntity 需在 BeginPlay 前据 InitialTroops 落地兵力，避免视觉先用类默认 Troops 拉满。
	virtual void Init(const FHexEntityInfo& InInfo);
	// —— 设计师在 Details 面板填的放置配置 ——

	// 放上去后这一格是否挡路（寻路会绕开）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexEntity")
	bool bBlockMovementWhenPlaced = true;

	// —— 展示信息（编辑期填，Details 里折叠成一组） ——
	// 实体的类型 / 阵营是这里唯一真相（Info.EntityType / Info.OwnerFaction），
	// 不要在外层再放一份重复字段，登记时只读 Info 这一份。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HexEntity")
	FHexEntityInfo Info;

	// —— 运行期状态（每个实例一份，构造/游戏中变化） ——
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "HexEntity")
	FHexEntityRuntimeState Runtime;

	// 把自身挪到最近格子的正中心（只改位置，不动格子数据）
	UFUNCTION(BlueprintCallable, Category = "HexEntity")
	void SnapToGrid();

	// 取自身所在格子坐标（BeginPlay 时缓存，运行期稳定可用）
	UFUNCTION(BlueprintPure, Category = "HexEntity")
	FHexCoord GetHexCoord() const { return CachedHexCoord; }

	// 由 MapSubsystem 在登记引用时回填坐标：BeginPlay 只交"自身引用"，
	// 坐标交给 Map 算（Map 握有 Grid，算完回填到这里）。
	void SetCachedHexCoord(const FHexCoord& Coord) { CachedHexCoord = Coord; }

	// 登记完成回调：MapSubsystem 在 InitEntity 回填坐标后调用（此时 GetHexCoord() 已就绪）。
	// 默认空实现；需要"落格即做事"的子类（如城池染周边）覆写。不要在 BeginPlay 里做坐标相关的事——那时坐标还没回填。
	virtual void OnGridRegistered() {}

	// ========== 阵营染色（按 Info.OwnerFaction 给 Mesh 上色）==========

	// 阵营→颜色配色表（蓝图可在 Class Defaults 里改；默认 中立灰/玩家蓝/敌方红）
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "HexEntity|Faction")
	TMap<EHexFaction, FLinearColor> FactionColors;

	// 材质里接收颜色的 Vector 参数名（和蓝图材质里的参数名保持一致；默认 TintColor）
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "HexEntity|Faction")
	FName FactionColorParamName = "TintColor";

	// 给传入的网格组件按当前 Info.OwnerFaction 上色：
	// 克隆一份动态材质实例（MID）并在其上写颜色参数，仅影响该 Mesh，互不串色。
	// 初始化 / 易主时都可调用，蓝图把自己的根 Mesh 组件传进来即可。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Faction")
	void ApplyFactionTint(UMeshComponent* TargetMesh);

	// 阵营变更后重涂（易主/占领后调一次即可即时变色）。
	// 传 Mesh 则用指定 Mesh；传 nullptr 则自动定位自身首个 Mesh 组件（取 Mesh 方式与 FlashRed 一致）。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Faction")
	void RefreshFactionColor(UMeshComponent* TargetMesh);

	/** 阵营染色用的材质参数名（供其它系统复用同一套染色，如军队小兵受击闪红后恢复）。 */
	FName GetFactionColorParamName() const { return FactionColorParamName; }

	/** 取当前阵营的染色颜色（供复用同一份 MID 时直接写回阵营色，避免重复 CreateDynamicMaterialInstance）。 */
	FLinearColor GetFactionColor() const { const FLinearColor* C = FactionColors.Find(Info.OwnerFaction); return C ? *C : FLinearColor::Gray; }

	// BeginPlay 末尾发出的蓝图事件钩子：此时自定义 Mesh 已就绪，
	// 蓝图在此事件里把自身根 Mesh 传给 ApplyFactionTint 完成初始化上色。
	UFUNCTION(BlueprintImplementableEvent, Category = "HexEntity|Faction")
	void OnEntityVisualReady();

	// —— 实体对象池（军队池，削大回合 AI 造兵的分配/BeginPlay/组件创建尖峰）——
	// 实体被 HexMapSubsystem 回收进池（停用但存活）时为 true；
	// 订阅 OnSubTurn/OnTurnAdvanced 的回调与战斗目标校验据此跳过/判失效，避免池中实体空转或互殴。
	UPROPERTY(BlueprintReadOnly, Category = "HexEntity|Pool")
	bool bInPool = false;

	// 从池中取出复用时重置为干净状态：基类重设 Info 与 bInPool，子类覆写清各自特字段（任务/动画/血量）。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Pool")
	virtual void ResetForReuse(const FHexEntityInfo& InInfo);

	// 被回收进池时调用：子类清自身对外引用/停动画等。基类默认空。
	virtual void OnReleased();

	// 按当前世界位置实时反算所在格子（实体在运行期移动后调用，无需等重新登记）
	UFUNCTION(BlueprintPure, Category = "HexEntity")
	FHexCoord GetHexCoordAtCurrentLocation() const;

	// —— 信息读取辅助（菜单直接绑这些，避免蓝图里再拼） ——

	// 取显示名：填了用填的，没填回退到 Actor 名字
	UFUNCTION(BlueprintPure, Category = "HexEntity|Info")
	FText GetDisplayName() const
	{
		return Info.DisplayName.IsEmpty() ? FText::FromName(GetFName()) : Info.DisplayName;
	}

	// 取唯一 ID（字符串版，蓝图表/日志用）
	UFUNCTION(BlueprintPure, Category = "HexEntity|Info")
	FString GetEntityIDString() const { return Runtime.EntityID.ToString(); }

	// 血量百分比 0~1：血条进度直接绑这个
	UFUNCTION(BlueprintPure, Category = "HexEntity|Runtime")
	float GetHealthPercent() const
	{
		return Runtime.MaxHealth > 0.f ? FMath::Clamp(Runtime.Health / Runtime.MaxHealth, 0.f, 1.f) : 0.f;
	}

	// ========== 战斗/受伤（通用基类接口，士兵与城池共用）==========
	// 注：兵力(Troops)不在基类——士兵/城池各自持有，避免建筑/资源点无辜白带此字段。

	/** 受到伤害：扣 Runtime.Health；归零时走 HandleDefeated()。Attacker=攻击方实体（内部取 Info.OwnerFaction 用，城池易主时用得到）。Damage 为浮点（攻击力已跟人数挂钩，可能为小数）。 */
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Combat")
	virtual void TakeDamageAmount(float Damage, AHexEntity* Attacker = nullptr);

	/** 是否已被击败。基类默认按血量（血量 <= 0）；士兵覆写为按兵力（Troops<=0）。城池被攻破、士兵阵亡都共用这判断 */
	UFUNCTION(BlueprintPure, Category = "HexEntity|Combat")
	virtual bool IsDefeated() const;

	/** 子类覆写：血量归零时的"被击败"处理。士兵=置死亡；城池=易主。Attacker=攻击方实体（取 Info.OwnerFaction 用） */
	virtual void HandleDefeated(AHexEntity* Attacker) {}

	/** 受击表现（飘字/闪红等由蓝图实现，Damage 为浮点损失的兵力/血量，蓝图按需取整显示） */
	UFUNCTION(BlueprintImplementableEvent, Category = "HexEntity|Combat")
	void OnDamageTaken(float Damage);

	/** 受击/开火时的缩放脉冲表现（C++ 自动，无需蓝图）。短暂放大后还原。 */
	void PulseScale(float Multiplier = 1.15f, float Duration = 0.12f);

	/** 受击闪红（C++ 自动，无需蓝图）。临时把 Mesh 染色为红，短暂后复原阵营色。 */
	void FlashRed(float Duration = 0.15f);

	/** 被击败表现（士兵=死亡动画；由蓝图实现） */
	UFUNCTION(BlueprintImplementableEvent, Category = "HexEntity|Combat")
	void OnDefeated();

	// 拖进场景 / 移动时自动吸附，所见即所得
	virtual void OnConstruction(const FTransform& Transform) override;

	// 编辑器里用视口 gizmo 拖动结束（松手）时触发；bFinished=true 即本次拖拽结束的那一下
#if WITH_EDITOR
	virtual void PostEditMove(bool bFinished) override;
#endif

	// PIE 开始时把自身登记进实体登记表（Subsystem），结束/销毁时注销
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	// 当前所在格子坐标（BeginPlay 时算好，注销时用）
	FHexCoord CachedHexCoord;

	// 取网格管理器：运行期走地图子系统缓存，编辑器构造期回退到场景查找（统一来源，不各自 GetActorOfClass）
	AHexGridManager* GetGridManager() const;
};
