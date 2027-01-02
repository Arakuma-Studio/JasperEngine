"""analyze_shader and the cycle limits (docs/specs/S108-shader-cost.md R22-R45; AC11, AC14-AC17, AC21, AC22, AC28),
with a shell script in place of the Mali Offline Compiler: one cycle for every 1,000 bytes of GLSL ES it is given,
and on Mali-G615 one more for every atan (what costs only another GPU).

The tests run in order: malioc is missing until `shader-cost setup --package` installs the fake one,
and the same editor finds it on its next call.
"""

from __future__ import annotations

import asyncio
import contextlib
import io
import json
import os
import subprocess
import sys
import tarfile
from pathlib import Path

import harness
import pngdiff
from harness import Editor, tool_meta

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_build_method import fake_runtime, install  # noqa: E402

CI = True
EDITOR = {"create": True, "name": "ShaderCost"}
TIMEOUT = 600

GPUS = ["Mali-G52", "Mali-G57", "Mali-G615", "Immortalis-G925"]
LICENCE = "developer.arm.com"
VERT = "#version 450\n#include \"includes/surface_vs.glsl\"\n"
FRAG = ("#version 450\n// @shader mesh\nout vec4 g_finalColor;\n#include \"includes/output.glsl\"\n"
        "void main() { g_finalColor = finalizeColor(vec4(1.0, 0.5, 0.25, 1.0)); }\n")

MANIFEST = ("#version 450\n// @shader mesh\n// @property speed range(0, 4) 1 \"Speed\"\n"
            "uniform u_fs_customParams { float speed; float time; } customParams;\nout vec4 g_finalColor;\n#include \"includes/output.glsl\"\n")


def stripes(colour: str, x: str = "gl_FragCoord.x * 0.05") -> str:
    """A fork whose picture is `colour` in stripes that its time and a parameter move."""
    return MANIFEST + (f"void main() {{\n    float x = {x} + customParams.time * customParams.speed;\n"
                       f"    g_finalColor = finalizeColor(vec4({colour}, 1.0));\n}}\n")


WAVE = "vec3(0.5 + 0.5 * sin(x), 0.4, 0.2)"
# the same wave, the long way
LONG_WAVE = "vec3(0.5 + 0.5 * sin(x), 0.4, 0.2) * (sin(x) * sin(x) + cos(x) * cos(x)) + vec3(tan(x) * cos(x) - sin(x)) * 0.01"


def fake_package(ed: Editor):
    """Arm's package with the fake in it. It counts its runs in <scratch>/malioc-runs."""
    root = ed.scratch.root
    for stage in ("fragment", "vertex"):
        saved = harness.REPO / "editor" / "tests" / "fixtures" / "shadercost" / f"sprite.{stage}.Mali-G57.json"
        report = json.loads(saved.read_text())
        shader = report["shaders"][0]
        shader["hardware"]["core"] = "@CORE@"
        for variant in shader["variants"]:
            for path in ("longest_path_cycles", "shortest_path_cycles", "total_cycles"):
                cycles = variant["performance"][path]
                texture = variant["performance"]["pipelines"].index("texture")
                cycles["cycle_count"] = ["@COST@" if i == texture else 0.0 for i in range(len(cycles["cycle_count"]))]
                cycles["bound_pipelines"] = ["texture"]
        (root / f"malioc-{stage}.json").write_text(json.dumps(report).replace('"@COST@"', "@COST@"))
    cores = json.dumps({"schema": {"name": "list", "version": 0}, "cores": [{"core": gpu, "apis": ["OpenGL ES"]} for gpu in GPUS]})
    script = ("#!/bin/sh\ncase \"$1\" in\n--version) echo 'Mali Offline Compiler v2026.7.0 (Build 39474b)' ;;\n"
              f"--list) echo '{cores}' ;;\n"
              f"*) echo run >> '{root}/malioc-runs'\n"
              "   cost=$(awk -v gpu=\"$5\" '{n += length($0) + 1; if (gpu == \"Mali-G615\") n += 1000 * gsub(/atan\\(/, \"\")} END {printf \"%.3f\", n / 1000}')\n"
              f"   sed -e \"s/@COST@/$cost/g\" -e \"s/@CORE@/$5/g\" '{root}/malioc-'\"${{3#--}}.json\" ;;\nesac\n").encode()
    package = root / "Arm_Performance_Studio_2026.7_linux_x86-64.tgz"
    with tarfile.open(package, "w:gz") as archive:
        info = tarfile.TarInfo("Arm_Performance_Studio_2026.7/mali_offline_compiler/malioc")
        info.size, info.mode = len(script), 0o755
        archive.addfile(info, io.BytesIO(script))
    return package


async def cli(ed: Editor, *args: str) -> subprocess.CompletedProcess:
    env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME")}
    env["HOME"] = str(ed.scratch.home)   # the editor's own: where it looks for malioc
    return await asyncio.to_thread(subprocess.run, harness.editor_command() + list(args), cwd=str(ed.scratch.home), env=env,
                                   capture_output=True, text=True, timeout=300)


def runs(ed: Editor) -> int:
    log = ed.scratch.root / "malioc-runs"
    return len(log.read_text().splitlines()) if log.exists() else 0


async def test_hidden_until_profiling(ed: Editor):
    ed.check("analyze_shader" not in {t.name for t in await ed.tools(groups=None)}, "not in the default tools/list")
    ed.check("analyze_shader" in {t.name for t in await ed.tools(groups=["profiling"])}, "listed with profiling")
    ed.check_eq(tool_meta(ed.tool("analyze_shader")).get("jasper/group"), "profiling", "its group")
    prompt = await ed.session.get_prompt("optimize_shader", {"target": "library:toon"})
    text = prompt.messages[0].content.text
    for part in ("library:toon", "analyze_shader", "licence", "fork"):
        ed.check_in(part, text.lower(), "the prompt")


