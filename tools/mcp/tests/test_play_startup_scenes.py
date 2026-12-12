"""Play's startup reads the scenes on the main thread, and agents' edits wait for it.

Project::runPlayStartup used to save the scenes, write their generated sources, make the runtime
copies and take the Play snapshot on its worker thread while the main thread kept changing them
(MCP edits, the other scenes' views making gizmos, a scene opened or created). That part now runs as
one main-thread task (Project::preparePlayStartup); the worker only builds shaders and C++ scripts.
While Play is starting (its scene LOADING) MCP refuses edits and project switches, with a message.
This plays a two-scene project (a child scene that starts active, both with Lua scripts, the child
open in its own tab) several times, stopping during the startup too.
"""

from __future__ import annotations

from harness import Editor, find_key

EDITOR = {"create": True, "name": "Play Startup Scenes"}
CI = True
TIMEOUT = 600

S: dict = {}


def probe_script(tag: str) -> str:
    return f"""local Probe = {{}}
function Probe:init()
    Log.print("{tag}-INIT")
end
return Probe
"""


async def batch_results(ed: Editor, calls: list[tuple[str, dict]]) -> list[dict]:
    return (await ed.batch(calls, stop_on_error=False))["results"]


async def test_edits_refused_while_play_starts(ed: Editor):
    child = (await ed.call("create_scene", name="StartupChild", type="3D"))["scene"]["id"]
    made = await ed.call("create_entity", scene=child, name="ChildProbe", type="cube", position=[0, 1, 0],
                         components=["Rigidbody"])
    await ed.call("create_script", kind="lua", name="ChildProbe", content=probe_script("CHILD"), scene=child,
                  entity=made["entity_id"])
    await ed.call("create_entity", scene=child, name="ChildLight", type="point_light", position=[0, 3, 0])
    await ed.call("save_scene", scene=child, path="StartupChild.scene")

    main = (await ed.call("create_scene", name="StartupMain", type="3D"))["scene"]["id"]
    made = await ed.call("create_entity", scene=main, name="MainProbe", type="cube", position=[2, 1, 0])
    await ed.call("create_script", kind="lua", name="MainProbe", content=probe_script("MAIN"), scene=main,
                  entity=made["entity_id"])
    await ed.call("set_child_scene", scene=main, child=child, start_active=True)
    await ed.call("save_scene", scene=main, path="StartupMain.scene")
    S.update(main=main, child=child)

    main, child = S["main"], S["child"]
    results = await batch_results(ed, [
        ("play", {"action": "start", "scene": main, "wait": False}),
        # in the same frame: the scene is LOADING
        ("create_entity", {"scene": child, "name": "TooEarly", "type": "cube"}),
        ("set_transform", {"scene": main, "entity": "MainProbe", "position": [5, 5, 5]}),
        ("open_project", {"path": str(ed.scratch.root / "no-such-project")}),
        ("eval_lua", {"code": "return 1", "allow_edit_mode": True}),
        # these only drive the game: not refused for the startup (they answer about it themselves)
        ("wait", {"frames": 1}),
        ("send_input", {"events": [{"type": "key", "key": "space"}]}),
        ("get_play_state", {}),
    ])
    try:
        ed.check(results[0]["ok"], f"play started: {results[0]}")
        job = find_key(results[0], "job_id") or results[0]["text"].split("job ")[1].split(")")[0]
        for item in results[1:3] + [results[4]]:
            ed.check(not item["ok"] and "is refused while Play mode is starting" in item["text"],
                     f"{item['tool']} refused while Play starts: {item}")
            ed.check(item["text"].startswith("This call") and f'get_job with job_id "{job}"' in item["text"],
                     f"{item['tool']}: neutral wording, the play job to poll: {item['text']}")
        # (a project switch is refused while any scene plays or starts)
        ed.check(not results[3]["ok"] and ("Play mode is starting" in results[3]["text"] or "playing" in results[3]["text"]),
                 f"open_project refused while Play starts: {results[3]}")
        for item in results[5:7]:
            ed.check("refused while Play mode is starting" not in item["text"], f"{item['tool']} not refused: {item}")
        ed.check(results[7]["ok"] and "loading" in results[7]["text"].lower(), f"still starting: {results[7]}")
        # joining the startup waits for it
        started = await ed.call("play", action="start", scene=main)
        ed.check_eq(started["state"], "playing", f"started: {started}")
    finally:
        await ed.call("play", action="stop")
    await ed.check_error("get_entity", {"scene": child, "entity": "TooEarly"})
    probe = await ed.call("get_entity", scene=main, entity="MainProbe")
    position = [round(v, 4) for v in find_key(probe, "position")]
    ed.check_eq(position, [2, 1, 0], "the refused move did nothing")
    # edits work again once stopped
    await ed.call("create_entity", scene=child, name="AfterStop", type="cube")
    await ed.call("delete_entities", scene=child, entity="AfterStop")


