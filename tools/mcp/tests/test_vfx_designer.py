# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT

"""The Visual Effect Designer (docs/specs/VFX-visual-effects.md R62-R78; AC35, AC37, AC41, AC42, AC56, AC57), driven
through focus_window {window: "vfx_designer", vfx_designer: {...}}: every key is the window's scripted API, which the
window's own buttons, menus and shortcuts call too. editor_status.ui.vfx_designer reads it back.

- wiring (AC41): closed it holds no stage; focus_window opens it on an effect; the search palette lists it; a layout
  preset saves it and the Default layout closes it (and its stage goes); screenshot {view: vfx_designer};
- the Timeline (AC37): a bar drag is one undo step, Esc during one leaves none and the file as it was; a marker drag
  moves the bars on it; rows reorder the layers, and undo puts the order back;
- Properties (AC56): a field that does not apply is hidden until it does, search, reset, a warning naming its fix,
  Add Layer makes a layer the playhead shows, a curve chip sets the curve, the transport frame-steps;
- Open in Particle Effect (AC57): an inline emitter's edit in the Particle Effect window is one undo step of the
  Visual Effect's document, and undo restores the file;
- In Context (AC42): the scene is exactly as before once it ends;
- Checks (AC35): the Designer's rows equal preview_vfx frames: 0 on the same effect.

Runs in one new empty project; tests run in order and share the editor.
"""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path

from harness import Editor
from ui_input import Ui

CI = True
EDITOR = {"create": True, "name": "Visual Effect Designer", "xvfb": "harness", "ui_probe": True}
TIMEOUT = 900

EFFECT = "assets/fx/designer.vfx"
STARTER = "slash/moon_arc_cut"
WINDOW = "Visual Effect Designer"

S: dict = {}


async def setup(ed: Editor) -> dict:
    if S.get("ed") is ed:
        return S
    S.clear()
    S["ed"] = ed
    ed.require_tools("tool_groups", "focus_window", "editor_status", "get_undo_history", "undo")
    await ed.call("tool_groups", enable=["vfx", "editor_ux"])
    made = await ed.call("create_scene", name="VfxDesigner", type="3D", path="scenes/VfxDesigner")
    S["scene"] = made["scene"]["id"]
    await ed.call("select_scene", scene=S["scene"])
    await ed.call("edit_vfx", path=EFFECT, create={"from": STARTER})
    # a marker and a Mesh on it: the bar the marker drag moves
    await ed.call("edit_vfx", path=EFFECT, ops=[
        {"op": "set_marker", "id": "hit", "time": 0.3},
        {"op": "add_layer", "type": "mesh", "name": "Ring", "values": {"start": {"at": "hit", "offset": 0.05}, "duration": 0.5}},
    ])
    return S


async def state(ed: Editor) -> dict:
    return (await ed.call("editor_status"))["ui"]["vfx_designer"]


async def focus(ed: Editor, **keys) -> dict:
    return (await ed.call("focus_window", window="vfx_designer", vfx_designer=keys))["state"]


async def steps(ed: Editor, scope: str = "project") -> int:
    return len((await ed.call("get_undo_history", scope=scope, limit=500))["entries"])


def text(ed: Editor) -> str:
    return (ed.project / EFFECT).read_text()


def row(s: dict, name: str) -> dict:
    for layer in s["layers"]:
        if layer["name"] == name:
            return layer
    raise AssertionError(f"no layer {name}: {[layer['name'] for layer in s['layers']]}")


def keys_of(s: dict) -> list[str]:
    return [r["key"] for r in s["properties"]]


async def shot(ed: Editor, name: str) -> None:
    shots = Path(os.environ["JASPER_SHOTS_DIR"]) if os.environ.get("JASPER_SHOTS_DIR") else ed.scratch.root
    shots.mkdir(parents=True, exist_ok=True)
    await ed.screenshot("vfx_designer", path=str(shots / f"vfx-designer-{name}.png"), max_width=1600)