async def test_missing_then_installed(ed: Editor):
    missing = await ed.call_raw("analyze_shader", {"shader": "mesh:Ult"})
    ed.check(missing.is_error, f"no malioc is an error: {missing.text[:300]}")
    # an agent sees the text alone: who decides, about what, and the steps
    for part in ("not installed", "ask the user first", "Only the user can accept it", LICENCE, "--package", "no restart"):
        ed.check_in(part, missing.text, "the error's text")
    ed.check(missing.text.index("ask the user first") < missing.text.index("--package"), "the question comes before the steps")
    ed.check_eq(missing.value["error"]["code"], "tool_missing", "its code")
    ed.check(missing.value["setup"]["steps"] and missing.value["setup"]["searched"], f"setup: {missing.value['setup']}")

    done = await cli(ed, "shader-cost", "setup", "--package", str(fake_package(ed)), "--json")
    ed.check_eq(done.returncode, 0, f"the fake was installed: {done.stdout[-800:]} {done.stderr[-800:]}")
    found = await ed.call("analyze_shader", shader="mesh:Ult")
    ed.check_eq(found["tool_version"], "2026.7.0", "the same editor's next call finds it")


async def test_by_shader(ed: Editor):
    data = await ed.call("analyze_shader", shader="mesh:Ult,Uv1,Vc4,Txr")
    ed.check_eq((data["main_gpu"], data["gpus"], data["total"]), ("Mali-G57", GPUS, 1), "the project's GPUs")
    row = data["shaders"][0]
    ed.check_eq((row["shader"], row["source"]), ("mesh:Ult,Uv1,Vc4,Txr", "engine"), "named as it was asked for")
    ed.check(row["cycles"] > 0, f"cycles: {row}")
    ed.check_eq(row["findings"][0]["code"], "limited_by_texture", "the finding of its limiting unit")
    stages = {(cost["gpu"], cost["stage"]) for cost in row["costs"]}
    ed.check_eq(stages, {(gpu, stage) for gpu in GPUS for stage in ("fragment", "vertex")}, "one shader has every cost")
    ed.check_in("units", row["costs"][0], "and each unit")
    ed.check("not time" in data["unit"], "cycles are not a frame time")

    before = runs(ed)
    ed.check(before > 0, "the fake ran")
    one = await ed.call("analyze_shader", shader="mesh:Ult,Uv1,Vc4,Txr", gpus=["mali-g615 MC6"])
    ed.check_eq((one["main_gpu"], one["gpus"]), ("Mali-G615", ["Mali-G615"]), "gpus replaces the project's")
    ed.check_eq(runs(ed), before, "a cost it has is not measured again")
    await ed.check_error("analyze_shader", {"shader": "mesh:Ult", "gpus": ["Mali-G59"]}, contains="Mali-G57")
    await ed.check_error("analyze_shader", {"shader": "shaders/Nope"}, contains="list_shaders")


