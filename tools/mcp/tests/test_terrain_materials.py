"""T3's agent surface: tiers and material fields through sample_terrain, set_properties and
set_project_settings; the project's defaults; the export of cooked array slices (R39-R46, R51; AC21, AC37-AC39, AC43).
"""

import asyncio
import contextlib
import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

import yaml

import build_cache
import harness
import pngdiff
from harness import Editor, skip
from job_result import wait_job

EDITOR = {"create": True, "name": "Terrain Materials"}
CI = True
# test_players_draw_cooked_layers
PREBUILT_PLAYERS = ["glcore-release"]
# it opens an editor of its own, so the games it builds and runs count
TIMEOUT = 1800

MATERIAL_KEYS = {"quality", "quality_source", "limit_layers_per_pixel", "layers", "blend_maps_read", "fetches", "texture_slots", "detail_array", "features"}


async def make_terrain(ed, name="Hills"):
    scene = (await ed.call("list_scenes"))["scenes"][0]["id"]
    made = await ed.call("create_entity", scene=scene, type="terrain", name=name, select=False)
    # a height map, so the terrain draws and sample_terrain's stats read it
    await ed.call("edit_terrain", scene=scene, entity=made["entity_id"], create="test_patch", map_resolution=65)
    return scene, made["entity_id"]


async def material(ed, scene, entity):
    return (await ed.call("sample_terrain", scene=scene, entity=entity, grid=0))["info"]["material"]


async def test_agent_fields(ed):
    scene, entity = await make_terrain(ed, "Fields")
    info = await material(ed, scene, entity)
    assert MATERIAL_KEYS <= set(info), info
    assert set(info["fetches"]) >= {"flat", "slope", "worst", "by_tier"}
    assert set(info["fetches"]["by_tier"]) == {"high", "medium", "low"}
    assert info["texture_slots"]["limit"] == 16

    # a tier by reflection, and what decided it
    await ed.call("set_properties", scene=scene, entity=entity, values={"terrain": {"quality": "LOW"}})
    info = await material(ed, scene, entity)
    assert info["quality"] == "low" and info["quality_source"] == "component"
    assert info["fetches"]["worst"] <= 6

    # an invalid value is refused atomically: the valid one beside it is not written either
    limited = info["limit_layers_per_pixel"]
    await ed.call("set_properties", scene=scene, entity=entity, values={"terrain": {"quality": "ULTRA", "limitLayersPerPixel": not limited}}, expect_error=True)
    info = await material(ed, scene, entity)
    assert info["quality"] == "low" and info["limit_layers_per_pixel"] == limited
    await ed.call("undo")
    info = await material(ed, scene, entity)
    assert info["quality"] != "low", "undo restores the tier"

    # a point says what it draws
    sampled = await ed.call("sample_terrain", scene=scene, entity=entity, points=[[0, 0]], grid=0)
    point = sampled["samples"][0]
    assert {"hole", "collision_gap", "nav_excluded", "layers_painted", "layers_drawn", "fetches"} <= set(point), point
    assert point["hole"] is False
    assert (await ed.call("sample_terrain", scene=scene, entity=entity, grid=0))["info"]["holes"] is None

    # stats of a rectangle
    stats = await ed.call("sample_terrain", scene=scene, entity=entity, grid=0, stats=["coverage"], region={"min": [-5, -5], "max": [5, 5]})
    assert stats["stats"]["coverage"]["hole_fraction"] == 0

    # a tier per platform through the settings, validated
    await ed.call("set_project_settings", values={"graphics.terrainQuality.android": "low"})
    settings = await ed.call("get_project_settings", keys=["graphics.terrainQuality.android", "graphics.shipped_terrain_tiers"])
    assert "low" in json.dumps(settings)
    await ed.call("set_project_settings", values={"graphics.terrainQuality.android": "ultra"}, expect_error=True)


