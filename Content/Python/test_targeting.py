# test_targeting.py - 索敌 / 敌对判定 功能测试（验证"自相残杀"修复）
#
# 跑法（前提：编辑器里开着带六边形网格的游戏地图）：
#   1. 按 ~ 打开控制台
#   2. 输入：py "D:/UnrealProjects/DreamProject/Content/Python/test_targeting.py"
#   3. 看输出日志：[PASS] 绿字 / [FAIL] 红字，末尾有汇总
#
# 特性：
#   - 全程在临时 PIE(模拟)世界里跑，结束自动退出，不修改你的关卡资产
#   - 脚本任何出错只打红字日志，不会崩编辑器（Python 解释执行，异常被 on_tick 捕获）
#   - 走真实游戏代码：SpawnEntity 生成真实士兵，FindHostileSoldiersInRange /
#     HasHostileSoldierNearby / IsHostileFaction 全走真实 C++ 实现
#   - 比 C++ 自动化测试安全：C++ 测试里 NewObject + 自建 World 一旦野指针就整进程崩；
#     这里最多打红字，IDE 不会崩
#
# 覆盖场景：
#   T1 外交敌对矩阵（IsHostileFaction）：同阵营/中立/结盟均不敌对，宣战敌对
#   T2 FindHostileSoldiersInRange 修复：友军/盟友不被当敌，仅真正交战方入选；
#      并复现旧 bug（蓝图把 QueryFaction 硬编码成 Player）验证修复后免疫误传
#   T3 HasHostileSoldierNearby 同源修复：仅同阵营友军时（即便 QueryFaction=Player）不为真

import unreal

PASSED = []   # 通过的断言名
FAILED = []   # 失败的断言名

# 阵营枚举值（与 C++ EHexFaction 对齐；UE Python 枚举支持 == 与哈希，直接用于成员判定/集合）
PLAYER   = unreal.HexFaction.PLAYER
FACTION2 = unreal.HexFaction.FACTION2
FACTION3 = unreal.HexFaction.FACTION3
NEUTRAL  = unreal.HexFaction.NEUTRAL


def check(cond, name, detail=""):
    (PASSED if cond else FAILED).append(name)
    if cond:
        unreal.log("[PASS] %s %s" % (name, detail))
    else:
        unreal.log_error("[FAIL] %s %s" % (name, detail))


def get_sub(world, cls):
    """取世界子系统：走项目自己的 C++ 便捷 getter（GameGlobalLibrary）。
    UE 5.7 Python 没有取世界子系统的原生入口，故由 C++ 侧提供积木。"""
    lib = unreal.GameGlobalLibrary
    if cls == unreal.HexMapSubsystem:
        return lib.get_hex_map_subsystem(world)
    if cls == unreal.ArmySubsystem:
        return lib.get_army_subsystem(world)
    if cls == unreal.DiplomacySubsystem:
        return lib.get_diplomacy_subsystem(world)
    unreal.log_error("[诊断] get_sub 不认识的子系统类型：%s" % cls)
    return None


def free_cells(map_sys):
    grid = map_sys.get_grid_manager()
    if not grid:
        return []
    return [c for c in grid.get_all_coords() if map_sys.is_cell_free(c)]


def free_neighbors(map_sys, coord, count):
    """返回 coord 周围最多 count 个空闲邻格。"""
    out = []
    for n in unreal.HexMathLibrary.get_hex_neighbors(coord):
        if map_sys.is_cell_free(n):
            out.append(n)
            if len(out) >= count:
                break
    return out


def spawn(map_sys, cls, coord, faction, ctype):
    info = unreal.HexEntityInfo()
    info.entity_type = ctype
    info.owner_faction = faction
    return map_sys.spawn_entity(cls, coord, info)


def free_patch(map_sys):
    """找一个自身与全部 6 邻格都空闲的格子，避免地图既有实体干扰"仅友军"判定。"""
    for c in free_cells(map_sys):
        if all(map_sys.is_cell_free(n) for n in unreal.HexMathLibrary.get_hex_neighbors(c)):
            return c
    return None