async def test_by_entity_and_scene(ed: Editor):
    for name, text in (("shaders/Flat.vert", VERT), ("shaders/Flat.frag", FRAG)):
        await ed.call("write_file", path=name, content=text, timeout=300)
    scene = (await ed.call("create_scene", name="Level", type="3D"))["scene"]["id"]
    made = [(await ed.call("create_entity", scene=scene, type="cube", name=name, select=False))["entity_id"] for name in ("Crate", "Box", "Rock")]
    crate, box, rock = made
    await ed.call("set_properties", scene=scene, entity=rock, values={"mesh": {"customShader": "shaders/Flat"}})

    lit = await ed.call("analyze_shader", scene=scene, entity=crate, submesh=0)
    row = lit["shaders"][0]
    ed.check_eq((lit["total"], row["source"], row["submesh"]), (1, "engine", 0), "the cube's one submesh")
    ed.check_eq([user["id"] for user in row["used_by"]], [crate], "what draws with it")
    ed.check("fork_shader" in lit["next"] and f'"entity":{crate}' in lit["next"], f"an engine shader is copied first: {lit['next']}")
    again = (await ed.call("analyze_shader", shader=row["shader"]))["shaders"][0]
    ed.check_eq((again["variant"], again["cycles"]), (row["variant"], row["cycles"]), "a row's shader asks for it again")
    flat = (await ed.call("analyze_shader", scene=scene, entity="Rock"))["shaders"][0]
    ed.check_eq((flat["shader"], flat["source"]), ("shaders/Flat", "project"), "the fork the cube draws with")
    ed.check(flat["file"].endswith("shaders/Flat.frag"), f"and its file: {flat}")
    ed.check(flat["cycles"] < row["cycles"], f"cheaper than Lit: {flat['cycles']} {row['cycles']}")
    await ed.check_error("analyze_shader", {"scene": scene, "entity": crate, "submesh": 4}, contains="submeshes 0..0")
    await ed.check_error("analyze_shader", {"scene": scene, "shader": "mesh:Ult"}, contains="shader, or entity, or scene")

    # side by side, and one more behind a wall: its shader is drawn, and none of its pixels are left
    for name, text in (("shaders/Hidden.vert", VERT), ("shaders/Hidden.frag", FRAG)):
        await ed.call("write_file", path=name, content=text, timeout=300)
    for entity, x in ((crate, -1.5), (box, 0.0), (rock, 1.5)):
        await ed.call("set_properties", scene=scene, entity=entity, values={"transform": {"position": [x, 0, 0]}})
    wall = (await ed.call("create_entity", scene=scene, type="cube", name="Wall", position=[0, 0, -3], scale=[30, 30, 1], select=False))["entity_id"]
    await ed.call("create_entity", scene=scene, type="cube", name="Hidden", position=[0, 0, -8], select=False,
                  values={"mesh": {"customShader": "shaders/Hidden"}})
    await ed.call("create_entity", scene=scene, type="camera", name="Eye", position=[0, 0, 6], select=False, values={"camera": {"target": [0, 0, 0]}})
    await ed.call("set_main_camera", scene=scene, entity="Eye")

    whole = await ed.call("analyze_shader", scene=scene)
    ed.check("frame_error" not in whole and whole["frame"]["cycles_per_screen_pixel"] > 0, f"the frame was counted: {whole.get('frame')} {whole.get('frame_error')}")
    shares = [shader["frame_share_percent"] for shader in whole["shaders"]]
    ed.check_eq(shares, sorted(shares, reverse=True), "the most work in the frame first")
    ed.check(abs(sum(shares) - 100.0) <= 0.1 * len(shares), f"the shares are of the whole frame: {shares}")
    pixels = whole["frame"]["pixels"]
    work = sum(shader["cycles"] * shader["screen_percent"] / 100.0 * pixels for shader in whole["shaders"])
    ed.check(abs(work / pixels / whole["frame"]["cycles_per_screen_pixel"] - 1.0) < 0.02, f"cycles by pixels: {work / pixels} {whole['frame']}")
    screen = {shader["shader"]: shader["screen_percent"] for shader in whole["shaders"]}
    ed.check(0 < screen["shaders/Flat"] < 30, f"one cube's part of the screen: {screen}")
    ed.check_eq(screen["shaders/Hidden"], 0, "what the wall hides shades nothing")
    users = {shader["variant"]: [user["id"] for user in shader.get("used_by", [])] for shader in whole["shaders"]}
    ed.check(sorted([crate, box, wall]) in [sorted(ids) for ids in users.values()], f"one row for the three Lit cubes: {users}")
    ed.check_eq(sum(shader["shader"] == "shaders/Flat" for shader in whole["shaders"]), 1, "the fork is in it")
    first = await ed.call("analyze_shader", scene=scene, limit=1)
    ed.check_eq((len(first["shaders"]), first["total"], first["shaders"][0]["variant"]), (1, whole["total"], whole["shaders"][0]["variant"]), "limit")

    # an edit on disk counts at once, before the editor has noticed the file
    fork = ed.project / "shaders" / "Flat.frag"
    fork.write_text(FRAG.replace("vec4(1.0, 0.5, 0.25, 1.0)", "vec4(sin(gl_FragCoord.x), cos(gl_FragCoord.y), sin(gl_FragCoord.y * 3.0), 1.0)"))
    edited = (await ed.call("analyze_shader", scene=scene, entity=rock))["shaders"][0]
    ed.check(edited["cycles"] > flat["cycles"], f"the file as it is now: {edited['cycles']} after {flat['cycles']}")


async def set_limits(ed: Editor, **limits):
    gpus = [{"core": "Mali-G57", "main": True, **limits}, {"core": "Mali-G52"}]
    await ed.call("set_project_settings", values={"quality.shader_cost.gpus": gpus})


async def check_json(ed: Editor, *options: str) -> tuple[int, dict]:
    done = await cli(ed, "check", "--project", str(ed.project), "--shader-cost", "--format", "json", *options)
    ed.check(done.stdout.strip().startswith("{"), f"JSON: {done.returncode} {done.stdout[-800:]} {done.stderr[-1500:]}")
    return done.returncode, json.loads(done.stdout)


@contextlib.contextmanager
def without_malioc(ed: Editor):
    """The installed fake moved away and back."""
    program = next(p for p in ed.scratch.home.rglob("malioc") if p.is_file())
    hidden = program.with_name("malioc.hidden")
    program.rename(hidden)
    try:
        yield
    finally:
        hidden.rename(program)


