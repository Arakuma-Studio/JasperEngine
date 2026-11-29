"""S95 REQ-13 (AC-14): Project Settings > Time as an agent sees it. time.fixed_timestep and
time.maximum_delta_time are set before the scripts of Play run; a step a script sets in Play does
not leak into the next Play (Play stop gives the editor the defaults back). A scene's own
fixed_timestep (set_scene_settings, one undo step) is the step while it is the played scene.

The game clocks start with Play (#53): Time.time, Time.frameCount, Engine.gameTime and the other
game clocks are 0 in the scripts' init and count the Play's frames after it, the played scene's
water clock and the fixed-delta shader clock too, so two Plays of the same scene see the same
values, whatever edit time ran before."""

from harness import Editor

CI = True
EDITOR = {"create": True, "name": "Time Settings"}
TIMEOUT = 600


async def step(ed: Editor, edit_mode: bool = False) -> float:
    return (await ed.call("eval_lua", code="return Time.fixedDeltaTime", allow_edit_mode=edit_mode))["values"][0]


async def play(ed: Editor, scene: int) -> None:
    started = await ed.call("play", action="start", scene=scene)
    ed.check_eq(started["state"], "playing", f"start: {started}")
    await ed.call("wait", frames=2)


CLOCK_PROBE = """---@class ClockProbe : ScriptInstance
local ClockProbe = { properties = {} }

local function clocks()
    return {Time.time, Time.frameCount, Engine.gameTime, Engine.frameCount, Time.fixedTime, Time.unscaledTime,
            Time.timeSinceLevelLoad}
end

function ClockProbe:init()
    clockLog = {clocks()}
    RegisterEngineEvent(self, "onUpdate")
end

function ClockProbe:onUpdate()
    if #clockLog < 4 then clockLog[#clockLog + 1] = clocks() end
end

return ClockProbe
"""


async def play_clocks(ed: Editor, scene: int) -> tuple[list, list, float, float]:
    """The probe's clocks in init and its first three updates, then the game time and frames, the
    water and shader clocks once the frames ran (Play's first frame, then three)."""
    started = await ed.call("play", action="start", scene=scene, auto_pause=True, fixed_fps=60, time_scale=1)
    ed.check_eq(started["state"], "playing", f"start: {started}")
    try:
        await ed.call("wait", frames=3)
        log = (await ed.call("eval_lua", code="return clockLog"))["values"][0]
        now = (await ed.call("eval_lua", code="return Engine.gameTime, Engine.frameCount"))["values"]
        sampled = await ed.call("sample_water", points=[[0, 0, 0]])
        return log, now, sampled["water_time"], sampled["shader_time"]
    finally:
        await ed.call("play", action="stop", auto_pause=False, fixed_fps=0, time_scale=1)


async def test_play_starts_the_game_clocks(ed: Editor):
    ed.require_tools("play", "wait", "eval_lua", "sample_water", "create_script")
    made = await ed.call("create_scene", name="ClockCI", type="2D", path="scenes/ClockCI")
    sid = made["scene"]["id"]
    probe = (await ed.call("create_entity", scene=sid, name="Probe"))["entity_id"]
    await ed.call("create_script", kind="lua", name="ClockProbe", content=CLOCK_PROBE, scene=sid, entity=probe)
    await ed.call("save_scene", scene=sid)
    edit = (await ed.call("eval_lua", code="return Engine.gameTime, Engine.frameCount", allow_edit_mode=True))["values"]
    ed.check(edit[1] > 0, f"edit time runs the engine's frames: {edit}")

    first, now, water, shader = await play_clocks(ed, sid)
    ed.check_eq(len(first), 4, f"init and three updates: {first}")
    ed.check_eq(first[0], [0, 0, 0, 0, 0, 0, 0], "every game clock is 0 in init, nothing of edit time in it")
    for frame in (1, 2, 3):
        got = first[frame]
        ed.check_eq((got[1], got[3]), (frame, frame), f"update {frame} is frame {frame}: {got}")
        for value in (got[0], got[2], got[5], got[6]):
            ed.check(abs(value - frame / 60) < 1e-9, f"update {frame} is at {frame}/60 s: {got}")
    ed.check(abs(water - now[0]) < 1e-6, f"the played scene's water clock starts with Play: {water}, game time {now}")
    ed.check(abs(shader - now[1] / 60) < 1e-6, f"the fixed-delta shader clock counts the Play's frames: {shader}, {now}")

    # more edit time, then the same Play again: the same clocks, bit for bit
    await ed.call("eval_lua", code="return 1", allow_edit_mode=True)
    second, now2, water2, shader2 = await play_clocks(ed, sid)
    ed.check_eq((second, now2), (first, now), "a second Play sees the same clocks")
    ed.check_eq((water2, shader2), (water, shader), "and the same water and shader clocks")


