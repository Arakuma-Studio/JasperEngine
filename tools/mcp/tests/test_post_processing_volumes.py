"""Post-processing Volumes through MCP (docs/specs/scene-rendering-controls.md R9-R12, AC5):
create_entity makes one, apply_post_processing_preset {entity} links a preset (its copy made in the
same undo step) and unlinks, edit_post_processing_profile edits the file as one undo step of the
project, get_post_processing_status lists the volumes weighing anything at the game camera and,
with resolved, each blendable field's value and source as the camera's Transform moves; the
base-only (R3) and effect-off (R6) warnings reach `next`; the volume's Inspector draws its rows.

Runs in one new empty project; tests run in order and share the editor.
"""

from __future__ import annotations

from harness import Editor

CI = True
EDITOR = {"xvfb": "harness", "create": True, "name": "Post Volumes CI", "ui_probe": True}
TIMEOUT = 900

S: dict = {}
FILM = "PostProcessingProfiles/film.postprofile"
KEY = "postprocessingvolume"


async def setup(ed: Editor) -> dict:
    """A 3D scene of its own with a main camera inside a Box volume at the origin."""
    if S.get("ed") is ed:
        await ed.call("select_scene", scene=S["scene"])
        return S
    S.clear()
    S["ed"] = ed
    made = await ed.call("create_scene", name="PostLooks", type="3D", path="scenes/PostLooks")
    S["scene"] = made["scene"]["id"]
    await ed.call("select_scene", scene=S["scene"])
    S["camera"] = (await ed.call("create_entity", scene=S["scene"], type="camera", name="Main Camera", position=[0, 0, 0]))["entity_id"]
    await ed.call("set_main_camera", scene=S["scene"], entity=S["camera"])
    S["volume"] = (await ed.call("create_entity", scene=S["scene"], type="post_processing_volume", name="Cave"))["entity_id"]
    return S


async def status(ed: Editor, **args) -> dict:
    await ed.call("wait", frames=2)
    return await ed.call("get_post_processing_status", scene=S["scene"], **args)


async def volume_values(ed: Editor) -> dict:
    got = await ed.call("get_entity", scene=S["scene"], entity=S["volume"], components=[KEY])
    return got["components"][KEY]


def near(a: float, b: float, tolerance: float = 1e-3) -> bool:
    return abs(a - b) <= tolerance * max(1.0, abs(b))


async def test_group_lists_edit_post_processing_profile(ed: Editor):
    default = {t.name for t in await ed.tools(groups=None)}
    ed.check("edit_post_processing_profile" not in default, "hidden until rendering_fx is enabled")
    await ed.call("tool_groups", enable=["rendering_fx"])
    ed.check("edit_post_processing_profile" in {t.name for t in await ed.tools(groups=None)}, "listed once enabled")


async def test_create_volume(ed: Editor):
    ed.require_tools("create_entity", "get_entity")
    await setup(ed)
    values = await volume_values(ed)
    ed.check_eq(values.get("shape"), "global", "Mode defaults to Global")
    ed.check(near(values["weight"], 1.0) and near(values["blendDistance"], 5.0), f"defaults: {values}")
    ed.check(not values.get("profile"), "no profile yet")
    got = await status(ed)
    ed.check_eq(got["volumes"], [], "a volume without a profile weighs nothing")