async def test_render_budgets(ed: Editor):
    """AC21 in check_render_budgets, on the scene test_by_entity_and_scene made."""
    await ed.call("save_project", untitled_scene_dir="scenes")
    await ed.call("edit_build_scenes", action="add", scene="Level")   # what the two tests after this one check
    unset = await ed.call_raw("check_render_budgets", {"scene": "Level", "platform": "mobile"})
    ed.check(not unset.is_error and "Shader cost skipped" in unset.text, f"no limit: {unset.text}")
    ed.check_eq(unset.value["shader_cost"]["status"], "skipped", "and it says so")
    whole = await ed.call("analyze_shader", scene="Level")
    worst = max(whole["shaders"], key=lambda shader: shader["cycles"])
    frame = whole["frame"]["cycles_per_screen_pixel"]

    await set_limits(ed, max_shader_cycles=round(worst["cycles"] * 0.8, 2), max_frame_cycles=round(frame * 0.5, 2))
    over = await ed.call_raw("check_render_budgets", {"scene": "Level", "platform": "web"})
    ed.check(over.is_error, f"over both: {over.text}")
    ed.check_eq([(v["metric"], v["code"]) for v in over.value["violations"]],
                [("max_shader_cycles", "shader-over-budget"), ("max_frame_cycles", "shader-over-budget")], "each limit")
    ed.check(abs(over.value["violations"][1]["value"] - frame) < 0.05 * frame, f"the frame analyze_shader counts, {frame}: {over.value['violations']}")
    first = over.value["offenders"][0]
    ed.check_eq((first["shader"], first["gpu"], first["next"]["tool"]), (worst["shader"], "Mali-G57", "analyze_shader"), "the worst shader")
    ed.check(first["drawn_by"] and first["entity"], f"and what draws with it: {first}")
    ed.check_eq(over.value["next"], first["next"], "the next call")
    for part in (worst["shader"], "Mali-G57", "max_frame_cycles", 'analyze_shader {"shader"'):
        ed.check_in(part, over.text, "the error's text")
    ed.check(not (await ed.call_raw("check_render_budgets", {"scene": "Level", "platform": "mobile"})).value["ok"], "mobile has the same limits")

    # a limit of another GPU, whose devices have another tier: the next call shows the numbers that are over
    await ed.call("set_project_settings", values={"quality.shader_cost.gpus": [{"core": "Mali-G57", "main": True}, {"core": "Mali-G615", "max_shader_cycles": 0.1}]})
    other = (await ed.call_raw("check_render_budgets", {"scene": "Level", "platform": "mobile"})).value["offenders"][0]
    seen = await ed.call("analyze_shader", **other["next"]["arguments"])
    ed.check_eq((other["gpu"], seen["main_gpu"], seen["device_tier"]), ("Mali-G615", "Mali-G615", "medium"), "whose numbers they are")
    ed.check(any(abs(shader["cycles"] - other["cycles"]) < 0.011 for shader in seen["shaders"]), f"{other} is in {seen['shaders']}")

    await set_limits(ed, max_shader_cycles=round(worst["cycles"] * 1.2, 2), max_frame_cycles=round(frame * 1.5, 2))
    met = await ed.call_raw("check_render_budgets", {"scene": "Level", "platform": "mobile"})
    ed.check(not met.is_error, f"met: {met.text}")
    ed.check_eq(([c["status"] for c in met.value["shader_cost"]["checks"]], met.value["ok"]), (["within", "within"], True), "both")
    with without_malioc(ed):
        gone = await ed.call_raw("check_render_budgets", {"scene": "Level", "platform": "mobile"})
        ed.check(gone.is_error and "cannot be checked" in gone.text and "licence" in gone.text, f"never a pass: {gone.text}")
        ed.check_eq((gone.value["shader_cost"]["status"], gone.value["next"]["tool"]), ("cannot_be_checked", "analyze_shader"), "who has the steps")
        # what malioc measured is on the disk, and it is still no pass on the command line
        code, report = await check_json(ed)
        ed.check_eq((code, {f["code"] for f in report["findings"]}), (1, {"shader-cost-unchecked"}), f"the command line: {report}")


async def test_check_command(ed: Editor):
    """AC21 and AC22 in check --shader-cost: the project as test_render_budgets left it, on the disk."""
    await set_limits(ed)
    code, report = await check_json(ed)
    ed.check_eq((code, [f["code"] for f in report["findings"]]), (0, ["shader-cost-skipped"]), f"no limit: {report}")
    await set_limits(ed, max_shader_cycles=0.1)
    code, report = await check_json(ed)
    ed.check_eq((code, {f["code"] for f in report["findings"]}), (1, {"shader-over-budget"}), f"over: {report}")
    ed.check(report["checked"]["shader_cost"] > 0, f"counted: {report['checked']}")
    await set_limits(ed, max_shader_cycles=10000)

    baseline = ed.project / "shader-cost.baseline.json"
    code, report = await check_json(ed, "--update-baseline")
    ed.check_eq((code, report["findings"]), (0, []), "written, and within the limit")
    written_first = baseline.read_text()
    ed.check("mesh_shaders_Flat_" in written_first and str(ed.scratch.root) not in written_first, f"the build's variants, no path: {written_first[:500]}")
    flat = ed.project / "shaders" / "Flat.frag"
    before = flat.read_text()
    flat.write_text(before.replace("sin(gl_FragCoord.x)", " + ".join(f"sin(gl_FragCoord.x * {i}.5)" for i in range(1, 40))))
    code, report = await check_json(ed)
    ed.check_eq((code, {f["code"] for f in report["findings"]}, {f["path"] for f in report["findings"]}),
                (1, {"shader-cost-regression"}, {"shaders/Flat.frag"}), f"the shader that got dearer: {report}")
    code, _ = await check_json(ed, "--max-regression", "1000")
    ed.check_eq(code, 0, "a wider tolerance")
    flat.write_text(before)
    ed.check_eq((await cli(ed, "check", "--project", str(ed.project), "--shader-cost", "--hook")).returncode, 1, "not in a hook")
    default = await cli(ed, "check", "--project", str(ed.project), "--format", "json")
    ed.check("shader_cost" not in json.loads(default.stdout)["checked"], "not in the default set")
    baseline.unlink()


async def test_build_action(ed: Editor):
    """AC21 in a web build (a stand-in player: it stages files, and nothing runs)."""
    info = await ed.call("get_build_info")
    page = "<html><head>{{JASPERENGINE_HEAD_INCLUDE}}</head><body>{{JASPERENGINE_LOADER}}</body></html>\n"
    await install(ed, fake_runtime(ed.scratch.root / "web-runtime.zip", info["editor_version"], "web-wasm32-gles3-release", "web", "wasm32", "gles3",
                                   {"files/index.html": page.encode(), "files/player-loader.js": b"// loader\n",
                                    "files/jasperengine-player-st.js": b"// player\n", "files/jasperengine-player-st.wasm": b"\0asm\x01\0\0\0"}))

    async def build(name: str, action: str, **args):
        await ed.call("set_project_settings", values={"quality.shader_cost.build_action": action})
        return await ed.call("build_project", mode="player", platform="web", method="prebuilt", output_dir=str(ed.scratch.root / name), timeout_seconds=600, **args)

    def warned(job: dict) -> list[str]:
        return [w["message"] for w in job["result"]["warnings"] if w.get("code") == "W-SHADER-BUDGET"]

    await set_limits(ed, max_shader_cycles=0.1, max_frame_cycles=0.1)
    message = await build("web-over", "fail", expect_error=True)
    ed.check("Shader budget: max_shader_cycles on Mali-G57" in message, f"over: {message}")
    await set_limits(ed, max_shader_cycles=10000, max_frame_cycles=10000)
    met = await build("web-met", "fail")
    ed.check_eq((met["status"], warned(met)), ("succeeded", []), f"met, its frame counted while it builds: {met}")
    with without_malioc(ed):
        unchecked = await build("web-unchecked", "warn")
        ed.check_eq(unchecked["status"], "succeeded", f"{unchecked}")
        ed.check(warned(unchecked) and all("cannot be checked" in line for line in warned(unchecked)), f"said: {unchecked['result']['warnings']}")
    await ed.call("set_project_settings", values={"quality.shader_cost.build_action": "off", "quality.shader_cost.gpus": None})


