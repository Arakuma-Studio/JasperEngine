"""edit_terrain, sample_terrain's numbers and the terrain guide (T1 R68-R70, R73, R95; AC54, AC55, AC58, AC66, AC75).

One terrain per test, made with edit_terrain's smallest preset so each call stays a few milliseconds.
"""

import re
import struct
import zlib

import harness
from harness import Editor
from htmlui_pixels import decode_png

EDITOR = {"create": True, "name": "Terrain Ops"}
CI = True

CIRCLE = {"type": "circle", "center": [0, 0], "radius": 8}


async def new_terrain(ed: Editor, name: str):
    sid = (await ed.call("create_scene", name=name, type="3d"))["scene"]["id"]
    terrain = (await ed.call("create_entity", scene=sid, name=name, type="terrain"))["entity_id"]
    await ed.call("edit_terrain", scene=sid, entity=terrain, create="test_patch", map_resolution=65)
    return sid, terrain


async def hashes(ed: Editor, sid, terrain) -> dict:
    return (await ed.call("sample_terrain", scene=sid, entity=terrain, hash=True))["hashes"]


async def test_create_preset(ed: Editor):
    sid, terrain = await new_terrain(ed, "Preset")
    fields = await ed.call("get_entity", scene=sid, entity=terrain, components=["terrain"], properties=["terrainSize", "maxHeight"])
    values = fields["components"]["terrain"]
    ed.check_eq(values["terrainSize"], 64.0, "test_patch is 64 m")
    ed.check_eq(values["maxHeight"], 16.0, "test_patch is 16 m high")
    sampled = await ed.call("sample_terrain", scene=sid, entity=terrain, stats=["height"])
    ed.check_eq(sampled["stats"]["height"]["max"], 0.0, "a new terrain is flat at 0")
    await ed.check_error("edit_terrain", scene=sid, entity=terrain, create="small", contains="already has a height map")


async def test_result_shape(ed: Editor):
    sid, terrain = await new_terrain(ed, "Result")
    out = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "raise", "delta": 4, "shape": CIRCLE}])
    ed.check_eq(out["dry_run"], False)
    ed.check_eq([c["map"] for c in out["changed"]], ["height"])
    change = out["changed"][0]
    ed.check(change["texels"] > 0 and len(change["rect"]) == 4, f"a texel rectangle and count: {change}")
    ed.check(-10 <= change["local"]["min"][0] < -6 and 6 < change["local"]["max"][0] <= 10, f"the circle's box: {change['local']}")
    op = out["ops"][0]
    for key in ("op", "changed_texels", "clipped_low", "clipped_high", "filtered_out", "outside"):
        ed.check(key in op, f"ops[0] has {key}: {op}")
    ed.check_eq(op["changed_texels"], change["texels"])
    ed.check(abs(out["stats"]["max_delta"] - 4.0) < 0.01, f"a 4 m raise: {out['stats']}")
    ed.check("next" in out, "the result says what to call next")