async def test_closed_it_holds_nothing_and_opens_on_an_effect(ed: Editor):
    """AC41, R57: before it opens there is no stage; focus_window opens it on the effect and fronts it"""
    await setup(ed)
    before = await state(ed)
    ed.check(not before["open"] and not before["stage"], f"closed, it holds no stage: {before}")
    s = await focus(ed, path=EFFECT)
    ed.check(s["open"] and s["stage"], f"open, it has its stage: {s}")
    ed.check_eq(s["path"], EFFECT, "it shows the effect")
    ed.check(len(s["layers"]) >= 2, f"its layers: {s['layers']}")
    for _ in range(3):
        status = await ed.call("editor_status")
    ed.check_eq(status["windows"]["focused"], WINDOW, "focus_window fronts it")
    ed.check_eq(status["windows"]["open"].get(WINDOW), True, "a panel the layouts know")
    ring = row(s, "Ring")
    ed.check(f"vfx_designer.timeline.bar.{ring['id']}" in ed.ui_items(), f"the Timeline draws Ring's bar: {sorted(ed.ui_items())[:40]}")
    await shot(ed, "01-opened")


async def test_search_palette_layouts_and_screenshot(ed: Editor):
    """AC41: the search palette's window list, a layout preset, the Default layout closing it, screenshot"""
    await setup(ed)
    await focus(ed, path=EFFECT)
    listed = await ed.call("search_editor", query="/", scopes=["panel"], limit=100)
    ed.check_in("panel:" + WINDOW, {r["key"] for r in listed["results"]}, "the palette lists the window")
    saved = await ed.call("edit_layout_presets", action="save", name="VfxDesigner")
    ed.check_in(WINDOW, Path(saved["files_written"][0]).read_text(), "the preset's panels hold it")
    await ed.call("edit_layout_presets", action="apply", name="Default")
    for _ in range(3):
        status = await ed.call("editor_status")
    ed.check_eq(status["windows"]["open"].get(WINDOW), False, "the Default layout closes it")
    closed = status["ui"]["vfx_designer"]
    ed.check(not closed["stage"] and not closed["checks"]["pending"] and not closed["in_context"]["on"], f"closed, it holds nothing: {closed}")
    await ed.call("edit_layout_presets", action="apply", name="VfxDesigner")
    for _ in range(3):
        status = await ed.call("editor_status")
    ed.check_eq(status["windows"]["open"].get(WINDOW), True, "the preset opens it again")
    await ed.call("edit_layout_presets", action="delete", name="VfxDesigner")
    await focus(ed, path=EFFECT)
    small = await ed.screenshot("vfx_designer", max_width=400)
    ed.check(len(small) > 1000, "screenshot view vfx_designer is an image")


async def test_a_bar_drag_is_one_step_and_esc_leaves_none(ed: Editor):
    """AC37, R65: a drag's commits merge into one undo step; Esc during a drag restores the file with no step"""
    await setup(ed)
    s = await focus(ed, path=EFFECT, select=["Ring"])
    before = row(s, "Ring")
    count = await steps(ed)
    s = await focus(ed, drag={"layer": "Ring", "by": 0.1})
    after = row(s, "Ring")
    ed.check(abs(after["start"] - before["start"] - 0.1) < 0.02, f"the bar moved by the drag: {before} -> {after}")
    ed.check_eq(after["marker"], "hit", "a dragged bar keeps its marker (its offset changes)")
    ed.check_eq(await steps(ed), count + 1, "the drag is one undo step")

    held = text(ed)
    count = await steps(ed)
    s = await focus(ed, drag={"layer": "Ring", "by": 0.2, "edge": "end", "cancel": True})
    ed.check_eq(text(ed), held, "Esc puts the file back")
    ed.check_eq(await steps(ed), count, "and leaves no undo step")
    ed.check(abs(row(s, "Ring")["duration"] - after["duration"]) < 1e-4, "the bar is as it was")


async def test_a_marker_drag_moves_its_bars(ed: Editor):
    """AC37, R66: the bars on a marker move with it, in one undo step"""
    await setup(ed)
    s = await focus(ed, path=EFFECT)
    ring = row(s, "Ring")
    marker = s["markers"]["hit"]
    count = await steps(ed)
    s = await focus(ed, drag_marker={"marker": "hit", "by": 0.1})
    ed.check(abs(s["markers"]["hit"] - marker - 0.1) < 0.02, f"the marker moved: {marker} -> {s['markers']['hit']}")
    ed.check(abs(row(s, "Ring")["start"] - ring["start"] - 0.1) < 0.02, "Ring follows its marker")
    ed.check_eq(await steps(ed), count + 1, "one undo step")