async def test_the_variants_are_the_phones(ed: Editor):
    """A stopped scene has the variants Play draws on a device of the first GPU's tier, not this computer's."""
    scene = (await ed.call("create_scene", name="Tiers", type="3D"))["scene"]["id"]
    made = {}
    for kind, name, position, values in (
            ("cube", "Block", [0, 0, 0], {}), ("sphere", "Ball", [2, 0, 0], {}), ("plane", "Ground", [0, -1, 0], {}),
            ("directional_light", "Sun", [0, 5, 0], {"light": {"shadows": True, "contactShadows": True}}),
            ("point_light", "Lamp", [1, 2, 1], {"light": {"range": 10}}),
            ("fog", "Fog", None, {"fog": {"type": "height", "volumetric": True}}),
            ("camera", "Main Camera", [0, 2, 8], {"camera": {"target": [0, 0, 0]}})):
        where = {"position": position} if position else {}
        made[name] = (await ed.call("create_entity", scene=scene, type=kind, name=name, select=False, values=values, **where))["entity_id"]
    await ed.call("set_main_camera", scene=scene, entity="Main Camera")
    await ed.call("set_scene_settings", scene=scene, settings={"ssao_enabled": True, "post_processing.bloom_enabled": True, "post_processing.vignette_enabled": True})
    await ed.call("set_project_settings", values={"quality.device_preset": "recommended"})

    def variants(data: dict) -> dict:
        return {row["variant"]: row for row in data["shaders"]}
    tiers = {"low": "Mali-G57", "medium": "Mali-G615", "high": "Immortalis-G925"}
    stopped = {}
    for tier, gpu in tiers.items():
        data = await ed.call("analyze_shader", scene=scene, gpus=[gpu], limit=100)
        ed.check("frame_error" not in data, f"{tier}: the frame was counted: {data.get('frame_error')}")
        ed.check_eq((data["device_tier"], data["device_tier_source"]), (tier, "gpu"), gpu)
        stopped[tier] = variants(data)
        lit = [row for row in data["shaders"] if any(user["id"] == made["Block"] for user in row.get("used_by", []))]
        ed.check(len(lit) == 1 and lit[0]["screen_percent"] > 0, f"{tier}: this computer's pixels are the phone's variant's: {lit}")
        if tier == "low":
            ed.check("ssao" in data.get("passes_not_drawn", []) and data.get("render_scale") == 0.5, f"what a Low device does without: {data}")
    ed.check(set(stopped["low"]) != set(stopped["medium"]), "a Low device has other variants")

    reply = await ed.call_raw("analyze_shader", {"scene": scene, "limit": 1})
    for part in (f"1 of {len(stopped['low'])} shader(s)", "as an Android Low device draws it (Mali-G57)", "does not draw them: ", "Not shown: ", "Raise limit"):
        ed.check_in(part, reply.text, "the text")

    await ed.call("set_device_simulation", tier="low", platform="android")
    await ed.call("play", action="start", scene=scene)
    try:
        for tier in tiers:
            await ed.call("set_device_simulation", tier=tier, platform="android")
            await ed.call("wait", frames=30)
            data = await ed.call("analyze_shader", scene=scene, gpus=["Mali-G57"], limit=100)
            ed.check("frame_error" not in data, f"{tier}: Play's frame was counted: {data.get('frame_error')}")
            ed.check_eq((data["device_tier"], data["device_tier_source"]), (tier, "simulated"), "the simulated tier wins")
            ed.check_eq(sorted(variants(data)), sorted(stopped[tier]), f"{tier}: what Play draws is what the stopped scene was measured with")
    finally:
        await ed.call("play", action="stop")
        await ed.call("set_device_simulation", tier="auto", platform="auto")


async def written(ed: Editor, name: str, content: str):
    return await ed.call("write_file", path=f"shaders/{name}.frag", content=content, timeout=300)


async def compare(ed: Editor, **args) -> dict:
    """compare_to with its job waited for, past the call's own limit on a slow computer."""
    data = await ed.call("analyze_shader", timeout=600, **args)
    while data.get("status") == "running":
        await asyncio.sleep(1.0)
        data = await ed.call("get_job", job_id=data.get("job_id") or data["id"])
    return data["result"] if "result" in data else data


def why(data: dict) -> set[str]:
    return {reason["code"] for reason in data["reasons"]}