async def test_dry_run_changes_nothing(ed: Editor):
    sid, terrain = await new_terrain(ed, "Dry")
    ops = [{"op": "add_noise", "amplitude": 3, "noise_size": 6, "seed": 11}, {"op": "smooth", "shape": CIRCLE}]
    before = await hashes(ed, sid, terrain)
    async def step_ids():
        return [entry["id"] for entry in (await ed.call("get_undo_history", scene=sid, scope="scene"))["entries"]]
    history = await step_ids()
    dry = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=ops, dry_run=True)
    ed.check_eq(await hashes(ed, sid, terrain), before, "a dry run writes nothing")
    ed.check_eq(await step_ids(), history, "and adds no undo step")
    real = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=ops)
    ed.check_eq(dry["changed"], real["changed"], "the same changed maps")
    ed.check_eq(dry["ops"], real["ops"], "the same per-op numbers")
    ed.check(await hashes(ed, sid, terrain) != before, "the real run wrote")

    # a detail layer without a map: the scatter counts on a blank one and makes none
    await ed.call("set_properties", scene=sid, entity=terrain, values={"terrain": {"foliageLayers": [{"density": 1.0}]}})
    await ed.call("save_scene", scene=sid, path="scenes/Dry.scene")
    async def state():
        values = (await ed.call("get_entity", scene=sid, entity=terrain, components=["terrain"], properties=["foliageLayers"]))["components"]["terrain"]
        scenes = (await ed.call("list_scenes"))["scenes"]
        return values["foliageLayers"], next(s["modified"] for s in scenes if s["id"] == sid), await hashes(ed, sid, terrain)
    before, history = await state(), await step_ids()
    scatter = [{"op": "scatter_by_rules", "target": {"detail_layer": 0}, "density": 1, "seed": 1, "shape": CIRCLE}]
    dry = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=scatter, dry_run=True)
    ed.check_eq(await state(), before, "a dry run's scatter makes no density map")
    ed.check_eq(await step_ids(), history, "and adds no undo step")
    real = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=scatter)
    ed.check(real["changed"], f"the real one paints: {real}")
    ed.check_eq((dry["changed"], dry["ops"]), (real["changed"], real["ops"]), "the same numbers")


async def test_all_or_nothing(ed: Editor):
    sid, terrain = await new_terrain(ed, "Atomic")
    before = await hashes(ed, sid, terrain)
    message = await ed.check_error("edit_terrain", scene=sid, entity=terrain,
                                   ops=[{"op": "raise", "delta": 2}, {"op": "lower", "delta": 1, "shape": {"type": "circle", "radius": 2, "centre": [0, 0]}}])
    ed.check("ops[1].shape.centre" in message, f"the error names the field: {message}")
    ed.check_eq(await hashes(ed, sid, terrain), before, "the first op did not run either")