async def test_time_settings(ed: Editor):
    ed.require_tools("set_project_settings", "get_project_settings", "set_scene_settings", "get_scene_settings", "play",
                     "eval_lua", "undo")
    made = await ed.call("create_scene", name="TimeCI", type="2D", path="scenes/TimeCI")
    sid = made["scene"]["id"]
    await ed.call("save_scene", scene=sid)

    keys = ["time.fixed_timestep", "time.maximum_delta_time"]
    got = (await ed.call("get_project_settings", keys=keys))["settings"]
    ed.check_eq((round(got["time.fixed_timestep"], 9), got["time.maximum_delta_time"]), (round(1 / 60, 9), 0.25), "defaults")
    await ed.call("set_project_settings", values={"time.fixed_timestep": 0.02, "time.maximum_delta_time": 0.1})
    got = (await ed.call("get_project_settings", keys=keys))["settings"]
    ed.check_eq((got["time.fixed_timestep"], got["time.maximum_delta_time"]), (0.02, 0.1), "set")
    refused = await ed.call_raw("set_project_settings", {"values": {"time.fixed_timestep": 0}})
    ed.check(refused.is_error, f"a zero step is refused: {refused.text}")

    await play(ed, sid)
    try:
        ed.check_eq(round(await step(ed), 6), 0.02, "Play starts at the project's step")
        maximum = (await ed.call("eval_lua", code="return Time.maximumDeltaTime"))["values"][0]
        ed.check_eq(round(maximum, 6), 0.1, "and its frame cap")
        await ed.call("eval_lua", code="Time.fixedDeltaTime = 1 / 120")
        ed.check_eq(round(await step(ed), 6), round(1 / 120, 6), "a script sets it at runtime")
    finally:
        await ed.call("play", action="stop")
    ed.check_eq(round(await step(ed, edit_mode=True), 6), round(1 / 60, 6), "Play stop gives the editor its step back")

    await play(ed, sid)
    try:
        ed.check_eq(round(await step(ed), 6), 0.02, "the script's step did not leak into the next Play")
    finally:
        await ed.call("play", action="stop")

    # the scene's own step while it is the played scene
    await ed.call("set_scene_settings", scene=sid, settings={"fixed_timestep": 0.0025})
    ed.check_eq((await ed.call("get_scene_settings", scene=sid, names=["fixed_timestep"]))["settings"]["fixed_timestep"],
                0.0025, "scene setting")
    bad = await ed.call_raw("set_scene_settings", {"scene": sid, "settings": {"fixed_timestep": -1}})
    ed.check(bad.is_error, f"a negative step is refused: {bad.text}")
    await play(ed, sid)
    try:
        ed.check_eq(round(await step(ed), 6), 0.0025, "the scene's override")
    finally:
        await ed.call("play", action="stop")
    await ed.call("undo")
    ed.check_eq((await ed.call("get_scene_settings", scene=sid, names=["fixed_timestep"]))["settings"]["fixed_timestep"],
                0, "one undo step: back to the project's")
