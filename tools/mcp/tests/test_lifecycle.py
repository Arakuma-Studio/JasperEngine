"""Script lifecycle (script-lifecycle spec 11): init / onEnable / start / onDisable / onDestroy in
editor Play, the runtime script fields of get_runtime_entity, enabling a script while playing,
check_script's lifecycle warnings, and a scene loaded again in Play being built anew. After Stop,
an idle editor finishes cooking the scenes the project's build lacks, and that cook keeps the main
thread's frames short (#1371, #1397)."""

import asyncio
import re
import shutil
import statistics
import tempfile
import time
from pathlib import Path

import harness
from harness import REPO, Editor

EDITOR = {"create": True, "name": "Lifecycle"}
CI_EXCLUDED = ("long-running (about 100 s on a loaded server: a C++ script compiled for Play); "
               "in the full suite (MCP_SUITE=all) on the build servers")
AFTER_PLAYER_BUILDS = "a C++ script built for Play"
# a test's own cap: test_idle_editor_finishes_the_cook_pass plays a project of 101 scenes, whose first start
# reads every closed one (minutes with the nightly's heap checks) before the cook after Stop
TIMEOUT = 1500

LOGGER = """---@class Logger : ScriptInstance
local Logger = {}
function Logger:init()
    lifecycleInits = (lifecycleInits or 0) + 1
    print("lifecycle init " .. self.gameObject.name .. " " .. lifecycleInits)
end
function Logger:onEnable() print("lifecycle enable") end
function Logger:start() print("lifecycle start") end
function Logger:onDisable() print("lifecycle disable") end
function Logger:onDestroy() print("lifecycle destroy") end
function Logger:onApplicationQuit() print("lifecycle quit") end
return Logger
"""


def lifecycle_lines(entries: list[dict], counts: bool = True) -> list[str]:
    lines = [e["message"] for e in entries if e["message"].startswith("lifecycle ")]
    # "lifecycle init <name> <n>": n counts across Play sessions (a Lua global)
    return lines if counts else [" ".join(line.split(" ")[:3]) for line in lines]


async def test_check_script_lifecycle_warnings(ed: Editor):
    code = ("local M = { properties = {{ name = 'enabled', type = 'bool', default = true }} }\n"
            "function M:Update() end\n"
            "function M:onUpdate() end\n"
            "-- function M:Start() end\n"
            "function M:init() end\n"
            "return M\n")
    result = await ed.call("check_script", code=code, language="lua")
    warnings = result.get("warnings", [])
    text = " | ".join(w["message"] for w in warnings)
    ed.check(any(w["line"] == 2 and "Update is never called" in w["message"] and "onUpdate" in w["message"] for w in warnings), text)
    ed.check(any(w["line"] == 3 and "never registered" in w["message"] for w in warnings), text)
    ed.check(any("reserved name" in w["message"] for w in warnings), text)
    ed.check(not any("Start" in w["message"] for w in warnings), "a commented-out method is not reported")
    clean = await ed.call("check_script", code="local M = {}\nfunction M:init() RegisterEngineEvent(self, 'onUpdate') end\n"
                                                "function M:onUpdate() end\nfunction M:start() end\nreturn M\n", language="lua")
    ed.check("warnings" not in clean, f"no warnings for a correct script: {clean.get('warnings')}")