async def test_two_scene_play_repeats(ed: Editor):
    main, child = S["main"], S["child"]
    for cycle in range(4):
        # the child's own tab in front on odd cycles: its Scene view draws (and makes gizmos) while
        # the played scene starts
        await ed.call("focus_window", window="scene", scene=child if cycle % 2 else main)
        cursor = (await ed.call("read_console", limit=1))["next_cursor"]
        if cycle == 2:
            # stopped during the startup
            await ed.call("play", action="start", scene=main, wait=False)
            await ed.call("play", action="stop")
            continue
        await ed.call("play", action="start", scene=main, auto_pause=True, fixed_fps=60)
        try:
            await ed.call("wait", frames=2)
            logs = [e["message"] for e in (await ed.call("read_console", since=cursor))["entries"]]
            for tag in ("MAIN-INIT", "CHILD-INIT"):
                ed.check(any(tag in m for m in logs), f"cycle {cycle}: {tag} logged: {logs[-20:]}")
            # the child was created first (it comes first in the scene list): the played scene's
            # scripts still start first, then its child scenes', as the exported game's GameRunner does
            order = [tag for m in logs for tag in ("MAIN-INIT", "CHILD-INIT") if tag in m]
            ed.check_eq(order[:2], ["MAIN-INIT", "CHILD-INIT"], f"cycle {cycle}: the player's init order")
            listed = await ed.call_raw("list_runtime_entities", {})
            ed.check(not listed.is_error and "MainProbe" in listed.text, f"cycle {cycle}: it runs: {listed.text[:600]}")
        finally:
            await ed.call("play", action="stop", auto_pause=False, fixed_fps=0)
        ed.check_eq((await ed.call("get_play_state"))["state"], "stopped")
    await ed.check_alive()
    for scene, name in ((main, "MainProbe"), (child, "ChildProbe"), (child, "ChildLight")):
        await ed.call("get_entity", scene=scene, entity=name)


CAMERA_PROBE = """local CameraProbe = {}
function CameraProbe:init()
    initCamera = self.scene.camera
end
return CameraProbe
"""


async def test_script_init_reads_the_main_camera(ed: Editor):
    # an export resolves the main camera before any script runs; Play read the Scene view's (#412)
    scene = (await ed.call("create_scene", name="CameraInit", type="3D"))["scene"]["id"]
    camera = (await ed.call("create_entity", scene=scene, type="camera", name="Main Camera", position=[0, 2, 8]))["entity_id"]
    await ed.call("set_main_camera", scene=scene, entity=camera)
    made = await ed.call("create_entity", scene=scene, name="CameraProbe", type="empty")
    await ed.call("create_script", kind="lua", name="CameraProbe", content=CAMERA_PROBE, scene=scene,
                  entity=made["entity_id"])
    await ed.call("save_scene", scene=scene, path="CameraInit.scene")
    await ed.call("play", action="start", scene=scene)
    try:
        ed.check_eq((await ed.call("eval_lua", code="return initCamera"))["values"], [camera])
    finally:
        await ed.call("play", action="stop")


