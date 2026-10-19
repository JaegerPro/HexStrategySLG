#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HexGridManager.h"   // 复用格子的枚举：EHexContentType / EHexFaction，以及 HexSize
#include "HexEntity.generated.h"

// 资源类型：城池库存/产出用。定义在实体模块共有头，便于城市与未来资源实体复用。
// 人口也当一个"资源"：与金/粮共用同一套容器（Stockpile）与读写接口 —— 统一显示、统一配置。
UENUM(BlueprintType)
enum class EResourceType : uint8
{
	Gold  UMETA(DisplayName = "金币"),
	Food  UMETA(DisplayName = "粮草"),
	Population UMETA(DisplayName = "人口"),   // 加在末尾：不动 Gold/Food 已有的枚举值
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
	// 阶段 2-C1：运行期只读（设计期仍可填）。写请走 AHexEntity 的受伤收口，蓝图不该直接改血量。
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Runtime")
	float Health = 100.f;

	// 最大血量
	// 阶段 2-C1：运行期只读（设计期仍可填）。
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Runtime")
	float MaxHealth = 100.f;
};

// 展示信息：编辑期填一次，菜单/信息面板/血条用
USTRUCT(BlueprintType)
struct FHexEntityInfo
{
	GENERATED_BODY()

	// 显式写出现有默认值（零值语义不变）：只为消掉引擎的 EnumProperty is not initialized properly
	// —— 那条报的是"属性没有显式默认值"（元数据），不是运行期 bug。零值本就是 None（空）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	EHexContentType EntityType = EHexContentType::None;
	// 显示名：菜单、信息面板、头顶牌用的标题（蓝图可覆盖，留空则回退到 Actor 名）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	FText DisplayName;

	// 简述：详情面板 / 悬停提示里展示的一句话说明
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	FText Description;

	// 阶段 2-C1：运行期只读（设计期/关卡里仍可填）。易主要走城池/建筑自己的收口（如 CaptureCity），
	// 蓝图直接改它等于"不破城换阵营"，会让外交/胜负/寻路判定瞬间错乱。
	// 显式写出 Neutral = 现有零值，行为不变。注意别顺手改成哨兵 None(=255)：那是**行为变更**
	// （默认构造出来的实体从"中立"变成"无效"），要单独走一遍验收，不算一行默认值。
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Info")
	EHexFaction OwnerFaction = EHexFaction::Neutral;
	// 等级：排序、战力展示用
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	int32 Level = 1;

	// 初始兵力：SpawnEntity 动态生成时经此传入，由 AHexGarrisonEntity::Init 在 BeginPlay 前落地。
	// INDEX_NONE 表示"沿用类默认/实例填写的 Troops"，不强制覆盖（城池等不传即不受影响）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Info")
	int32 InitialTroops = INDEX_NONE;
};

// 【单一真相】实体的**逻辑在场状态**：它现在处在生命周期的哪一段。
//
// 为什么把两个 bool 收成一个枚举：
//   原先"在不在场"由 bInPool、bPendingDespawn 两个 bool 拼出来 —— 两个 bool = 8 种组合，
//   而真实存在的只有 3 种，非法组合只能靠各处"兜底"扶着（实测：ReleaseToPool 里要专门兜
//   "蓝图直接调"的情况、池自检要专门写"例外"）。收成一个状态后，非法组合**无法表达**。
//
// 生命周期是单向的：OnBoard →（逻辑离场）→ Leaving →（入池）→ Pooled →（复用/出生）→ OnBoard
UENUM(BlueprintType)
enum class EHexPresence : uint8
{
	OnBoard UMETA(DisplayName = "在棋盘上"),   // 可被操作：登记表 / 占格 / 寻路都能看到它
	Leaving UMETA(DisplayName = "已离场"),     // 逻辑已离场（尸体 / 走进城池），演出可能还在进行
	Pooled  UMETA(DisplayName = "已入池"),     // 已回收入池，等待复用（逻辑与表现都应停用）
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
	void SetCachedHexCoord(const FHexCoord& Coord) { CachedHexCoord = Coord; bHasCachedCoord = true; }