async def test_lifecycle_in_play(ed: Editor):
    await ed.call("eval_lua", code="lifecycleInits = nil", allow_edit_mode=True)
    entity = (await ed.call("create_entity", name="LifeHost", type="empty"))["entity_id"]
    await ed.call("create_script", kind="lua", name="Logger", content=LOGGER, entity=entity)
    await ed.console_since(None)
    await ed.call("play", action="start", auto_pause=True, fixed_fps=60)
    try:
        await ed.call("wait", frames=2)
        lines = lifecycle_lines(await ed.console_since())
        ed.check_eq(lines, ["lifecycle init LifeHost 1", "lifecycle enable", "lifecycle start"], "load order")

        live = await ed.call("get_runtime_entity", entity="LifeHost")
        script = live["scripts"][0]
        ed.check_eq((script["enabled"], script["initialized"], script["started"], script["active_and_enabled"]),
                    (True, True, True, True), f"runtime script fields: {script}")

        # the Inspector / MCP path: onDisable, onEnable at once
        await ed.call("set_runtime_property", entity="LifeHost", component="script", property="scripts[0].enabled", value=False)
        ed.check_eq(lifecycle_lines(await ed.console_since()), ["lifecycle disable"])
        live = await ed.call("get_runtime_entity", entity="LifeHost")
        ed.check_eq(live["scripts"][0]["active_and_enabled"], False)
        await ed.call("set_runtime_property", entity="LifeHost", component="script", property="scripts[0].enabled", value=True)
        await ed.call("wait", frames=1)
        ed.check_eq(lifecycle_lines(await ed.console_since()), ["lifecycle enable"], "start ran already")

        # from Lua: self.enabled, deactivating the GameObject
        value = await ed.call("eval_lua", code="local s = object('LifeHost'):getScript('Logger'); s.enabled = false; "
                                                "local was = s.isActiveAndEnabled; s.enabled = true; "
                                                "object('LifeHost'):setActive(false); return was, s.isActiveAndEnabled")
        ed.check_eq(value["values"], [False, False])
        ed.check_eq(lifecycle_lines(await ed.console_since()), ["lifecycle disable", "lifecycle enable", "lifecycle disable"])
        await ed.call("eval_lua", code="object('LifeHost'):setActive(true)")
        ed.check_eq(lifecycle_lines(await ed.console_since()), ["lifecycle enable"], "no second init")

        # the scene loaded again is built anew, as in an exported build (old onDestroy first)
        await ed.call("eval_lua", code="SceneManager.loadScene(SceneManager.currentSceneName)")
        await ed.call("wait", frames=3)
        ed.check_eq(lifecycle_lines(await ed.console_since()),
                    ["lifecycle disable", "lifecycle destroy", "lifecycle init LifeHost 2", "lifecycle enable", "lifecycle start"],
                    "reload: the old instance goes, a new one starts")
        count = await ed.call("eval_lua", code="return lifecycleInits, object('LifeHost'):getScript('Logger').isActiveAndEnabled")
        ed.check_eq(count["values"], [2, True])
        live = await ed.call("get_runtime_entity", entity="LifeHost")
        ed.check_eq(live["scripts"][0]["started"], True, "the default scene is the reloaded copy")
    finally:
        await ed.call("play", action="stop", auto_pause=False, fixed_fps=0)

    lines = lifecycle_lines(await ed.console_since())
    ed.check_eq(lines, ["lifecycle quit", "lifecycle disable", "lifecycle destroy"], "Play stop quits")
    # the played scene is back to its saved state, with its script
    listed = await ed.call("list_scripts", entity="LifeHost")
    ed.check_eq([s["class_name"] for s in listed["scripts"]], ["Logger"])
    await ed.check_alive()


