#!/usr/bin/env python3
# (c) JasperDev and contributors
# SPDX-License-Identifier: MIT
"""Writes the measured part of docs/perf/shader-cost.md (from "## Measured" down): what the engine's and the library's
shaders cost on phone GPUs, as the project templates and the fixtures draw them (docs/specs/S108-shader-cost.md R49).

    uv run --no-project --with-requirements tools/mcp/requirements.txt python tools/perf/shader_cost.py
        [--only TEXT] [-j N] [--save results.json] [--load results.json] [--out docs/perf/shader-cost.md]

It needs a built editor and Arm's Mali Offline Compiler, which each user installs (`jasperengine-editor shader-cost
setup`; it is found as the editor finds it, JASPER_MALIOC first): without it, it stops and says so. Each project is
opened as a scratch copy in an editor of its own, and every scene goes through analyze_shader. --save keeps the
answers, --load writes the document from kept ones.
"""

from __future__ import annotations

import argparse
import asyncio
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "mcp"))
from harness import Editor, ToolError, editor_command  # noqa: E402

PROJECT_ROOTS = ("editor/resources/templates", "tools/fixtures", "tools/test-projects")
UNITS = {"arith_total": "AR", "arithmetic": "AR", "arith_fma": "FMA", "arith_cvt": "CVT", "arith_sfu": "SFU", "load_store": "LS",
         "varying": "VAR", "texture": "TEX"}
# the device tiers a phone can have (docs/device-tiers.md): they decide which variants it draws
TIERS = ("low", "medium", "high")
GPU_TIERS = ROOT / "engine/core/device/gpu_tiers.json"
# the cheapest variant the tables list, in cycles of the main GPU
FLOOR = 5
MEASURED = "## Measured\n"
# Loops whose count is a uniform, or a value of the instance: the compiler takes the constant they can't pass, however
# few turns the scene asks for. By the variant's name, the first that matches (engine/shaderlib)
LOOP_LIMITS = (
    (r"^volumetricfog", "64 steps, 8 volumes, 4 lights"),
    (r"^volumetricclouds", "96 steps, 6 light steps"),
    (r"^mesh.*Til", "32 lights"),
    (r"^mesh.*Puc.*Lc4", "4 lights"),
    (r"^mesh.*Puc.*L16", "16 lights"),
    (r"^mesh.*Puc", "8 lights"),
    (r"^mesh.*L2d", "16 2D lights"),
    (r"OUTLINE_STYLE", "2 texels of outline, 32 ramp steps"),
    (r"^htmluiprim", "16 gradient stops, 16 clip corners"),
    (r"^htmluigradient", "16 gradient stops"),
    (r"^htmlui(:|$)", "16 clip corners"),
    (r"^atmospheredepth", "16 texels"),
    (r"^blit:.*Gli", "8 glitch bands"),
)
SETTLE_FRAMES = 30
SETTLE_TRIES = 10
LIST_LIMIT = 100


def find_malioc() -> dict:
    """The compiler `shader-cost setup` found ({path, version...}), or exits with what it says."""
    run = subprocess.run(editor_command() + ["shader-cost", "setup", "--json"], capture_output=True, text=True)
    try:
        answer = json.loads(run.stdout)
    except ValueError:
        sys.exit(f"shader-cost setup gave no answer: {run.stderr[-800:]}")
    if not answer.get("ready"):
        why = answer.get("setup", {}).get("message") or json.dumps(answer.get("check"))
        sys.exit(f"Nothing was measured: {why}\nRun `jasperengine-editor shader-cost setup` for the steps.")
    return answer["tool"]


async def analyze(ed: Editor, **args) -> dict:
    """analyze_shader with its job waited for"""
    data = await ed.call("analyze_shader", timeout=900, **args)
    while data.get("status") == "running":
        await asyncio.sleep(0.5)
        job = await ed.call("get_job", job_id=data["job_id"])
        if job["status"] in ("failed", "cancelled"):
            raise RuntimeError(job.get("message", "the job failed"))
        data = job["result"] if job["status"] == "succeeded" else {"status": "running", "job_id": data["job_id"]}
    return data