def find_center_with_neighbors(map_sys, n):
    """找一个空闲格子，其周围至少有 n 个空闲邻格（用于需要放 攻击者+多个目标 的场景）。
    不固定用 cells[0]——前面场景已占格，cells[0] 周围可能已无足够空地。找不到返回 None。"""
    for c in free_cells(map_sys):
        if len(free_neighbors(map_sys, c, n)) >= n:
            return c
    return None


def factions_of(soldiers):
    return set(s.info.owner_faction for s in soldiers)


# ============ T1：外交敌对矩阵（直接打真实 IsHostileFaction） ============

def test_diplomacy(world):
    dip = get_sub(world, unreal.DiplomacySubsystem)
    if not dip:
        check(False, "外交-前置", "外交子系统未取到")
        return

    check(not dip.is_hostile_faction(unreal.HexFaction.FACTION2, unreal.HexFaction.FACTION2),
          "外交-同阵营不敌对")
    check(not dip.is_hostile_faction(unreal.HexFaction.FACTION2, unreal.HexFaction.NEUTRAL),
          "外交-中立阵营恒不敌对")

    dip.set_ally(unreal.HexFaction.FACTION2, unreal.HexFaction.FACTION3)
    check(not dip.is_hostile_faction(unreal.HexFaction.FACTION2, unreal.HexFaction.FACTION3),
          "外交-结盟不敌对")

    dip.set_war(unreal.HexFaction.FACTION2, unreal.HexFaction.PLAYER)
    check(dip.is_hostile_faction(unreal.HexFaction.FACTION2, unreal.HexFaction.PLAYER),
          "外交-宣战敌对")
    check(dip.is_hostile_faction(unreal.HexFaction.PLAYER, unreal.HexFaction.FACTION2),
          "外交-宣战对称")


# ============ T2：FindHostileSoldiersInRange 不把友军当目标（修复自相残杀） ============
# 场景：Faction2 射手，邻格一名同阵营友军(Mate)、一名结盟友军(Ally)、一名真正交战的 Player。
# 模拟旧 bug：蓝图把 QueryFaction 硬编码成 Player（查询者其实是 Faction2）。
#   修复前：以 Player 为参照 → 同阵营 Mate(=Faction2) 相对 Player 是敌 → 被选中 → 自相残杀。
#   修复后：参照取 Center 实体真实阵营(Faction2) → 友军/结盟均不算敌，仅真正交战的 Player 入选。

def test_find_hostile(world):
    map_sys = get_sub(world, unreal.HexMapSubsystem)
    dip = get_sub(world, unreal.DiplomacySubsystem)
    if not map_sys or not dip:
        check(False, "索敌-前置", "子系统未取到")
        return

    dip.set_war(unreal.HexFaction.FACTION2, unreal.HexFaction.PLAYER)
    dip.set_ally(unreal.HexFaction.FACTION2, unreal.HexFaction.FACTION3)

    cells = free_cells(map_sys)
    if not cells:
        check(False, "索敌-前置", "地图无空格")
        return
    center = find_center_with_neighbors(map_sys, 3)
    if center is None:
        check(False, "索敌-前置", "找不到周围有 3 个空格的中心（需放 友军/盟友/敌军）")
        return
    neighs = free_neighbors(map_sys, center, 3)
    mate_coord, ally_coord, enemy_coord = neighs[0], neighs[1], neighs[2]

    shooter = spawn(map_sys, unreal.HexSoldier, center,      unreal.HexFaction.FACTION2, unreal.HexContentType.SOLDIER)
    mate    = spawn(map_sys, unreal.HexSoldier, mate_coord,  unreal.HexFaction.FACTION2, unreal.HexContentType.SOLDIER)
    ally    = spawn(map_sys, unreal.HexSoldier, ally_coord,  unreal.HexFaction.FACTION3, unreal.HexContentType.SOLDIER)
    enemy   = spawn(map_sys, unreal.HexSoldier, enemy_coord, unreal.HexFaction.PLAYER,   unreal.HexContentType.SOLDIER)
    if not shooter or not mate or not ally or not enemy:
        check(False, "索敌-生成", "士兵生成失败")
        return

    # —— 关键回归：蓝图把 QueryFaction 硬编码成 Player（旧 bug 触发点）——
    bad = map_sys.find_hostile_soldiers_in_range(center, unreal.HexFaction.PLAYER, 1)
    bad_f = factions_of(bad)
    check(FACTION2 not in bad_f,
          "索敌-抗误传QueryFaction:同阵营友军不被当敌",
          "即使QueryFaction=Player，Faction2 友军不应入选")
    check(FACTION3 not in bad_f,
          "索敌-抗误传QueryFaction:结盟友军不被当敌",
          "即使QueryFaction=Player，Faction3 盟友不应入选")
    check(PLAYER in bad_f,
          "索敌-抗误传QueryFaction:真敌仍被识别",
          "即使QueryFaction=Player，真敌 Player 应入选")

    # —— 正确用法：传自身阵营 Faction2（应与修复后行为一致）——
    good = map_sys.find_hostile_soldiers_in_range(center, unreal.HexFaction.FACTION2, 1)
    good_f = factions_of(good)
    check(FACTION2 not in good_f, "索敌-正确传参:友军不被当敌")
    check(FACTION3 not in good_f, "索敌-正确传参:盟友不被当敌")
    check(PLAYER in good_f,       "索敌-正确传参:真敌被识别")

    # 修复核心：两次结果应完全一致（参照阵营取自中心实体，不受 QueryFaction 误传影响）
    check(good_f == bad_f, "索敌-结果不受QueryFaction影响",
          "正确传参 %s vs 误传 %s" % (good_f, bad_f))


