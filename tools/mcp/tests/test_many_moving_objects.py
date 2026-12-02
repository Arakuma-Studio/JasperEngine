"""#104: 10,000 GameObjects moved every frame from Lua, the issue's scene, as a benchmark.

A 100 x 100 grid of cylinders ("coins") made from a prefab at Play start, seen whole by the camera,
a directional light with shadows or without. Modes:
- object: each coin's own script, onUpdate calls setRotation and assigns position (the issue's coin);
- bulk: one script moves every coin with Scene:setPositions / setRotations (docs/specs/lua-bulk-transforms.md);
- static: nothing moves.
Each configuration plays at a fixed step, captures 60 frames and prints the median frame's busiest CPU
scopes and the render counters. The numbers are a benchmark ([bench] lines; budgets through
harness.over_budget): the checks only hold what every renderer must give (the coins exist and move).
"""

from __future__ import annotations

import os

from harness import Editor

EDITOR = {"create": True}
CI_EXCLUDED = "a benchmark of 10,000 GameObjects in six configurations (about 30 minutes): run by hand on a quiet machine"
TIMEOUT = 3600

COUNT = int(os.environ.get("JASPER_BENCH_OBJECTS", "10000"))
FRAMES = int(os.environ.get("JASPER_BENCH_FRAMES", "60"))
S: dict = {}

COIN = """
local Coin = {}

function Coin:init()
    self.go = GameObject(self.scene, self.entity)
    local p = self.go.position
    self.x, self.z = p.x, p.z
    self.phase = (p.x + p.z) * 0.1
    RegisterEngineEvent(self, "onUpdate")
end

function Coin:onUpdate()
    local t = Time.time
    self.go:setRotation(0, t * 90, 0)
    self.go.position = Vector3(self.x, math.sin(t * 2 + self.phase) * 0.5, self.z)
end

return Coin
"""

SPAWNER = """
local Spawner = {
    properties = {
        { name = "mode", type = "string", default = "object" },
        { name = "count", type = "int", default = 10000 },
        -- prefab properties: a prefab a script names is in the build (a path string is not loaded)
        { name = "coin", type = "prefab" },
        { name = "plain", type = "prefab" },
    }
}

function Spawner:init()
    self.side = math.ceil(math.sqrt(self.count))
    self.prefab = self.mode == "object" and self.coin or self.plain
    self.ids, self.pos, self.rot, self.phase = {}, {}, {}, {}
    _G.BenchSpawned = 0
    RegisterEngineEvent(self, "onUpdate")
end

-- 1,000 a frame: 10,000 instantiations in init would run past the hang watchdog
function Spawner:spawn()
    local side = self.side
    local from = #self.ids
    for i = from, math.min(from + 999, self.count - 1) do
        local x = (i % side) * 1.5 - side * 0.75
        local z = math.floor(i / side) * 1.5 - side * 0.75
        local go = GameObject.instantiate(self.prefab, Vector3(x, 0, z), Quaternion.IDENTITY)
        local k = 3 * i
        self.ids[i + 1] = go.entity
        self.pos[k + 1], self.pos[k + 2], self.pos[k + 3] = x, 0, z
        self.rot[k + 1], self.rot[k + 2], self.rot[k + 3] = 0, 0, 0
        self.phase[i + 1] = (x + z) * 0.1
    end
    _G.BenchSpawned = #self.ids
    if _G.BenchSpawned == self.count then
        _G.BenchFirst = GameObject(self.scene, self.ids[1])
    end
end

function Spawner:onUpdate()
    if #self.ids < self.count then
        self:spawn()
        return
    end
    if self.mode ~= "bulk" then return end
    local t = Time.time
    local pos, rot, phase = self.pos, self.rot, self.phase
    local turn = t * 90
    for i = 1, #self.ids do
        local k = 3 * i
        pos[k - 1] = math.sin(t * 2 + phase[i]) * 0.5
        rot[k - 1] = turn
    end
    self.scene:setPositions(self.ids, pos)
    self.scene:setRotations(self.ids, rot)
end

return Spawner
"""


