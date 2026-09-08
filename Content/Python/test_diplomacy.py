# test_diplomacy.py - 外交 CD / 阵营团灭 功能测试（验证两个真实 bug 修复）
#
# 跑法（前提：编辑器里开着带六边形网格的游戏地图）：
#   1. 按 ~ 打开控制台
#   2. 输入：py "D:/UnrealProjects/DreamProject/Content/Python/test_diplomacy.py"
#   3. 看输出日志：[PASS] 绿字 / [FAIL] 红字，末尾有汇总
#
# 覆盖的真实 bug：
#   Bug1 外交 CD 被 action bypass：SetAlly 后关系进入冷却期，但 SetWar 入口此前不判冷却，
#        导致 AI 的"宣战 action"在冷却期内照样能把关系改成交战（反复横跳）。
#        复现：SetAlly(F2,F3) 后立刻 SetWar(F2,F3)，修复后应保持同盟、不得越过冷却宣战。
#   Bug2 团灭阵营还被求盟：某阵营被灭（无任何城/兵）后，AI 的结盟目标筛选只按战力(=0)挑最弱，
#        于是"死人"成了最弱目标，AI 一直向其发结盟请求。
#        复现：向一个已团灭(无实体)的阵营 ProposeAlly，修复后应被拒（不生成待决提议）；
#        并直接验证新能力 IsFactionAlive（在场=有城或兵）。
#
# 这两个断言在"修复前"会 FAIL（即复现 bug），"修复后" PASS —— 这才是真复现，不是自造自修。

import unreal

PASSED = []
FAILED = []
HANDLE = [None]
STATE = {"phase": "init"}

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
    """取世界子系统：走项目自己的 C++ 便捷 getter（GameGlobalLibrary）。"""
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


def spawn(map_sys, cls, coord, faction, ctype):
    info = unreal.HexEntityInfo()
    info.entity_type = ctype
    info.owner_faction = faction
    return map_sys.spawn_entity(cls, coord, info)


# ============ Bug2：团灭阵营不应被当作外交目标 ============
def test_wiped_faction(world):
    dip = get_sub(world, unreal.DiplomacySubsystem)
    map_sys = get_sub(world, unreal.HexMapSubsystem)
    if not dip or not map_sys:
        check(False, "团灭-前置", "子系统缺失")
        return

    # FACTION2 放一个兵 → 在场（alive）
    cells = free_cells(map_sys)
    if not cells:
        check(False, "团灭-前置", "地图无空格")
        return
    s = spawn(map_sys, unreal.HexSoldier, cells[0], FACTION2, unreal.HexContentType.SOLDIER)
    if not s:
        check(False, "团灭-前置", "F2 士兵生成失败")
        return
    check(dip.is_faction_alive(FACTION2), "团灭-在场阵营为真", "F2 有兵→alive")

    # FACTION3 不放置任何实体；若地图本就摆了 F3，则跳过"死人"部分（换不成团灭样本）。
    if dip.is_faction_alive(FACTION3):
        check(True, "团灭-向死人求盟(跳过)", "F3 地图已有实体，非团灭样本")
        return

    check(not dip.is_faction_alive(FACTION3), "团灭-已灭阵营为假", "F3 无任何城/兵")

    # 向已团灭的 FACTION3 发结盟请求：修复后应被拒（不生成待决提议）。
    # 若 F2/F3 初始即同盟，ProposeAlly 会在更靠前短路，本断言无意义，故跳过。
    if dip.are_allied(FACTION2, FACTION3):
        check(True, "团灭-向死人求盟(跳过)", "F2/F3 初始已同盟，走不到死人判定")
        return
    dip.propose_ally(FACTION2, FACTION3)
    check(not dip.has_pending_ally_proposal(FACTION2, FACTION3),
          "团灭-向死人求盟被拒", "ProposeAlly 拒绝对已团灭阵营发请求")


# ============ Bug1：宣战应被关系变更冷却拦截 ============
def test_relation_cooldown(world):
    dip = get_sub(world, unreal.DiplomacySubsystem)
    if not dip:
        check(False, "CD-前置", "外交子系统缺失")
        return
    # SetAlly 会令 F2/F3 进入"关系变更冷却"；冷却期内 SetWar 必须被拦截。
    dip.set_ally(FACTION2, FACTION3)
    dip.set_war(FACTION2, FACTION3)   # 修复前：不判冷却，直接改成交战（bypass CD）
    check(dip.are_allied(FACTION2, FACTION3),
          "CD-盟友关系保持", "SetWar 被冷却拦截，F2/F3 仍为同盟")
    check(not dip.are_at_war(FACTION2, FACTION3),
          "CD-未越过冷却宣战", "关系变更冷却拦截了 SetWar（action 不再 bypass CD）")


def on_tick(context):
    try:
        if STATE["phase"] == "init":
            start_simulate()
            STATE["phase"] = "wait"
        elif STATE["phase"] == "wait":
            world = try_game_world()
            if world is None:
                return
            unreal.log("[外交测试] 开始执行（世界已就绪）=====")
            # 先跑团灭测试（不改关系状态），再跑 CD 测试，避免两者互相污染。
            test_wiped_faction(world)
            test_relation_cooldown(world)
            summarize()
            STATE["phase"] = "done"
            finish()
        elif STATE["phase"] == "done":
            pass
    except Exception as e:
        unreal.log_error("[外交测试] 脚本异常：%s" % e)
        summarize()
        finish()


def start_simulate():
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
    unreal.log("===== 外交 CD/团灭 测试汇总：%d 通过 / %d 失败（共 %d 项）====="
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
    unreal.log("[外交测试] 已退出模拟世界，关卡资产未做任何修改。")


HANDLE[0] = unreal.register_slate_post_tick_callback(on_tick)
unreal.log("[外交测试] 脚本已装载：启动模拟世界并等待就绪……")
