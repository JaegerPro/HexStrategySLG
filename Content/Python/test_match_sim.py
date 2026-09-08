# test_match_sim.py - 模拟对局的功能测试（进城 / 兵兵互殴 / 攻城易主）
#
# 跑法（前提：编辑器里开着带六边形网格的游戏地图）：
#   1. 按 ~ 打开控制台
#   2. 输入：py "D:/UnrealProjects/DreamProject/Content/Python/test_match_sim.py"
#   3. 看输出日志：[PASS] 绿字 / [FAIL] 红字，末尾有汇总
#
# 特性：
#   - 全程在临时 PIE(模拟)世界里跑，结束自动退出，不修改你的关卡资产
#   - 脚本任何出错只打红字日志，不会崩编辑器（Python 解释执行）
#   - 测试用的城/兵全部由正规入口 SpawnEntity 生成，跑你真实的游戏代码

import unreal

PASSED = []   # 通过的断言名
FAILED = []   # 失败的断言名
PENDING = []  # 延迟一帧才验证的断言（Destroy 后 EndPlay 在下一帧，立刻查会误报）

# 简易状态机：start(启动模拟) -> wait(等世界就绪) -> run(跑测试) -> verify(下帧验证销毁) -> done
STATE = {"phase": "start", "ticks": 0, "world": None}
HANDLE = [None]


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
    unreal.log_error("[诊断] get_sub 不认识的子系统类型：%s" % cls)
    return None


def free_cells(map_sys):
    grid = map_sys.get_grid_manager()
    if not grid:
        return []
    return [c for c in grid.get_all_coords() if map_sys.is_cell_free(c)]


def free_neighbor_of(map_sys, coord):
    for n in unreal.HexMathLibrary.get_hex_neighbors(coord):
        if map_sys.is_cell_free(n):
            return n
    return None


def spawn(map_sys, cls, coord, faction, ctype):
    info = unreal.HexEntityInfo()
    info.entity_type = ctype
    info.owner_faction = faction
    return map_sys.spawn_entity(cls, coord, info)


# ============ 场景 1：进城并入（友军城池） ============

def test_enter_city(world):
    map_sys = get_sub(world, unreal.HexMapSubsystem)
    army_sys = get_sub(world, unreal.ArmySubsystem)

    cells = free_cells(map_sys)
    if not cells:
        check(False, "进城-前置", "地图上找不到空格（当前地图可能没有六边形网格）")
        return
    city_coord = cells[0]
    soldier_coord = free_neighbor_of(map_sys, city_coord)
    if soldier_coord is None:
        check(False, "进城-前置", "城周围没有空格放兵")
        return

    city = spawn(map_sys, unreal.HexCity, city_coord,
                 unreal.HexFaction.PLAYER, unreal.HexContentType.CITY)
    soldier = spawn(map_sys, unreal.HexSoldier, soldier_coord,
                    unreal.HexFaction.PLAYER, unreal.HexContentType.SOLDIER)
    if not city or not soldier:
        check(False, "进城-生成", "城/兵生成失败")
        return
    city.set_troops(100)
    soldier.set_troops(50)

    mission = unreal.HexMission()
    mission.type = unreal.HexMissionType.ENTER_CITY
    mission.target_entity = city
    soldier.set_mission(mission)

    # 下令进城（走你游戏的真实结算入口）
    army_sys.resolve_enter_city(soldier, city)

    troops = city.get_troops()
    check(troops == 150, "进城-兵力并入", "守军应 100+50=150，实际 %d" % troops)
    # 兵被 Destroy 是同步调用、但 EndPlay 清格子要下一帧 —— 推迟到 verify 阶段查
    PENDING.append((map_sys, soldier_coord, "进城-部队销毁清格"))


# ============ 场景 2：兵兵互殴（双向掉兵） ============

