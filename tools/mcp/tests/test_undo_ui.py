"""S24 AC5, AC15 and AC16, scripted: real mouse and key input (xdotool in the harness's Xvfb,
1600x900, default layout) checked through MCP, with screenshots.

- AC5: Esc during a drag puts the values back and adds no step: the move gizmo in the Scene
  view, an Inspector float drag, a terrain sculpt stroke.
- AC15: the Undo History panel: a click jumps to a row, "(Start)" reverts everything, Forward
  redoes one, the filter and the Show Selection Changes toggle, the memory footer.
- AC16: the Play Mode Changes window opens on a Stop from the editor with the Inspector's
  play-time edits checked; Keep Selected applies the checked ones as one step; closing the
  window discards.

Positions come from the editor: the controls where find_ui_item says they are drawn now, the
Scene view from the scene screenshot's view_rect_in_window. Every action is verified through MCP.
Screenshots go to $JE_EVIDENCE_DIR (else the scratch directory).
"""

from __future__ import annotations

import os
import shutil
from pathlib import Path

from harness import Editor, skip
import ui_input

EDITOR = {"xvfb": "harness", "create": True, "name": "Undo UI"}
CI = True
TIMEOUT = 900

# find_ui_item labels: the Inspector's Transform X fields (a box selected)
POSITION_X = "##input_x_position"
SCALE_X = "##input_x_scale"
# an On-Screen Button's Action, a Rigidbody's Mass
ACTION = "##input_string_action"
MASS = "##input_float_mass"
# the Terrain window's Raise or Lower Terrain brush
TERRAIN_RAISE_BRUSH = "##terrain_raise"
# the Inspector: its lock (ICON_FA_LOCK_OPEN, ICON_FA_LOCK)
LOCK, LOCKED = "\uf3c1##inspector_lock", "\uf023##inspector_lock"
# the Undo History toolbar
UNDO_HISTORY = "Undo History"
UNDO_BACK = "##UndoHistoryBack"
UNDO_FORWARD = "##UndoHistoryForward"
UNDO_FILTER = "##UndoHistoryFilter"
UNDO_SHOW_SELECTION = "Show Selection Changes"
UNDO_START = "(Start)"
# the Play Mode Changes window: a row's checkbox is labelled with its property
PLAY_MODE_CHANGES = "Play Mode Changes"
# the main toolbar's Play button (ICON_FA_PLAY)
TOOLBAR_PLAY = "\uf04b##MainPlay"

S: dict = {}


Ui = ui_input.Ui   # frame-paced xdotool input (tools/mcp/ui_input.py)


def evidence(ed: Editor) -> Path:
    folder = Path(os.environ.get("JE_EVIDENCE_DIR") or ed.scratch.root)
    folder.mkdir(parents=True, exist_ok=True)
    return folder


async def setup(ed: Editor) -> dict:
    if S.get("ed") is ed:
        # a test that failed mid-drag left the button down
        S["ui"].xdo("mouseup", "1")
        S["ui"].xdo("key", "Escape")
        return S
    if not shutil.which("xdotool") or not ed._xvfb or not ed._xvfb.display:
        skip("needs xdotool and the harness's Xvfb")
    S.clear()
    S["ed"] = ed
    S["ui"] = Ui(ed)
    S["out"] = evidence(ed)
    return S


async def scene(ed: Editor, name: str) -> int:
    made = await ed.call("create_scene", name=name, type="3D", path=f"scenes/{name}")
    sid = made["scene"]["id"]
    await ed.call("select_scene", scene=sid)
    return sid


async def position(ed: Editor, sid: int, entity: int, prop: str = "position") -> list[float]:
    got = await ed.call("get_entity", scene=sid, entity=entity, components=["transform"], properties=[prop])
    return [round(float(v), 3) for v in got["components"]["transform"][prop]]