async def test_unknown_op_and_key_name_the_valid_ones(ed: Editor):
    sid, terrain = await new_terrain(ed, "Names")
    message = await ed.check_error("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "flatten"}])
    ed.check("set_height" in message and "raise" in message, f"the valid ops are listed: {message}")
    message = await ed.check_error("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "raise", "amount": 2}])
    ed.check("ops[0].amount" in message and "jasper://docs/terrain" in message, f"the field and where the fields are: {message}")
    message = await ed.check_error("edit_terrain", scene=sid, entity=terrain,
                                   ops=[{"op": "raise", "delta": 1, "shape": CIRCLE}, {"op": "erase_objects", "shape": CIRCLE}])
    ed.check("call of their own" in message, f"objects and map ops go in separate calls: {message}")


async def test_outside_shape_fails_with_bounds(ed: Editor):
    sid, terrain = await new_terrain(ed, "Outside")
    message = await ed.check_error("edit_terrain", scene=sid, entity=terrain,
                                   ops=[{"op": "raise", "delta": 1, "shape": {"type": "circle", "center": [500, 500], "radius": 4}}])
    ed.check("ops[0]" in message, f"the op is named: {message}")


async def test_one_undo_per_call(ed: Editor):
    sid, terrain = await new_terrain(ed, "Undo")
    before = await hashes(ed, sid, terrain)
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[
        {"op": "raise", "delta": 3, "shape": CIRCLE},
        {"op": "paint_layer", "layer": 1, "shape": CIRCLE},
        {"op": "cut_holes", "shape": {"type": "circle", "center": [0, 0], "radius": 2}}])
    after = await hashes(ed, sid, terrain)
    ed.check(after["height"] != before["height"] and "hole" in after and "blend:0" in after, f"three maps changed: {after}")
    await ed.call("undo", scene=sid)
    ed.check_eq(await hashes(ed, sid, terrain), before, "one undo takes the whole call back, made maps included")
    await ed.call("redo", scene=sid)
    ed.check_eq(await hashes(ed, sid, terrain), after, "and redo gives it again")


async def test_an_edit_of_a_duplicate_names_its_own_maps(ed: Editor):
    """A duplicate's maps are the original's files: an edit moves those it writes to files of the duplicate's, and says so"""
    await ed.call("tool_groups", enable=["splines"])
    sid, land = await new_terrain(ed, "Shared")
    await ed.call("edit_terrain", scene=sid, entity=land, ops=[
        {"op": "raise", "delta": 3, "shape": CIRCLE}, {"op": "paint_layer", "layer": 1, "shape": CIRCLE}])
    await ed.call("save_scene", scene=sid, path="scenes/Shared.scene")
    original = await hashes(ed, sid, land)

    async def copy() -> int:
        made = (await ed.call("duplicate_entities", scene=sid, entities=[land]))["created"][0]
        return made.get("entity_id", made.get("id")) if isinstance(made, dict) else made

    async def files() -> dict:
        await ed.call("save_scene", scene=sid)
        return {path: path.read_bytes() for path in ed.project.rglob("terrain_edit_*.png")}

    async def check(out: dict, maps: set, what: str):
        moved = {item["map"]: item for item in out.get("own_maps", [])}
        ed.check_eq(set(moved), maps, f"{what} names the maps it moved: {out.get('own_maps')}")
        for item in moved.values():
            ed.check(item["file"] != item["was"] and item["file"] in out["next"] and item["was"] in out["next"], f"{what}: next says it: {out['next']}")
            ed.check(any(path.as_posix().endswith(item["file"]) for path in await files()), f"{what}: {item['file']} is there")
        ed.check_eq(await hashes(ed, sid, land), original, f"{what} leaves the original as it was")

    before = await files()
    target = await copy()
    ops = [{"op": "raise", "delta": 2, "shape": CIRCLE}, {"op": "paint_layer", "layer": 2, "shape": CIRCLE}]
    await check(await ed.call("edit_terrain", scene=sid, entity=target, ops=ops), {"height", "blend:0"}, "edit_terrain")
    again = await ed.call("edit_terrain", scene=sid, entity=target, ops=ops)
    ed.check("own_maps" not in again, f"its own maps are written in place: {again.get('own_maps')}")
    await check(await ed.call("generate_terrain", scene=sid, entity=await copy(), preset="rolling_hills", seed=3, apply_to=["height"]),
                {"height"}, "generate_terrain")
    road = (await ed.call("edit_spline", scene=sid, create={"name": "Road"}, stroke={"points": [[-20, 6, 0], [20, 6, 0]], "tolerance": 0.25}))["entity"]["id"]
    # all the copies lie at one place: the bake goes to the named one, and never to another in its stead
    named = await copy()
    built = await ed.call("build_spline", scene=sid, entity=road, terrain={"terrain": named}, apply_terrain=True)
    await check(built, {"height"}, "build_spline")
    ed.check(f"_{named}_height" in built["own_maps"][0]["file"], f"the named terrain's: {built['own_maps']}")
    baked = await hashes(ed, sid, named)
    await ed.call("build_spline", scene=sid, entity=road, preset="path", apply_terrain=True)
    ed.check((await hashes(ed, sid, named))["height"] != baked["height"], "a preset keeps the spline's terrain")
    ed.check_eq(await hashes(ed, sid, land), original, "and bakes into no other")
    for wrong in (road, 999999):
        message = await ed.check_error("build_spline", scene=sid, entity=road, terrain={"terrain": wrong}, apply_terrain=True)
        ed.check("terrain.terrain" in message, f"the key is named: {message}")
    for automatic in (0, None):
        await ed.call("build_spline", scene=sid, entity=road, terrain={"terrain": named})
        baked = await hashes(ed, sid, named)
        await ed.call("build_spline", scene=sid, entity=road, terrain={"terrain": automatic}, apply_terrain=True)
        ed.check((await hashes(ed, sid, land))["height"] != original["height"], f"{automatic}: the first terrain under the spline again")
        ed.check_eq(await hashes(ed, sid, named), baked, f"{automatic}: and not the one named before")
        await ed.call("undo", scene=sid)
        ed.check_eq(await hashes(ed, sid, land), original, f"{automatic}: undone")
    after = await files()
    ed.check_eq({path: after.get(path) for path in before}, before, "the original's files, byte for byte")


async def test_an_edit_on_an_assigned_blend_image_keeps_its_layers(ed: Editor):
    """A blend image loads in a format only the GPU reads: an op took it for no map, and painted on a blank one"""
    size = 64
    source = [bytes(c for x in range(size) for c in (x * 3, 200 - y * 2, (x * y) % 50, 255)) for y in range(size)]

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(b"".join(b"\0" + row for row in source))) + chunk(b"IEND", b""))
    edits = {
        "op": ("edit_terrain", {"ops": [{"op": "paint_layer", "layer": 2, "strength": 1, "shape": CIRCLE}]}),
        "brush": ("sculpt_terrain", {"space": "local", "strokes": [
            {"mode": "paint_layer", "layer": 2, "size": 8, "strength": 1, "seconds_per_point": 1, "points": [[0, 0]] * 4}]}),
    }
    await ed.call("sync_files")   # the first call makes the project
    (ed.project / "assets").mkdir(exist_ok=True)
    read = []
    for form in ("gpu_only", "rgba8"):
        for name, (tool, args) in edits.items():
            what = f"{name}, {form}"
            path = f"assets/weights_{name}_{form}.png"
            image = ed.project / path
            image.write_bytes(png)
            await ed.call("sync_files")
            if form == "rgba8":
                await ed.call("set_texture_import_settings", paths=[path], platform="desktop", settings={"format": "RGBA8"})
            sid, terrain = await new_terrain(ed, f"Weights {what}")
            await ed.call("set_terrain_maps", scene=sid, entity=terrain, blendmap={"path": path})
            report = await ed.call("reimport_textures", paths=[path], platforms=["desktop"])
            cooked = report["textures"][0]["platforms"]["desktop"]["format"]
            ed.check((cooked.upper() == "RGBA8") == (form == "rgba8"), f"{what}: the image loads as {cooked}")
            read.append((await hashes(ed, sid, terrain)).get("blend:0"))
            ed.check(read[-1] and read[-1] == read[0], f"{what}: sample_terrain reads the image's weights: {read}")
            out = await ed.call(tool, scene=sid, entity=terrain, **args)
            ed.check_eq(out.get("created_maps", []), [], f"{what}: the terrain has a blend map")
            ed.check_eq([(item["map"], item["was"]) for item in out.get("own_maps", [])], [("blend:0", path)], what)
            ed.check("files it had are unchanged" in out["next"], f"{what}: next says so: {out['next']}")
            await ed.call("save_scene", scene=sid, path=f"scenes/Weights_{name}_{form}.scene")
            ed.check(image.read_bytes() == png, f"{what}: the image is as it was")
            own = next(p for p in ed.project.rglob("*.png") if p.as_posix().endswith(out["own_maps"][0]["file"]))
            width, height, channels, rows = decode_png(own.read_bytes())
            ed.check_eq((width, height, channels), (size, size, 4), what)
            # a texel is a metre, the circle's radius 8 m: every weight past it is the image's
            middle = (size - 1) / 2
            outside = [(x, y) for y in range(size) for x in range(size) if (x - middle) ** 2 + (y - middle) ** 2 > 10 ** 2]
            lost = [(x, y, list(rows[y][x * 4:x * 4 + 4])) for x, y in outside if bytes(rows[y][x * 4:x * 4 + 4]) != source[y][x * 4:x * 4 + 4]]
            ed.check(not lost, f"{what}: {len(lost)} of {len(outside)} weights outside the circle changed: {lost[:4]}")
            painted = list(rows[size // 2][size // 2 * 4:size // 2 * 4 + 4])
            ed.check(painted[2] > 200, f"{what}: layer 2 is painted inside it: {painted}")


async def test_a_map_that_cannot_be_read_is_not_replaced(ed: Editor):
    """A map whose file could not be read was taken for none: create and a dry run's scatter put a blank one in its place"""
    sid, terrain = await new_terrain(ed, "Unread")
    await ed.call("save_scene", scene=sid, path="scenes/Unread.scene")
    (ed.project / "assets").mkdir(exist_ok=True)
    for name in ("heights", "grass"):
        (ed.project / f"assets/unread_{name}.png").write_bytes(b"not an image")
    await ed.call("sync_files")
    await ed.call("set_properties", scene=sid, entity=terrain, values={"terrain": {"foliageLayers": [{"density": 1.0}]}})
    await ed.call("set_properties", scene=sid, entity=terrain, values={"terrain": {
        "heightMap": "assets/unread_heights.png", "foliageLayers[0].densityMap": "assets/unread_grass.png"}})
    fields = ["heightMap", "foliageLayers", "terrainSize"]
    scatter = [{"op": "scatter_by_rules", "target": {"detail_layer": 0}, "density": 1, "seed": 1, "shape": CIRCLE}]
    await ed.call("sample_terrain", scene=sid, entity=terrain, issues=True)   # reads the height map
    # the second time the layer's load has failed too
    for turn in (1, 2):
        for name, args in (("heights", {"create": "small"}), ("grass", {"ops": scatter, "dry_run": True}), ("grass", {"ops": scatter})):
            await ed.check_error("edit_terrain", scene=sid, entity=terrain, contains=f"unread_{name}.png could not be read", **args)
            values = (await ed.call("get_entity", scene=sid, entity=terrain, components=["terrain"], properties=fields))["components"]["terrain"]
            ed.check("unread_heights.png" in str(values["heightMap"]) and "unread_grass.png" in str(values["foliageLayers"]),
                     f"turn {turn}, {args}: the terrain keeps its maps: {values['heightMap']}, {values['foliageLayers']}")
            ed.check_eq(values["terrainSize"], 64.0, f"turn {turn}, {args}")


async def test_next_names_the_fix(ed: Editor):
    sid, terrain = await new_terrain(ed, "Clipped")
    out = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "set_height", "height": 40}])
    ed.check(any(w["code"] == "clipped_high" for w in out["warnings"]), f"40 m on a 16 m terrain clips: {out['warnings']}")
    ed.check("maxHeight" in out["next"], f"next names the fix: {out['next']}")