async def test_rows_reorder_the_layers(ed: Editor):
    """AC37, R65: a row drag is the layers' draw order; undo puts it back"""
    await setup(ed)
    s = await focus(ed, path=EFFECT)
    order = [layer["id"] for layer in s["layers"]]
    reversed_order = list(reversed(order))
    s = await focus(ed, reorder=reversed_order)
    ed.check_eq([layer["id"] for layer in s["layers"]], reversed_order, "the rows, front first, in the new order")
    await ed.call("undo", scope="project")
    ed.check_eq([layer["id"] for layer in (await state(ed))["layers"]], order, "undo puts the order back")


async def test_properties_rows(ed: Editor):
    """AC56, R68: a hidden field, search, reset, a warning naming its fix"""
    await setup(ed)
    s = await focus(ed, path=EFFECT, select=["Ring"], search="")
    ed.check("innerRadius" in keys_of(s), f"a Ring's rows: {keys_of(s)}")
    ed.check("spikeCount" not in keys_of(s), "Spike Count does not apply to a Ring: hidden")
    count = await steps(ed)
    s = await focus(ed, set={"field": "shape", "value": "spikes"})
    ed.check("spikeCount" in keys_of(s), "it shows once the shape has spikes")
    shape = next(r for r in s["properties"] if r["key"] == "shape")
    ed.check(not shape["default"], "a value off its default is marked")
    ed.check_eq(await steps(ed), count + 1, "one undo step")

    s = await focus(ed, search="spike")
    ed.check(keys_of(s) and all("spike" in k.lower() for k in keys_of(s)), f"search keeps the matching rows: {keys_of(s)}")
    s = await focus(ed, search="", set={"field": "shape", "value": None})
    shape = next(r for r in s["properties"] if r["key"] == "shape")
    ed.check(shape["default"] and "spikeCount" not in keys_of(s), "reset: back to the default, and the row it showed hides again")

    s = await focus(ed, add_layer={"type": "ribbon"})
    ribbon = s["selection"]["layers"][-1]
    ed.check_eq(s["warnings"], [], f"a new Ribbon follows a path: {s['warnings']}")
    s = await focus(ed, set={"field": "path", "value": None})
    ed.check(any("Draw Path" in w for w in s["warnings"]), f"a Ribbon without a path names the fix: {s['warnings']}")
    await ed.call("undo", scope="project")
    await ed.call("undo", scope="project")
    ed.check(all(layer["id"] != ribbon for layer in (await state(ed))["layers"]), "undo removes the Ribbon")


async def test_add_layer_curve_chip_and_frame_step(ed: Editor):
    """AC56, R67, R69, R70: a new layer shows at once; a chip sets the curve; comma and period step frames"""
    await setup(ed)
    s = await focus(ed, path=EFFECT)
    near_end = s["duration"] - 0.02
    s = await focus(ed, time=near_end)
    count, layers = await steps(ed), len(s["layers"])
    s = await focus(ed, add_layer={"type": "mesh"})
    ed.check_eq(len(s["layers"]), layers + 1, "a layer added")
    ed.check_eq(await steps(ed), count + 1, "one undo step")
    added = next(layer for layer in s["layers"] if layer["id"] == s["selection"]["layers"][-1])
    ed.check(added["start"] - 1e-3 <= s["time"] <= added["start"] + added["duration"], f"the playhead moved where it shows: {s['time']} {added}")

    count = await steps(ed)
    await focus(ed, curve_chip={"field": "sizeCurve", "chip": "Pulse"})
    saved = json.loads(text(ed))["layers"][added["id"]]
    ed.check("sizeCurve" in saved, f"the chip set the curve: {saved}")
    ed.check_eq(await steps(ed), count + 1, "one undo step")
    wrong = await ed.call("focus_window", window="vfx_designer", vfx_designer={"curve_chip": {"field": "sizeCurve", "chip": "Wobble"}},
                          expect_error=True)
    ed.check("Pulse" in wrong, f"an unknown chip names the chips: {wrong}")

    s = await focus(ed, time=0.0, step=1)
    ed.check(abs(s["time"] - 1.0 / 30.0) < 1e-3, f"one frame on: {s['time']}")
    s = await focus(ed, command="vfxDesigner.stepForward")
    ed.check(abs(s["time"] - 2.0 / 30.0) < 1e-3, f"the period command: {s['time']}")
    s = await focus(ed, command="vfxDesigner.stepBack")
    ed.check(abs(s["time"] - 1.0 / 30.0) < 1e-3, f"the comma command: {s['time']}")
    await shot(ed, "02-edited")