async def history(ed: Editor, sid: int, **args) -> list[dict]:
    """T(scene) oldest first"""
    got = await ed.call("get_undo_history", scene=sid, limit=500, **args)
    return list(reversed(got["entries"]))


async def undo_label(ed: Editor) -> str:
    return (await ed.call("editor_status"))["undo"]["undo_label"]


async def heights(ed: Editor, sid: int, terrain: int) -> list:
    """the terrain's heights on a 65 x 65 grid"""
    return (await ed.call("sample_terrain", scene=sid, entity=terrain, grid=65))["grid"]["world_heights"]


async def rect(ed: Editor, window: str, **args) -> dict:
    return (await ed.call("focus_window", window=window, **args))["rect"]


async def dock_close_button(ed: Editor, window: str) -> dict:
    """The rect of the close button on the tab bar of the dock panel showing this window (focused
    first): the "#CLOSE" item ImGui draws there, inside the top of the panel's rect."""
    panel = await rect(ed, window)
    await frames(ed)
    buttons = [i["rect"] for i in (await ed.call("find_ui_item", label="#CLOSE"))["items"] if i["visible"]]
    inside = [b for b in buttons
              if panel["x"] <= b["x"] + b["width"] / 2 <= panel["x"] + panel["width"]
              and panel["y"] <= b["y"] + b["height"] / 2 <= panel["y"] + 2 * b["height"] + 8]
    ed.check(inside, f"a close button on the {window} panel's tab bar {panel}: {buttons}")
    return min(inside, key=lambda b: b["y"])


async def frames(ed: Editor, count: int = 3):
    await ed.call("wait", frames=count)


# --------------------------------------------------------------------------------------- AC5


async def test_esc_cancels_a_gizmo_drag(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "EscGizmo")
    cube = (await ed.call("create_entity", scene=sid, type="box", name="Cube"))["entity_id"]
    await ed.call("select_entities", scene=sid, entities=[cube])
    await ed.call("frame_entity", scene=sid, entity=cube)
    shot = await ed.call_raw("screenshot", {"view": "scene", "scene": sid})
    view = shot.structured["view_rect_in_window"]
    center = ui.at(view, (view["width"] / 2, view["height"] / 2))
    before = await position(ed, sid, cube)
    steps = [e["id"] for e in await history(ed, sid)]
    label = await undo_label(ed)

    ui.focus()
    await ui.press(center)
    await ui.drag_to(center, 160, 0)
    await frames(ed, 3)
    during = await position(ed, sid, cube)
    await ed.screenshot("editor", path=str(s["out"] / "ac5-1-gizmo-dragging.png"))
    ed.check(during != before, f"the drag moved the cube ({before} -> {during}): the press missed the gizmo's centre")
    await ui.key("Escape")
    await ui.release()
    await frames(ed)
    await ed.screenshot("editor", path=str(s["out"] / "ac5-2-gizmo-cancelled.png"))
    ed.check_eq(await position(ed, sid, cube), before, "Esc put the cube back")
    ed.check_eq([e["id"] for e in await history(ed, sid)], steps, "no new Undo History row")
    ed.check_eq(await undo_label(ed), label, "Edit > Undo shows the previous step")

    # the same drag released without Esc is one step
    await ui.press(center)
    await ui.drag_to(center, 120, 0)
    await ui.release()
    await frames(ed)
    after = await history(ed, sid)
    ed.check_eq(len(after), len(steps) + 1, f"one step for the drag: {[e['name'] for e in after]}")
    ed.check(after[-1]["name"] == "Move Cube", f"named: {after[-1]['name']}")
    S["gizmo_scene"] = sid


