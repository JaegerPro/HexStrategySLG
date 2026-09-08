# 任务输出模板规范

## 功能模块总览模板

```
━━━━━━━━━━━━━━━━━━━━━━━━━━━━
📋 【策划案名称】功能模块总览
━━━━━━━━━━━━━━━━━━━━━━━━━━━━

| 序号 | 模块名称 | 核心功能 | 🟦蓝图工期 | 🟨C++工期 | 依赖 |
|------|---------|---------|-----------|----------|------|
| M1   | 地图网格系统 | 六边形/正方形地图生成、渲染、坐标转换 | 5天 | 3天 | 无 |
| M2   | 地图交互 | 点击选格、框选、右键移动 | 3天 | 2天 | M1 |
| M3   | 单位系统 | 创建、移动、属性 | 4天 | 3天 | M1 M2 |
| ...  | ...     | ...     | ...       | ...      | ...  |

📊 统计：
  - 蓝图原型总工期：XX 天（约 X 周）
  - C++ 重构总工期：XX 天（约 X 周）
  - 总工期（含缓冲）：XX 天

⚡ 关键路径：M1 → M2 → M5 → M8 → M12
```

## 功能点拆解模板

```
━━━━━━━━━━━━━━━━━━━━━━━━━━━━
🔧 M1-地图网格系统 功能点拆解
━━━━━━━━━━━━━━━━━━━━━━━━━━━━

【FP-001】创建空地图网格

🎮 游戏任务：在世界中铺设第一块战略地图
🎯 任务目标：在关卡中看到 N×N 个六边形/正方形格子，每个格子可独立显示颜色
🏆 奖励：你拥有了自己的战略沙盘

🟦 蓝图原型（预计 4h）：
  Step 1: 创建 BP_GridManager Actor，放在关卡中
  Step 2: 在 Construction Script 中，用 ForLoop 生成 N×N 个 Static Mesh Component
  Step 3: 实现 TileToWorld 函数（轴向坐标 → 世界坐标）
  Step 4: 给不同格子设不同颜色（用材质实例的 Vector Parameter）
  Step 5: 调整 Camera，让地图在视口居中

  🔍 蓝图验证方式：
    在编辑器中选中 BP_GridManager → 修改 GridSize 变量 → 地图自动更新格子数
    拖动 BP_GridManager 位置 → 地图跟随移动

🟨 C++ 重构（蓝图跑通后，预计 2h）：
  Step 1: 创建 GridManager.h/.cpp，继承 AActor
  Step 2: 用 UInstancedStaticMeshComponent 替代逐个 Static Mesh
  Step 3: 实现 TMap<FIntPoint, int32> 存储格子 → Instance 索引映射
  Step 4: 暴露 BlueprintCallable 的 SetTileColor(FIntPoint, FLinearColor)
  Step 5: 创建 BP_GridManager_Cpp 蓝图子类，设置 Mesh 和参数

────────────────────────

【FP-002】实现格子高亮选中

🎮 游戏任务：鼠标悬停时格子发光，点击时格子高亮
🎯 任务目标：鼠标移到哪个格子上哪个格子就变亮，点击后保持高亮
🏆 奖励：你可以"看见"你的领土了

🟦 蓝图原型（预计 3h）：
  Step 1: 在 PlayerController 中实现 GetMouseWorldLocation（用 LineTrace）
  Step 2: 调用 BP_GridManager 的 WorldToTile 函数获取鼠标所在格子
  Step 3: 悬停格子 → 设置该格子的材质为"高亮材质"
  Step 4: 点击格子 → 记录 SelectedTile，设置不同颜色的高亮
  Step 5: 鼠标移开 → 恢复悬停格子原色

  🔍 蓝图验证方式：
    Play → 移动鼠标到格子上 → 格子发光
    点击格子 → 格子保持高亮（不同颜色）
    点击另一个格子 → 上一个恢复，新格子高亮

🟨 C++ 重构（蓝图跑通后，预计 1.5h）：
  Step 1: 在 GridManager C++ 中添加 HighlightTile / ClearHighlight 方法
  Step 2: 创建 PlayerController C++ 子类，处理输入
  Step 3: 用 FTimerHandle 做鼠标悬停防抖（避免每帧都 Trace）
  Step 4: 蓝图子类只做材质设置，逻辑全在 C++
```

## 每日任务模板

```
━━━━━━━━━━━━━━━━━━━━━━━━━━━━
📅 【第 X 天】YYYY-MM-DD
━━━━━━━━━━━━━━━━━━━━━━━━━━━━

🎯 今日总目标：完成地图网格的渲染和基础交互

━━━━━━━━━━━━━━━━━━━━━━━━━━━━
📋 上午（4h）
━━━━━━━━━━━━━━━━━━━━━━━━━━━━
  □ [FP-001 Step 1-3] 创建 BP_GridManager，生成网格 — 预计 1.5h
  □ [FP-001 Step 4] 实现 TileToWorld 坐标转换 — 预计 1h
  □ [FP-001 Step 5] 格子颜色区分 + 相机调整 — 预计 1.5h

━━━━━━━━━━━━━━━━━━━━━━━━━━━━
📋 下午（4h）
━━━━━━━━━━━━━━━━━━━━━━━━━━━━
  □ [FP-002 Step 1-2] 鼠标位置检测 + WorldToTile — 预计 2h
  □ [FP-002 Step 3-4] 悬停高亮 + 点击选中 — 预计 2h

✅ 今日验收标准：
  - Play 后看到完整网格地图
  - 鼠标移到格子上有高亮效果
  - 点击格子后保持选中状态

📝 今日复盘（当天结束时填写）：
  - 遇到的问题：
  - 解决方案：
  - 明天要接着做的：
```

## 模块完成检查清单模板

```
━━━━━━━━━━━━━━━━━━━━━━━━━━━━
✅ M1-地图网格系统 完成检查
━━━━━━━━━━━━━━━━━━━━━━━━━━━━

蓝图原型：
  □ FP-001 创建空地图网格
  □ FP-002 实现格子高亮选中
  □ FP-003 实现邻接查询
  □ FP-004 实现范围高亮（移动范围预览）
  □ 全部功能可独立 Play 验证

C++ 重构：
  □ GridManager 核心类
  □ InstancedStaticMesh 替代逐个 Mesh
  □ 坐标转换纯 C++ 实现
  □ 蓝图子类可正常使用

集成测试：
  □ 与 M2 地图交互联动测试通过
  □ 性能：100×100 网格下 FPS > 60
```

## 常用 Unreal 蓝图操作速查

在写任务步骤时，使用以下标准化术语：

| 操作描述 | 蓝图操作 |
|---------|---------|
| 获取鼠标世界位置 | PlayerController → GetHitResultUnderCursor → Break Hit Result → Location |
| 创建动态材质 | Create Dynamic Material Instance → Set Vector Parameter Value |
| 循环生成对象 | ForLoop → Add Instance (InstancedStaticMesh) 或 Spawn Actor |
| 定时执行 | Set Timer by Event / Set Timer by Function Name |
| 数据表读取 | Get Data Table Row → Break [StructName] |
| 输入绑定 | Project Settings → Input → Action Mappings → 绑定到 IA_Click |
| Widget 显示/隐藏 | Create Widget → Add to Viewport / Remove from Parent |
| 存档 | Create Save Game Object → Save Game to Slot |
| 读档 | Load Game from Slot → Cast to SaveGame Class |