async def test_sample_stats_and_issues(ed: Editor):
    sid, terrain = await new_terrain(ed, "Stats")
    # the left half at 4 m, the right half at 12 m
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[
        {"op": "set_height", "height": 4},
        {"op": "set_height", "height": 12, "shape": {"type": "rect", "min": [0, -32], "max": [32, 32]}, "strength": 1}])
    stats = (await ed.call("sample_terrain", scene=sid, entity=terrain, stats=["height", "slope", "layers"]))["stats"]
    height = stats["height"]
    ed.check(abs(height["min"] - 4.0) < 0.01 and abs(height["max"] - 12.0) < 0.01, f"the two levels: {height}")
    ed.check(abs(height["p05"] - 4.0) < 0.01 and abs(height["p95"] - 12.0) < 0.01, f"percentiles: {height}")
    shares = stats["slope"]["shares"]
    ed.check(abs(sum(shares) - 1.0) < 1e-6, f"the slope histogram sums to 1: {shares}")
    ed.check(shares[0] > 0.9, f"most of it is flat: {shares}")
    region = (await ed.call("sample_terrain", scene=sid, entity=terrain, stats=["height"], region={"min": [-30, -30], "max": [-2, 30]}))["stats"]
    ed.check(abs(region["height"]["max"] - 4.0) < 0.01, f"the region sees the left half only: {region['height']}")
    issues = (await ed.call("sample_terrain", scene=sid, entity=terrain, issues=True))["issues"]
    ed.check(isinstance(issues, list), f"issues is a list: {issues}")
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "set_height", "height": 30}])
    issues = (await ed.call("sample_terrain", scene=sid, entity=terrain, issues=True))["issues"]
    ed.check(any(i["code"] == "height_clipped_high" and i.get("fix") for i in issues), f"a clipped map is an issue with a fix: {issues}")


