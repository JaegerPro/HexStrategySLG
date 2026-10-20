// EnemyAISubsystem.h - 敌方 AI 总指挥：定预算(书) + 按回合计 + 循环挑最高分 action（行为在 action 子类里）

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HexGridManager.h"   // EHexFaction
#include "HexMapSubsystem.h"  // 按阵营枚举城/兵
#include "HexCity.h"          // AHexCity*（GetTroops）
#include "TurnSubsystem.h"    // 订阅 OnEnemyPhaseStart
#include "EnemyAIAction.h"    // UEnemyAIAction + FEnemyAIParams
#include "EnemyAIQueries.h"   // EnemyAI 命名空间（回合开始时算自适应阈值用 GetEffectiveAttackLine）
#include "EnemyAIInfluence.h" // 影响力场（只读观察：只算 + 只打日志，不被任何 action 读取）
#include "EnemyAICampaign.h"  // 战役层（基于影响力快照的判断，同样只观察）
#include "EnemyAIDirection.h" // 方向压力表（多规则投票 → 一条进攻方向，带有效期）
#include "EnemyAIBrain.h"     // 主脑：WorldView(输入) + Strategy(唯一决策) + 每阵营状态
#include "Tickable.h"            // FTickableGameObject：让子系统随 World 每帧 Tick（替代手开定时器）
#include "EnemyAISubsystem.generated.h"

class UHexActionLogSubsystem;

