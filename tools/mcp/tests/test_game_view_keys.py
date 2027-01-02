"""Keys in the editor's Game view during Play, from REAL X input (xdotool on the harness' Xvfb): runtime-core
spec 6.8. Escape in the focused Game view is the game's key, as in Unity (a pause menu reads it), and the
view keeps the focus: ImGui's keyboard navigation took Escape to leave the view's canvas, so the game
never saw it and the keys after it went nowhere. The other keys a game uses for menus (Tab, the arrows,
Space, Enter) reach it the same way. And the real mouse, captured: Project Settings > Input > Mouse Delta.

A Lua script counts the key downs it reads in onUpdate; Play runs freely (no auto_pause) while the keys
are pressed.
"""

from __future__ import annotations

import ctypes
import os
import re
import shutil
import subprocess

import yaml

import harness
from harness import Editor

CI = True
EDITOR = {"create": True, "name": "Game Keys", "xvfb": "harness"}

COUNTER = """---@class KeyCounter : ScriptInstance
local KeyCounter = { properties = {} }

function KeyCounter:init()
    keys = { escape = 0, tab = 0, left = 0, space = 0, enter = 0 }
    RegisterEngineEvent(self, "onUpdate")
end

function KeyCounter:onUpdate()
    if Input.getKeyDown(Input.KEY_ESCAPE) then keys.escape = keys.escape + 1 end
    if Input.getKeyDown(Input.KEY_TAB) then keys.tab = keys.tab + 1 end
    if Input.getKeyDown(Input.KEY_LEFT) then keys.left = keys.left + 1 end
    if Input.getKeyDown(Input.KEY_SPACE) then keys.space = keys.space + 1 end
    if Input.getKeyDown(Input.KEY_ENTER) then keys.enter = keys.enter + 1 end
end

return KeyCounter
"""


LOOK = """---@class LookCounter : ScriptInstance
local LookCounter = { properties = {} }

function LookCounter:init()
    look = { x = 0, y = 0, down = {}, up = {}, wheel = 0 }
    Engine.mouseMode = MouseMode.CAPTURED
    RegisterEngineEvent(self, "onUpdate")
end

function LookCounter:onUpdate()
    look.x = look.x + Input.mouseDelta.x
    look.y = look.y + Input.mouseDelta.y
    look.wheel = look.wheel + Input.mouseScrollDelta.y
    for button = 0, 4 do
        if Input.getMouseButtonDown(button) then table.insert(look.down, button) end
        if Input.getMouseButtonUp(button) then table.insert(look.up, button) end
    end
end

return LookCounter
"""


def xdo(ed: Editor, *args: str) -> str:
    if not getattr(ed, "_xvfb", None) or not ed._xvfb.display:
        harness.skip("needs the harness' Xvfb (xvfb='harness')")
    if not shutil.which("xdotool"):
        raise harness.TestFailure("xdotool is not installed: the Game view's real-key test needs it with the harness' Xvfb")
    env = dict(os.environ, DISPLAY=ed._xvfb.display)
    return subprocess.run(["xdotool", *args], env=env, capture_output=True, text=True, timeout=20).stdout


async def press(ed: Editor, key: str) -> None:
    """A real key press (down, then up a few frames later), then a few frames."""
    xdo(ed, "keydown", key)
    await ed.call("wait", frames=3)
    xdo(ed, "keyup", key)
    await ed.call("wait", frames=4)


async def keys(ed: Editor) -> dict:
    return (await ed.call("eval_lua", code="return keys"))["values"][0]


async def test_escape_in_the_focused_game_view_reaches_the_game(ed: Editor):
    made = await ed.call("create_scene", name="Keys", type="3D", path="scenes/Keys")
    scene = made["scene"]["id"]
    ent = await ed.call("create_entity", scene=scene, type="empty", name="Counter")
    await ed.call("create_script", kind="lua", name="KeyCounter", content=COUNTER, scene=scene, entity=ent["entity_id"])
    await ed.call("save_scene", scene=scene)
    started = await ed.call("play", action="start", scene=scene)
    ed.check_eq(started["state"], "playing", f"start: {started}")
    try:
        await ed.call("focus_window", window="game")
        ids = xdo(ed, "search", "--onlyvisible", "--name", "JasperEngine").split()
        ed.check(ids, "the editor's X window")
        xdo(ed, "windowfocus", "--sync", ids[-1])
        await ed.call("wait", frames=6)

        await press(ed, "Escape")
        ed.check_eq((await keys(ed))["escape"], 1, "the game read Escape")
        # the view kept the focus: the keys after Escape reach the game too
        for key in ("Tab", "Left", "space", "Return"):
            await press(ed, key)
        got = await keys(ed)
        ed.check_eq((got["tab"], got["left"], got["space"], got["enter"]), (1, 1, 1, 1),
                    f"the Game view kept the focus after Escape: {got}")
        await press(ed, "Escape")
        ed.check_eq((await keys(ed))["escape"], 2, "a second Escape reaches it as well")
    finally:
        await ed.call("play", action="stop")