async def test_hash_tracks_content(ed: Editor):
    sid, terrain = await new_terrain(ed, "Hash")
    first = await hashes(ed, sid, terrain)
    ed.check_eq(await hashes(ed, sid, terrain), first, "a read does not change it")
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "raise", "delta": 1, "shape": CIRCLE}])
    raised = await hashes(ed, sid, terrain)
    ed.check(raised["height"] != first["height"], "an edit does")
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "lower", "delta": 1, "shape": CIRCLE}])
    ed.check_eq((await hashes(ed, sid, terrain))["height"], first["height"], "the same bytes give the same hash")


async def test_pain_points(ed: Editor):
    sid, terrain = await new_terrain(ed, "Pain")
    # An out-of-bounds query on the flat patch must return a finite height.
    sample = (await ed.call("sample_terrain", scene=sid, entity=terrain, points=[[1000, 1000]]))["samples"][0]
    ed.check_eq(sample["height"], 0.0, f"the flat patch stays at zero outside its bounds: {sample}")
    # a paint stroke leaves the height map's bytes alone
    before = (await hashes(ed, sid, terrain))["height"]
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "paint_layer", "layer": 1, "shape": CIRCLE}])
    ed.check_eq((await hashes(ed, sid, terrain))["height"], before, "painting does not touch the height map")