async def test_link_preset_makes_its_copy(ed: Editor):
    ed.require_tools("apply_post_processing_preset", "undo", "redo")
    s = await setup(ed)
    copy = ed.project / FILM
    linked = await ed.call("apply_post_processing_preset", scene=s["scene"], entity=s["volume"], preset="film")
    ed.check_eq(linked["profile"], FILM, "linked to the project's copy")
    ed.check(linked["created"], f"the copy is made in that step: {linked}")
    ed.check(copy.is_file(), "the copy is written")
    ed.check(near(linked["fields"]["vignette_intensity"], 0.25), f"its non-default blendable fields are ticked: {linked['fields']}")
    ed.check("vignette_enabled" not in linked["fields"], "a switch is never ticked by a preset copy")
    ed.check_in("Vignette", linked.get("next", ""), "the scene has the vignette off: R6 says so")
    ed.check_in("off in the scene's settings", linked.get("next", ""))
    meta = (ed.project / (FILM + ".meta")).read_text()

    # one undo step: the link and the copy go together
    await ed.call("undo", scope="scene", scene=s["scene"])
    ed.check(not copy.exists(), "undo deletes the copy")
    ed.check(not (await volume_values(ed)).get("profile"), "and the link")
    await ed.call("redo", scope="scene", scene=s["scene"])
    ed.check(copy.is_file(), "redo writes it again")
    ed.check_eq((ed.project / (FILM + ".meta")).read_text(), meta, "with the same GUID")

    again = await ed.call("apply_post_processing_preset", scene=s["scene"], entity=s["volume"], preset=FILM)
    ed.check_eq(again["changed"], False, "linking the copy again changes nothing")
    error = await ed.call("apply_post_processing_preset", scene=s["scene"], entity=s["volume"], preset="nope", expect_error=True)
    ed.check_in("film", error, "an unknown preset lists the presets")
    error = await ed.call("apply_post_processing_preset", scene=s["scene"], entity=s["camera"], preset="film", expect_error=True)
    ed.check_in("post_processing_volume", error, "a GameObject without a volume names create_entity")


async def test_edit_profile_and_undo(ed: Editor):
    ed.require_tools("edit_post_processing_profile", "undo")
    s = await setup(ed)
    before = (ed.project / FILM).read_text()
    edited = await ed.call("edit_post_processing_profile", path=FILM, set={"exposure": -2.0, "bloom_enabled": True})
    ed.check(edited["changed"], f"{edited}")
    ed.check_eq(edited["fields"]["exposure"], -2, "set ticks a field the profile did not set")
    ed.check_eq(edited["users"], [{"scene": s["scene"], "scene_name": "PostLooks", "entity": s["volume"]}])
    ed.check_in('"exposure": -2', (ed.project / FILM).read_text(), "the file holds it (camelCase)")
    ed.check_in("taken from the scene's settings only", edited.get("next", ""), "R3: a switch is the scene's")
    ed.check_in("bloom", edited.get("next", "").lower())

    cleared = await ed.call("edit_post_processing_profile", path=FILM, clear=["bloom_enabled"])
    ed.check("bloom_enabled" not in cleared["fields"], "clear unticks")
    ed.check("taken from the scene's settings only" not in cleared.get("next", ""), "and the warning goes")

    await ed.call("undo", scope="project")
    await ed.call("undo", scope="project")
    ed.check_eq((ed.project / FILM).read_text(), before, "two undo steps put the file back")

    bad = await ed.call("edit_post_processing_profile", path=FILM, set={"thickness": 2}, expect_error=True)
    ed.check_in("not a post-processing field", bad)
    bad = await ed.call("edit_post_processing_profile", path=FILM, set={"exposure": "dark"}, expect_error=True)
    ed.check_in("exposure", bad, "a bad value names the field")
    bad = await ed.call("edit_post_processing_profile", path="PostProcessingProfiles/none.postprofile", set={"exposure": 1}, expect_error=True)
    ed.check_in("from", bad, "a new file needs from")
    made = await ed.call("edit_post_processing_profile", path="PostProcessingProfiles/cave.postprofile", **{"from": {"profile": FILM}})
    ed.check(made["created"] and made["used_by"] == 0, f"{made}")
    ed.check_in("apply_post_processing_preset", made.get("next", ""), "an unused profile's next says how to link it")
    exists = await ed.call("edit_post_processing_profile", path="PostProcessingProfiles/cave.postprofile",
                           **{"from": {"preset": "vhs"}}, expect_error=True)
    ed.check_in("exists", exists)