# ============ T3：HasHostileSoldierNearby 同源修复（纯布尔版） ============
# 仅同阵营友军、无任何敌方时，QueryFaction 硬编码 Player 不应误判"有敌可打"。
#   修复前：IsHostileFaction(Player, Faction2)=true → 返回 true（自相残杀根源）。
#   修复后：参照自身阵营 → 同阵营不算敌 → 返回 false。

def test_has_hostile(world):
    map_sys = get_sub(world, unreal.HexMapSubsystem)
    dip = get_sub(world, unreal.DiplomacySubsystem)
    if not map_sys or not dip:
        check(False, "接敌-前置", "子系统未取到")
        return

    dip.set_war(unreal.HexFaction.FACTION2, unreal.HexFaction.PLAYER)
    dip.set_ally(unreal.HexFaction.FACTION2, unreal.HexFaction.FACTION3)

    cells = free_cells(map_sys)
    if not cells:
        check(False, "接敌-前置", "无空格")
        return
    center = find_center_with_neighbors(map_sys, 1)
    if center is None:
        check(False, "接敌-前置", "找不到带空闲邻格的中心")
        return
    neighs = free_neighbors(map_sys, center, 3)
    shooter = spawn(map_sys, unreal.HexSoldier, center,     unreal.HexFaction.FACTION2, unreal.HexContentType.SOLDIER)
    enemy   = spawn(map_sys, unreal.HexSoldier, neighs[0],  unreal.HexFaction.PLAYER,   unreal.HexContentType.SOLDIER)
    mate, ally = None, None
    if len(neighs) >= 3:
        mate = spawn(map_sys, unreal.HexSoldier, neighs[1], unreal.HexFaction.FACTION2, unreal.HexContentType.SOLDIER)
        ally = spawn(map_sys, unreal.HexSoldier, neighs[2], unreal.HexFaction.FACTION3, unreal.HexContentType.SOLDIER)
    if not shooter or not enemy:
        check(False, "接敌-生成", "士兵生成失败")
        return

    # 有敌军时应为真
    has = map_sys.has_hostile_soldier_nearby(center, unreal.HexFaction.FACTION2, 1)
    check(has, "接敌判定-有敌军时为真")

    # 仅同阵营友军、无任何敌方：旧 bug 据此误判"有敌可打" -> 自相残杀
    # 用完全空闲的一块地，保证附近没有地图既有实体干扰判定
    c2 = free_patch(map_sys)
    if c2 is None:
        check(True, "接敌-仅友军场景(跳过)", "找不到完全空闲的 3x3 区域，跳过")
        return
    n2 = free_neighbors(map_sys, c2, 1)
    if not n2:
        check(True, "接敌-仅友军场景(跳过)", "无邻格，跳过")
        return
    spawn(map_sys, unreal.HexSoldier, c2,    unreal.HexFaction.FACTION2, unreal.HexContentType.SOLDIER)
    spawn(map_sys, unreal.HexSoldier, n2[0], unreal.HexFaction.FACTION2, unreal.HexContentType.SOLDIER)

    # 正确用法（传自身阵营）
    has2 = map_sys.has_hostile_soldier_nearby(c2, unreal.HexFaction.FACTION2, 1)
    check(not has2, "接敌判定-仅友军时为假(不自相残杀)", "同阵营相邻不应判为有敌可打")
    # 复现旧 bug 触发点：硬编码 QueryFaction=Player
    has2_wrong = map_sys.has_hostile_soldier_nearby(c2, unreal.HexFaction.PLAYER, 1)
    check(not has2_wrong, "接敌判定-仅友军+硬编码Player也不误判",
          "QueryFaction=Player 时同阵营不应判敌")