async def bench_scene(ed: Editor) -> int:
    if "scene" in S:
        return S["scene"]
    scene = (await ed.call("create_scene", name="ManyMoving", type="3D", path="scenes/ManyMoving", overwrite=True))["scene"]["id"]
    await ed.call("create_script", kind="lua", name="Coin", content=COIN)
    await ed.call("create_script", kind="lua", name="Spawner", content=SPAWNER)
    for name, script in (("Coin", "Coin.lua"), ("CoinPlain", None)):
        made = await ed.call("create_entity", scene=scene, type="cylinder", name=name, position=[0, 0, 0],
                             scale=[0.5, 0.1, 0.5], select=False)
        entity = made["entity_id"]
        if script:
            await ed.call("attach_script", scene=scene, entity=entity, path=script)
        await ed.call("create_prefab", scene=scene, entity=entity, path=f"prefabs/{name}.prefab")
        await ed.call("delete_entities", scene=scene, entities=[entity])
    spawner = (await ed.call("create_entity", scene=scene, type="empty", name="Spawner", select=False))["entity_id"]
    await ed.call("attach_script", scene=scene, entity=spawner, path="Spawner.lua")
    light = (await ed.call("find_entities", scene=scene, component="Light"))["entities"]
    if not light:
        light = [{"id": (await ed.call("create_entity", scene=scene, type="directional_light", name="Directional Light",
                                         rotation={"euler": [50, 30, 0]}, select=False))["entity_id"]}]
    side = (COUNT ** 0.5) * 1.5
    await ed.call("create_entity", scene=scene, type="camera", name="BenchCamera", position=[0, side * 0.9, side * 0.9],
                  rotation={"euler": [-45, 0, 0]}, select=False)
    await ed.call("set_main_camera", scene=scene, entity="BenchCamera")
    S.update(scene=scene, spawner=spawner, light=light[0]["id"])
    await ed.call("save_scene", scene=scene)
    return scene


async def measure(ed: Editor, mode: str, shadows: bool) -> dict:
    scene = await bench_scene(ed)
    await ed.call("set_script_properties", scene=scene, entity=S["spawner"], script="Spawner",
                  values={"mode": mode, "count": COUNT, "coin": "prefabs/Coin.prefab", "plain": "prefabs/CoinPlain.prefab"})
    await ed.call("set_properties", scene=scene, entity=S["light"], values={"Light": {"shadows": shadows}})
    await ed.call("save_scene", scene=scene)
    try:
        await ed.call("play", action="start", scene=scene, fixed_fps=30, auto_pause=False, timeout=900)
        spawned = None
        for _ in range(200):
            spawned = ((await ed.call("eval_lua", code="return _G.BenchSpawned", timeout=600)).get("values") or [None])[0]
            if spawned == COUNT:
                break
            await ed.call("wait", frames=1, timeout=600)
        ed.check_eq(spawned, COUNT, f"{mode}: the spawner made every coin")
        await ed.call("wait", frames=20, timeout=600)
        first = (await ed.call("eval_lua", code="return _G.BenchFirst:getWorldPosition().y"))["values"][0]
        await ed.call("wait", frames=5, timeout=600)
        second = (await ed.call("eval_lua", code="return _G.BenchFirst:getWorldPosition().y"))["values"][0]
        moved = first != second
        ed.check(moved == (mode != "static"), f"{mode}: the coins {'move' if mode != 'static' else 'stand still'} ({first} -> {second})")
        stats = await ed.call("get_render_stats", view="game", samples=10)
        capture = await ed.call("capture_profile", frames=FRAMES, gpu=False, timeout=1800)
        flat = await ed.call("get_cpu_profile", capture_id=capture["capture_id"], view="flat", frame="median", max_rows=40)
        times = await ed.call("get_frame_times", window=FRAMES)
    finally:
        await ed.call("play", action="stop", timeout=600)
    label = f"{mode}, shadows {'on' if shadows else 'off'}"
    summary = {k: v for k, v in times.items() if k not in ("frames", "monitors", "spikes")}
    print(f"     [bench] {COUNT} coins, {label}: frame times {summary}")
    print(f"     [bench] {COUNT} coins, {label}: render stats draws {stats.get('draw_calls')}, "
          f"{ {k: v for k, v in stats.items() if 'instanc' in k or k in ('cpu_ms', 'fps', 'triangles')} }")
    for row in flat.get("rows", []):
        print(f"     [bench]   {label}: {row['name']}: total {row['total_ms']} ms, self {row['self_ms']} ms, calls {row['calls']}")
    return {"flat": flat, "times": times, "stats": stats}


async def test_object_scripts_shadows(ed: Editor):
    await measure(ed, "object", True)


async def test_object_scripts_no_shadows(ed: Editor):
    await measure(ed, "object", False)


async def test_bulk_shadows(ed: Editor):
    await measure(ed, "bulk", True)


async def test_bulk_no_shadows(ed: Editor):
    await measure(ed, "bulk", False)


async def test_static_shadows(ed: Editor):
    await measure(ed, "static", True)


async def test_static_no_shadows(ed: Editor):
    await measure(ed, "static", False)