async def test_status_follows_the_camera(ed: Editor):
    ed.require_tools("set_transform", "set_properties", "set_scene_settings", "get_post_processing_status")
    s = await setup(ed)
    # the base turns the vignette and the curve on, so the volume's values show
    await ed.call("set_scene_settings", scene=s["scene"], settings={"post_processing": {
        "tonemap": "aces", "vignette_enabled": True, "vignette_intensity": 0.2}})
    await ed.call("edit_post_processing_profile", path=FILM, set={"exposure": -2.0})
    await ed.call("set_properties", scene=s["scene"], entity=s["volume"],
                  values={KEY: {"shape": "box", "size": [10, 10, 10], "blendDistance": 10.0, "priority": 2, "weight": 1.0}})
    for x, weight in ((0, 1.0), (10, 0.5), (30, 0.0)):
        await ed.call("set_transform", scene=s["scene"], entity=s["camera"], position=[x, 0, 0])
        got = await status(ed, resolved=True)
        volumes = {v["entity"]: v for v in got["volumes"]}
        vignette = got["resolved"]["vignette_intensity"]
        exposure = got["resolved"]["exposure"]
        if weight > 0:
            ed.check(s["volume"] in volumes, f"camera at x={x}: the volume is listed: {got['volumes']}")
            v = volumes[s["volume"]]
            ed.check(near(v["weight"], weight, 0.02), f"camera at x={x}: weight {v['weight']}, expected {weight}")
            ed.check_eq((v["shape"], v["priority"], v["profile"], v["name"]), ("box", 2, FILM, "Cave"))
            ed.check_eq(vignette["source"], f"volume:{s['volume']}", f"at x={x} the vignette comes from the volume")
            ed.check(near(vignette["value"], 0.2 + (0.25 - 0.2) * weight, 0.02), f"at x={x}: {vignette}")
            ed.check(near(exposure["value"], -2.0 * weight, 0.02), f"at x={x}: {exposure}")
        else:
            ed.check(s["volume"] not in volumes, f"camera at x={x}: no weight, not listed: {got['volumes']}")
            ed.check_eq(vignette, {"value": 0.2, "source": "scene"}, f"at x={x} the scene's value")
            ed.check_eq(exposure["source"], "scene")
        ed.check("bloom_enabled" not in got["resolved"], "a switch is never resolved")
    await ed.call("set_transform", scene=s["scene"], entity=s["camera"], position=[0, 0, 0])

    # the effect-off warning follows the base
    got = await status(ed)
    ed.check("Vignette is off" not in got.get("next", ""), f"vignette on in the scene: {got.get('next')}")
    ed.check_in("Halation", got.get("next", ""), "the film copy ticks halation, off in the scene")
    await ed.call("set_scene_settings", scene=s["scene"], settings={"post_processing": {"vignette_enabled": False}})
    got = await status(ed)
    ed.check_in("Vignette", got.get("next", ""), "R6 for the vignette once the scene turns it off")
    await ed.call("set_scene_settings", scene=s["scene"], settings={"post_processing": {"vignette_enabled": True}})


async def test_inspector_rows(ed: Editor):
    ed.require_tools("select_entities", "get_inspector_layout")
    s = await setup(ed)
    await ed.call("tool_groups", enable=["editor_ux"])
    await ed.call("select_entities", scene=s["scene"], entities=[s["volume"]])
    await ed.call("wait", frames=4)
    layout = await ed.call("get_inspector_layout", scene=s["scene"], entities=[s["volume"]])
    rows = [row for row in layout["rows"] if "volume" in row.get("component", "").lower()]
    paths = [row["path"] for row in rows]
    for path in ("shape", "size", "blendDistance", "priority", "weight", "profile"):
        ed.check_in(path, paths, f"the volume's {path} row")
    # the rows the Inspector drew, by their Unity names
    labels = [row.get("label", "") for row in rows]
    for label in ("Mode", "Blend Distance", "Priority", "Weight", "Profile"):
        ed.check_in(label, labels, f"the Inspector draws {label}")


async def test_unlink(ed: Editor):
    ed.require_tools("apply_post_processing_preset", "undo")
    s = await setup(ed)
    unlinked = await ed.call("apply_post_processing_preset", scene=s["scene"], entity=s["volume"], unlink=True)
    ed.check(unlinked["changed"] and unlinked["profile"] is None, f"{unlinked}")
    got = await status(ed, resolved=True)
    ed.check_eq(got["volumes"], [], "an unlinked volume weighs nothing")
    ed.check_eq(got["resolved"]["exposure"]["source"], "scene")
    await ed.call("undo", scope="scene", scene=s["scene"])
    ed.check_in("film.postprofile", str((await volume_values(ed)).get("profile")), "undo links it again")
    both = await ed.call("apply_post_processing_preset", scene=s["scene"], entity=s["volume"], unlink=True, preset="film",
                         expect_error=True)
    ed.check_in("not both", both)