def other_window(ed: Editor) -> str:
    """Another program's X window, which xdotool can give the focus. It goes with the test's process."""
    xdo(ed, "version")   # skips without the harness' Xvfb
    x11 = ctypes.CDLL("libX11.so.6")
    x11.XOpenDisplay.restype = ctypes.c_void_p
    display = ctypes.c_void_p(x11.XOpenDisplay(ed._xvfb.display.encode()))
    window = x11.XCreateSimpleWindow(display, x11.XDefaultRootWindow(display), 0, 0, 40, 40, 0, 0, 0)
    x11.XMapWindow(display, window)
    x11.XSync(display, 0)
    return str(window)


async def look_scene(ed: Editor, name: str) -> int:
    """A scene whose script captures the mouse and adds up its movement in `look`."""
    scene = (await ed.call("create_scene", name=name, type="3D", path=f"scenes/{name}"))["scene"]["id"]
    ent = await ed.call("create_entity", scene=scene, type="empty", name="Look")
    await ed.call("create_script", kind="lua", name=f"{name}Counter", content=LOOK, scene=scene, entity=ent["entity_id"])
    await ed.call("save_scene", scene=scene)
    return scene


async def look_around(ed: Editor) -> str:
    """Gives the playing Game view the focus and moves the mouse, which only tells where it is. The X window."""
    await ed.call("focus_window", window="game")
    window = xdo(ed, "search", "--onlyvisible", "--name", "JasperEngine").split()[-1]
    xdo(ed, "windowfocus", "--sync", window)
    await ed.call("wait", frames=6)
    for _ in range(3):
        xdo(ed, "mousemove_relative", "5", "5")
        await ed.call("wait", frames=2)
    await ed.call("eval_lua", code="look.x, look.y = 0, 0")
    return window


async def test_a_captured_mouse_looks_the_same_at_every_size(ed: Editor):
    """Mouse Delta: 80 of the mouse's units are 80 in Raw whatever the canvas, and follow it in Canvas Units.
    A project older than the setting keeps Canvas Units, and its developer is told once its game captures the mouse."""
    scene = await look_scene(ed, "Look")

    async def turned(mode: str, width: int, height: int) -> dict:
        await ed.call("set_project_settings", values={"input.mouse_delta": mode, "graphics.canvas_width": width,
                                                      "graphics.canvas_height": height})
        await ed.call("play", action="start", scene=scene)
        try:
            await look_around(ed)
            for _ in range(10):
                xdo(ed, "mousemove_relative", "--", "8", "-3")
                await ed.call("wait", frames=2)
            await ed.call("wait", frames=4)
            return (await ed.call("eval_lua", code="return look"))["values"][0]
        finally:
            await ed.call("play", action="stop")

    for width, height in ((1280, 720), (320, 180)):
        got = await turned("raw", width, height)
        ed.check(abs(got["x"] - 80) < 0.5 and abs(got["y"] + 30) < 0.5, f"raw, canvas {width}x{height}: {got}")
    large, small = await turned("canvas", 1280, 720), await turned("canvas", 320, 180)
    ed.check(abs(large["x"] / small["x"] - 4) < 0.2, f"canvas units follow the canvas: {large}, {small}")

    await ed.call("save_project")
    original = ed.project.resolve()
    older = ed.scratch.root / "older-look"
    shutil.copytree(original, older, ignore=shutil.ignore_patterns(".jasperengine"))
    settings = yaml.safe_load((older / "project.yaml").read_text())
    settings.pop("mouseDelta")
    (older / "project.yaml").write_text(yaml.safe_dump(settings))
    try:
        opened = await ed.call("open_project", path=str(older), unsaved="discard")
        ed.check("notices" not in opened, "nothing to tell before the game captures the mouse")
        scene = (await ed.call("open_scene", scene="scenes/Look.scene"))["scene"]["id"]
        await ed.call("play", action="start", scene=scene)
        try:
            await ed.call("focus_window", window="game")
            await ed.call("wait", frames=6)
        finally:
            await ed.call("play", action="stop")
        ed.check_eq([n["id"] for n in (await ed.call("editor_status"))["notices"]], ["mouse-delta-canvas"])
        await ed.call("set_project_settings", values={"project_notices.mouse-delta-canvas": "restore"})
        ed.check_eq(yaml.safe_load((older / "project.yaml").read_text())["mouseDelta"], "raw")
        ed.check("notices" not in await ed.call("editor_status"), "answered")
    finally:
        await ed.call("open_project", path=str(original), unsaved="discard")