async def test_disabled_and_inactive_scripts(ed: Editor):
    scene = (await ed.call("create_scene", name="Disabled", type="2d"))["scene"]["id"]
    host = (await ed.call("create_entity", name="OffHost", type="empty"))["entity_id"]
    asleep = (await ed.call("create_entity", name="Asleep", type="empty"))["entity_id"]
    await ed.call("create_script", kind="lua", name="Logger2", content=LOGGER.replace("Logger", "Logger2"), entity=host)
    await ed.call("attach_script", entity=asleep, path="Logger2.lua")
    await ed.call("update_script_entry", entity=host, enabled=False)
    await ed.call("set_entity_state", entity=asleep, active=False)
    await ed.console_since(None)
    await ed.call("play", action="start", scene=scene, auto_pause=True, fixed_fps=60)
    try:
        await ed.call("wait", frames=2)
        ed.check_eq(lifecycle_lines(await ed.console_since(), False), ["lifecycle init OffHost"],
                    "a disabled script inits (Awake); an inactive object waits")
        live = await ed.call("get_runtime_entity", entity="Asleep")
        ed.check_eq(live["scripts"][0]["initialized"], False)
        await ed.call("set_entity_state", entity="Asleep", active=True)
        ed.check_eq(lifecycle_lines(await ed.console_since(), False), ["lifecycle init Asleep", "lifecycle enable"])
        # update_script_entry in Play: enabled only, on the running GameObject
        await ed.check_error("update_script_entry", entity="OffHost", move_to=0, contains="only enabled")
        updated = await ed.call("update_script_entry", entity="OffHost", enabled=True)
        ed.check_eq(updated["scripts"][0]["enabled"], True)
        await ed.call("wait", frames=1)
        ed.check_eq(lifecycle_lines(await ed.console_since()), ["lifecycle enable", "lifecycle start", "lifecycle start"])
    finally:
        await ed.call("play", action="stop", auto_pause=False, fixed_fps=0)


CPP_HEADER = """#pragma once
#include "ScriptBase.h"
#include "ScriptProperty.h"
#include <string>

class CppLife : public jasperengine::ScriptBase {
public:
    DPROPERTY("Label")
    std::string label = "constructor";

    CppLife(jasperengine::Scene* scene, jasperengine::Entity entity);
    void init() override;
    void start() override;
    void onEnable() override;
    void onDisable() override;
    void onDestroy() override;
};
"""

CPP_SOURCE = """#include "CppLife.h"
#include "Log.h"

using namespace jasperengine;

CppLife::CppLife(Scene* scene, Entity entity): ScriptBase(scene, entity) {}
void CppLife::init() { Log::print("lifecycle cpp init %s %s", label.c_str(), getScript<CppLife>() == this ? "self" : "other"); }
void CppLife::start() { Log::print("lifecycle cpp start"); }
void CppLife::onEnable() { Log::print("lifecycle cpp enable %d", isEnabled() ? 1 : 0); }
void CppLife::onDisable() { Log::print("lifecycle cpp disable"); }
void CppLife::onDestroy() { Log::print("lifecycle cpp destroy"); }
"""


async def test_cpp_script_lifecycle(ed: Editor):
    scene = (await ed.call("create_scene", name="Cpp", type="2d"))["scene"]["id"]
    entity = (await ed.call("create_entity", scene=scene, name="CppHost", type="empty", select=False))["entity_id"]
    await ed.call("create_script", kind="cpp_script", name="CppLife", entity=entity, scene=scene,
                  header_content=CPP_HEADER, source_content=CPP_SOURCE)
    await ed.call("set_script_properties", entity=entity, scene=scene, values={"label": "bound"})
    await ed.call("save_scene", scene=scene, path="CppLife.scene")
    await ed.console_since(None)
    started = await ed.call_raw("play", {"action": "start", "scene": scene, "timeout_seconds": 900, "auto_pause": True,
                                         "fixed_fps": 60}, timeout=1000)
    ed.check(not started.is_error, f"play with the C++ script: {started.text[:1500]}")
    try:
        await ed.call("wait", frames=2)
        ed.check_eq(lifecycle_lines(await ed.console_since()),
                    ["lifecycle cpp init bound self", "lifecycle cpp enable 1", "lifecycle cpp start"],
                    "init after the properties are bound, then onEnable, then start")
        await ed.call("set_runtime_property", entity="CppHost", component="script", property="scripts[0].enabled", value=False)
        ed.check_eq(lifecycle_lines(await ed.console_since()), ["lifecycle cpp disable"])
        live = await ed.call("get_runtime_entity", entity="CppHost")
        ed.check_eq((live["scripts"][0]["initialized"], live["scripts"][0]["started"], live["scripts"][0]["active_and_enabled"]),
                    (True, True, False))
        await ed.call("set_runtime_property", entity="CppHost", component="script", property="scripts[0].enabled", value=True)
        ed.check_eq(lifecycle_lines(await ed.console_since()), ["lifecycle cpp enable 1"])
    finally:
        await ed.call("play", action="stop", auto_pause=False, fixed_fps=0)
    ed.check_eq(lifecycle_lines(await ed.console_since()), ["lifecycle cpp disable", "lifecycle cpp destroy"], "Play stop")