SIZE_PROBE = """local SizeProbe = {}
local function sample(self, tag)
    local c = self.scene:getCanvasScaler().canvasSize
    table.insert(sizeLog, {tag, c.x, c.y, Engine.canvasWidth, Engine.canvasHeight})
end
function SizeProbe:init()
    sizeLog = {}
    RegisterEngineEvent(self, "onCanvasChanged")
    sample(self, "init")
end
function SizeProbe:start() sample(self, "start") end
function SizeProbe:onCanvasChanged() sample(self, "canvas") end
return SizeProbe
"""


PORTRAIT_LAYOUT = """local s = getScene('PortraitHud')
local function rect(name)
    local r = RectTransform(s, s:findEntity(name))
    return {r.width, r.height, r.anchorPointBottom}
end
local c = s:getCanvasScaler().canvasSize
local safe = Screen.safeArea
return {ui = {c.x, c.y}, canvas = {Engine.canvasWidth, Engine.canvasHeight}, backdrop = rect('Backdrop'),
        safe = rect('SafePanel'), screen_safe = {safe.width, safe.height}, holder = rect('HolderCopy'),
        nested = rect('NestedSafe'), seen = sizeLog}
"""


async def test_child_ui_scene_lays_out_for_the_play_resolution(ed: Editor):
    # #997: a child UI scene of a played scene, the Game view at a portrait resolution and the project
    # canvas landscape (Fit Width, the UI scaled with the screen size, Expand): its stretched panels
    # cover the portrait UI size from the first frames, not the landscape one, whichever view was in front
    await ed.call("set_project_settings", values={
        "graphics.canvas_width": 2784, "graphics.canvas_height": 1566, "graphics.scaling_mode": "fit_width",
        "graphics.ui_scale": {"mode": "scale_with_screen_size", "reference": [2784, 1566], "match_mode": "expand"}})
    try:
        hud = (await ed.call("create_scene", name="PortraitHud", type="UI", path="scenes/PortraitHud"))["scene"]["id"]
        await ed.call("create_ui", scene=hud, root={"type": "image", "name": "Backdrop", "color": [1, 0, 0, 1],
                                                    "layout": {"anchor": "stretch"}})
        await ed.call("create_ui", scene=hud, root={"type": "safe_area", "name": "SafePanel"})
        # as the reporter's HUD: a Safe Area panel inside a stretched prefab instance its script scales
        await ed.call("create_ui", scene=hud, root={"type": "image", "name": "Holder", "color": [0, 0, 1, 0.5],
                                                    "layout": {"anchor": "stretch"},
                                                    "children": [{"type": "safe_area", "name": "NestedSafe"}]})
        await ed.call("create_prefab", scene=hud, entity="Holder", path="prefabs/PortraitHolder.prefab")
        await ed.call("delete_entities", scene=hud, entity="Holder")
        await ed.call("instantiate_prefab", scene=hud, prefab="prefabs/PortraitHolder.prefab", name="HolderCopy")
        await ed.call("set_transform", scene=hud, entity="HolderCopy", scale=[0.8, 0.8, 1])
        # what a script of the child scene sees from its init on (the reporter's sizes come from there)
        probe = (await ed.call("create_entity", scene=hud, type="empty", name="SizeProbe"))["entity_id"]
        await ed.call("create_script", kind="lua", name="SizeProbe", content=SIZE_PROBE, scene=hud, entity=probe)
        await ed.call("save_scene", scene=hud)
        main = (await ed.call("create_scene", name="PortraitMain", type="3D"))["scene"]["id"]
        camera = (await ed.call("create_entity", scene=main, type="camera", name="Main Camera", position=[0, 2, 8]))["entity_id"]
        await ed.call("set_main_camera", scene=main, entity=camera)
        await ed.call("set_child_scene", scene=main, child=hud, start_active=True)
        await ed.call("save_scene", scene=main, path="PortraitMain.scene")

        def portrait(width, height):
            # Fit Width: the canvas 2784 wide at the view's aspect, and Expand's UI size the same
            return [2784, round(2784 * height / width)]

        results = {}
        for front in ("main", "hud", "switched"):
            await ed.call("focus_window", window="scene", scene=hud if front == "hud" else main)
            await ed.call("configure_game_view", resolution="2400x1080" if front == "switched" else "1080x2400")
            await ed.call("play", action="start", scene=main)
            try:
                if front == "switched":
                    await ed.call("wait", frames=2)
                    await ed.call("configure_game_view", resolution="1080x2400")
                await ed.call("wait", frames=3)
                results[front] = ((1080, 2400), (await ed.call("eval_lua", code=PORTRAIT_LAYOUT))["values"][0])
            finally:
                await ed.call("play", action="stop")

        # sizes changed in quick succession while playing, the main thread held between them (the
        # reporter's machine under load): each settles once frames have run
        await ed.call("play", action="start", scene=main)
        try:
            steps = ((720, 1560), (1080, 2400), (2400, 1080), (720, 1560), (1080, 1920), (720, 1560))
            for index, (width, height) in enumerate(steps):
                await ed.call("configure_game_view", resolution=f"{width}x{height}")
                await ed.call("eval_lua", code="local x = 0 for i = 1, 20000000 do x = x + i end return x > 0")
                if index % 2 == 0:
                    continue
                await ed.call("wait", frames=3)
                results[f"rapid{index}"] = ((width, height), (await ed.call("eval_lua", code=PORTRAIT_LAYOUT))["values"][0])
        finally:
            await ed.call("play", action="stop")

        # the reporter's sequence: a Play started landscape and turned portrait (right), then Play started
        # again, and restarted, with the view already portrait; also after a resize during that Play
        await ed.call("configure_game_view", resolution="1920x1080")
        await ed.call("play", action="start", scene=main)
        try:
            await ed.call("wait", frames=3)
            await ed.call("configure_game_view", resolution="1080x2340")
            await ed.call("wait", frames=3)
            results["turned"] = ((1080, 2340), (await ed.call("eval_lua", code=PORTRAIT_LAYOUT))["values"][0])
        finally:
            await ed.call("play", action="stop")
        await ed.call("play", action="start", scene=main)
        try:
            await ed.call("wait", frames=3)
            results["again3"] = ((1080, 2340), (await ed.call("eval_lua", code=PORTRAIT_LAYOUT))["values"][0])
            await ed.call("wait", frames=27)
            results["again30"] = ((1080, 2340), (await ed.call("eval_lua", code=PORTRAIT_LAYOUT))["values"][0])
            await ed.call("play", action="restart")
            await ed.call("wait", frames=3)
            results["restart3"] = ((1080, 2340), (await ed.call("eval_lua", code=PORTRAIT_LAYOUT))["values"][0])
            await ed.call("configure_game_view", resolution="1080x2400")
            await ed.call("wait", frames=10)
            results["restart_resized"] = ((1080, 2400), (await ed.call("eval_lua", code=PORTRAIT_LAYOUT))["values"][0])
        finally:
            await ed.call("play", action="stop")

        for front, ((width, height), got) in results.items():
            expected = portrait(width, height)
            # (the game canvas is whole units: it may round down where the UI size has a fraction)
            for what in ("canvas", "ui", "backdrop", "safe"):
                ed.check(abs(got[what][0] - expected[0]) <= 1 and abs(got[what][1] - expected[1]) <= 1,
                         f"{front}: the {what} size is the view's: {results}")
            # a script reads the Play size from its init on, as in the exported game (whose window size is
            # known before any scene loads): never the Scene view's (#997)
            if front in ("main", "hud", "again3", "again30"):
                for tag, ui_w, ui_h, canvas_w, canvas_h in got["seen"]:
                    ed.check(abs(ui_w - expected[0]) <= 1 and abs(ui_h - expected[1]) <= 1 and abs(canvas_h - expected[1]) <= 1,
                             f"{front}: the child scene's script saw the Play size at {tag}: {got['seen']}")
            # the nested panel fills its scaled holder (no insets): its layout is the holder's
            ed.check(abs(got["nested"][0] - got["holder"][0]) <= 1 and abs(got["nested"][1] - got["holder"][1]) <= 1,
                     f"{front}: the nested Safe Area panel fills its holder: {results}")
    finally:
        await ed.call("configure_game_view", resolution="free")
        await ed.call("set_project_settings", values={"graphics.ui_scale": {"mode": "follow_game_canvas"}})