async def settled(ed: Editor, scene: int) -> dict:
    """The scene's answer once it stops changing: a new tier loads other variants, and a busy computer counts late"""
    found = await analyze(ed, scene=scene, limit=LIST_LIMIT)
    for _ in range(SETTLE_TRIES):
        await ed.call("wait", frames=SETTLE_FRAMES)
        before, found = found, await analyze(ed, scene=scene, limit=LIST_LIMIT)
        same = {row["variant"] for row in before["shaders"]} == {row["variant"] for row in found["shaders"]}
        notes = " ".join([found.get("frame_error") or "", *(found.get("unlisted") or [])])
        if same and "too long" not in notes and "still loading" not in notes:
            break
    return found


async def measure_tier(ed: Editor, scene: int, known: dict) -> dict:
    """The scene as it is drawn now: its frame and its shaders, each with every GPU's numbers. `known` keeps the costs of
    each variant between the tiers, which don't change them"""
    found = await settled(ed, scene)
    entry = {key: found.get(key) for key in ("frame", "frame_error", "uncounted", "unlisted", "not_measured", "total", "main_gpu", "gpus", "shaders")}
    rows = {(row["variant"], row["shader"]): row for row in entry["shaders"]}

    def add(answer: dict, gpu: str) -> None:
        for row in answer.get("shaders", []):
            mine = rows.get((row["variant"], row["shader"]))
            if not mine:
                # past the end of the scene's list: without a share of the frame
                mine = rows[(row["variant"], row["shader"])] = {key: row[key] for key in ("variant", "shader", "source", "pass")} | {"costs": []}
                entry["shaders"].append(mine)
            costs = known.setdefault((row["variant"], row["shader"]), {})
            measured = [cost for cost in row.get("costs", []) if cost["gpu"] == gpu]
            if measured:
                costs[gpu] = measured
            mine["costs"] = [cost for costs_of_gpu in costs.values() for cost in costs_of_gpu]

    # a list has the registers and the spill of its first GPU alone, and LIST_LIMIT shaders at most: one list a GPU,
    # and the shaders past its end by the GameObjects that draw them
    add(found, found["main_gpu"])
    for gpu in found["gpus"]:
        if gpu != found["main_gpu"]:
            add(await analyze(ed, scene=scene, limit=LIST_LIMIT, gpus=[gpu]), gpu)
    if found["total"] > LIST_LIMIT:
        for drawer in (await ed.call("find_entities", scene=scene, runtime=True, limit=100000))["entities"]:
            try:
                for gpu in found["gpus"]:
                    answer = await analyze(ed, scene=scene, entity=drawer["id"], limit=LIST_LIMIT, gpus=[gpu])
                    add(answer, gpu)
                    if all(len(known[(row["variant"], row["shader"])]) == len(found["gpus"]) for row in answer["shaders"]):
                        break
            except ToolError:  # it draws nothing
                continue
    return entry


async def measure(project: Path, gate: asyncio.Semaphore) -> list[dict]:
    """One entry a scene, with one frame a device tier"""
    scenes = []
    files = sorted(p.relative_to(project).as_posix() for p in project.rglob("*.scene"))
    if not files:
        return [{"project": project.relative_to(ROOT).as_posix(), "scene": "", "error": "no scene file, its scenes are made by code"}]
    async with gate:
        async with Editor(project=project) as ed:
            for file in files:
                entry = {"project": project.relative_to(ROOT).as_posix(), "scene": file, "tiers": {}}
                scenes.append(entry)
                try:
                    scene = (await ed.call("open_scene", scene=file, close_previous=True))["scene"]["id"]
                    # a stopped scene draws as on this computer: only Play takes a phone's tier (docs/device-tiers.md)
                    await ed.call("set_device_simulation", tier=TIERS[0], platform="android")
                    await ed.call("play", action="start", scene=scene, timeout=900)
                    known: dict = {}
                    for tier in TIERS:
                        await ed.call("set_device_simulation", tier=tier, platform="android")
                        entry["tiers"][tier] = await measure_tier(ed, scene, known)
                except Exception as error:  # noqa: BLE001 - a scene that cannot be measured is a line of the document
                    entry["error"] = str(error).split("\n")[0]
                await ed.call_raw("play", {"action": "stop"})
                counts = ", ".join(f"{tier} {len(found['shaders'])}" for tier, found in entry["tiers"].items())
                print(entry["project"], file, counts, entry.get("error", ""), flush=True)
    return scenes