async def test_compare_verdicts(ed: Editor):
    await ed.call("write_file", path="shaders/Wave.vert", content=VERT, timeout=300)
    await written(ed, "Wave", stripes(LONG_WAVE))
    first = (await ed.call("analyze_shader", shader="shaders/Wave"))["shaders"][0]
    snapshot = first["snapshot"]

    # AC14: the same picture for less
    await written(ed, "Wave", stripes(WAVE))
    kept = await compare(ed, shader="shaders/Wave", compare_to=snapshot)
    ed.check_eq((kept["verdict"], why(kept)), ("keep", {"cheaper", "looks_the_same"}), f"cheaper and the same: {kept}")
    ed.check_eq((kept["images"]["compared"], kept["images"]["failed"], kept["precision"]), (24, 0, "unchanged"), "every view of the preview")
    main = next(cost for cost in kept["costs"] if (cost["gpu"], cost["stage"]) == ("Mali-G57", "fragment"))
    ed.check(main["before"] == first["cycles"] and main["after"] < main["before"], f"its cost before and after: {main}")

    # another hue is not the same shader; the step that made it is the one to undo
    await written(ed, "Wave", stripes("vec3(0.4, 0.5 + 0.5 * sin(x), 0.2)"))
    hue = await compare(ed, shader="shaders/Wave", compare_to=kept["snapshot"])
    ed.check_eq(hue["verdict"], "revert", f"another hue: {hue}")
    ed.check_in("looks_different", why(hue), "why")
    ed.check_in('undo {"scope": "project", "expect_top_id"', hue["next"], "how to put it back")
    await ed.call("undo", scope="project", expect_top_id=int(hue["next"].split('"expect_top_id": ')[1].split("}")[0]))
    ed.check_eq((ed.project / "shaders" / "Wave.frag").read_text(), stripes(WAVE), "the version before it")

    # an edit that is no step of the editor goes back by its snapshot
    (ed.project / "shaders" / "Wave.frag").write_text(stripes("vec3(0.4, 0.5 + 0.5 * sin(x), 0.2)"))
    outside = await compare(ed, shader="shaders/Wave", compare_to=kept["snapshot"], view="none")
    ed.check_eq(outside["verdict"], "revert", f"not cheaper: {outside}")
    ed.check_in(f'restore_shader {{"snapshot": "{kept["snapshot"]}"}}', outside["next"], "how to put it back")
    await ed.call("restore_shader", snapshot=kept["snapshot"])
    ed.check_eq((ed.project / "shaders" / "Wave.frag").read_text(), stripes(WAVE), "restored")
    again = await ed.call("restore_shader", snapshot=kept["snapshot"])
    ed.check_eq((again["changed"], again["files"]), (False, []), f"nothing left to put back: {again}")

    # AC14: cheaper here, dearer on another GPU
    await written(ed, "Wave", stripes("vec3(0.5 + 0.5 * sin(x), 0.4, 0.2) + max(atan(x) - 2.0, 0.0)"))
    moved = await compare(ed, shader="shaders/Wave", compare_to=snapshot)
    ed.check_eq((moved["verdict"], "worse_elsewhere" in why(moved)), ("review", True), f"worse on Mali-G615: {moved}")

    # AC17: what does not compile is never kept
    await written(ed, "Wave", stripes("vec3(nothing_like_it(x))"))
    broken = await compare(ed, shader="shaders/Wave", compare_to=snapshot)
    ed.check_eq((broken["verdict"], "does_not_compile" in why(broken)), ("revert", True), f"it does not compile: {broken}")
    ed.check_in("nothing_like_it", broken["reasons"][0]["message"], "the compiler's words")
    await ed.call("restore_shader", snapshot=kept["snapshot"])

    # a loop the scene ends is counted at its maximum: a lower one is no gain
    loop = MANIFEST + ("void main() {\n    float sum = 0.0;\n    for (int i = 0; i < 8; i++) {\n        if (float(i) >= customParams.speed) break;\n"
                       "        sum += 0.1;\n    }\n    g_finalColor = finalizeColor(vec4(vec3(sum), 1.0));\n}\n")
    await ed.call("write_file", path="shaders/Turns.vert", content=VERT, timeout=300)
    await written(ed, "Turns", loop)
    counted = await ed.call_raw("analyze_shader", {"shader": "shaders/Turns"})
    ed.check(": at most " in counted.text, f"said where the cycles are: {counted.text}")
    turns = counted.value["shaders"][0]
    ed.check_in("counted at 8 turns", {f["code"]: f["message"] for f in turns["findings"]}.get("counted_at_maximum", ""), "its finding")
    await written(ed, "Turns", loop.replace("i < 8", "i < 1"))
    lower = await compare(ed, shader="shaders/Turns", compare_to=turns["snapshot"], view="none")
    ed.check_eq((lower["verdict"], why(lower)), ("review", {"loop_maximum_changed", "not_looked_at"}), f"8 turns, then 1: {lower}")
    ed.check(lower["costs"][0]["cycles_comparable"] is False and "old maximum back" in lower["next"], f"and the way out: {lower}")

    await ed.check_error("analyze_shader", {"shader": "mesh:Ult", "compare_to": "engine"}, contains="fork_shader")
    await ed.check_error("analyze_shader", {"shader": "shaders/Wave", "compare_to": "s000000000000"}, contains="no snapshot")
    await ed.check_error("analyze_shader", {"shader": "shaders/Wave", "compare_to": "engine"}, contains="no engine shader is close enough")
    await ed.check_error("analyze_shader", {"shader": "shaders/Wave", "tolerance": "similar"}, contains="compare_to")