UCLASS(config = Game)
class UEnemyAISubsystem : public UWorldSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void OnWorldBeginPlay(UWorld& World) override;
	virtual void Deinitialize() override;

	// FTickableGameObject：每帧推进一步；⚠ GetTickableGameObjectWorld 必须返回本 World（否则 PIE 下不跑），
	// IsTickable 返回 bRunningAI
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override { return bRunningAI; }
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }

	// 每回合命令书基数（出兵/征兵/指挥各占 1 书；2026-09-24 由 4 调到 10，玩家侧同额）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	int32 CommandBudget = 10;

	// 每多一座城每回合多几本书（默认 0 = 与城数无关；调大 = 大国行动力更多）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI", meta = (ClampMin = "0"))
	int32 CommandBudgetPerExtraCity = 0;

	// 玩家阵营也交给 AI 接管（默认关；控制台 Hex.PlayerAI 1 开，回放时别再开否则打两次）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	bool bAlsoDrivePlayerFaction = false;

	// AI 每帧时间预算 ms：预算内连跑多个 action，用完让出本帧（默认 2；调大 = AI 阶段更短）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	float AIFrameBudgetMs = 2.0f;

	// 决策期参数表（唯一实例；ini / Details / 控制台改的就是它，见 FEnemyAIParams）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	FEnemyAIParams BaseParams;

	// 战略层旋钮（情绪/节奏）—— 和兵力旋钮分开放，两个结构体各自不会越滚越大
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Brain")
	FEnemyAIBrainParams BrainParams;

	// 逐阵营个性覆盖；留空 = 按 枚举值+本局随机种 自动派生（见 FEnemyAIPersonality）
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI")
	TMap<EHexFaction, FEnemyAIPersonality> FactionPersonalities;

	// —— 影响力场（2026-10-12 起：**只读观察**，只算 + 只打日志，不被任何 action 读取）——
	// 见 EnemyAIInfluence.h。目的不是"攒着以后用"，是**验证**它跟现有的"前线判断"
	// （= 敌城附近的那几座城）到底一不一样：一样 → 它就是换个算法，扔掉；
	// 不一样 → 那些差异点就是第一批可以用它的规则。
	//
	// 每个源（城 / 兵）只往半径内辐射，系数 1/(1+d²) —— 这是"影响力天生局部"，不是优化技巧。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Influence", meta = (ClampMin = "1", ClampMax = "60"))
	int32 InfluenceDecayRadius = 10;

	// 城的底数（一座空城也算"这儿有人"）；兵不加底数，纯按兵力辐射。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Influence", meta = (ClampMin = "0"))
	float InfluenceCityBase = 200.f;

	// —— 价值场（对地不对人：谁占着都一样值钱）——
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Influence", meta = (ClampMin = "0"))
	float InfluenceCityValue = 200.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Influence", meta = (ClampMin = "0"))
	float InfluenceResourceValue = 150.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Influence", meta = (ClampMin = "0"))
	float InfluenceBuildingValue = 80.f;

	// 每隔几回合打一次文本地图 + 战役计划（0 = 不打；第 1 回合总会打一份）。
	// ⚠ 只在要打日志的那一回合才重算（场 + 战役）—— 其余回合零开销。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Influence", meta = (ClampMin = "0"))
	int32 InfluenceLogInterval = 20;

	// 战役层：边界带影响力比 M/T 达到这个值才"推进"，否则先"集结"。
	// 这是个**阈值**不是开关 —— 含义是"我在这方向要有 (K-1) 的余量才动手"。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Campaign", meta = (ClampMin = "0.1"))
	float CampaignPushRatio = 1.2f;

	// 势场决策开关：0 = 旧行为（固定半径里有没有敌兵）；1 = 读影响力场（敌对威胁）。
	// 默认 0：打开后行为会变，必须能一键回到旧版做同种子对照。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Field", meta = (ClampMin = "0", ClampMax = "1"))
	int32 FieldMode = 0;

	// 势场模式下"这座城算被压"的门槛：敌对我的影响力比 > 此值才算（1 = 敌人至少与我对等）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Field", meta = (ClampMin = "0.1"))
	float FieldThreatRatio = 1.f;

	// 本回合影响力场快照（ObserveStrategy 每回合重建）。只读；给查询/日志用，别在别处缓存引用。
	const FEnemyAIInfluenceField& GetInfluenceField() const { return Influence; }

	// —— 方向压力表（2026-10-19）：多规则投票选"一条进攻方向"，带有效期 ——
	// 0 = 旧行为（每回合重算最弱的城）；1 = 读方向表（锁定期内所有出征都服务同一座目标城）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Direction", meta = (ClampMin = "0", ClampMax = "1"))
	int32 DirectionMode = 0;

	// 方向有效期（回合）：到期才允许换方向 —— 这是"看得出一股兵往哪走"的关键。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Direction", meta = (ClampMin = "1"))
	int32 DirectionHoldTurns = 4;

	// 只有离方向目标这么近的城才往前线送兵。全帝国一起往一个方向推 = 兵在路上饿死（实测饥荒 34→1583）。
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Direction", meta = (ClampMin = "1"))
	int32 DirectionLaunchRadius = 6;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Direction", meta = (ClampMin = "0"))
	float W_DirThreat = 1.f;      // ① 受压票权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Direction", meta = (ClampMin = "0"))
	float W_DirWeak = 1.f;        // ② 机会票权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Direction", meta = (ClampMin = "0"))
	float W_DirAlly = 0.2f;       // ③ 求援票权重
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "EnemyAI|Direction", meta = (ClampMin = "0"))
	float W_DirShortage = 2.f;    // ④ 缺兵票权重（负票放大）

	// 该阵营本回合的进攻方向；没算过 / 无方向 → nullptr。
	const FEnemyAIDirection* GetDirection(EHexFaction F) const { return Brain.FindDirection(F); }

	// 主脑状态（看见的 + 决定的）。只读；外部别缓存指针。
	const FEnemyAIBrainState* GetBrain(EHexFaction F) const { return Brain.Find(F); }

	// 行动集：优先级由各自 Score 决定，数组顺序无关。**只能由代码装配**（InitActions / C++ 子类）：
	// 已摘掉 EditAnywhere —— 从编辑器挂进来的 action 没人给它焊 Owner / 注配置，会静默不工作。
	UPROPERTY(BlueprintReadOnly, Category = "EnemyAI")
	TArray<UEnemyAIAction*> Actions;

	// 回放（确定性重演）：必须在第一个敌人阶段之前注入记录里的同一个种子，晚了本回合个性已派生完
	UFUNCTION(BlueprintCallable, Category = "EnemyAI|Replay")
	void SetWorldSeed(int32 InSeed);

	UFUNCTION(BlueprintPure, Category = "EnemyAI|Replay")
	int32 GetWorldSeed() const { return static_cast<int32>(WorldSeed); }

	// 本回合的账：换阵营时整体重建（加字段不用补清空）；⚠ action 不准直接碰它，只经 accessor 问
	struct FEnemyAITurnState
	{
		int32 Books = 0;                             // 本回合剩余命令书（出兵/征兵/指挥各占 1）
		TSet<const AHexCity*>    LaunchedCities;     // 本回合已出兵的城
		TSet<const AHexSoldier*> CommandedSoldiers;  // 本回合已指挥过的兵
		int32 AttackCount = 0;                       // 攻城/攻军次数（仅用于结束日志）
		int32 DevelopCount = 0;                      // 发展次数（仅用于结束日志）
		int32 DefendCount = 0;                       // 支援次数（仅用于结束日志）
	};

	// —— 本回合的"已用过"标记（读 TurnState）——
	bool WasCityLaunchedThisTurn(const AHexCity* C) const { return C && TurnState.LaunchedCities.Contains(C); }
	void MarkCityLaunchedThisTurn(AHexCity* C) { if (C) { TurnState.LaunchedCities.Add(C); } }

	bool WasSoldierCommandedThisTurn(const AHexSoldier* S) const { return S && TurnState.CommandedSoldiers.Contains(S); }
	void MarkSoldierCommandedThisTurn(AHexSoldier* S) { if (S) { TurnState.CommandedSoldiers.Add(S); } }

	// 给 action / 共享查询读 AI 自己的状态（以前拷进上下文，现在都问拥有者）
	FEnemyAIPersonality GetPersonality(EHexFaction F) const;
	// 该阵营本局见过的最高敌城守军（自适应阈值用，单调抬升）。
	int32 GetPeakGarrison(EHexFaction F) const;

	// —— 按阵营个性调制后的旋钮（原在 BuildTurn 里预计算进上下文；现在按需算，上下文不再装参数）——
	// 公式与原 BuildTurn 逐字一致，只是从"每回合算一次存起来"改成"读的时候算"。
	int32 GetSupplyRange(EHexFaction F) const;
	int32 GetEngageRange(EHexFaction F) const;
	int32 GetDefendRange(EHexFaction F) const;
	int32 GetMinReserve(EHexFaction F) const;
	float GetReserveFraction(EHexFaction F) const;
	float GetDefenseReserveFraction(EHexFaction F) const;
	float GetEmergencyReserveFraction(EHexFaction F) const;

	// —— action 的入口：action 通过 `Owner->` 读世界 / 本回合状态 ——
	UHexMapSubsystem*    GetMap() const;
	UBuildingSubsystem*  GetBuild() const;
	UDiplomacySubsystem* GetDip() const;
	EHexFaction GetFaction() const { return AICurrentFaction; }
	int32 GetTurn() const { return AICurrentTurn; }

	// —— 战役层（只读）：该阵营本回合的跨回合意图（打谁 / 打哪 / 处于哪个阶段）——
	// 每回合由 ObserveStrategy 重算；没算过（或该阵营不存在）→ nullptr。
	// 接线分步：A=只提频 + 提供入口（本步，无人读取）；B=CaptureCity 开始读（需配兵力配额）。
	const FEnemyAICampaign* GetCampaign(EHexFaction F) const { return Brain.FindCampaign(F); }
	int32 Books() const { return TurnState.Books; }
	void  ConsumeBook() { --TurnState.Books; }   // 出兵/征兵/指挥各占 1 本

	// AI 分帧是否还在跑：回放驱动器必须等它跑完才能推进下一个(大回合/小回合)。
	UFUNCTION(BlueprintPure, Category = "EnemyAI|Replay")
	bool IsAIRunning() const { return bRunningAI; }

	// 固定本局随机种（0=随机；复现某局时填它的种子，用完记得改回 0）
	UPROPERTY(EditAnywhere, config, Category = "EnemyAI|Replay")
	int32 FixedWorldSeed = 0;