async def test_guide_is_served(ed: Editor):
    ed.check("jasper://docs/terrain" in ed.tool("edit_terrain").description, "the description points to the guide")
    got = await ed.session.read_resource("jasper://docs/terrain")
    guide = "".join(getattr(c, "text", "") or "" for c in got.contents)
    # a guide past the split size serves its intro and an index of sections to read one by one
    for uri in re.findall(r"`(jasper://docs/terrain/[^`]+)`", guide):
        part = await ed.session.read_resource(uri)
        guide += "".join(getattr(c, "text", "") or "" for c in part.contents)
    ed.check("import_heightmap" in guide and "paint_by_rules" in guide, f"the guide has the ops: {guide[:400]}")


async def test_refused_while_playing(ed: Editor):
    sid, terrain = await new_terrain(ed, "Playing")
    path = "scenes/Playing.scene"
    await ed.call("save_scene", scene=sid, path=path)
    await ed.call("play", action="start", scene=sid, auto_pause=True)
    try:
        await ed.check_error("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "raise", "delta": 1}], contains="Stop Play")
    finally:
        await ed.call("play", action="stop")


async def test_navmesh_goes_stale(ed: Editor):
    """AC67 (R80): an edit leaves the NavMesh as baked; sample_terrain says so until the next bake."""
    sid, terrain = await new_terrain(ed, "Nav")
    await ed.call("add_component", scene=sid, entity=terrain, component="navmeshsurface")
    await ed.call("bake_navigation", scene=sid, mode="full")
    issues = (await ed.call("sample_terrain", scene=sid, entity=terrain, issues=True))["issues"]
    ed.check(not any(i["code"] == "navmesh_stale" for i in issues), f"fresh after the bake: {issues}")
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "raise", "delta": 4, "shape": CIRCLE}])
    issues = (await ed.call("sample_terrain", scene=sid, entity=terrain, issues=True))["issues"]
    ed.check(any(i["code"] == "navmesh_stale" for i in issues), f"the edit made it stale: {issues}")
    await ed.call("bake_navigation", scene=sid, mode="dirty")
    issues = (await ed.call("sample_terrain", scene=sid, entity=terrain, issues=True))["issues"]
    ed.check(not any(i["code"] == "navmesh_stale" for i in issues), f"a bake clears it: {issues}")


async def big_terrain(ed: Editor, name: str):
    sid = (await ed.call("create_scene", name=name, type="3d"))["scene"]["id"]
    terrain = (await ed.call("create_entity", scene=sid, name=name, type="terrain"))["entity_id"]
    # 2049 squared is past the 4 M texels of R69
    await ed.call("edit_terrain", scene=sid, entity=terrain, create="test_patch", map_resolution=2049)
    return sid, terrain