async def test_project_defaults():
    # the saved project outlives its editor's scratch directory here, outside the repository
    keep = Path(tempfile.mkdtemp(prefix="t3-terrain-defaults-"))
    project_path = keep / "project"
    # a new project from the template: Platform Defaults Equal, one tier on every platform
    async with Editor(create=True, name="Terrain Defaults") as ed:
        # the file as a save writes it: a new project's may still be on its way to the disk
        await ed.call("save_project")
        project_yaml = yaml.safe_load((ed.project / "project.yaml").read_text())
        tiers = project_yaml["graphics"]["terrainQuality"]
        assert tiers == dict.fromkeys(("macos", "ios", "web", "android", "linux", "windows"), "medium"), tiers
        assert project_yaml["graphics"]["compressTerrainLayers"] is True
        assert project_yaml["platformDefaults"] == "equal", project_yaml.get("platformDefaults")
        scene = (await ed.call("list_scenes"))["scenes"][0]["id"]
        made = await ed.call("create_entity", scene=scene, type="terrain", name="New", select=False)
        info = await material(ed, scene, made["entity_id"])
        assert info["limit_layers_per_pixel"] is True, "a new terrain limits its layers (R53)"
        await ed.call("save_project")
        shutil.copytree(ed.project, project_path)

    # an old project has no key: High everywhere, and none is written on a re-save
    text = yaml.safe_load((project_path / "project.yaml").read_text())
    del text["platformDefaults"]
    del text["graphics"]["terrainQuality"]
    del text["graphics"]["compressTerrainLayers"]
    (project_path / "project.yaml").write_text(yaml.safe_dump(text))
    async with Editor(project=project_path) as ed:
        scene = (await ed.call("list_scenes"))["scenes"][0]["id"]
        terrains = await ed.call("sample_terrain", scene=scene, grid=0)
        assert terrains["info"]["material"]["quality_source"] == "project"
        assert terrains["info"]["material"]["quality"] == "high"
        await ed.call("save_project")
        saved = yaml.safe_load((Path(ed.project) / "project.yaml").read_text())
    shutil.rmtree(keep)
    assert "terrainQuality" not in (saved.get("graphics") or {}), "an old project writes no key"
    assert "platformDefaults" not in saved, "nor that of Platform Defaults"


async def test_ui_readout(ed):
    scene, entity = await make_terrain(ed, "Readout")
    await ed.call("select_entities", scene=scene, entities=[entity])
    layout = await ed.call("get_inspector_layout", scene=scene, entities=[entity])
    text = json.dumps(layout)
    for row in ("quality", "limitLayersPerPixel", "offscreenShadows", "macroMode", "resampleEnabled", "heightBlendSharpness", "macroNormal"):
        assert row in text, row
    before = await material(ed, scene, entity)
    flipped = not before["limit_layers_per_pixel"]
    await ed.call("set_properties", scene=scene, entity=entity, values={"terrain": {"limitLayersPerPixel": flipped}})
    after = await material(ed, scene, entity)
    assert after["limit_layers_per_pixel"] is flipped
    await ed.call("undo")
    assert (await material(ed, scene, entity))["limit_layers_per_pixel"] == before["limit_layers_per_pixel"]


async def source_game_json(ed, name):
    out = ed.scratch.root / name
    made = await ed.call("build_project", mode="source", output_dir=str(out), platform="linux", backends=["opengl"], allow_missing_assets=True,
                         overwrite=True, timeout_seconds=900)
    assert made["status"] == "succeeded", str(made)[:2000]
    return json.loads((out / "project" / "content" / "game.json").read_text())


async def test_game_json_ships_the_tiers_of_each_export(ed):
    """R34: a source export's game.json ships the tiers of every platform, from the first export the
    editor makes, and the next export follows a changed tier, not the mask of the one before"""
    await ed.call("save_project", untitled_scene_dir="scenes")
    await ed.call("set_project_settings", values={f"graphics.terrainQuality.{name}": "high" for name in ("windows", "linux", "macos")})
    await ed.call("set_project_settings", values={"graphics.terrainQuality.ios": "high", "graphics.terrainQuality.web": "high",
                                                  "graphics.terrainQuality.android": "low"})
    first = await source_game_json(ed, "tiers-1")
    assert first["terrainShippedTiers"] == 5, first["terrainShippedTiers"]
    await ed.call("set_project_settings", values={"graphics.terrainQuality.android": "medium"})
    second = await source_game_json(ed, "tiers-2")
    assert second["terrainShippedTiers"] == 3, second["terrainShippedTiers"]
    # every tier shipped
    await ed.call("set_project_settings", values={"graphics.terrainQuality.android": "low", "graphics.terrainQuality.web": "medium"})
    third = await source_game_json(ed, "tiers-3")
    assert third["terrainShippedTiers"] == 7, third["terrainShippedTiers"]
    # every platform at High, the Terrain of a closed scene at Low and one a script can spawn at Medium: a game
    # draws a tier it does not ship at another one
    await ed.call("set_project_settings", values={"graphics.terrainQuality.android": "high", "graphics.terrainQuality.web": "high"})
    scene = (await ed.call("create_scene", name="Own", type="3d", path="scenes/Own", in_build=True))["scene"]["id"]
    land = (await ed.call("create_entity", scene=scene, type="terrain", name="Land"))["entity_id"]
    await ed.call("set_properties", scene=scene, entity=land, values={"terrain": {"quality": "MEDIUM"}})
    await ed.call("create_prefab", scene=scene, entity=land, path="prefabs/Land.prefab")
    await ed.call("delete_entities", scene=scene, entities=[land])
    await ed.call("set_standalone_prefab", prefab="prefabs/Land.prefab", standalone=True)
    land = (await ed.call("create_entity", scene=scene, type="terrain", name="Low"))["entity_id"]
    await ed.call("set_properties", scene=scene, entity=land, values={"terrain": {"quality": "LOW"}})
    await ed.call("save_scene", scene=scene)
    await ed.call("create_scene", name="Blank", type="3d", in_build=False)
    await ed.call("close_scene", scene=scene)
    own = await source_game_json(ed, "tiers-4")
    assert own["terrainShippedTiers"] == 7, own["terrainShippedTiers"]