def test_combat(world):
    map_sys = get_sub(world, unreal.HexMapSubsystem)
    army_sys = get_sub(world, unreal.ArmySubsystem)

    pair = None
    for c in free_cells(map_sys):
        n = free_neighbor_of(map_sys, c)
        if n is not None:
            pair = (c, n)
            break
    if pair is None:
        check(False, "互殴-前置", "找不到相邻空格对")
        return

    a = spawn(map_sys, unreal.HexSoldier, pair[0],
              unreal.HexFaction.PLAYER, unreal.HexContentType.SOLDIER)
    b = spawn(map_sys, unreal.HexSoldier, pair[1],
              unreal.HexFaction.ENEMY, unreal.HexContentType.SOLDIER)
    if not a or not b:
        check(False, "互殴-生成", "士兵生成失败")
        return
    a.set_troops(100)
    b.set_troops(100)

    army_sys.resolve_combat(a, b)

    ta, tb = a.get_troops(), b.get_troops()
    check(tb < 100, "互殴-守方掉兵", "守方 100 -> %d" % tb)
    check(ta < 100, "互殴-攻方被反击", "攻方 100 -> %d" % ta)


# ============ 场景 3：攻城破城易主（城防打穿全链路） ============

def test_capture(world):
    map_sys = get_sub(world, unreal.HexMapSubsystem)

    cells = free_cells(map_sys)
    if not cells:
        check(False, "易主-前置", "没有空格")
        return
    city_coord = cells[0]
    soldier_coord = free_neighbor_of(map_sys, city_coord)
    if soldier_coord is None:
        check(False, "易主-前置", "城周围没有空格放兵")
        return

    city = spawn(map_sys, unreal.HexCity, city_coord,
                 unreal.HexFaction.ENEMY, unreal.HexContentType.CITY)
    soldier = spawn(map_sys, unreal.HexSoldier, soldier_coord,
                    unreal.HexFaction.PLAYER, unreal.HexContentType.SOLDIER)
    if not city or not soldier:
        check(False, "易主-生成", "城/兵生成失败")
        return
    city.set_troops(100)
    soldier.set_troops(50)

    # 一击打穿城防（1000 耐久），触发 HandleDefeated -> CaptureCity 全链路
    city.take_damage_amount(2000.0, soldier)

    owner = city.info.owner_faction
    check(owner == unreal.HexFaction.PLAYER, "易主-归属变更",
          "应易主给玩家，实际 %s" % owner)
    check(city.runtime.health >= city.runtime.max_health, "易主-城防回满",
          "城防 %.0f/%.0f" % (city.runtime.health, city.runtime.max_health))
    troops = city.get_troops()
    check(troops == 150, "易主-攻城兵并入守军", "守军应 0+100+50=150，实际 %d" % troops)
    PENDING.append((map_sys, soldier_coord, "易主-攻城兵销毁清格"))


# ============ 主控状态机（挂在编辑器逐帧回调上，模拟世界有时间初始化） ============

def on_tick(_dt):
    try:
        STATE["ticks"] += 1

        if STATE["phase"] == "start":
            start_simulate()
            STATE["phase"] = "wait"
            unreal.log("[对局测试] 模拟世界启动中……")

        elif STATE["phase"] == "wait":
            world = try_game_world()
            if world and get_sub(world, unreal.HexMapSubsystem):
                STATE["world"] = world
                STATE["phase"] = "run"
            elif STATE["ticks"] > 600:  # ~10 秒超时
                unreal.log_error("[对局测试] 超时：模拟世界未能就绪。请确认当前打开的是带六边形网格的游戏地图。")
                finish()

        elif STATE["phase"] == "run":
            world = STATE["world"]
            unreal.log("[对局测试] 开始执行（世界已就绪）=====")
            test_enter_city(world)
            test_combat(world)
            test_capture(world)
            STATE["phase"] = "verify"  # 等一帧，让 Destroy 的 EndPlay 清完格子

        elif STATE["phase"] == "verify":
            map_sys = get_sub(STATE["world"], unreal.HexMapSubsystem)
            for pending_map, coord, name in PENDING:
                occ = pending_map.get_entity_at(coord)
                check(occ is None, name, "该格应已空，实际被 %s 占用" % occ)
            summarize()
            STATE["phase"] = "done"
            finish()

    except Exception as e:
        unreal.log_error("[对局测试] 脚本异常：%s" % e)
        summarize()
        STATE["phase"] = "done"
        finish()


def start_simulate():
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
    unreal.log("===== 对局模拟测试汇总：%d 通过 / %d 失败（共 %d 项）====="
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
    unreal.log("[对局测试] 已退出模拟世界，关卡资产未做任何修改。")


HANDLE[0] = unreal.register_slate_post_tick_callback(on_tick)
unreal.log("[对局测试] 脚本已装载：启动模拟世界并等待就绪……")