async def wait_job(ed: Editor, job_id: str) -> dict:
    # polled from outside with no frame asked for: the result must reach an idle editor (a hand-back
    # through jobs::postToMain waits for a frame that draws a scene, which an idle editor never has)
    for _ in range(600):
        job = await ed.call("get_job", job_id=job_id)
        if job["status"] != "running":
            return job
    raise AssertionError(f"job {job_id} did not finish in 600 editor turns: {job}")


async def test_large_edit_is_a_job(ed: Editor):
    """AC54 (R69): past 4 M texels the edit runs as a job on a copy and lands as one undo step."""
    sid, terrain = await big_terrain(ed, "Big")
    before = await hashes(ed, sid, terrain)
    # Both calls run in the same editor turn, before the worker can commit.
    batch = await ed.batch([
        ("edit_terrain", {"scene": sid, "entity": terrain, "ops": [{"op": "raise", "delta": 2}], "wait": False}),
        ("edit_terrain", {"scene": sid, "entity": terrain, "ops": [{"op": "raise", "delta": 1}]}),
    ])
    first, conflict = batch["results"]
    started = first["structured"]
    ed.check(first["ok"] and "job_id" in started and started["status"] == "running", f"a job: {first}")
    ed.check(not conflict["ok"] and "get_job" in conflict["text"], f"the terrain is busy: {conflict}")
    job = await wait_job(ed, started["job_id"])
    ed.check_eq(job["status"], "succeeded", f"the job: {job}")
    ed.check(job["result"]["changed"][0]["texels"] > 4_000_000, f"the whole map changed: {job['result']['changed']}")
    after = await hashes(ed, sid, terrain)
    ed.check(after["height"] != before["height"], "the job's edit reached the map")
    await ed.call("undo", scene=sid)
    ed.check_eq((await hashes(ed, sid, terrain))["height"], before["height"], "one undo takes it back")


async def test_reopened_maps_stay_as_their_files(ed: Editor):
    """Import settings (Max Size, one 8-bit format) are for the cook: in a project opened again, a stroke and
    its undo write a map back as it was. It came back at Max Size, with its heights rounded to 8 bits."""
    sid = (await ed.call("create_scene", name="Reopened", type="3d", path="scenes/Reopened"))["scene"]["id"]
    terrain = (await ed.call("create_entity", scene=sid, name="Land", type="terrain"))["entity_id"]
    await ed.call("edit_terrain", scene=sid, entity=terrain, create="test_patch", map_resolution=65)
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "add_noise", "amplitude": 3, "noise_size": 6, "seed": 11}])
    paint = {"mode": "paint_layer", "layer": 1, "size": 20, "strength": 0.6, "points": [[5, 5]]}
    await ed.call("sculpt_terrain", scene=sid, entity=terrain, space="local", map_resolution=65, strokes=[paint])
    await ed.call("save_scene", scene=sid)
    maps = [p.relative_to(ed.project) for p in ed.project.rglob(f"terrain_edit_{sid}_{terrain}_*.png") if ".jasperengine" not in p.parts]
    ed.check_eq(sorted(p.name.split("_")[4] for p in maps), ["blend", "height"], f"the terrain's files: {maps}")
    await ed.call("set_texture_import_settings", paths=[p.as_posix() for p in maps], settings={"max_size": 32})
    before = await hashes(ed, sid, terrain)
    files = {p: (ed.project / p).read_bytes() for p in maps}

    async with Editor(project=ed.project, label="maps-reopened") as again:
        await again.call("open_scene", scene=sid)
        for _ in range(600):
            if not (await again.call_raw("sample_terrain", {"scene": sid, "entity": terrain, "hash": True})).is_error:
                break
        again.check_eq(await hashes(again, sid, terrain), before, "the maps load as their files hold them")
        for stroke in ({"mode": "raise", "size": 6, "strength": 1, "points": [[0, 0]]}, dict(paint, points=[[-9, -9]])):
            await again.call("sculpt_terrain", scene=sid, entity=terrain, space="local", strokes=[stroke])
        await again.call("save_scene", scene=sid)
        for path, content in files.items():
            stroked = (again.project / path).read_bytes()
            again.check(stroked != content, f"the stroke reached {path}")
            # the PNG's size, bits and colour type
            again.check_eq(stroked[16:26], content[16:26], f"{path} keeps its size and depth")
        for _ in range(2):
            await again.call("undo", scene=sid)
        await again.call("save_scene", scene=sid)
        for path, content in files.items():
            again.check((again.project / path).read_bytes() == content, f"undo gives {path} back bit for bit")


