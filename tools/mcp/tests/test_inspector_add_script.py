"""The Inspector's Add Script and script drops, driven like a human with xdotool in the harness's
Xvfb (scripting catch-up, Doriax 9844a94a7): Add Script lists the project's scripts and attaches the
one picked (a Lua one too: it used to add an empty C++ entry), one undo step; a script dragged
from the Project window onto a GameObject in the Hierarchy is attached to it. S104 R115: a script's
property attributes in the Inspector (a range's slider, an enum's dropdown, the header, the multiline
box, R45's error marks); the screenshots go to build/test-output/script-fields."""

from __future__ import annotations

import harness
from harness import Editor
import ui_input

EDITOR = {"create": True, "name": "Inspector Add Script", "xvfb": "harness", "ui_probe": True}
TIMEOUT = 600
CI = True

ENEMY = """local Enemy = {
    properties = {
        { name = "speed", type = "float", default = 3.0 },
    }
}
return Enemy
"""


async def scripts_of(ed: Editor, entity: str) -> list:
    return (await ed.call("list_scripts", entity=entity))["scripts"]


def centre(rect) -> tuple[int, int]:
    """the middle of a UI probe rectangle [x0, y0, x1, y1] (editor window pixels; ui.at makes it a screen point)"""
    return int((rect[0] + rect[2]) / 2), int((rect[1] + rect[3]) / 2)


async def reveal(ed: Editor, ui, name: str) -> list:
    """A probed Inspector widget's rectangle, scrolling the Inspector from its top until it is drawn whole."""
    await ui.frames()
    rect = ed.ui_items().get(name)
    if rect:
        return rect
    panel = await ed.ui_rect("inspector")
    ed.check(panel, "the inspector is drawn")
    at = ui.at(list(centre(panel)))
    await ui.wheel(at, -60)
    for _ in range(80):
        await ui.frames()
        rect = ed.ui_items().get(name)
        if rect:
            return rect
        await ui.wheel(at, 2)
    ed.fail(f"{name} is never drawn in the inspector: {sorted(ed.ui_items())}")


async def test_add_script_picks_a_lua_script(ed: Editor):
    ui = ui_input.for_editor(ed)
    ui.focus()
    await ed.call("create_script", kind="lua", name="Enemy", content=ENEMY, directory="ai")
    # an empty GameObject: the Script component is drawn near the Inspector's top
    await ed.call("create_entity", name="Grunt", type="empty")
    await ed.call("add_component", entity="Grunt", component="script")
    await ed.call("select_entities", entities=["Grunt"])
    await ed.call("focus_window", window="inspector")
    await ui.frames(6)

    await ui.click(ui.at(list(centre(await reveal(ed, ui, "inspector.addScript")))))
    await ui.frames(4)
    await ui.type("ene")
    await ui.frames(4)
    await ui.click_item("Enemy  [Lua]")
    await ui.frames(6)

    scripts = await scripts_of(ed, "Grunt")
    ed.check_eq(len(scripts), 1, f"one script attached: {scripts}")
    ed.check_eq(scripts[0]["type"], "lua", scripts[0])
    ed.check(scripts[0]["path"].endswith("ai/Enemy.lua"), scripts[0])
    ed.check_eq([p["name"] for p in scripts[0]["properties"]], ["speed"], "its properties are read")

    await ed.call("undo", scope="scene")
    ed.check_eq(await scripts_of(ed, "Grunt"), [], "one undo step takes it off")


async def test_drop_on_hierarchy(ed: Editor):
    ui = ui_input.for_editor(ed)
    ui.focus()
    await ed.call("create_entity", name="Target", type="box")
    await ed.call("focus_window", window="project")
    await ui.frames(6)

    def node(state, path):
        return next((n for n in state["tree"] if n["path"] == path), None)

    def entry(state):
        return next((e["rect"] for e in state["entries"] if e["name"] == "Enemy.lua"), None)

    state = (await ed.call("editor_status"))["ui"]["project_window"]
    for _ in range(10):
        if state["directory"] == "ai" and entry(state):
            break
        target = node(state, "ai")
        ed.check(target, f"ai in the tree: {[n['path'] for n in state['tree']]}")
        await ui.click(ui.centre(target["rect"]))
        await ui.frames()
        state = (await ed.call("editor_status"))["ui"]["project_window"]
    source = entry(state)
    ed.check(source, f"Enemy.lua listed: {[e['name'] for e in state['entries']]}")

    row = await ui.find("Target", window="Hierarchy")
    ed.check(row, "the Hierarchy row is drawn")
    await ui.drag(ui.centre(source), ui.centre(row["rect"]), steps=16)
    await ui.frames(8)

    scripts = await scripts_of(ed, "Target")
    ed.check(len(scripts) == 1 and scripts[0]["path"].endswith("ai/Enemy.lua"), f"dropped script attached: {scripts}")