async def measure_all(only: str, jobs: int) -> list[dict]:
    gate = asyncio.Semaphore(jobs)
    projects = sorted({file.parent for root in PROJECT_ROOTS for file in (ROOT / root).rglob("project.yaml")})
    results = await asyncio.gather(*(measure(p, gate) for p in projects if only in p.as_posix()), return_exceptions=True)
    scenes = []
    for project, result in zip([p for p in projects if only in p.as_posix()], results):
        if isinstance(result, BaseException):
            scenes.append({"project": project.relative_to(ROOT).as_posix(), "scene": "", "error": repr(result).split("\n")[0]})
        else:
            scenes += result
    return scenes


def gpu_tier(gpu: str) -> str:
    """The device tier the engine gives a GPU of a phone"""
    name = gpu.lower().replace("-", " ")
    rules = [rule for rule in json.loads(GPU_TIERS.read_text())["rules"] if rule["vendor"] == "arm" and rule["platform"] in ("android", "any")]
    named = [rule["tier"] for rule in rules if rule["kind"] == "name" and rule["name"] == name]
    return (named + [rule["tier"] for rule in rules if rule["kind"] == "family" and re.match(rule["pattern"] + r"(?!\d)", name)])[0]


def fragment_costs(row: dict) -> dict[str, dict]:
    return {cost["gpu"]: cost for cost in row.get("costs", []) if cost["stage"] == "fragment"}


def gpu_cell(cost: dict | None, drawn: bool) -> str:
    """cycles, limiting unit, work registers and spill; in brackets on a GPU whose tier does not draw the variant"""
    if not cost:
        return "-"
    basis = " T" if cost["basis"] == "total" else ""
    cycles = f"{cost['cycles']:.0f}" if cost["cycles"] >= 1000 else f"{cost['cycles']:.4g}"
    text = f"{cycles}{basis} {UNITS.get(cost['limiting_unit'], cost['limiting_unit'])}, r{cost.get('work_registers', 0):.0f}"
    text += f", s{cost['spill_bytes']:.0f}" if cost.get("spill_bytes") else ""
    return text if drawn else f"({text})"


def loop_limit(variant: str) -> str:
    return next((limit for pattern, limit in LOOP_LIMITS if re.search(pattern, variant)), "")


def markdown(header: list[str], rows: list[list[str]]) -> str:
    return "\n".join("| " + " | ".join(row) + " |" for row in [header, ["---"] * len(header), *rows]) + "\n"


def scene_name(scene: dict) -> str:
    return f"{re.sub('^(editor/resources|tools)/', '', scene['project'])} {scene['scene']}".strip()