# enough closed scenes (900 KB each) that their cook outlasts the frames Stop itself asks for
COOK_COPIES = 100


def bench_with_copies(copies: int) -> Path:
    """The lighting bench (one 900 KB scene) and `copies` closed copies of its scene, in the build."""
    src = Path(tempfile.mkdtemp(prefix="lifecycle-cook-")) / "project"
    shutil.copytree(REPO / "tools" / "fixtures" / "lighting" / "bench", src)
    scene = (src / "bench.scene").read_text()
    listed = (src / "project.yaml").read_text().rstrip("\n") + "\n"
    for i in range(copies):
        guid = f"{i + 1:032x}"
        copy = re.sub(r"^guid: .*$", f"guid: {guid}", scene, count=1, flags=re.M)
        copy = re.sub(r"^id: .*$", f"id: {1000000 + i}", copy, count=1, flags=re.M)
        copy = re.sub(r"^name: .*$", f"name: CookCopy{i}", copy, count=1, flags=re.M)
        (src / f"cook_copy{i}.scene").write_text(copy)
        listed += f"  - filepath: cook_copy{i}.scene\n    filepathGuid: {guid}\n"
    (src / "project.yaml").write_text(listed)
    return src


# Play/Stop cycles a cook's step times are judged over: the median of the cycles, one alone is noise
COOK_CYCLES = 5

# what the editor reports at the end of each cook pass (JASPER_TEST_REPORT_COOK_STEPS): its steps
COOK_STEPS = re.compile(r"JASPER_TEST_EDITOR: cook pass (\d+): (\d+) of (\d+) scenes, (\d+) steps, "
                        r"longest ([0-9.]+) ms, p99 ([0-9.]+) ms, (\d+) restarts, "
                        r"at most (\d+) top-level GameObjects a step, (\d+) steps sharing a frame; "
                        r"longest step of a loaded scene ([0-9.]+) ms, of a closed scene ([0-9.]+) ms, of a bake ([0-9.]+) ms, "
                        r"the last ([0-9.]+) ms")


async def cook_steps_after_stop(ed: Editor, scene: str, cooked_dir: Path, scenes: int) -> dict:
    """Play, Stop, then the editor's report of the cook pass after it, once all `scenes` are cooked:
    its steps, longest step and p99 (ms), the most top-level GameObjects a step decoded, and the
    steps that ran in the same frame as the one before. No call meanwhile: the pass asks for its
    own frames (#1393)."""
    since = len(ed.stderr_text())
    await ed.call("play", action="start", scene=scene)
    await ed.call("wait", frames=2)
    await ed.call("play", action="stop")

    # (Play's start cooks the played scene itself: the pass after Stop cooks the others)
    def report(text: str):
        found = [m for m in COOK_STEPS.finditer(text[since:]) if int(m.group(2)) == int(m.group(3)) > 0]
        return found[-1] if found else None

    def cooked() -> int:
        return len(list(cooked_dir.glob("*.jscn")))

    try:
        await asyncio.wait_for(ed.wait_for_stderr(lambda text: report(text) is not None and cooked() == scenes), 900)
    except asyncio.TimeoutError:
        ed.fail(f"no cook pass ended with every scene cooked: {cooked()} of {scenes}")
    found = report(ed.stderr_text())
    return {"steps": int(found.group(4)), "longest": float(found.group(5)), "p99": float(found.group(6)),
            "nodes": int(found.group(8)), "shared": int(found.group(9)), "loaded": float(found.group(10)),
            "closed": float(found.group(11)), "bake": float(found.group(12)), "last": float(found.group(13))}