async def test_animated_and_mediump(ed: Editor):
    # AC15: only a comment changed, and it moves with time
    await ed.call("write_file", path="shaders/Clock.vert", content=VERT, timeout=300)
    await written(ed, "Clock", stripes(WAVE))
    snapshot = (await ed.call("analyze_shader", shader="shaders/Clock"))["shaders"][0]["snapshot"]
    await written(ed, "Clock", stripes(WAVE) + "// the same\n")
    same = await compare(ed, shader="shaders/Clock", compare_to=snapshot)
    ed.check_eq((same["images"]["compared"], same["images"]["failed"], why(same)), (24, 0, {"not_cheaper"}), f"equal to itself: {same}")

    # AC16: large coordinates in 16 bits. This GPU runs mediump at 32, where nothing shows
    await written(ed, "Clock", stripes(LONG_WAVE, "fract((gl_FragCoord.x + 5000.0) * 0.05) * 6.0"))
    snapshot = (await ed.call("analyze_shader", shader="shaders/Clock"))["shaders"][0]["snapshot"]
    await written(ed, "Clock", stripes(WAVE, "0.0").replace("float x = 0.0", "mediump float wide = gl_FragCoord.x + 5000.0;\n    float x = fract(wide * 0.05) * 6.0"))
    half = await compare(ed, shader="shaders/Clock", compare_to=snapshot)
    ed.check_eq((half["verdict"], why(half) - {"cheaper"}, half["precision"]), ("revert", {"breaks_at_16_bits"}, "emulated"), f"broken at 16 bits alone: {half}")
    ed.check(half["images"]["worst"]["at_16_bits"], "the worst view is a 16-bit one")

    # reduced precision where 16 bits are enough
    await written(ed, "Clock", stripes(WAVE, "fract((gl_FragCoord.x + 5000.0) * 0.05) * 6.0").replace("finalizeColor(vec4(", "finalizeColor(vec4(shade * ").replace(
        "    g_finalColor", "    mediump float shade = 1.0;\n    g_finalColor"))
    fine = await compare(ed, shader="shaders/Clock", compare_to=snapshot)
    ed.check_eq((fine["verdict"], fine["images"]["failed"]), ("keep", 0), f"a safe one: {fine}")


async def test_compare_reply_and_committed(ed: Editor):
    git = ["git", "-c", "user.name=t", "-c", "user.email=t@example.com", "-C", str(ed.project)]
    await ed.call("write_file", path="shaders/Kept.vert", content=VERT, timeout=300)
    await written(ed, "Kept", stripes(LONG_WAVE))
    for args in (["init", "-q"], ["add", "-A"], ["commit", "-qm", "first"]):
        done = await asyncio.to_thread(subprocess.run, git + args, capture_output=True, text=True)
        ed.check_eq(done.returncode, 0, f"git {args}: {done.stderr}")
    await ed.call("tool_groups", enable=["vcs"])
    ed.check_eq((await ed.call("get_vcs_status", refresh=True)).get("state"), "active", "after git init")
    await written(ed, "Kept", stripes(WAVE))
    reply = await ed.call_raw("analyze_shader", {"shader": "shaders/Kept", "compare_to": "committed", "view": "none"}, timeout=600)
    ed.check(reply.text.startswith("review:") and "view none" in reply.text, f"cheaper than the commit, not looked at: {reply.text[:400]}")
    ed.check("not time" in reply.text and reply.value["next"] in reply.text, "an estimate, and the next step")
    seen = await ed.call_raw("analyze_shader", {"shader": "shaders/Kept", "compare_to": reply.value["before_snapshot"]}, timeout=600)
    if seen.value.get("status") != "running":
        ed.check_eq((len(seen.images), seen.text[:5]), (1, "keep:"), "with a picture of the worst view")
        width, _, pixels = pngdiff.decode(seen.images[0][0])
        ed.check_eq(len({bytes(pixels[(40 * width + x) * 4:][:3]) for x in range(4, 44, 4)}), 1, "the whole shape: what is around it has no stripes")