async def test_esc_cancels_an_inspector_drag(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "EscInspector")
    cube = (await ed.call("create_entity", scene=sid, type="box", name="Cube"))["entity_id"]
    await ed.call("select_entities", scene=sid, entities=[cube])
    await ui.focus_window("inspector")
    field = ui.centre((await ui.reveal(POSITION_X, "Inspector"))["rect"])
    before = await position(ed, sid, cube)
    steps = [e["id"] for e in await history(ed, sid)]
    label = await undo_label(ed)

    await ui.press(field)
    await ui.drag_to(field, 90, 0)
    await frames(ed, 3)
    during = await position(ed, sid, cube)
    await ed.screenshot("editor", path=str(s["out"] / "ac5-3-inspector-dragging.png"))
    ed.check(during[0] != before[0], f"the drag changed Position X ({before} -> {during}): the field moved")
    await ui.key("Escape")
    await ui.release()
    await frames(ed)
    await ed.screenshot("editor", path=str(s["out"] / "ac5-4-inspector-cancelled.png"))
    ed.check_eq(await position(ed, sid, cube), before, "Esc put Position back")
    ed.check_eq([e["id"] for e in await history(ed, sid)], steps, "no new Undo History row")
    ed.check_eq(await undo_label(ed), label, "Edit > Undo shows the previous step")

    # released normally: one step for the whole drag
    await ui.press(field)
    await ui.drag_to(field, 60, 0)
    await ui.release()
    await frames(ed)
    after = await history(ed, sid)
    ed.check_eq(len(after), len(steps) + 1, f"one step for the drag: {[e['name'] for e in after]}")
    ed.check_eq(after[-1]["name"], "Set Position (Cube)", "named")


async def test_esc_cancels_a_terrain_stroke(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "EscTerrain")
    terrain = (await ed.call("create_entity", scene=sid, type="terrain", name="Ground"))["entity_id"]
    # a small terrain with a height map to sculpt, seen from above
    await ed.call("set_properties", scene=sid, entity=terrain, values={"terrain": {"terrainSize": 20}})
    await ed.call("set_terrain_maps", scene=sid, entity=terrain, heightmap={"generate": "flat", "base_height": 0.2})
    await ed.call("select_entities", scene=sid, entities=[terrain])
    await ed.call("set_scene_camera", scene=sid, position=[0, 14, -16], target=[0, 0, 0])
    # the generated map loads asynchronously: a stroke needs its pixels
    for _ in range(100):
        info = (await ed.call("sample_terrain", scene=sid, entity=terrain, grid=2))["info"]
        if info.get("height_map_loaded"):
            break
        await ui.frames(2)
    ed.check(info.get("height_map_loaded"), f"the height map loaded: {info}")
    await ui.focus_window("terrain")
    await ui.click_revealed(TERRAIN_RAISE_BRUSH, "Terrain")
    shot = await ed.call_raw("screenshot", {"view": "scene", "scene": sid})
    view = shot.structured["view_rect_in_window"]
    start = ui.at(view, (view["width"] / 2 + 120, view["height"] / 2 + 80))
    before = await heights(ed, sid, terrain)
    steps = [e["id"] for e in await history(ed, sid)]
    label = await undo_label(ed)

    await ui.press(start)
    await frames(ed, 3)
    await ui.drag_to(start, 120, 30, steps=20)
    await frames(ed, 3)
    during = await heights(ed, sid, terrain)
    # a loaded machine draws a few frames a second: keep the brush held (and moving) until the
    # stroke shows in the samples
    for k in range(20):
        if during != before:
            break
        await ui.move((start[0] + 120 - (k % 2) * 6, start[1] + 30), frames=2)
        during = await heights(ed, sid, terrain)
    await ed.screenshot("editor", path=str(s["out"] / "ac5-5-terrain-stroke.png"))
    ed.check(during != before, "the stroke raised the terrain: the brush or the press missed")
    await ui.key("Escape")
    await ui.release()
    await frames(ed)
    after = await heights(ed, sid, terrain)
    await ed.screenshot("editor", path=str(s["out"] / "ac5-6-terrain-cancelled.png"))
    ed.check(after == before, "Esc put the heights back")
    ed.check_eq([e["id"] for e in await history(ed, sid)], steps, "no new Undo History row")
    ed.check_eq(await undo_label(ed), label, "Edit > Undo shows the previous step")

    # a stroke released normally is one step
    await ui.press(start)
    await ui.drag_to(start, 100, 0, steps=12)
    await ui.release()
    await frames(ed)
    done = await history(ed, sid)
    ed.check_eq(len(done), len(steps) + 1, f"one step: {[e['name'] for e in done]}")
    ed.check(done[-1]["name"].startswith("Sculpt Terrain"), f"named: {done[-1]['name']}")
    # leave the brush off for the next tests
    await ed.call("focus_window", window="terrain")
    await ui.click_revealed(TERRAIN_RAISE_BRUSH, "Terrain")