FIELDS = """local Sentinel = {
    properties = {
        { name = "speed", type = "float", default = 2, min = 0, max = 10, tooltip = "Cells per second", header = "Motion" },
        { name = "kind", type = "enum", options = { "Grunt", { name = "Archer", color = "#FF8000" } } },
        { name = "note", type = "string", multiline = true, default = "Guards the gate" },
        { name = "door", type = "entity", required = true, gizmo = "link" },
    }
}
return Sentinel
"""
SHOT_DIR = harness.REPO / "build" / "test-output" / "script-fields"


async def fields_shot(ed: Editor, name: str):
    r = await ed.call_raw("screenshot", {"view": "editor", "max_width": 1600})
    ed.check(not r.is_error and r.images, f"no editor screenshot: {r.text[:300]}")
    SHOT_DIR.mkdir(parents=True, exist_ok=True)
    (SHOT_DIR / f"{name}.png").write_bytes(r.images[0][0])


def field_value(scripts: list, name: str):
    return next(p for p in scripts[0]["properties"] if p["name"] == name)["value"]


async def test_inspector_draws_property_attributes(ed: Editor):
    ui = ui_input.for_editor(ed)
    ui.focus()
    await ed.call("create_entity", name="Watch", type="empty")
    made = await ed.call("create_script", kind="lua", name="Sentinel", content=FIELDS, entity="Watch")
    await ed.call("set_script_properties", entity="Watch", values={"speed": 8})
    # the range shrinks under the stored 8: kept, and marked as an error like the unset required door
    await ed.call("write_file", path=made["path"], content=FIELDS.replace("max = 10", "max = 5"))
    for _ in range(50):
        listed = await scripts_of(ed, "Watch")
        if next(p for p in listed[0]["properties"] if p["name"] == "speed").get("max") == 5:
            break
        await ui.frames(2)
    ed.check_eq(next(p for p in listed[0]["properties"] if p["name"] == "speed").get("max"), 5, "the new range is read")
    await ed.call("select_entities", entities=["Watch"])
    await ed.call("focus_window", window="inspector")
    await ui.frames(6)

    await reveal(ed, ui, "inspector.scriptPropertyError.door")
    await reveal(ed, ui, "inspector.scriptPropertyError.speed")
    ed.check_eq(field_value(await scripts_of(ed, "Watch"), "speed"), 8, "a stored value outside the range is kept")
    await fields_shot(ed, "inspector-fields")

    # the enum's dropdown: its names, one picked
    await ui.click(ui.at(list(centre(await reveal(ed, ui, "scriptValue.kind")))))
    await ui.frames(4)
    await fields_shot(ed, "inspector-enum-open")
    await ui.click_item("Archer")
    await ui.frames(4)
    ed.check_eq(field_value(await scripts_of(ed, "Watch"), "kind"), "Archer")

    # the slider: a click at its left end edits the value inside the range, and the mark goes
    slider = await reveal(ed, ui, "scriptValue.speed")
    await ui.click(ui.at([int(slider[0]) + 2, int((slider[1] + slider[3]) / 2)]))
    await ui.frames(6)
    speed = field_value(await scripts_of(ed, "Watch"), "speed")
    ed.check(0 <= speed <= 0.5, f"the slider set a value at its low end: {speed}")
    await ui.frames(2)
    ed.check("inspector.scriptPropertyError.speed" not in ed.ui_items(), "the value is back in range")
    ed.check("inspector.scriptPropertyError.door" in ed.ui_items(), "the unset required door stays marked")
    await fields_shot(ed, "inspector-fields-edited")