async def test_the_mouse_of_another_window_does_not_turn_the_look(ed: Editor):
    """A captured mouse: what it does while another window has the focus is not the game's, then or afterwards."""
    scene = await look_scene(ed, "Focus")
    other = other_window(ed)

    async def moved_by(x: int) -> float:
        await ed.call("eval_lua", code="look.x, look.y = 0, 0")
        xdo(ed, "mousemove_relative", "--", str(x), "0")
        await ed.call("wait", frames=4)
        return (await ed.call("eval_lua", code="return look"))["values"][0]["x"]

    for mode in ("raw", "canvas"):
        await ed.call("set_project_settings", values={"input.mouse_delta": mode})
        await ed.call("play", action="start", scene=scene)
        try:
            window = await look_around(ed)
            playing = await moved_by(8)
            ed.check(playing > 1 if mode == "canvas" else abs(playing - 8) < 0.5, f"{mode}: the game has the mouse: {playing}")
            xdo(ed, "windowfocus", "--sync", other)
            await ed.call("wait", frames=4)
            elsewhere = [await moved_by(x) for x in (300, -120, 90)]
            xdo(ed, "windowfocus", "--sync", window)
            await ed.call("wait", frames=6)
            # the first move may only tell where the pointer is (in Canvas Units it also brings it back)
            first, again = await moved_by(8), [await moved_by(8), await moved_by(8)]
            got = f"{mode}: {playing} while playing, {elsewhere} in another window, {first} and {again} back in the game"
            ed.check_eq(elsewhere, [0, 0, 0], got)
            ed.check(all(abs(x - playing) < 0.5 for x in again), got)
            ed.check(mode == "canvas" or -0.5 < first < 8.5, got)
        finally:
            await ed.call("play", action="stop")


async def test_play_started_from_another_window_leaves_it_the_mouse(ed: Editor):
    """An agent starts a game that captures the mouse while the user works in another window: the pointer stays
    free and turns no look, the agent's own mouse does, and the editor's focus captures it."""
    await ed.call("set_project_settings", values={"input.mouse_delta": "raw"})
    scene = await look_scene(ed, "Elsewhere")
    window = xdo(ed, "search", "--onlyvisible", "--name", "JasperEngine").split()[-1]
    xdo(ed, "windowfocus", "--sync", other_window(ed))
    xdo(ed, "mousemove", "400", "300")
    await ed.call("wait", frames=4)
    await ed.call("play", action="start", scene=scene)

    async def look() -> float:
        await ed.call("wait", frames=4)
        return (await ed.call("eval_lua", code="local x = look.x; look.x = 0; return x"))["values"][0]

    try:
        await ed.call("focus_window", window="game")
        await look()
        turned = []
        for x in (200, -60, 40):
            xdo(ed, "mousemove_relative", "--", str(x), "0")
            turned.append(await look())
        pointer = xdo(ed, "getmouselocation").split()[0]
        ed.check_eq((turned, pointer), ([0, 0, 0], "x:580"), "the other window's pointer")
        await ed.call("send_input", events=[{"type": "mouse", "action": "move", "dx": 25, "dy": 0}])
        agent = await look()
        ed.check(abs(agent - 25) < 1, f"the agent's mouse turns the look by 25: {agent}")

        xdo(ed, "windowfocus", "--sync", window)
        for _ in range(2):
            xdo(ed, "mousemove_relative", "8", "0")
            turned.append(await look())
        ed.check(abs(turned[-1] - 8) < 0.5, f"the editor has the focus and the mouse: {turned}")
    finally:
        await ed.call("play", action="stop")