# -------------------------------------------------------------------------------------- AC15


async def click_row(ui: Ui, name: str):
    """the Undo History row of the step with this name (its icon left out), else "(Start)" """
    await ui.click_revealed(name, UNDO_HISTORY)


async def newest_applied(ed: Editor, sid: int, **args) -> int | None:
    applied = [e for e in await history(ed, sid, **args) if e["applied"]]
    return applied[-1]["id"] if applied else None


async def test_undo_history_panel(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "HistoryPanel")
    cube = (await ed.call("create_entity", scene=sid, type="box", name="Cube"))["entity_id"]
    await ed.call("select_entities", scene=sid, entities=[])        # a selection step, hidden by default
    await ed.call("rename_entity", scene=sid, entity=cube, name="Crate")
    for k in range(1, 6):
        await ed.call("set_transform", scene=sid, entity=cube, position=[k, 0, 0])
    listed = await history(ed, sid)
    selection = [e for e in await history(ed, sid, include_selection=True) if e["type"] == "SelectionCmd"]
    ed.check_eq(len(listed), 7, f"create, rename and 5 moves listed: {[e['name'] for e in listed]}")
    ed.check_eq(len(selection), 1, "one selection step")
    await ui.focus_window("undo_history")
    await ed.screenshot("editor", path=str(s["out"] / "ac15-1-panel.png"))

    # a click on the 2nd row: the create and the rename stay applied, the moves are undone
    await click_row(ui, listed[1]["name"])
    ed.check_eq(await newest_applied(ed, sid), listed[1]["id"], "jumped to the 2nd row")
    ed.check_eq(len([e for e in await history(ed, sid) if e["applied"]]), 2, "two applied rows")
    ed.check_eq(await position(ed, sid, cube), [0.0, 0.0, 0.0], "the scene matches: the moves are undone")
    await ed.screenshot("editor", path=str(s["out"] / "ac15-2-jumped.png"))

    # "(Start)" reverts everything, Forward redoes one
    await click_row(ui, UNDO_START)
    ed.check(not [e for e in await history(ed, sid, include_selection=True) if e["applied"]], "(Start) undid everything")
    ed.check(not (await ed.call("find_entities", scene=sid, name="Crate"))["entities"], "the cube is gone")
    await ui.click_revealed(UNDO_FORWARD, UNDO_HISTORY)
    ed.check_eq(await newest_applied(ed, sid), listed[0]["id"], "Forward redid one step")
    await ui.click_revealed(UNDO_BACK, UNDO_HISTORY)
    ed.check_eq(await newest_applied(ed, sid), None, "Back undid it")

    # the filter: only the rename row; a click on it jumps there
    await ui.click_revealed(UNDO_FILTER, UNDO_HISTORY)
    await ui.type("Rename")
    await ed.screenshot("editor", path=str(s["out"] / "ac15-3-filter.png"))
    await click_row(ui, listed[1]["name"])
    ed.check_eq(await newest_applied(ed, sid), listed[1]["id"], "the filtered row was the rename")
    await ui.click_revealed(UNDO_FILTER, UNDO_HISTORY)
    await ui.key("ctrl+a", "BackSpace", "Return")

    # Show Selection Changes: the selection step is listed (row 2) and can be jumped to
    await ui.click_revealed(UNDO_SHOW_SELECTION, UNDO_HISTORY)
    await ed.screenshot("editor", path=str(s["out"] / "ac15-4-selection-shown.png"))
    await click_row(ui, selection[0]["name"])
    ed.check_eq(await newest_applied(ed, sid, include_selection=True), selection[0]["id"],
                "the selection step is listed and jumped to when they are shown")
    await ui.click_revealed(UNDO_SHOW_SELECTION, UNDO_HISTORY)

    # the memory footer: deleting 100 GameObjects is a big step
    made = await ed.batch([("create_entity", {"scene": sid, "type": "box", "name": f"Bulk{k}"}) for k in range(100)])
    ids = [r["structured"]["entity_id"] for r in made["results"]]
    await ed.call("delete_entities", scene=sid, entities=ids)
    memory = (await ed.call("get_undo_history", scene=sid, limit=1))["memory"]
    await ed.screenshot("editor", path=str(s["out"] / "ac15-5-memory.png"))
    ed.check(memory["used"] > 100 * 1024, f"the footer's memory is non-zero after deleting 100 objects: {memory}")


