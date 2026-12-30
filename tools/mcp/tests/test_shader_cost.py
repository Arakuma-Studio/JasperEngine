"""analyze_shader (docs/specs/S108-shader-cost.md R22-R26; AC11, AC28), with a shell script in place of the
Mali Offline Compiler: one cycle for every 1,000 bytes of GLSL ES it is given.

The tests run in order: malioc is missing until `shader-cost setup --package` installs the fake one,
and the same editor finds it on its next call.
"""

from __future__ import annotations

import asyncio
import io
import json
import os
import subprocess
import tarfile

import harness
from harness import Editor, tool_meta

CI = True
EDITOR = {"create": True, "name": "ShaderCost"}
TIMEOUT = 600

GPUS = ["Mali-G52", "Mali-G57", "Mali-G615", "Immortalis-G925"]
LICENCE = "developer.arm.com"
VERT = "#version 450\n#include \"includes/surface_vs.glsl\"\n"
FRAG = ("#version 450\n// @shader mesh\nout vec4 g_finalColor;\n#include \"includes/output.glsl\"\n"
        "void main() { g_finalColor = finalizeColor(vec4(1.0, 0.5, 0.25, 1.0)); }\n")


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
              "   cost=$(wc -c | awk '{printf \"%.3f\", $1 / 1000}')\n"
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