async def cook_cycles(ed: Editor, scene: str, scenes: int, cycles: int = 5) -> list[dict]:
    """`cycles` cooks after Stop, each of every scene (the cooked files removed before the next Play)"""
    cooked_dir = Path(ed.project) / ".jasperengine" / "cooked" / "scenes"
    passes = []
    for cycle in range(cycles):
        if cycle:
            for cooked in cooked_dir.glob("*.jscn"):
                cooked.unlink()
        passes.append(await cook_steps_after_stop(ed, scene, cooked_dir, scenes))
    return passes


def check_frames_between_steps(ed: Editor, passes: list[dict]) -> None:
    """A step a frame: the editor draws between two steps of the pass (a step sharing its frame with
    the one before would be a frame doing the work of two)."""
    ed.check_eq([p["shared"] for p in passes], [0] * len(passes), "steps sharing a frame, per cook")


async def test_cook_after_stop_keeps_frames_short():
    """After Play the editor cooks, a few steps a scene, every scene without a cooked file for the
    project's build. A closed scene's frame read, parsed and migrated its file too, two thirds of it
    for a large scene (#1371); a job reads it now, and its decode is cut into steps (#1397). The
    editor times the pass's steps itself (a stall sampled from outside could not tell #1371's fix
    from its absence, #1429): the longest step of 40 such scenes' pass and its p99, the medians of a
    few cooks, are reported against budgets. The test itself checks the steps' state: a frame each."""
    src = bench_with_copies(40)
    try:
        async with Editor(src, env={"JASPER_TEST_REPORT_COOK_STEPS": "1"}, stderr_events=True) as ed:
            passes = await cook_cycles(ed, "BakedLightingBench", 41)
            print(f"     cook passes: {passes}", flush=True)
            check_frames_between_steps(ed, passes)
            # BUDGETS
            what = f"cook pass step while 40 closed scenes cook after Stop (median of {len(passes)})"
            slow = harness.over_budget(what, {"longest": statistics.median(p["longest"] for p in passes)}, 80, unit="ms")
            slow |= harness.over_budget(what, {"p99": statistics.median(p["p99"] for p in passes)}, 60, unit="ms")
            ed.check(not slow, f"steps while the scenes cook: {slow}")
    finally:
        shutil.rmtree(src.parent, ignore_errors=True)


async def cook_during_prefab_changes(ed: Editor, seconds: float) -> dict:
    """Play, Stop, then Leaf0's Part0 moved and the move applied to the prefab, a call after another,
    for `seconds` while the pass cooks; then the pass's report once every scene is cooked."""
    cooked_dir = Path(ed.project) / ".jasperengine" / "cooked" / "scenes"
    for cooked in cooked_dir.glob("*.jscn"):
        cooked.unlink()
    since = len(ed.stderr_text())
    await ed.call("play", action="start", scene="Base")
    await ed.call("wait", frames=2)
    await ed.call("play", action="stop")
    sid = (await ed.call("list_scenes"))["selected_scene_id"]
    end = time.monotonic() + seconds
    moves = 0
    while time.monotonic() < end:
        moves += 1
        await ed.call("set_properties", scene=sid, entity="Comp0/Leaf0/Part0", values={"transform": {"position": [moves % 7, 1, 0]}})
        await ed.call("prefab_overrides", scene=sid, entity="Comp0/Leaf0/Part0", action="apply", component="transform",
                      properties=["position"])

    def report(text: str):
        found = [m for m in COOK_STEPS.finditer(text[since:]) if int(m.group(2)) == int(m.group(3)) > 0]
        return found[-1] if found else None

    try:
        await asyncio.wait_for(ed.wait_for_stderr(lambda text: report(text) is not None and
                                                  len(list(cooked_dir.glob("*.jscn"))) == PREFAB_LEVELS + 1), 900)
    except asyncio.TimeoutError:
        ed.fail(f"no cook pass ended once the changes stopped: {len(list(cooked_dir.glob('*.jscn')))} of {PREFAB_LEVELS + 1}")
    found = report(ed.stderr_text())
    return {"moves": moves, "steps": int(found.group(4)), "longest": float(found.group(5)), "restarts": int(found.group(7)),
            "nodes": int(found.group(8)), "closed": float(found.group(11))}