# -------------------------------------------------------------------------------------- AC19


async def test_undo_asks_before_it_writes_over_a_changed_file(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "UndoAsks")
    path = "scripts/shared.lua"
    file = Path(ed.project) / path
    await ed.call("write_file", path=path, content="-- one\n")
    first = (await ed.call("write_file", path=path, content="-- two\n"))["undo"]["id"]

    async def ask(chord: str) -> dict:
        file.write_text("-- theirs\n")
        await ui.focus_window("scene")
        await ui.key(chord)
        dialog = None
        for _ in range(40):
            dialog = (await ed.call("editor_status")).get("dialog")
            if dialog:
                break
            await ui_input.frames(ed)
        ed.check(dialog and dialog["title"] == "File Changed on Disk", f"{chord} asks: {dialog}")
        ed.check_in(path, str(dialog), "the question names the file")
        ed.check_eq(file.read_text(), "-- theirs\n", "nothing is written before the answer")
        return dialog

    async def closed():
        for _ in range(40):
            if not (await ed.call("editor_status")).get("dialog"):
                return
            await ui_input.frames(ed)
        ed.fail("the question stays open")

    await ask("ctrl+z")
    await ui_input.frames(ed, 5)
    await ed.screenshot("editor", path=str(s["out"] / "ac19-1-question.png"))
    await ui.key("Return")          # Cancel holds the focus
    await closed()
    ed.check_eq(file.read_text(), "-- theirs\n", "Return is Cancel")
    ed.check_eq(await newest_applied(ed, sid), first, "the step is still applied")

    await ask("ctrl+z")
    await ui.click_revealed("Undo Anyway")
    await closed()
    ed.check_eq(file.read_text(), "-- one\n", "Undo Anyway")
    await ask("ctrl+y")
    await ui.click_revealed("Redo Anyway")
    await closed()
    ed.check_eq(file.read_text(), "-- two\n", "Redo Anyway")

    await ask("ctrl+z")
    await ui.click_revealed("Skip This Step")
    await closed()
    ed.check_eq(file.read_text(), "-- theirs\n", "Skip This Step leaves the file")
    ed.check(first not in [e["id"] for e in await history(ed, sid)], "and the step is gone")


# -------------------------------------------------------------------------------------- AC16