def render(results: dict) -> str:
    """The document from "## Measured" down"""
    scenes = [scene for scene in results["scenes"] if scene.get("tiers")]
    first = next(iter(scenes[0]["tiers"].values()))
    main, gpus = first["main_gpu"], first["gpus"]
    tier_of = {gpu: gpu_tier(gpu) for gpu in gpus}
    variants: dict[str, dict] = {}
    for scene in scenes:
        for tier, found in scene["tiers"].items():
            for row in found["shaders"]:
                if row["source"] == "project":
                    continue
                kept = variants.setdefault(row["variant"], {"costs": {}, "seen": {}, "scenes": set(), "share": None, "in": ""})
                kept["shader"] = row["shader"]
                # a scene that spawns and removes objects may show a variant to some GPUs' lists alone
                kept["costs"] = fragment_costs(row) | kept["costs"]
                kept["error"] = row.get("error")
                covered = row.get("screen_percent")
                kept["seen"].setdefault(tier, set()).add("unknown" if covered is None else "drawn" if covered else "off screen")
                kept["scenes"].add(scene_name(scene))
                share = row.get("frame_share_percent")
                if tier == tier_of[main] and share is not None and share > (kept["share"] or -1):
                    kept["share"], kept["in"] = share, scene_name(scene)
    for kept in variants.values():
        # drawn where a scene shows it; where none could count it, a tier that lists it
        kept["tiers"] = {t for t, seen in kept["seen"].items() if "drawn" in seen or seen == {"unknown"}} or set(kept["seen"])
    ranked = sorted((v for v in variants.items() if main in v[1]["costs"]), key=lambda v: (-v[1]["costs"][main]["cycles"], v[0]))

    def table(basis: str, on_main: bool, at_limit: bool = False) -> str:
        rows: dict[tuple, dict] = {}
        cheap = 0
        for name, kept in ranked:
            cost = kept["costs"][main]
            if cost["basis"] != basis or (tier_of[main] in kept["tiers"]) != on_main:
                continue
            limit = loop_limit(name) if basis == "longest" else ""
            if bool(limit) != at_limit:
                continue
            if cost["cycles"] < FLOOR:
                cheap += 1
                continue
            cells = [" ".join(t[0].upper() for t in TIERS if t in kept["tiers"]),
                     *(gpu_cell(kept["costs"].get(gpu), tier_of[gpu] in kept["tiers"]) for gpu in gpus), f"{cost['fp16_share']:.0f}%", *([limit] if at_limit else [])]
            # variants of one shader that cost the same (a blend mode's, a mesh's attributes) are one row
            group = rows.setdefault((kept["shader"], *cells), {"names": [], "cells": cells, "scenes": set(), "share": None, "in": ""})
            group["names"].append(name)
            group["scenes"] |= kept["scenes"]
            if kept["share"] is not None and kept["share"] > (group["share"] or -1):
                group["share"], group["in"] = kept["share"], kept["in"]
        lines = []
        for number, group in enumerate(rows.values(), 1):
            more = f" and {len(group['names']) - 1} more" if len(group["names"]) > 1 else ""
            share = "not counted" if group["share"] is None else f"{group['share']:.3g}% ({group['in']})"
            lines.append([str(number), f"`{group['names'][0]}`{more}", *group["cells"], *([share] if on_main else []), str(len(group["scenes"]))])
        text = markdown(["#", "Variant", "Tiers", *(f"{gpu} ({tier_of[gpu].capitalize()})" for gpu in gpus), "16-bit",
                         *(["Loops counted at"] if at_limit else []),
                         *(["Share of a frame, at most" if at_limit else "Largest share of a frame"] if on_main else []), "Scenes"], lines) if lines else f"None of {FLOOR} cycles or more.\n"
        return text + (f"\n{cheap} more cost less than {FLOOR} cycles.\n" if cheap else "")

    def frame(found: dict | None) -> str:
        per_pixel = ((found or {}).get("frame") or {}).get("cycles_per_screen_pixel")
        return "-" if per_pixel is None else f"{per_pixel:.3g}" + (" +" if found.get("uncounted") else "")

    def at_limit(row: dict) -> bool:
        cost = fragment_costs(row).get(main)
        return bool(cost and cost["basis"] == "longest" and loop_limit(row["variant"]))

    scene_rows = []
    for scene in scenes:
        found = scene["tiers"].get(tier_of[main], {})
        top = max((r for r in found.get("shaders", []) if r.get("frame_share_percent")), key=lambda r: r["frame_share_percent"], default=None)
        scene_rows.append([scene_name(scene), *(frame(scene["tiers"].get(tier)) for tier in TIERS),
                           f"`{top['variant']}` {'at most ' if at_limit(top) else ''}{top['frame_share_percent']:.0f}%" if top else "-",
                           str(len(found.get("uncounted") or [])), str(found.get("total", "-"))])
    left_out: dict[str, set[str]] = {}
    for scene in results["scenes"]:
        if scene.get("error"):
            left_out.setdefault(f"Not measured: {scene['error']}", set()).add(scene_name(scene))
        for found in scene.get("tiers", {}).values():
            for item in found.get("uncounted") or []:
                left_out.setdefault(f"No share of the frame: {item['reason']}", set()).add(f"`{item['shader']}`")
            for note in [*(found.get("unlisted") or []), *([found["frame_error"]] if found.get("frame_error") else [])]:
                left_out.setdefault(note, set()).add(scene_name(scene))
            if found["total"] > len(found["shaders"]):
                left_out.setdefault("The list is incomplete", set()).add(scene_name(scene))
    for name, kept in variants.items():
        if main not in kept["costs"]:
            why = kept.get("error") or ("its scene stopped drawing it before every GPU was asked" if kept["costs"] else "no answer from the compiler")
            left_out.setdefault(f"No cost: {why}", set()).add(f"`{name}`")

    main_tier = tier_of[main].capitalize()
    parts = [
        MEASURED,
        f"Mali Offline Compiler {results['malioc']}, engine commit `{results['commit'][:10]}`, {len(scenes)} scenes, "
        f"{len(variants)} variants of the engine's and the library's shaders.\n",
        *(part for on_main, drawn in ((True, "Drawn on"), (False, "Not drawn on")) for part in (
            f"### {drawn} {main_tier}, the longest path\n",
            "The most a pixel can cost. Compare these rows with each other, not with those of the other tables.\n",
            table("longest", on_main),
            f"### {drawn} {main_tier}, the longest path with loops at their limit\n",
            "A ceiling: the most a pixel could cost if the scene asked for every turn. Compare a row with rows counted at the "
            "same limit, or with itself after a change.\n",
            table("longest", on_main, True),
            f"### {drawn} {main_tier}, all the code\n",
            "The size of the code, not what a pixel costs. Compare these rows, and their spill, with each other only.\n",
            table("total", on_main))),
        "## Scenes\n",
        f"Cycles of {main} for each screen pixel, by device tier, and the shader with the largest share on {main_tier}. "
        "Loops count at their limit here too: where the largest share is \"at most\", the cycles are a ceiling. "
        "A + marks a frame with draws that are not counted.\n",
        markdown(["Scene", *(tier.capitalize() for tier in TIERS), "Largest share", "Not counted", "Shaders"], scene_rows),
        "## What the numbers leave out\n",
        "\n".join(f"- {why.rstrip('.')}: {', '.join(sorted(what))}." for why, what in sorted(left_out.items())) + "\n",
    ]
    return "\n".join(parts)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--only", default="", help="projects whose path has this text")
    parser.add_argument("-j", type=int, default=2, dest="jobs", help="editors at once")
    parser.add_argument("--save", type=Path)
    parser.add_argument("--load", type=Path)
    parser.add_argument("--out", type=Path, default=ROOT / "docs/perf/shader-cost.md")
    args = parser.parse_args()
    if args.only and args.out == parser.get_default("out"):
        parser.error("--only needs --out: the document has every project")
    if args.load:
        results = json.loads(args.load.read_text())
    else:
        tool = find_malioc()
        # the scratch editors have a HOME of their own
        os.environ["JASPER_MALIOC"] = tool["path"]
        commit = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
        results = {"commit": commit, "malioc": tool["version"], "scenes": asyncio.run(measure_all(args.only, args.jobs))}
        if args.save:
            args.save.write_text(json.dumps(results, indent=1) + "\n")
    written = args.out.read_text(encoding="utf-8") if args.out.exists() else MEASURED
    args.out.write_text(written.split(MEASURED)[0] + render(results), encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