async def pegs(ed: Editor, sid) -> int:
    return len(harness.find_key(await ed.call("find_entities", scene=sid, name="peg*"), "entities") or [])


async def test_place_and_erase_objects(ed: Editor):
    """R21: place_objects plans against what is there and lands as one undo step; erase_objects takes what is inside."""
    sid, terrain = await new_terrain(ed, "Props")
    model = ed.project / "assets" / "peg.obj"
    model.parent.mkdir(parents=True, exist_ok=True)
    model.write_text("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
    region = {"type": "circle", "center": [0, 0], "radius": 6}
    place = {"op": "place_objects", "asset": "assets/peg.obj", "shape": region, "count": 12, "spacing": 2, "seed": 3}
    dry = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[place], dry_run=True)
    ed.check_eq(await pegs(ed, sid), 0, "a dry run places nothing")
    placed = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[place])
    ed.check(0 < placed["placed"] <= 12, f"the plan placed some: {placed['placed']}")
    ed.check_eq(placed["placed"], dry["placed"], "the dry run planned the same")
    ed.check_eq(await pegs(ed, sid), placed["placed"], "one GameObject per planned object")
    again = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[dict(place, spacing=40)])
    ed.check_eq(again["placed"], 0, "spacing counts the objects already there, and nothing placed is no step")
    await ed.call("undo", scene=sid)
    ed.check_eq(await pegs(ed, sid), 0, "one undo takes the whole placement away")
    await ed.call("redo", scene=sid)
    erased = await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "erase_objects", "shape": region}])
    ed.check_eq(erased["erased"], placed["placed"], "erase_objects takes every object inside")
    ed.check_eq(await pegs(ed, sid), 0, "none left")


async def test_instanced_objects_are_trees(ed: Editor):
    """R21 with T5: instanced place_objects plans into the Terrain's tree store; erase_objects takes those trees."""
    (ed.project / "assets").mkdir(exist_ok=True)
    (ed.project / "assets" / "tree.obj").write_text("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n")
    sid = (await ed.call("create_scene", name="Grove", type="3d", path="scenes/Grove"))["scene"]["id"]
    terrain = (await ed.call("create_entity", scene=sid, name="Grove", type="terrain"))["entity_id"]
    await ed.call("edit_terrain", scene=sid, entity=terrain, create="test_patch", map_resolution=65)
    region = {"type": "circle", "center": [0, 0], "radius": 6}
    place = {"op": "place_objects", "asset": "assets/tree.obj", "instanced": True, "shape": region, "count": 10, "spacing": 2, "seed": 5}
    message = await ed.check_error("edit_terrain", scene=sid, entity=terrain, ops=[place])
    ed.check("treePrototypes" in message, f"a model the Terrain has no prototype for names the fix: {message}")
    await ed.call("set_properties", scene=sid, entity=terrain, values={"terrain": {"treePrototypes": [{"id": 1, "meshPath": "assets/tree.obj"}]}})

    async def trees() -> int:
        got = await ed.call("sample_terrain", scene=sid, entity=terrain, foliage=True, grid=0)
        return sum(item["count"] for item in got["foliage"]["trees"])

    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[place])
    planted = await trees()
    ed.check(0 < planted <= 10, f"the plan planted trees: {planted}")
    await ed.call("edit_terrain", scene=sid, entity=terrain, ops=[{"op": "erase_objects", "instanced": True, "shape": region}])
    ed.check_eq(await trees(), 0, "erase_objects takes the trees inside")
    await ed.call("undo", scene=sid)
    ed.check_eq(await trees(), planted, "one undo brings them back")