async def play_and_drag(ed: Editor, ui: Ui, sid: int, cube: int, fields: list[str]):
    """Play started, the Inspector's fields (find_ui_item labels) dragged, Stop from the editor's toolbar"""
    started = await ed.call("play", action="start", scene=sid)
    ed.check_eq(started["state"], "playing", "play")
    await ed.call("select_entities", scene=sid, entities=[cube])
    await ui.focus_window("inspector")
    for label in fields:
        point = ui.centre((await ui.reveal(label, "Inspector"))["rect"])
        await ui.press(point)
        await ui.drag_to(point, 70, 0)
        await ui.release()
    # Stop from the editor (the toolbar's Play button, else Ctrl+P), not through MCP
    for attempt in (lambda: ui.click_revealed(TOOLBAR_PLAY), lambda: ui.key("ctrl+p")):
        await attempt()
        for _ in range(20):
            if (await ed.call("get_play_state"))["state"] == "stopped":
                break
            await ui.frames(2)
        if (await ed.call("get_play_state"))["state"] == "stopped":
            break
    ed.check_eq((await ed.call("get_play_state"))["state"], "stopped", "the editor stopped play")
    await frames(ed, 5)


async def test_play_mode_changes_window(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "PlayReview")
    cube = (await ed.call("create_entity", scene=sid, type="box", name="Cube"))["entity_id"]
    await ed.call("save_scene", scene=sid)
    edit_position = await position(ed, sid, cube)
    edit_scale = await position(ed, sid, cube, "scale")

    # two Inspector edits while playing: Stop opens the window with two checked rows
    await play_and_drag(ed, ui, sid, cube, [POSITION_X, SCALE_X])
    rows = (await ed.call("get_play_changes", scene=sid))["rows"]
    ed.check_eq(len(rows), 2, f"two rows: {rows}")
    ed.check(all(r["keepable"] for r in rows), "both keepable")
    await ed.screenshot("editor", path=str(s["out"] / "ac16-1-window-opened.png"))

    # uncheck the Scale row, Keep Selected: one step "Apply Play Mode Changes (1)"
    await ed.call("focus_window", window="play_mode_changes")
    await ui.click_revealed("Scale", PLAY_MODE_CHANGES)
    await ed.screenshot("editor", path=str(s["out"] / "ac16-2-unchecked.png"))
    await ui.click_revealed("Keep Selected", PLAY_MODE_CHANGES)
    top = (await history(ed, sid))[-1]
    ed.check_eq(top["name"], "Apply Play Mode Changes (1)", "one step for the kept row")
    ed.check(await position(ed, sid, cube) != edit_position, "the kept Position has its play value")
    ed.check_eq(await position(ed, sid, cube, "scale"), edit_scale, "the unchecked Scale keeps its edit value")
    ed.check_eq((await ed.call("get_play_state"))["pending_play_changes"], 0, "nothing pending")
    await ed.screenshot("editor", path=str(s["out"] / "ac16-3-kept.png"))

    # closing the window without choosing discards
    steps = [e["id"] for e in await history(ed, sid)]
    kept_position = await position(ed, sid, cube)
    await play_and_drag(ed, ui, sid, cube, [POSITION_X])
    ed.check_eq((await ed.call("get_play_state"))["pending_play_changes"], 1, "one row pending")
    await ui.click(ui.centre(await dock_close_button(ed, "play_mode_changes")))
    await ed.screenshot("editor", path=str(s["out"] / "ac16-4-closed.png"))
    ed.check_eq((await ed.call("get_play_state"))["pending_play_changes"], 0, "closing discarded the rows")
    ed.check_eq([e["id"] for e in await history(ed, sid)], steps, "no step")
    ed.check_eq(await position(ed, sid, cube), kept_position, "the edit value stays")


# ----------------------------------------------------------------- the Inspector's rows and undo


async def values_of(ed: Editor, sid: int, entity: int, component: str, *properties: str) -> list:
    got = await ed.call("get_entity", scene=sid, entity=entity, components=[component], properties=list(properties))
    return [got["components"][component][p] for p in properties]


async def label_menu(ed: Editor, ui: Ui, field: str, entry: str) -> None:
    """an entry of the right-click menu of the label left of a field"""
    row = (await ui.reveal(field, "Inspector"))["rect"]
    panel = await rect(ed, "inspector")
    await ui.click(ui.at([panel["x"] + 25, row["y"] + row["height"] / 2]), button="3")
    await ui.click_item(entry)
    await ui.frames(4)