# ============ T4：攻击 action 不会打己方（任务校验闸 + ResolveCombat 兜底） ============
# 直接实证"攻军 action 不会把 target 设成己方军队"：
#   - 任务目标校验：对同阵营/结盟目标设 Attack，validate_mission_target 应返回 FactionConflicts（不开火）
#   - ResolveCombat 兜底：让 Faction2 攻击者去打同阵营/结盟目标，对方兵力不变；打真正交战的 Player 才掉血

def test_combat_guard(world):
    map_sys = get_sub(world, unreal.HexMapSubsystem)
    army_sys = get_sub(world, unreal.ArmySubsystem)
    dip = get_sub(world, unreal.DiplomacySubsystem)
    if not map_sys or not army_sys or not dip:
        check(False, "战斗兜底-前置", "子系统未取到")
        return

    dip.set_war(unreal.HexFaction.FACTION2, unreal.HexFaction.PLAYER)
    dip.set_ally(unreal.HexFaction.FACTION2, unreal.HexFaction.FACTION3)

    cells = free_cells(map_sys)
    if not cells:
        check(False, "战斗兜底-前置", "地图无空格")
        return
    center = find_center_with_neighbors(map_sys, 3)
    if center is None:
        check(False, "战斗兜底-前置", "找不到周围有 3 个空格的中心（需放 友军/盟友/敌军）")
        return
    neighs = free_neighbors(map_sys, center, 3)

    attacker = spawn(map_sys, unreal.HexSoldier, center,     unreal.HexFaction.FACTION2, unreal.HexContentType.SOLDIER)
    mate     = spawn(map_sys, unreal.HexSoldier, neighs[0],  unreal.HexFaction.FACTION2, unreal.HexContentType.SOLDIER)
    ally     = spawn(map_sys, unreal.HexSoldier, neighs[1],  unreal.HexFaction.FACTION3, unreal.HexContentType.SOLDIER)
    enemy    = spawn(map_sys, unreal.HexSoldier, neighs[2],  unreal.HexFaction.PLAYER,   unreal.HexContentType.SOLDIER)
    if not attacker or not mate or not ally or not enemy:
        check(False, "战斗兜底-生成", "士兵生成失败")
        return
    for s in (attacker, mate, ally, enemy):
        s.set_troops(100)

    # —— 任务目标校验闸（开火前在 OnTacticalStep 里据此 AbortMission）——
    # EMissionTargetState 是 C++ UENUM；必须重编 C++ 模块（或 Live Coding）后才会进 Python 的 unreal
    # 命名空间。兼容两种命名（剥离 E 前缀 / 保留 E），拿不到就明确提示去重编，而不是糊里糊涂 FAIL。
    ms_enum = getattr(unreal, "MissionTargetState", None) or getattr(unreal, "EMissionTargetState", None)
    if ms_enum is None:
        check(False, "任务校验-枚举未暴露(需重编C++)",
              "unreal 里找不到 MissionTargetState/EMissionTargetState，请重编 C++ 模块后再跑本测试")
    else:
        conflict = ms_enum.FactionConflicts
        valid = ms_enum.Valid
        attacker.set_attack_target(mate)
        check(attacker.validate_mission_target() == conflict,
              "任务校验-同阵营友军判冲突(不开火)", "实际 %s" % attacker.validate_mission_target())
        attacker.set_attack_target(ally)
        check(attacker.validate_mission_target() == conflict,
              "任务校验-结盟友军判冲突(不开火)", "实际 %s" % attacker.validate_mission_target())
        attacker.set_attack_target(enemy)
        check(attacker.validate_mission_target() == valid,
              "任务校验-真正交战方判有效", "实际 %s" % attacker.validate_mission_target())

    # —— ResolveCombat 兜底：打友军/盟友不掉血，打敌军才掉血 ——
    army_sys.resolve_combat(attacker, mate)
    check(mate.get_troops() == 100, "战斗兜底-打同阵营友军不掉血(不自相残杀)",
          "友军剩余 %d" % mate.get_troops())
    army_sys.resolve_combat(attacker, ally)
    check(ally.get_troops() == 100, "战斗兜底-打结盟友军不掉血",
          "盟友剩余 %d" % ally.get_troops())
    army_sys.resolve_combat(attacker, enemy)
    check(enemy.get_troops() < 100, "战斗兜底-打真正交战方掉血",
          "敌军剩余 %d" % enemy.get_troops())