LAYER_COLORS = [(210, 60, 50), (60, 180, 70), (70, 90, 215), (220, 200, 60), (200, 70, 200)]


def layer_map(color: tuple, size: int) -> bytes:
    """A map a block encoder keeps: soft stripes of one hue, no two alike by their offset"""
    rgba = bytearray()
    for y in range(size):
        for x in range(size):
            shade = 0.6 + 0.4 * abs(((x * 4 + y * 2) % (2 * size)) / size - 1.0)
            rgba += bytes([int(c * shade) for c in color] + [255])
    return pngdiff.encode(size, size, bytes(rgba))


async def layered_scene(ed, name, maps, size=64, in_build=True):
    """A saved scene of its own whose terrain shows its first three layers on a third of it each, seen from above. None: a
    layer without a map"""
    folder = ed.project / "assets" / "ground"
    folder.mkdir(parents=True, exist_ok=True)
    for index, layer in enumerate(maps):
        if layer and not (folder / f"{layer}.png").exists():
            (folder / f"{layer}.png").write_bytes(layer_map(LAYER_COLORS[index], size))
            (folder / f"{layer}_n.png").write_bytes(pngdiff.encode(size, size, bytes([128, 128, 255, 255]) * size * size))
    (folder / "thirds.png").write_bytes(pngdiff.encode(48, 48, b"".join(
        bytes([255 if x // 16 == c else 0 for c in range(3)] + [255]) for _ in range(48) for x in range(48))))
    await ed.call("sync_files")
    scene = (await ed.call("create_scene", name=name, type="3d", path=f"assets/{name}.scene", in_build=in_build))["scene"]["id"]
    terrain = (await ed.call("create_entity", scene=scene, type="terrain", name=f"{name} Ground", select=False))["entity_id"]
    await ed.call("set_properties", scene=scene, entity=terrain, values={"terrain": {"terrainSize": 48, "maxHeight": 1}})
    await ed.call("set_terrain_maps", scene=scene, entity=terrain, heightmap={"generate": "middle", "resolution": 33}, blendmap="assets/ground/thirds.png",
                  layers=[{"index": i, "pbr": True, "uv_scale": [4, 4]} |
                          ({"color": f"assets/ground/{layer}.png", "normal": f"assets/ground/{layer}_n.png"} if layer else {})
                          for i, layer in enumerate(maps)])
    await ed.call("create_entity", scene=scene, type="directional_light", name="Sun", rotation={"euler": [-60, 20, 0]}, select=False)
    await ed.call("create_entity", scene=scene, type="camera", name="View", position=[0, 40, 0.1], rotation={"euler": [-90, 0, 0]}, select=False)
    await ed.call("save_scene", scene=scene)
    return scene, terrain


@contextlib.asynccontextmanager
async def settings(ed, **values):
    await ed.call("set_project_settings", values={key.replace("__", "."): value for key, value in values.items()})
    try:
        yield
    finally:
        await ed.call("set_project_settings", values={"player.asset_stripping": "referenced_only", "graphics.compress_terrain_layers": True})


async def close_scenes(ed):
    """every scene of the build is closed, as in an export from the command line"""
    await ed.call("create_scene", name="Nothing", type="3d", in_build=False, close_previous=True, unsaved="discard")


async def shipped_maps(ed, name):
    """A source export: (the slices cooked for every family, the layer maps that ship as files, the job's result)"""
    out = ed.scratch.root / name
    job = await wait_job(ed, await ed.call("build_project", mode="source", output_dir=str(out), platform="linux", backends=["opengl"], overwrite=True))
    ed.check_eq(job["status"], "succeeded", f"{job.get('message')}")
    assets = out / "project" / "assets"
    families = [set(json.loads(index.read_text())["textures"]) for index in assets.glob("je-cooked/*/index.json") if index.parent.name != "models"]
    ed.check(len(families) >= 3, f"every texture family is cooked: {len(families)}")
    slices = [{key for key in family if key.startswith("__terrain_slices/")} for family in families]
    ed.check(all(family == slices[0] for family in slices), f"the same slices for every family: {slices}")
    return slices[0], {file.stem for file in (assets / "ground").glob("*.png")} - {"thirds"}, job["result"]


def notes_of(result):
    return [note for note in result.get("notes", []) if "Compress Terrain Layers" in note]


async def test_every_export_cooks_terrain_layers():
    """R16, AC21: the cooked slices ship and their sources do not, whatever scenes are open and whatever Asset Stripping leaves
    out; a map something else needs, and every map with the setting off, ships as its file. Red before the fix: with a closed
    scene no slice shipped, and with every scene open and Referenced Only neither the slices nor the maps did"""
    async with Editor(create=True, name="Terrain Export", env={"JASPER_TEST_FLAT_NEW_PROJECT": "0"}) as ed:
        await close_scenes(ed)
        await layered_scene(ed, "Meadow", ["grass", "rock", "sand"])
        abc = {"grass", "rock", "sand", "grass_n", "rock_n", "sand_n"}
        for stripping in ("referenced_only", "ship_all"):
            async with settings(ed, player__asset_stripping=stripping):
                slices, files, result = await shipped_maps(ed, f"open-{stripping}")
                ed.check_eq((len(slices), files), (6, set()), f"scene open, {stripping}")
                ed.check_eq(notes_of(result), [], "a compressed terrain needs no note")
        await close_scenes(ed)
        for stripping in ("referenced_only", "ship_all"):
            async with settings(ed, player__asset_stripping=stripping):
                slices, files, _ = await shipped_maps(ed, f"closed-{stripping}")
                ed.check_eq((len(slices), files), (6, set()), f"scene closed, {stripping}")
        async with settings(ed, graphics__compress_terrain_layers=False):
            slices, files, _ = await shipped_maps(ed, "setting-off")
            ed.check_eq((slices, files), (set(), abc), "the setting off")

        # a second scene shares two maps; a prefab's terrain is in no scene and only a script
        # names it; one terrain has five layers, one of them without a map
        await layered_scene(ed, "Hills", ["grass", "rock", "snow"], size=32)
        scene, terrain = await layered_scene(ed, "Workshop", ["ash", "clay", "moss"], in_build=False)
        await ed.call("create_prefab", scene=scene, entity=terrain, path="assets/Island.prefab")
        await layered_scene(ed, "Five", ["grass", "mud", None, "peat", "silt"])
        probe = (await ed.call("create_entity", scene="Five", type="empty", name="Spawner", select=False))["entity_id"]
        await ed.call("create_script", kind="lua", name="Spawner", entity=probe, content="""local Spawner = {}
function Spawner:start() self.island = "Island.prefab" self.swap = Texture("ground/sand.png") end
return Spawner
""")
        await ed.call("save_project")
        await close_scenes(ed)
        slices, files, result = await shipped_maps(ed, "many")
        # the seven of the scenes and the prefab's three, each with its normal map, and a white one for the layers without a map
        ed.check_eq(len(slices), 21, f"{sorted(slices)}")
        ed.check_eq(files, {"sand"}, "the one a script loads")
        ed.check_eq(notes_of(result), [], "every terrain is compressed")

        # a map that cannot be read: its terrain ships as its files, and a note says so
        (ed.project / "assets" / "ground" / "silt.png").write_bytes(b"no image")
        await ed.call("sync_files")
        slices, files, result = await shipped_maps(ed, "unread")
        ed.check_eq(files, {"grass", "grass_n", "mud", "mud_n", "peat", "peat_n", "silt", "silt_n", "sand"}, "the files of that terrain")
        ed.check_eq(len(notes_of(result)), 1, f"{result.get('notes')}")
        ed.check_in("Five Ground in scene Five: ", notes_of(result)[0], "the note names the terrain and why")
        ed.check(not [w for w in result["warnings"] if "Terrain" in w["message"]], f"a note, not a warning: {result['warnings']}")


START = """local Start = {}
function Start:start() SceneManager.loadScene("Meadow") end
return Start
"""


async def test_players_draw_cooked_layers():
    """AC21's picture: a prebuilt player draws the terrain as Play does, within what the compression changes"""
    if os.environ.get("JASPER_SLOW_BUILD", "") in ("", "0"):
        skip("set JASPER_SLOW_BUILD=1 to build and run a real Desktop player (the run builds its prebuilt runtime once)")
    scratch = Path(tempfile.mkdtemp(prefix="terrain-key-"))
    env = {**build_cache.player_env("glcore", "release"), "JASPER_TEST_FLAT_NEW_PROJECT": "0", "JASPER_BUNDLE_SIGNING_KEY": str(scratch / "game.jbkey")}
    async with Editor(create=True, name="Terrain Player", env=env) as ed:
        runtime = await build_cache.player_runtime(ed, "glcore", "release")
        await close_scenes(ed)
        # four layers, the third without a map
        scene, _ = await layered_scene(ed, "Meadow", ["grass", "rock", None, "sand"])
        await ed.call("edit_build_scenes", action="set_start", scene=scene)
        # (small: a software renderer decodes a compressed block again for every texel it reads, a second a frame at 640x360)
        await ed.call("set_project_settings", values={"player.window_width": 320, "player.window_height": 180})
        await ed.call("configure_game_view", resolution="320x180")
        await ed.call("play", action="start", scene=scene, fixed_fps=60)
        play = pngdiff.decode((await ed.call_raw("screenshot", {"view": "game", "device_overlay": False})).images[0][0])
        await ed.call("play", action="stop")
        ed.check(not pngdiff.flat(play), "Play draws the terrain")

        async def player(label):
            out = ed.scratch.root / label
            job = await wait_job(ed, await ed.call("build_project", mode="desktop", output_dir=str(out), method="prebuilt"))
            ed.check_eq((job["status"], job["result"].get("player_id")), ("succeeded", runtime.name), f"{job}")
            raw = await ed.call_raw("run_build", {"after_ready": True, "fixed_fps": 60, "quit_after": 10, "args": ["--log-level", "trace"]})
            ed.check(not raw.is_error and raw.images and not raw.value["crashed"], raw.text[:2000])
            (ed.scratch.root / f"player-{label}.png").write_bytes(raw.images[0][0])
            log = Path(raw.value["log_file"]).read_text(errors="replace")
            ed.check("Texture file not found" not in log, f"{label}: the game finds its maps: {log[-2000:]}")
            got = pngdiff.stats(play, pngdiff.decode(raw.images[0][0]), tolerance=24)
            print(f"[test] {label} against Play: {got}")
            ed.check(got and got["fraction_over"] <= 0.01 and got["mean"] <= 4, f"{label}: the player draws what Play does: {got}")

        async with settings(ed, graphics__compress_terrain_layers=False):
            await player("raw")
        # (Ship All ships the same slices: test_every_export_cooks_terrain_layers)
        await player("open")
        await close_scenes(ed)
        await player("closed")

        # the terrain's scene is only in a bundle, which the build holds
        start = (await ed.call("create_scene", name="Start", type="3d", path="assets/Start.scene", in_build=True))["scene"]["id"]
        probe = (await ed.call("create_entity", scene=start, type="empty", name="Loader", select=False))["entity_id"]
        await ed.call("create_script", kind="lua", name="Start", entity=probe, content=START)
        await ed.call("save_scene", scene=start)
        await ed.call("edit_build_scenes", action="set_start", scene=start)
        await ed.call("edit_bundle", action="create", name="meadow", values={"scenes": ["assets/Meadow.scene"], "include_in_build": True})
        await ed.call("save_project")
        made = await asyncio.to_thread(subprocess.run, harness.editor_command() + ["bundle", "create-key", "--project", str(ed.project)],
                                       capture_output=True, text=True, timeout=600, env=dict(os.environ, **env))
        ed.check_eq(made.returncode, 0, made.stderr[-2000:])
        await close_scenes(ed)
        await player("bundle")
    shutil.rmtree(scratch)