private:
	UFUNCTION()
	void HandleEnemyPhase(int32 NewTurn);

	// 分帧执行：整回合拆成每帧一步（避免同帧集中 spawn 卡死）；⚠ 状态按生命期放：配置/游标/账各一处

	// 本局随机种：外部注入过就沿用，否则 FixedWorldSeed > 随机（并把取到的值打出来）
	void LogOrRollWorldSeed();
	// 装配行动集：为空则用默认集（每个都经 MakeAction 建好即办好入职）
	void InitActions();
	// 排本回合要跑的阵营名单（AI 阵营 [+ 演示开关下的玩家阵营]）
	void QueueFactions(UHexMapSubsystem* MapSys);

	// 每帧回调：时间预算驱动（AIFrameBudgetMs）——预算内连跑多个 action，用完即让出剩余帧；
	// 单 action 超 1ms 打 Warning 点名（定位"阻塞帧"的元凶 action）。
	void TickAI();
	// 分帧推进一步；返回 false = 本帧收工（名单跑完 / 预算用完）
	bool TickOneStep(double BudgetEnd, UHexActionLogSubsystem* LogSys);
	// 挑当前评分最高的可行 action（全 exhausted / 分数<=0 时返回 nullptr）
	UEnemyAIAction* PickBestAction() const;
	// 执行它一步：驱动标注 + 操作谱记录 + 超 1ms 点名 + 计数（失败则标 exhausted）
	void ExecuteOneStep(UEnemyAIAction& Action, UHexActionLogSubsystem* LogSys);
	// 只用于"结束日志"的动作计数（攻城/攻军、支援、发展各计一个）
	void CountActionForLog(UEnemyAIAction& Action);
	// 轮到某阵营开跑：换游标 → 整体重建账 → 重置各 action → 校准峰值 → 打开始日志。
	void BeginFactionTurn(EHexFaction F);
	// 当前阵营决策完成：打结束日志并推进到下一阵营
	void FinishPlan();
	// 全部阵营完成：复位分帧状态
	void FinishAI();

	// 校准某阵营的自适应峰值（跨回合单调抬升：本局见过的最高守军）。
	void CalibratePeak(EHexFaction F, const TArray<AHexCity*>& Cities);
	// 打印"开始"日志（纯日志；须在游标已指向 F 之后调用）。
	void LogFactionStart(EHexFaction F, int32 CityCount);

	// —— 战略观察（每回合重算；日志按间隔）——
	// 每回合：先建影响力场（世界快照），再用它算战役计划；顺序不能反（战役要读刚建好的场）。
	// A 步（2026-10-19）只提频 + 提供 GetCampaign 入口，仍无 action 读取；
	// 接线后的判据 = 同种子 playtest 逐项对照。
	void ObserveStrategy();
	FEnemyAIInfluenceField Influence;
	FEnemyAIBrain Brain;   // 主脑：每阵营（WorldView + Strategy）；Campaign/Direction 引擎挂在里面

	// —— 游标 ——
	EHexFaction AICurrentFaction = EHexFaction::Faction2;  // 当前正在跑的阵营
	int32 AICurrentTurn = 0;                               // 本回合回合号（整个敌人阶段不变）

	// —— 当前阵营本回合的账 ——
	FEnemyAITurnState TurnState;

	// —— 分帧进度 ——
	TArray<EHexFaction> PendingFactions;  // 本回合待跑的阵营名单（顺序执行）
	int32 FactionIndex = 0;               // 跑到名单第几个
	int32 LastResetIndex = -1;            // 上一帧已做过入场重置的下标（跨帧防重复）
	bool bRunningAI = false;              // AI 分帧进行中（防重入）

	TMap<EHexFaction, int32> PeakGarrisonByFaction;  // 每阵营跨回合持久：本局见过的最高守军，驱动自适应阈值
	bool bBound = false;

	uint32 WorldSeed = 0;        // 本局随机种：让各阵营的"随机"每局各异，避免每局 AI 行为完全复制
	bool bSeedInjected = false;  // 外部已显式注入过（回放驱动器）→ OnWorldBeginPlay 不再覆盖它
};