	// 登记完成回调：MapSubsystem 在 InitEntity 回填坐标后调用（此时 GetHexCoord() 已就绪）。
	// 默认空实现；需要"落格即做事"的子类（如城池染周边）覆写。不要在 BeginPlay 里做坐标相关的事——那时坐标还没回填。
	virtual void OnGridRegistered() {}

	// ========== 阵营染色（按 Info.OwnerFaction 给 Mesh 上色）==========

	// 阵营→颜色配色表（蓝图可在 Class Defaults 里改；默认 中立灰/玩家蓝/敌方红）
	// 【已回退】"颜色统一到 Core 全局表（UHexFactionStyle）"那次改动虽数值等价，
	// 但实测改变了 30 回合长谱的状态指纹（T23/S2 起分叉、可复现），机制未查明前不留树上。
	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "HexEntity|Faction")
	TMap<EHexFaction, FLinearColor> FactionColors;

	// 材质里接收颜色的 Vector 参数名（和蓝图材质里的参数名保持一致；默认 TintColor）
	// 注意：这是"材质绑定"，不是色表 —— 蓝图（BP_Army/BP_City/BP_Building）在用它，别改名。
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

	/** 取当前阵营的染色颜色（供复用同一份 MID 时直接写回阵营色，避免重复 CreateDynamicMaterialInstance）。
	 *  统一走 ResolveFactionColor()，保证与地板同源、不再各用各的表。 */
	FLinearColor GetFactionColor() const { return ResolveFactionColor(); }

	/** 解析本实体当前阵营的染色颜色（单一真相来源）：
	 *  优先取外交子系统调色板 —— 地形/归属查询表用的就是
	 *  DiplomacySubsystem::GetFactionPaletteIndex，这里取同一份 FactionPalette，
	 *  从而保证"实体染色"与"地板染色"颜色一致；
	 *  无子系统（编辑器预览等）或未配调色板时，回退实体自带的 FactionColors；都没有则灰。 */
	FLinearColor ResolveFactionColor() const;

	// BeginPlay 末尾发出的蓝图事件钩子：此时自定义 Mesh 已就绪，
	// 蓝图在此事件里把自身根 Mesh 传给 ApplyFactionTint 完成初始化上色。
	UFUNCTION(BlueprintImplementableEvent, Category = "HexEntity|Faction")
	void OnEntityVisualReady();

	// —— 实体对象池（军队池，削大回合 AI 造兵的分配/BeginPlay/组件创建尖峰）——
	// 【单一真相】实体当前处在生命周期的哪一段（见上方 EHexPresence）。**写它只走 SetPresence()**。
	UPROPERTY(BlueprintReadOnly, Category = "HexEntity|Pool")
	EHexPresence Presence = EHexPresence::OnBoard;

	// 状态迁移的唯一写入口（全项目只此一处改 Presence）。回退迁移会被报出来，而不是静默发生。
	void SetPresence(EHexPresence NewPresence);

	// 【单一判据】"逻辑上还在棋盘上吗" —— 可被操作 = 在场。全项目只此一处回答。
	// 收编前它就是 `bInPool || bPendingDespawn`，在 HexSoldier.cpp 里被逐字写了 4 遍、目标校验再写 1 遍。
	bool IsOnBoard() const { return Presence == EHexPresence::OnBoard; }

	// "已被池接管吗" —— 池自己的账（自检 / 悬空检测 / 幂等护栏）只问这一句。
	bool IsInPool() const { return Presence == EHexPresence::Pooled; }

	// 从池中取出复用时重置为干净状态：基类重设 Info 与 Presence，子类覆写清各自特字段（任务/动画/血量）。
	UFUNCTION(BlueprintCallable, Category = "HexEntity|Pool")
	virtual void ResetForReuse(const FHexEntityInfo& InInfo);

	// 被回收进池时调用：子类清自身对外引用/停动画等。基类默认空。
	virtual void OnReleased();

	// ============ 池化契约（BP 侧两个入口，C++ 保证被调用）============
	// 为什么需要：池化要求"从池里出来 ≡ 全新出生"。C++ 那一半由 ResetForReuse 负责 ✓，
	// 但**蓝图自己的变量/状态只能由蓝图自己清** ✗ —— 而池化恰恰不会重跑 BeginPlay ✗。
	// 不遵守的后果不是"不好看"，是**走向会变**：实测只把池取法从后进先出改成先进先出
	// （不改任何规则/数值），30 回合长谱 T9/S2 起分叉 250 条。
	// 判据（机器判，不靠自觉）：池取法 LIFO vs FIFO 双向验收必须一致。

	/**
	 * 从池中取出复用时调用（在 C++ 侧 ResetForReuse 之后）。
	 * **蓝图必须在这里把"自己读的所有状态"复位**，等价于 BeginPlay 里做过的那套初始化。
	 * 提示：若你的初始化在 BeginPlay 里，建议把它抽成一个自定义事件，BeginPlay 与 BP_OnReused 都调它 ——
	 * 这样"新建"和"复用"走同一条路，天然不会分叉。
	 */
	UFUNCTION(BlueprintImplementableEvent, Category = "HexEntity|Pool")
	void BP_OnReused();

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

	// 好认的短名：显示名 + 所在格坐标，如"城池(3,5)"/"农田(4,5)"。
	// 为什么用坐标：一格一实体 → 坐标天然唯一，既短又能区分个体，还能直接在地图上定位；
	// 且不像 GUID 那样随机、不像 Actor 实例名那样带 UAID 长串。
	// 日志/战报与头顶牌都读这一个函数，保证两处名字完全一致。
	// 坐标尚未回填时（BeginPlay 早期）只返回名字部分。
	UFUNCTION(BlueprintPure, Category = "HexEntity|Info")
	FString GetShortName() const;

	// 日志统一用的名字 = 短名 + (Actor 实例名)（实例名是 UAID 长串时只给短名）。
	// 为什么两段都要：短名（"市场#8" / "洛阳(-7,-5)"）短、好读、与头顶牌一致；而 Actor 实例名
	// （"BP_Market_C_8"）才是排查时习惯 grep 的那个串 —— 只给短名会导致按实例名过滤一条都搜不到。
	// 关卡里手动摆放的实体实例名是 UAID 长串（BP_City_C_UAID_..._1358819399），又长又不可检索，故不附
	// （在 World Outliner 里把这类 Actor 改个可读名，即可去掉长串、恢复可 grep）。
	// 所有日志点统一读这一个函数，保证"按名字过滤"在任何一行都有效。
	UFUNCTION(BlueprintPure, Category = "HexEntity|Info")
	FString GetLogName() const;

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

	/** 受击/开火时的缩放脉冲表现（C++ 自动，无需蓝图）。短暂放大后还原。 */
	void PulseScale(float Multiplier = 1.15f, float Duration = 0.12f);

	/** 受击闪红（C++ 自动，无需蓝图）。临时把 Mesh 染色为红，短暂后复原阵营色。 */
	void FlashRed(float Duration = 0.15f);

	// 拖进场景 / 移动时自动吸附，所见即所得
	virtual void OnConstruction(const FTransform& Transform) override;

	// 编辑器里用视口 gizmo 拖动结束（松手）时触发；bFinished=true 即本次拖拽结束的那一下
#if WITH_EDITOR
	virtual void PostEditMove(bool bFinished) override;
#endif

	// PIE 开始时把自身登记进实体登记表（Subsystem），结束/销毁时注销。
	// 顺序要紧：BeginPlay 一进来**先按配置表**（Config/GameConfig.ini）注入字段（见 Data/ConfigInject.h），
	// 再 Super::BeginPlay() 登记 —— 子类的 BeginPlay 里读到的就已是配置值。
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	// 当前所在格子坐标（BeginPlay 时算好，注销时用）
	FHexCoord CachedHexCoord;

	// 坐标是否已由 Map 回填：FHexCoord 默认 (0,0)，需它区分"还没回填"与"真在 (0,0) 格"
	bool bHasCachedCoord = false;

	// 取网格管理器：运行期走地图子系统缓存，编辑器构造期回退到场景查找（统一来源，不各自 GetActorOfClass）
	AHexGridManager* GetGridManager() const;
};