async def test_open_in_particle_effect_commits_through_the_effect(ed: Editor):
    """AC57, R71: an inline emitter opens in the Particle Effect window; an edit there is one undo step of the .vfx"""
    await setup(ed)
    s = await focus(ed, path=EFFECT, add_layer={"preset": "spark_burst"})
    sparks = s["selection"]["layers"][-1]
    ed.check(isinstance(json.loads(text(ed))["layers"][sparks].get("inline"), dict), "the preset brings an inline emitter")
    await focus(ed, open_particles=sparks)
    ui = Ui(ed)
    particle = (await ed.call("editor_status"))["ui"]["particle_effect"]
    ed.check_eq((particle["vfx"], particle["vfx_layer"]), (EFFECT, sparks), f"the window shows the inline emitter: {particle}")
    before = json.loads(text(ed))["layers"][sparks]["inline"]
    count = await steps(ed)
    rect = None
    for _ in range(40):
        await ui.frames(2)
        rect = ed.ui_items().get("particle_effect.effect.duration")
        if rect:
            break
    ed.check(rect is not None, "the emitter's Duration row is drawn")
    grab = ui.at(rect, ((rect[2] - rect[0]) / 2, (rect[3] - rect[1]) / 2))
    await ui.drag(grab, (grab[0] + 40, grab[1]))
    await ui.frames(4)
    after = json.loads(text(ed))["layers"][sparks]["inline"]
    ed.check(after != before, "the drag changed the inline emitter in the .vfx")
    ed.check_eq(await steps(ed), count + 1, "one undo step of the project (the effect's document)")
    await ed.call("undo", scope="project")
    ed.check_eq(json.loads(text(ed))["layers"][sparks]["inline"], before, "undo puts the emitter back")


async def test_in_context_restores_the_scene(ed: Editor):
    """AC42, R75: the instance plays the Designer's time over the scene; leaving puts the scene back exactly"""
    await setup(ed)
    entity = (await ed.call("create_entity", scene=S["scene"], name="FxHost"))["entity_id"]
    await ed.call("add_component", entity=entity, component="visualeffect", values={"visualeffect": {"effect": EFFECT}})
    await ed.call("select_entities", entities=[entity])

    async def scene_hash() -> str:
        tree = await ed.call("get_scene_tree", format="json")
        values = await ed.call("get_entity", entity=entity, detail="yaml")
        return hashlib.sha256(json.dumps([tree, values], sort_keys=True).encode()).hexdigest()

    before, count = await scene_hash(), await steps(ed, "scene")
    s = await focus(ed, path=EFFECT, in_context=True, time=0.3)
    ed.check(s["in_context"]["on"], f"In Context on the selected instance: {s['in_context']}")
    await focus(ed, time=0.5)
    s = await focus(ed, in_context=False)
    ed.check(not s["in_context"]["on"], "In Context off")
    ed.check_eq(await scene_hash(), before, "the scene is as it was")
    ed.check_eq(await steps(ed, "scene"), count, "and In Context made no undo step")


async def test_checks_rows_equal_preview_vfx(ed: Editor):
    """AC35, R76, R101: the Designer's Checks use preview_vfx's request builder: the same rows on one effect"""
    await setup(ed)
    await focus(ed, path=EFFECT, checks={"frames": 0})
    s = {}
    for _ in range(60):
        s = await state(ed)
        if not s["checks"]["pending"] and s["checks"].get("rows"):
            break
    ed.check(s["checks"].get("rows"), f"the Designer's run ended with rows: {s['checks']}")
    report = await ed.call("preview_vfx", path=EFFECT, frames=0)
    tool_rows = [(c["id"], c["status"], c.get("measured")) for c in report["checks"]]
    designer_rows = [(c["id"], c["status"], c.get("measured")) for c in s["checks"]["rows"]]
    ed.check_eq(designer_rows, tool_rows, "the same rows as preview_vfx frames: 0")