PREFAB_LEAVES = 20
PREFAB_COMPOSITES = 8
PREFAB_LEVELS = 12
PREFAB_PER_LEVEL = 30


async def prefab_heavy_project() -> Path:
    """#1395's project: 20 leaf prefabs (a cube and 4 child cubes), 8 prefabs nesting 4 leaves each,
    12 closed scenes of 30 instances each, and Base, which holds every prefab."""
    async with Editor(create=True, name="Cook Prefabs", keep=True, call_timeout=600) as gen:
        base = (await gen.call("create_scene", name="Base", type="3D", path="Base.scene", in_build=True))["scene"]["id"]
        leaves = []
        for k in range(PREFAB_LEAVES):
            root = (await gen.call("create_entity", scene=base, type="cube", name=f"Leaf{k}", select=False))["entity_id"]
            for c in range(4):
                await gen.call("create_entity", scene=base, type="cube", name=f"Part{c}", parent=root, position=[c, 1, 0], select=False)
            path = f"prefabs/Leaf{k}.prefab"
            await gen.call("create_prefab", scene=base, entity=root, path=path)
            await gen.call("delete_entities", scene=base, entities=[root])
            leaves.append(path)
        composites = []
        for k in range(PREFAB_COMPOSITES):
            root = (await gen.call("create_entity", scene=base, type="empty", name=f"Comp{k}", select=False))["entity_id"]
            for j in range(4):
                await gen.call("instantiate_prefab", prefab=leaves[(k * 4 + j) % PREFAB_LEAVES], scene=base, parent=root,
                               position=[j * 2, 0, 0])
            path = f"prefabs/Comp{k}.prefab"
            await gen.call("create_prefab", scene=base, entity=root, path=path)
            composites.append(path)
        await gen.call("save_scene", scene=base)
        everything = leaves + composites
        for level in range(PREFAB_LEVELS):
            sid = (await gen.call("create_scene", name=f"Level{level}", type="3D", path=f"Level{level}.scene", in_build=True,
                                  close_previous=True))["scene"]["id"]
            for n in range(PREFAB_PER_LEVEL):
                await gen.call("instantiate_prefab", prefab=everything[(level * 7 + n) % len(everything)], scene=sid,
                               position=[n % 6 * 3, 0, n // 6 * 3])
            await gen.call("save_scene", scene=sid)
        await gen.call("open_scene", scene="Base", close_previous=True)
        made = Path(gen.project)
    src = Path(tempfile.mkdtemp(prefix="lifecycle-prefabs-")) / "project"
    shutil.copytree(made, src)
    shutil.rmtree(made.parent, ignore_errors=True)
    shutil.rmtree(src / ".jasperengine" / "cooked", ignore_errors=True)
    return src


async def test_cook_after_stop_slices_prefab_heavy_scenes():
    """The project of #1395's measure: its prefab import was 343 of 407 ms a closed scene, one frame.
    A closed scene is decoded a few top-level GameObjects a step now (#1397). The test checks that
    state: no closed scene's 32 top-level GameObjects decoded in one step, and a frame between steps.
    The longest step, the bakes and the last step's prefab cook included, is reported against the
    spec's R7 (50 ms) on the median of a few cooks."""
    src = await prefab_heavy_project()
    try:
        async with Editor(src, env={"JASPER_TEST_REPORT_COOK_STEPS": "1"}, stderr_events=True) as ed:
            passes = await cook_cycles(ed, "Base", PREFAB_LEVELS + 1)
            print(f"     prefab-heavy cook passes: {passes}", flush=True)
            check_frames_between_steps(ed, passes)
            ed.check(all(p["nodes"] < PREFAB_PER_LEVEL for p in passes),
                     f"a closed scene's {PREFAB_PER_LEVEL} instances decoded over several steps: {[p['nodes'] for p in passes]}")
            ed.check(all(p["steps"] > 2 * PREFAB_LEVELS for p in passes), f"steps per cook: {[p['steps'] for p in passes]}")
            what = f"cook pass step while 12 prefab-heavy closed scenes cook after Stop (median of {len(passes)})"
            slow = harness.over_budget(what, {"longest": statistics.median(p["longest"] for p in passes)}, 50, unit="ms")
            ed.check(not slow, f"steps while the scenes cook: {slow}")

            # A prefab every scene uses changed again and again while the pass runs (a drag on a value,
            # applied to Leaf0, a call at a time): a scene whose decode held it is dropped and waits
            # until the changes stop, then the pass ends with them
            drag = await cook_during_prefab_changes(ed, seconds=10)
            print(f"     prefab-heavy cook with Leaf0 changing for 10 s: {drag}", flush=True)
            ed.check(drag["nodes"] < PREFAB_PER_LEVEL, f"no scene decoded in one step during the changes: {drag}")
            ed.check(drag["restarts"] <= PREFAB_LEVELS + 1, f"a scene dropped once at most while the changes go on: {drag}")
            harness.over_budget("cook pass step while Leaf0 changes for 10 s", {"longest": drag["longest"]}, 50, unit="ms")
    finally:
        shutil.rmtree(src.parent, ignore_errors=True)


async def test_cook_after_stop_one_huge_prefab_instance():
    """Slicing's limit (#1397): a step decodes at least one whole top-level GameObject, so a closed
    scene holding one instance of a large prefab (337 GameObjects: 16 prefabs nesting 4 of 5 each)
    is that instance's import in one step. The scene cooks, and that step's time is printed (the
    prefab-heavy test holds the budget)."""
    async with Editor(create=True, name="Cook Huge", keep=True, call_timeout=600) as gen:
        base = (await gen.call("create_scene", name="Base", type="3D", path="Base.scene", in_build=True))["scene"]["id"]
        root = (await gen.call("create_entity", scene=base, type="cube", name="Leaf", select=False))["entity_id"]
        for c in range(4):
            await gen.call("create_entity", scene=base, type="cube", name=f"Part{c}", parent=root, position=[c, 1, 0], select=False)
        await gen.call("create_prefab", scene=base, entity=root, path="prefabs/Leaf.prefab")
        await gen.call("delete_entities", scene=base, entities=[root])
        comp = (await gen.call("create_entity", scene=base, type="empty", name="Comp", select=False))["entity_id"]
        for j in range(4):
            await gen.call("instantiate_prefab", prefab="prefabs/Leaf.prefab", scene=base, parent=comp, position=[j * 2, 0, 0])
        await gen.call("create_prefab", scene=base, entity=comp, path="prefabs/Comp.prefab")
        await gen.call("delete_entities", scene=base, entities=[comp])
        mega = (await gen.call("create_entity", scene=base, type="empty", name="Mega", select=False))["entity_id"]
        for j in range(16):
            await gen.call("instantiate_prefab", prefab="prefabs/Comp.prefab", scene=base, parent=mega, position=[j % 4 * 9, 0, j // 4 * 9])
        await gen.call("create_prefab", scene=base, entity=mega, path="prefabs/Mega.prefab")
        await gen.call("delete_entities", scene=base, entities=[mega])
        await gen.call("save_scene", scene=base)
        huge = (await gen.call("create_scene", name="Huge", type="3D", path="Huge.scene", in_build=True, close_previous=True))["scene"]["id"]
        await gen.call("instantiate_prefab", prefab="prefabs/Mega.prefab", scene=huge)
        await gen.call("save_scene", scene=huge)
        await gen.call("open_scene", scene="Base", close_previous=True)
        made = Path(gen.project)
    src = Path(tempfile.mkdtemp(prefix="lifecycle-huge-")) / "project"
    shutil.copytree(made, src)
    shutil.rmtree(made.parent, ignore_errors=True)
    shutil.rmtree(src / ".jasperengine" / "cooked", ignore_errors=True)
    try:
        async with Editor(src, env={"JASPER_TEST_REPORT_COOK_STEPS": "1"}, stderr_events=True) as ed:
            passes = await cook_cycles(ed, "Base", 2, cycles=3)
            check_frames_between_steps(ed, passes)
            print(f"     one top-level instance of 337 GameObjects: longest step "
                  f"{statistics.median(p['longest'] for p in passes):.1f} ms (median of {len(passes)}): {passes}", flush=True)
    finally:
        shutil.rmtree(src.parent, ignore_errors=True)


async def wait_play_state(ed: Editor, wanted: str, seconds: float) -> None:
    """get_play_state until its state is `wanted`, bounded: the last state when it never is."""
    deadline = time.monotonic() + seconds
    state = ""
    while time.monotonic() < deadline:
        state = (await ed.call("get_play_state")).get("state", "")
        if state == wanted:
            return
        await asyncio.sleep(0.25)
    ed.fail(f"Play never reached {wanted!r} in {seconds:g} s: {state!r}")


async def test_idle_editor_finishes_the_cook_pass():
    """After Play the editor cooks every scene without a cooked file for the project's build, a scene
    a frame. The pass asked for no frames: once Stop's own frames ended, an editor nobody touched went
    idle with scenes left, and the pass waited for the next input (#1371). The test goes quiet only
    once Play has started (its preparation marks the cook) and Stop has ended (no pass runs while a
    session is there): a Stop sent while a slow start was still reading the closed scenes ended a Play
    that never prepared, and the idle editor that followed had nothing to cook (#1388)."""
    src = bench_with_copies(COOK_COPIES)
    try:
        async with Editor(src, env={"JASPER_TEST_REPORT_IDLE": "1"}, stderr_events=True) as ed:
            started = time.monotonic()
            await ed.call("play", action="start", scene="BakedLightingBench")
            await wait_play_state(ed, "playing", 600)
            # a first Play reads every closed scene's shader keys: each file hashed once (#1418)
            harness.over_budget("Play start with 100 closed scenes never read", {"to playing": time.monotonic() - started}, 75)
            await ed.call("wait", frames=2)
            await ed.call("play", action="stop")
            await wait_play_state(ed, "stopped", 300)
            since = len(ed.stderr_text())
            # no call from here until the editor idles: a main-thread call would give it a frame
            await asyncio.wait_for(ed.wait_for_stderr(lambda text: "JASPER_TEST_EDITOR: idle\n" in text[since:]), 400)
            cooked = len(list((Path(ed.project) / ".jasperengine" / "cooked" / "scenes").glob("*.jscn")))
            status = await ed.call("editor_status")
            cooking = [job for job in status.get("jobs", []) if job.get("kind") == "cook_scenes"]
            ed.check(not cooking, f"idle with the pass unfinished: {cooking}, {cooked} of {COOK_COPIES + 1} scenes cooked")
            ed.check_eq(cooked, COOK_COPIES + 1, "every scene cooked once the editor idles")
    finally:
        shutil.rmtree(src.parent, ignore_errors=True)
