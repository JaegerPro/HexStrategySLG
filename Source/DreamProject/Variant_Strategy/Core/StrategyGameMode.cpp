#include "StrategyGameMode.h"
#include "HexMapSubsystem.h"       // InitAllEntities / GetGridManager / RegisterGridManager / SetHostileChecker
#include "HexGridManager.h"        // 断环：把阵营色来源注入网格
#include "DiplomacySubsystem.h" // 阵营调色板 + 敌对判定的唯一真相（注入源）
#include "VariantStrategyLog.h"

AStrategyGameMode::AStrategyGameMode()
{
	// 策略游戏可能需要 Tick（回合 / AI），默认可用，蓝图里不需要时可关
	PrimaryActorTick.bCanEverTick = true;
}

void AStrategyGameMode::BeginPlay()
{
	Super::BeginPlay();

	// 统一初始化所有已登记的 HexEntity。GameMode BeginPlay 是关卡里最晚的，
	// GridManager 和所有实体都早已 BeginPlay，坐标计算必能成功。
	UHexMapSubsystem* MapSys = GetWorld() ? GetWorld()->GetSubsystem<UHexMapSubsystem>() : nullptr;

	// ========== 【阶段 4 断环】把"上层才知道的事"从下层手里收回，改为组装点注入 ==========
	// 断掉两条 Core/门面 → 外交的硬依赖：
	//   ① 网格（Core）原本自己去找外交要阵营色  → 注入阵营色查询
	//   ② 地图门面原本自己去找外交判敌对        → 注入敌对判定
	// 唯一真相仍是外交子系统（调色板 / IsHostileFaction 都没搬走），所以：
	//   - "地板 / 实体 / HUD 同色"这条不变量保持；
	//   - "结盟/和睦阵营不算敌"这条语义保持；
	//   - 未注入时两处都回退到与历史一致的兜底，不会崩。
	// 时机：必须早于 InitAllEntities()——城池涂领地会写归属查询表（要颜色），
	// 而更早的建表只填"中立=地形色"，不需要外交，所以顺序安全。
	if (MapSys)
	{
		// 【兜底回归】网格的"登记"也要在这一刻显式完成：阶段 4 起网格自己不再注册（Core 不认识上层），
		// 若这里也不登记，就会退化成"靠 GetGridManager() 的惰性查找 + 缓存"——取用时机从"开局"变成"首个调用者"。
		AHexGridManager* Grid = MapSys->GetGridManager();
		if (Grid)
		{
			MapSys->RegisterGridManager(Grid);
		}

		if (UDiplomacySubsystem* Dip = GetWorld()->GetSubsystem<UDiplomacySubsystem>())
		{
			TWeakObjectPtr<UDiplomacySubsystem> WeakDip(Dip);

			if (Grid)
			{
				Grid->SetFactionColorProvider(
					[WeakDip](EHexFaction F) -> FLinearColor
					{
						return WeakDip.IsValid() ? WeakDip->GetFactionColor(F) : FLinearColor::Gray;
					});
			}

			MapSys->SetHostileChecker(
				[WeakDip](EHexFaction A, EHexFaction B) -> bool
				{
					return WeakDip.IsValid() ? WeakDip->IsHostileFaction(A, B)
					                         : (B != EHexFaction::Neutral && B != A);
				});

			UE_LOG(LogVariantStrategy, Log,
				TEXT("[断环] 已注入阵营色 + 敌对判定：Core/地图门面不再直接依赖外交子系统（同色与盟友语义不变）"));
		}
		else
		{
			UE_LOG(LogVariantStrategy, Warning,
				TEXT("[断环] 找不到 UDiplomacySubsystem：网格用兜底阵营色（灰）、门面用兜底敌对规则（非中立且非我方），"
				     "可能与配置不一致"));
		}

		MapSys->InitAllEntities();
	}

	// 外交关系由 UDiplomacySubsystem::Initialize 每局（含 PIE 重开）自动清空（回到群雄混战），无需在此手动重置。
}