async def test_a_locked_inspector_records_in_its_own_scene(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    first = await scene(ed, "LockFirst")
    cube = (await ed.call("create_entity", scene=first, type="cube", name="Cube"))["entity_id"]
    second = await scene(ed, "LockSecond")
    other = (await ed.call("create_entity", scene=second, type="cube", name="Other"))["entity_id"]

    await ed.call("select_scene", scene=first)
    await ed.call("select_entities", scene=first, entities=[cube])
    await ui.focus_window("inspector")
    await ui.click_item(LOCK, window="Inspector")
    await ed.call("select_scene", scene=second)
    await ed.call("select_entities", scene=second, entities=[other])
    await ui.focus_window("inspector")
    steps = {sid: len(await history(ed, sid, scope="scene")) for sid in (first, second)}
    try:
        field = ui.centre((await ui.reveal(POSITION_X, "Inspector"))["rect"])
        await ui.drag(field, (field[0] + 60, field[1]))
        await frames(ed)
        ed.check((await position(ed, first, cube))[0] != 0, "the locked GameObject moved")
        ed.check_eq(await position(ed, second, other), [0, 0, 0], "the selected scene's did not")
        ed.check_eq(len(await history(ed, second, scope="scene")), steps[second], "no step in the selected scene")
        ed.check_eq(len(await history(ed, first, scope="scene")), steps[first] + 1, "one in the locked GameObject's")
        await ed.call("undo", scene=first)
        ed.check_eq(await position(ed, first, cube), [0, 0, 0], "its scene's undo takes it back")
    finally:
        await ui.click_item(LOCKED, window="Inspector")


async def test_esc_in_a_mixed_text_field_changes_nothing(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "EscMixed")
    made = [(await ed.call("create_entity", scene=sid, type="onscreen_button", name=action,
                           values={"onscreenbutton": {"action": action}}))["entity_id"] for action in ("Jump", "Fire")]
    await ed.call("select_entities", scene=sid, entities=made)
    await ui.focus_window("inspector")
    steps = [e["id"] for e in await history(ed, sid)]
    await ui.click(ui.centre((await ui.reveal(ACTION, "Inspector"))["rect"]))
    await ui.type("x")
    await frames(ed)
    await ui.key("Escape")
    await frames(ed)
    ed.check_eq([(await values_of(ed, sid, e, "onscreenbutton", "action"))[0] for e in made], ["Jump", "Fire"],
                "Esc put each one's own text back")
    ed.check_eq([e["id"] for e in await history(ed, sid)], steps, "no new Undo History row")


async def test_a_pasted_value_is_a_typed_one(ed: Editor):
    """The label menu's Paste does what typing the value does (Mass turns Automatic Mass off and
    keeps its range), in one step."""
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "PasteValue")
    heavy, light, negative = [(await ed.call("create_entity", scene=sid, type="cube", name=name, components=["rigidbody"],
                                             values={"rigidbody": {"type": "dynamic", "mass": mass, "automaticMass": auto}}))["entity_id"]
                              for name, mass, auto in (("Heavy", 7.5, False), ("Light", 1, True), ("Negative", -4, False))]
    await ed.call("select_entities", scene=sid, entities=[heavy])
    await ui.focus_window("inspector")
    await label_menu(ed, ui, MASS, "Copy")
    await ed.call("select_entities", scene=sid, entities=[light])
    steps = len(await history(ed, sid, scope="scene"))
    await label_menu(ed, ui, MASS, "Paste")
    ed.check_eq(await values_of(ed, sid, light, "rigidbody", "mass", "automaticMass"), [7.5, False], "the mass holds")
    ed.check_eq(len(await history(ed, sid, scope="scene")), steps + 1, "one step")
    await ed.call("undo", scene=sid)
    ed.check_eq((await values_of(ed, sid, light, "rigidbody", "automaticMass")), [True], "undone with it")

    await ed.call("select_entities", scene=sid, entities=[negative])
    await label_menu(ed, ui, MASS, "Copy")
    await ed.call("select_entities", scene=sid, entities=[heavy])
    await label_menu(ed, ui, MASS, "Paste")
    ed.check((await values_of(ed, sid, heavy, "rigidbody", "mass"))[0] >= 0, "the row's range holds a pasted number")