FRESH_LAYOUT = """local s = getScene('FreshHud')
local r = RectTransform(s, s:findEntity('Backdrop'))
local c = s:getCanvasScaler().canvasSize
return {ui = {c.x, c.y}, canvas = {Engine.canvasWidth, Engine.canvasHeight}, backdrop = {r.width, r.height}, seen = sizeLog}
"""


async def test_child_ui_scene_in_a_just_started_editor():
    # #997 as reported: a headless editor just started, its Game view at a portrait resolution and
    # never drawn, and Play started as the first call: the child UI scene and its scripts get the
    # Play size from their init on
    setup = Editor(create=True, keep=True, label="portrait-setup")
    async with setup as ed:
        await ed.call("set_project_settings", values={
            "graphics.canvas_width": 2784, "graphics.canvas_height": 1566, "graphics.scaling_mode": "fit_width",
            "graphics.ui_scale": {"mode": "scale_with_screen_size", "reference": [2784, 1566], "match_mode": "expand"}})
        hud = (await ed.call("create_scene", name="FreshHud", type="UI", path="scenes/FreshHud"))["scene"]["id"]
        await ed.call("create_ui", scene=hud, root={"type": "image", "name": "Backdrop", "color": [1, 0, 0, 1],
                                                    "layout": {"anchor": "stretch"}})
        probe = (await ed.call("create_entity", scene=hud, type="empty", name="SizeProbe"))["entity_id"]
        await ed.call("create_script", kind="lua", name="SizeProbe", content=SIZE_PROBE, scene=hud, entity=probe)
        await ed.call("save_scene", scene=hud)
        main = (await ed.call("create_scene", name="FreshMain", type="3D", path="scenes/FreshMain"))["scene"]["id"]
        camera = (await ed.call("create_entity", scene=main, type="camera", name="Main Camera", position=[0, 2, 8]))["entity_id"]
        await ed.call("set_main_camera", scene=main, entity=camera)
        await ed.call("set_child_scene", scene=main, child=hud, start_active=True)
        await ed.call("save_scene", scene=main)
        project = ed.project
    portrait = {"editor": {"game_view": {"resolution": {"name": "1080x2340", "width": 1080, "height": 2340}}}}
    fresh = Editor(project=project, keep=False, label="portrait-play", settings=portrait)
    try:
        async with fresh as played:
            await played.call("play", action="start", scene="FreshMain")
            try:
                await played.call("wait", frames=3)
                got = (await played.call("eval_lua", code=FRESH_LAYOUT))["values"][0]
            finally:
                await played.call("play", action="stop")
            expected = [2784, 6032]
            for what in ("canvas", "ui", "backdrop"):
                played.check(abs(got[what][0] - expected[0]) <= 1 and abs(got[what][1] - expected[1]) <= 1,
                             f"the {what} size is the Game view's: {got}")
            for tag, ui_w, ui_h, canvas_w, canvas_h in got["seen"]:
                played.check(abs(ui_w - expected[0]) <= 1 and abs(ui_h - expected[1]) <= 1 and abs(canvas_h - expected[1]) <= 1,
                             f"the child scene's script saw the Play size at {tag}: {got['seen']}")
    finally:
        setup.scratch.remove()
