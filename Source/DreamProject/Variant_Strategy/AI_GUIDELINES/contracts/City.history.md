# City 模块历史

> 只存历史；当前接口与规则见 `City.contract.md`。

- 2026-08-03：初版落地资源 / 出兵 / 易主三个原子接口；易主打通依赖 Army 模块提案。
- 2026-09-18：清理三个 0 命中的蓝图事件（`OnResourceProduced` / `OnGarrisonTrained` / `OnStarved`）。
- 2026-09-24：粮改按"本城区域里仍归我方的格数"产（`FoodPerRegionTile` / `DefaultFoodYield`）。
- 2026-09-29：**产粮模型改为"建筑岗位 + 人口上工"**（对齐文明6）：删 `FoodPerRegionTile` / `DefaultFoodYield` / `GetBuildingBonusYield`；`YieldPerTurn` 降级为"城心保底"；新增 `FCityPopulationRule Pop` 与私有 `AssignWorkersToBuildings`。
- 2026-09-29：`YieldBonus` 整条链删除（`AHexBuilding::YieldBonus` / `SetupBuilding` 的 `InYieldBonus` 参数 / `FBuildableInfo::YieldBonus`）；建筑数值改由 `Config/GameConfig.ini` 反射注入。
- 2026-09-29：`Entity/HexBuilding.*` 迁到 `Entity/Building/`（建筑域文件夹，含配置入口）。