# ============ 主控状态机（挂在编辑器逐帧回调上，模拟世界有时间初始化） ============

STATE = {"phase": "start", "ticks": 0, "world": None}
HANDLE = [None]


def on_tick(_dt):
    try:
        STATE["ticks"] += 1

        if STATE["phase"] == "start":
            start_simulate()
            STATE["phase"] = "wait"
            unreal.log("[索敌测试] 模拟世界启动中……")

        elif STATE["phase"] == "wait":
            world = try_game_world()
            if world and get_sub(world, unreal.HexMapSubsystem):
                STATE["world"] = world
                STATE["phase"] = "run"
            elif STATE["ticks"] > 600:  # ~10 秒超时
                unreal.log_error("[索敌测试] 超时：模拟世界未能就绪。请确认当前打开的是带六边形网格的游戏地图。")
                finish()

        elif STATE["phase"] == "run":
            world = STATE["world"]
            unreal.log("[索敌测试] 开始执行（世界已就绪）=====")
            test_diplomacy(world)
            test_find_hostile(world)
            test_has_hostile(world)
            test_combat_guard(world)
            summarize()
            STATE["phase"] = "done"
            finish()

        elif STATE["phase"] == "done":
            pass

    except Exception as e:
        unreal.log_error("[索敌测试] 脚本异常：%s" % e)
        summarize()
        finish()


def start_simulate():
    # UE 5.7 起 EditorLevelLibrary.editor_play_simulate 已弃用，改用 LevelEditorSubsystem；
    # 为兼容旧版本保留回退。
    try:
        unreal.get_editor_subsystem(unreal.LevelEditorSubsystem).editor_play_simulate()
        return
    except Exception:
        pass
    try:
        unreal.EditorLevelLibrary.editor_play_simulate()
    except Exception:
        unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).editor_play_simulate()


def try_game_world():
    try:
        return unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    except Exception:
        return None


def summarize():
    total = len(PASSED) + len(FAILED)
    unreal.log("===== 索敌/敌对判定测试汇总：%d 通过 / %d 失败（共 %d 项）====="
               % (len(PASSED), len(FAILED), total))
    if FAILED:
        unreal.log_error("失败项：%s" % "、".join(FAILED))


def finish():
    if HANDLE[0] is not None:
        unreal.unregister_slate_post_tick_callback(HANDLE[0])
        HANDLE[0] = None
    try:
        unreal.EditorLevelLibrary.editor_end_play()
    except Exception:
        pass
    unreal.log("[索敌测试] 已退出模拟世界，关卡资产未做任何修改。")


HANDLE[0] = unreal.register_slate_post_tick_callback(on_tick)
unreal.log("[索敌测试] 脚本已装载：启动模拟世界并等待就绪……")