async def test_compare_in_a_scene(ed: Editor):
    await ed.call("write_file", path="shaders/Seen.vert", content=VERT, timeout=300)
    await written(ed, "Seen", stripes(LONG_WAVE))
    scene = (await ed.call("create_scene", name="Seen", type="3D"))["scene"]["id"]
    await ed.call("create_entity", scene=scene, type="camera", name="Main Camera", position=[0, 0, 5], select=False)
    cube = (await ed.call("create_entity", scene=scene, type="cube", name="Cube", select=False))["entity_id"]
    await ed.call("set_properties", scene=scene, entity=cube, values={"mesh": {"customShader": "shaders/Seen"}})
    snapshot = (await ed.call("analyze_shader", scene=scene, entity=cube))["shaders"][0]["snapshot"]
    await written(ed, "Seen", stripes(WAVE))
    kept = await compare(ed, scene=scene, entity=cube, compare_to=snapshot, view="scene")
    ed.check_eq((kept["verdict"], kept["images"]["compared"]), ("keep", 1), f"through the Game camera: {kept}")
    ed.check_eq(kept["images"]["worst"]["noise_255"], 0.0, f"it moves with time, and time stands still: {kept}")
    await written(ed, "Seen", stripes("vec3(0.4, 0.5 + 0.5 * sin(x), 0.2)"))
    hue = await compare(ed, scene=scene, entity=cube, compare_to=snapshot, view="scene")
    ed.check_eq(("looks_different" in why(hue), hue["images"]["failed"]), (True, 1), f"another hue there: {hue}")
    # the old version has a property the new one lacks: each is drawn with its own
    old = stripes(WAVE, "gl_FragCoord.x * customParams.scale").replace("\nuniform", "\n// @property scale range(0, 1) 0.05 \"Scale\"\nuniform").replace("float speed;", "float speed; float scale;")
    await written(ed, "Seen", old)
    scaled = (await ed.call("analyze_shader", scene=scene, entity=cube))["shaders"][0]["snapshot"]
    await written(ed, "Seen", stripes(WAVE))
    baked = await compare(ed, scene=scene, entity=cube, compare_to=scaled, view="scene")
    ed.check_eq((baked["images"]["failed"], baked["images"]["worst"]["noise_255"]), (0, 0.0), f"a property made a constant: {baked}")
    # a fork of Lit has no manifest to name the engine's defines: what is measured is what the scene draws with,
    # and the preview draws that one too
    await ed.call("set_properties", scene=scene, entity=cube, values={"mesh": {"customShader": ""}})
    fork = await ed.call("fork_shader", target="component", entity=cube, scene=scene, name="Mine", fork_includes=True)
    source = (ed.project / fork["frag_path"]).read_text()
    for quality, view in (("high", "none"), ("standard", "preview")):
        await ed.call("set_scene_settings", scene=scene, settings={"lit_quality": quality})
        drawn = (await ed.call("analyze_shader", scene=scene, entity=cube))["shaders"][0]
        source += "// the same\n"
        await ed.call("write_file", path=fork["frag_path"], content=source)
        same = await compare(ed, scene=scene, entity=cube, compare_to=drawn["snapshot"], view=view)
        before = next(c["before"] for c in same["costs"] if (c["gpu"], c["stage"]) == ("Mali-G57", "fragment"))
        ed.check_eq((before, why(same) - {"not_looked_at"}), (drawn["cycles"], {"not_cheaper"}), f"{quality}: {drawn['variant']} {same}")
    # a copy of Lit from before its variant for directional lights is told of the line, and with it is measured and drawn shorter
    line = "#define LIT_DIRECTIONAL_VARIANT\n"
    ed.check_eq(source.count(line), 1, "a new copy has it")
    await ed.call("write_file", path=fork["frag_path"], content=source.replace(line, ""))
    older = await ed.call_raw("analyze_shader", {"scene": scene, "entity": cube})
    row = older.value["shaders"][0]
    ed.check_eq(row["findings"][0]["code"], "no_directional_variant", f"what comes first: {row['findings']}")
    ed.check(line.strip() in older.value["next"] and line.strip() in older.text, f"how: {older.text}")
    await ed.call("write_file", path=fork["frag_path"], content=source)
    added = await compare(ed, scene=scene, entity=cube, compare_to=row["snapshot"])
    before = next(c["before"] for c in added["costs"] if (c["gpu"], c["stage"]) == ("Mali-G57", "fragment"))
    ed.check_eq((before, added["verdict"], why(added)), (row["cycles"], "keep", {"cheaper", "looks_the_same"}), f"each version in its own variant: {added}")
    # nothing to see is no proof of anything
    await ed.call("set_properties", scene=scene, entity=cube, values={"transform": {"position": [0, 0, 5000]}})
    await ed.check_error("analyze_shader", {"scene": scene, "entity": cube, "compare_to": drawn["snapshot"], "view": "scene"}, contains="shows nothing", timeout=600)


async def test_a_thumbnail_never_shows_the_other_version(ed: Editor):
    """The Project window keeps its thumbnails on disk: one asked for during a comparison is drawn after it."""
    red, green = ("vec4(1.0, 0.0, 0.0, 1.0)", "vec4(0.0, 1.0, 0.0, 1.0)")
    await ed.call("write_file", path="shaders/Flag.vert", content=VERT, timeout=300)
    await written(ed, "Flag", FRAG.replace("vec4(1.0, 0.5, 0.25, 1.0)", red))
    scene = (await ed.call("create_scene", name="Flag", type="3D"))["scene"]["id"]
    await ed.call("create_entity", scene=scene, type="camera", name="Main Camera", position=[0, 0, 5], select=False)
    cube = (await ed.call("create_entity", scene=scene, type="cube", name="Cube", select=False))["entity_id"]
    await ed.call("set_properties", scene=scene, entity=cube, values={"mesh": {"customShader": "shaders/Flag"}})
    snapshot = (await ed.call("analyze_shader", scene=scene, entity=cube))["shaders"][0]["snapshot"]
    await written(ed, "Flag", FRAG.replace("vec4(1.0, 0.5, 0.25, 1.0)", green))
    comparing = asyncio.create_task(compare(ed, scene=scene, entity=cube, compare_to=snapshot, view="scene"))
    asked = []

    async def ask():
        asked.append(f"assets/materials/Flag{len(asked)}.material")
        await ed.call("write_file", path=asked[-1], content=f"name: {asked[-1][7:]}\nbaseColorFactor: [1, 1, 1, 1]\nshader: shaders/Flag\n")

    while not comparing.done() and len(asked) < 60:
        await ask()
        await asyncio.sleep(0.05)
    data = await comparing
    ed.check_in("looks_different", why(data), f"both versions were drawn: {data}")
    ed.check(len(asked) > 3, f"asked for while it compared: {len(asked)}")

    # cancelled while it draws: the shader is its files' again, and the thumbnails go on
    stopped = asyncio.create_task(ed.call_raw("analyze_shader", {"scene": scene, "entity": cube, "compare_to": snapshot, "view": "scene"}, timeout=600))
    cancelled = False
    while not stopped.done():
        for job in (await ed.call("get_job"))["jobs"]:
            if job["kind"] == "shader_compare" and job["status"] == "running" and (job["progress"] or 0) > 0.4:
                await ask()
                await ed.call("cancel_job", job_id=job["job_id"])
                cancelled = True
    ed.check(cancelled and stopped.result().is_error, f"stopped while it drew: {stopped.result().text[:300]}")
    for path in asked:
        seen = await ed.call_raw("view_asset", {"path": path}, timeout=120)
        ed.check(bool(seen.images), f"{path}: {seen.text[:200]}")
        width, height, pixels = pngdiff.decode(seen.images[0][0])
        r, g = pixels[(height // 2 * width + width // 2) * 4:][:2]
        ed.check(g > 200 and r < 60, f"{path} shows the files' version: {(r, g)}")