async def test_a_pasted_text_keeps_its_quotes(ed: Editor):
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "PasteText")
    quoted = '"Jump"'
    source, target = [(await ed.call("create_entity", scene=sid, type="onscreen_button", name=name,
                                     values={"onscreenbutton": {"action": action}}))["entity_id"]
                      for name, action in (("Source", quoted), ("Target", "Fire"))]
    await ed.call("select_entities", scene=sid, entities=[source])
    await ui.focus_window("inspector")
    await label_menu(ed, ui, ACTION, "Copy")
    await ed.call("select_entities", scene=sid, entities=[target])
    await label_menu(ed, ui, ACTION, "Paste")
    ed.check_eq((await values_of(ed, sid, target, "onscreenbutton", "action"))[0], quoted, "the text as copied")


async def test_a_pasted_json_of_something_else_is_refused(ed: Editor):
    """JSON whose "id" is a text (any file's, an embedded texture's), pasted on a number: refused, nothing
    changes, and the editor lives"""
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "PasteForeign")
    source = (await ed.call("create_entity", scene=sid, type="onscreen_button", name="Source",
                            values={"onscreenbutton": {"action": '{"id": "abc"}'}}))["entity_id"]
    body = (await ed.call("create_entity", scene=sid, type="cube", name="Body", components=["rigidbody"],
                          values={"rigidbody": {"type": "dynamic", "mass": 7.5, "automaticMass": False}}))["entity_id"]
    await ed.call("select_entities", scene=sid, entities=[source])
    await ui.focus_window("inspector")
    await label_menu(ed, ui, ACTION, "Copy")
    await ed.call("select_entities", scene=sid, entities=[body])
    steps = len(await history(ed, sid, scope="scene"))
    await label_menu(ed, ui, MASS, "Paste")
    ed.check_eq(await values_of(ed, sid, body, "rigidbody", "mass", "automaticMass"), [7.5, False], "the mass is as it was")
    ed.check_eq(len(await history(ed, sid, scope="scene")), steps, "no undo step")


async def test_the_lock_ends_with_its_project(ed: Editor):
    """A lock names a scene and GameObjects by id: another project's of the same ids are not what was locked"""
    s = await setup(ed)
    ui = s["ui"]
    sid = await scene(ed, "LockSwitch")
    cube = (await ed.call("create_entity", scene=sid, type="cube", name="Cube"))["entity_id"]
    await ed.call("save_scene", scene=sid)
    await ed.call("select_entities", scene=sid, entities=[cube])
    original = ed.project.resolve()
    # every id the same
    twin = ed.scratch.root / "twin" / "project"
    shutil.copytree(original, twin, ignore=shutil.ignore_patterns("*.lock"))
    await ui.focus_window("inspector")
    # (the tests before left the Inspector scrolled down: the lock is in its header)
    await ui.click(ui.centre((await ui.reveal(LOCK, "Inspector"))["rect"]))
    ed.check(await ui.find(LOCKED, "Inspector") is not None, "locked")
    try:
        await ed.call("open_project", path=str(twin), unsaved="discard")
        await ed.call("open_scene", scene="scenes/LockSwitch.scene")
        await ui.focus_window("inspector")
        ed.check(await ui.find(LOCK, "Inspector") is not None, "the other project's Inspector is not locked")
        ed.check(await ui.find(LOCKED, "Inspector", frames=4) is None, "and shows no lock")
    finally:
        await ed.call("open_project", path=str(original), unsaved="discard")