async def layout_of(ed: Editor, name: str) -> dict:
    """The editor's layout now, saved as the preset `name`"""
    path = ed.scratch.root / f"{name}.yaml"
    await ed.call("edit_layout_presets", action="save", name=name)
    await ed.call("edit_layout_presets", action="export", name=name, path=str(path))
    return yaml.safe_load(path.read_text())


async def test_a_click_after_a_long_turn_is_the_games(ed: Editor):
    """A captured mouse that turned far: every button and the wheel still reach the game, never the panel that lies
    where the pointer would be. After Escape a click outside the view is the editor's, one in it the game's again.
    Behind another tab the game does not hold the mouse."""
    await ed.call("set_project_settings", values={"input.mouse_delta": "raw"})
    scene = await look_scene(ed, "Shoot")

    async def look() -> dict:
        await ed.call("wait", frames=4)
        return (await ed.call("eval_lua", code="return look"))["values"][0]

    async def focused() -> str:
        return (await ed.call("editor_status"))["windows"]["focused"]

    got = {}
    for turn in ((0, 0), (900, 0), (-900, 0), (1800, 0), (-1800, 0), (0, 1800), (0, -1800)):
        await ed.call("play", action="start", scene=scene)
        try:
            await look_around(ed)
            for _ in range(6):
                xdo(ed, "mousemove_relative", "--", str(turn[0] // 6), str(turn[1] // 6))
                await ed.call("wait", frames=2)
            for button in ("1", "2", "3", "8", "9", "4", "5", "4"):
                xdo(ed, "click", button)
                await ed.call("wait", frames=4)
            # a turn and a click the editor sees in one frame
            xdo(ed, "mousemove_relative", "--", str(turn[0] // 3), str(turn[1] // 3), "click", "1")
            clicked = await look()
            await ed.call("eval_lua", code="look.x = 0")
            xdo(ed, "mousemove_relative", "8", "0")
            after = (await look())["x"]
            got[turn] = (sorted(clicked["down"]), sorted(clicked["up"]), clicked["wheel"], round(after), await focused())
        finally:
            await ed.call("play", action="stop")
    ed.check_eq(got, {turn: ([0, 0, 1, 2, 3, 4], [0, 0, 1, 2, 3, 4], 1, 8, "Game") for turn in got},
                "(buttons down, up, wheel, the look after, the focused panel) by turn")

    await ed.call("play", action="start", scene=scene)
    try:
        await look_around(ed)
        xdo(ed, "mousemove_relative", "900", "0")
        await ed.call("wait", frames=2)
        await press(ed, "Escape")
        row = (await ed.call("find_ui_item", label="Look", window="Hierarchy"))["items"][0]["rect"]

        async def click_outside() -> tuple[int, str]:
            xdo(ed, "mousemove", str(round(row["x"] + row["width"] / 2)), str(round(row["y"] + row["height"] / 2)))
            await ed.call("wait", frames=4)
            await ed.call("eval_lua", code="look.down = {}")
            xdo(ed, "click", "1")
            return len((await look())["down"]), await focused()

        ed.check_eq(await click_outside(), (0, "Hierarchy"), "after Escape a click in another panel is the editor's")
        game = re.search(r"\[Window\]\[Game\]\nPos=(\d+),(\d+)\nSize=(\d+),(\d+)", (await layout_of(ed, "Shooting"))["ini"])
        left, top, width, height = map(int, game.groups())
        xdo(ed, "mousemove", str(left + width // 2), str(top + height // 2))
        await ed.call("wait", frames=4)
        xdo(ed, "click", "1")
        await look()
        xdo(ed, "mousemove_relative", "900", "0", "click", "1")
        await ed.call("eval_lua", code="look.x = 0")
        xdo(ed, "mousemove_relative", "8", "0")
        ed.check_eq((round((await look())["x"]), await focused()), (8, "Game"), "a click in the Game view gives the mouse back to the game")

        # a game that captures the mouse while its view lies behind another tab does not get it
        await ed.call("eval_lua", code="Engine.mouseMode = MouseMode.NORMAL")
        await ed.call("focus_window", window="scene")
        await ed.call("wait", frames=6)
        await ed.call("eval_lua", code="Engine.mouseMode = MouseMode.CAPTURED")
        await ed.call("wait", frames=4)
        ed.check_eq(await click_outside(), (0, "Hierarchy"), "the Scene tab in front: the mouse is the editor's")

        # Escape with a button held: the pointer is the editor's, the game still gets the button's release
        await look_around(ed)
        await ed.call("eval_lua", code="look.down, look.up = {}, {}")
        xdo(ed, "mousedown", "1")
        await look()
        await press(ed, "Escape")
        await ed.call("eval_lua", code="look.x, look.y = 0, 0")
        xdo(ed, "mousemove_relative", "--", "-300", "0")
        moved = await look()
        xdo(ed, "mouseup", "1")
        released = await look()
        ed.check_eq((moved["down"], len(moved["up"]), released["up"], released["x"], released["y"]), ([0], 0, [0], 0, 0),
                    "(down, up while held, up, look) for a button held during Escape")
    finally:
        await ed.call("play", action="stop")


async def undock_game(ed: Editor, back: str) -> str:
    """Gives the Game view a window of its own: over the main window's centre, where a captured pointer is held, and
    past its edge (inside it the panel would stay a part of it). The layout before is saved as `back`."""
    await ed.call("focus_window", window="game")
    await ed.call("wait", frames=10)
    preset = await layout_of(ed, back)
    sections = [s for s in re.split(r"(?m)^(?=\[)", preset["ini"]) if not s.startswith("[Window][Game]")]
    preset["ini"] = "[Window][Game]\nPos=700,300\nSize=1000,400\nCollapsed=0\n\n" + "".join(sections)
    preset["name"] = "Undocked Game"
    layout = ed.scratch.root / "undocked.yaml"
    layout.write_text(yaml.safe_dump(preset, sort_keys=False))
    await ed.call("edit_layout_presets", action="import", path=str(layout))
    await ed.call("edit_layout_presets", action="apply", name="Undocked Game")
    await ed.call("focus_window", window="game")
    await ed.call("wait", frames=20)
    panel = xdo(ed, "search", "--onlyvisible", "--name", "^Game$").split()
    ed.check(panel, "the Game view's own X window")
    return panel[-1]


async def test_an_undocked_game_view_captures_the_mouse(ed: Editor):
    """Detachable Windows: the focus captures the mouse in the Game view's own window as in the main one, and
    another program gets its pointer back from there."""
    await ed.call("set_project_settings", values={"input.mouse_delta": "raw"})
    scene = await look_scene(ed, "Undocked")
    other = other_window(ed)
    await ed.call("run_command", id="window.detachableWindows")
    try:
        panel = await undock_game(ed, "Docked Game")

        def pointer() -> int:
            return int(xdo(ed, "getmouselocation").split()[0].removeprefix("x:"))

        async def moved(window: str) -> tuple[float, int]:
            """With the focus in `window`, what two moves of 8 over the Game view turn and how far they take the pointer"""
            xdo(ed, "windowfocus", "--sync", window)
            await ed.call("wait", frames=6)
            # the first move may only tell where the pointer is
            for to in (("mousemove", "--window", panel, "150", "200"), ("click", "1"), ("mousemove_relative", "8", "0")):
                if to[0] != "click" or window == panel:
                    xdo(ed, *to)
                    await ed.call("wait", frames=4)
            await ed.call("eval_lua", code="look.x, look.y = 0, 0")
            before = pointer()
            for _ in range(2):
                xdo(ed, "mousemove_relative", "8", "0")
                await ed.call("wait", frames=4)
            return round((await ed.call("eval_lua", code="return look"))["values"][0]["x"]), pointer() - before

        got = {}
        for name, order in (("another program", (other, panel)), ("the Game view", (panel, other))):
            xdo(ed, "windowfocus", "--sync", order[0])
            await ed.call("play", action="start", scene=scene)
            try:
                await ed.call("focus_window", window="game")
                got[name] = [await moved(window) for window in (*order, *order)]
            finally:
                await ed.call("play", action="stop")
        free, held = (0, 16), (16, 0)
        ed.check_eq(got, {"another program": [free, held, free, held], "the Game view": [held, free, held, free]},
                    "(look, pointer) with the focus there, in the other window, and both again")
    finally:
        await ed.call("edit_layout_presets", action="apply", name="Docked Game")
        await ed.call("run_command", id="window.detachableWindows")
