"""Script properties follow the script (scripting catch-up, Doriax 3d7a91e4e): a saved Lua script
that no longer declares a `properties` table has none in the Inspector, a scene opened after
its scripts changed on disk shows their current fields without being marked modified, and a
prefab saved before a field was added gives its new instances that field (#582); a new project keeps
stored values when a default changes (scripting.changed_property_defaults = keep, #580)."""

import os
from pathlib import Path

from harness import Editor

EDITOR = {"create": True, "name": "Script Properties Refresh"}
CI = True

WITH_SPEED = """local Patrol = {
    properties = {
        { name = "speed", type = "float", default = 5.0 },
    }
}
return Patrol
"""
WITHOUT_TABLE = """local Patrol = {}
function Patrol:init()
end
return Patrol
"""
WITH_JUMP = WITH_SPEED.replace('{ name = "speed", type = "float", default = 5.0 },',
                               '{ name = "speed", type = "float", default = 5.0 },\n'
                               '        { name = "jump", type = "float", default = 2.0 },')


def touch_write(path: Path, text: str) -> None:
    """An external edit, its stamp past the last MCP write's window."""
    previous = path.stat().st_mtime_ns if path.exists() else 0
    path.write_text(text)
    stamp = path.stat()
    os.utime(path, ns=(stamp.st_atime_ns, max(previous, stamp.st_mtime_ns) + 2_000_000_000))


def names(script: dict) -> list:
    return [p["name"] for p in script["properties"]]


async def test_dropped_properties_table_clears(ed: Editor):
    entity = (await ed.call("create_entity", name="Guard", type="box"))["entity_id"]
    made = await ed.call("create_script", kind="lua", name="Patrol", content=WITH_SPEED, entity=entity)
    await ed.call("set_script_properties", entity=entity, values={"speed": 9})
    ed.check_eq(names((await ed.call("list_scripts", entity=entity))["scripts"][0]), ["speed"])

    touch_write(ed.project / made["path"], WITHOUT_TABLE)
    listed = await ed.call("list_scripts", entity=entity)
    ed.check_eq(names(listed["scripts"][0]), [], "a saved script without a properties table has no fields")


async def test_scene_open_shows_current_fields(ed: Editor):
    await ed.call("create_scene", name="Opened")
    entity = (await ed.call("create_entity", name="Sentry", type="box"))["entity_id"]
    made = await ed.call("create_script", kind="lua", name="Sentry", content=WITH_SPEED, entity=entity)
    await ed.call("save_scene", path="Opened.scene")
    await ed.call("create_scene", name="Other")
    await ed.call("close_scene", scene="Opened")

    # changed while the scene was closed
    touch_write(ed.project / made["path"], WITH_JUMP)
    await ed.call("editor_status")
    await ed.call("open_scene", scene="Opened.scene")
    listed = await ed.call("list_scripts", entity="Sentry")
    ed.check_eq(names(listed["scripts"][0]), ["speed", "jump"], "the opened scene shows the script's current fields")
    scenes = (await ed.call("list_scenes"))["scenes"]
    opened = next(s for s in scenes if s["name"] == "Opened")
    ed.check_eq(opened["modified"], False, "the refresh at open is not an edit")


async def test_prefab_saved_before_a_field_gives_it(ed: Editor):
    entity = (await ed.call("create_entity", name="Gate", type="box"))["entity_id"]
    made = await ed.call("create_script", kind="lua", name="Gate", content=WITH_SPEED, entity=entity)
    await ed.call("create_prefab", entity=entity, path="prefabs/Gate.prefab")

    # the field added after the prefab was saved
    touch_write(ed.project / made["path"], WITH_JUMP)
    await ed.call("editor_status")
    await ed.call("instantiate_prefab", prefab="prefabs/Gate.prefab", name="Gate 2", position=[3, 0, 0])
    listed = await ed.call("list_scripts", entity="Gate 2")
    ed.check_eq(names(listed["scripts"][0]), ["speed", "jump"], "a new instance has the script's current fields")
    await ed.call("set_script_properties", entity="Gate 2", values={"jump": 4})
    jump = next(p for p in (await ed.call("list_scripts", entity="Gate 2"))["scripts"][0]["properties"] if p["name"] == "jump")
    ed.check_eq(jump["value"], 4)


async def test_new_project_keeps_stored_values_when_a_default_changes(ed: Editor):
    setting = "scripting.changed_property_defaults"
    got = await ed.call("get_project_settings", keys=[setting])
    ed.check_eq(got["settings"][setting], "keep", "a project made now keeps stored values")
    await ed.call("save_project")
    ed.check("changedPropertyDefaults: keep" in (ed.project / "project.yaml").read_text(), "project.yaml says so")

    entity = (await ed.call("create_entity", name="Tuned", type="box"))["entity_id"]
    made = await ed.call("create_script", kind="lua", name="Tuned", content=WITH_SPEED, entity=entity)
    touch_write(ed.project / made["path"], WITH_SPEED.replace("default = 5.0", "default = 8.0"))
    await ed.call("editor_status")
    speed = next(p for p in (await ed.call("list_scripts", entity=entity))["scripts"][0]["properties"] if p["name"] == "speed")
    ed.check_eq(speed["value"], 5, "the stored value stays when the default changes")

    await ed.call("set_project_settings", values={setting: "follow"})
    got = await ed.call("get_project_settings", keys=[setting])
    ed.check_eq(got["settings"][setting], "follow")


async def test_external_field_change_is_no_edit_and_play_keeps_the_file(ed: Editor):
    # a script that gained a field on disk is not an edit of the scenes using it: Play does not
    # save them for it (#504)
    scene = (await ed.call("create_scene", name="Kept"))["scene"]["id"]
    entity = (await ed.call("create_entity", name="Keeper", type="box"))["entity_id"]
    made = await ed.call("create_script", kind="lua", name="Keeper", content=WITH_SPEED, entity=entity)
    await ed.call("save_scene", path="Kept.scene")
    scene_file = ed.project / "Kept.scene"
    before = scene_file.read_bytes()

    touch_write(ed.project / made["path"], WITH_JUMP)
    await ed.call("editor_status")
    listed = await ed.call("list_scripts", entity="Keeper")
    ed.check_eq(names(listed["scripts"][0]), ["speed", "jump"], "the scene shows the script's new field")
    scenes = (await ed.call("list_scenes"))["scenes"]
    ed.check_eq(next(s for s in scenes if s["name"] == "Kept")["modified"], False, "the refresh is not an edit")

    await ed.call("play", action="start", scene=scene)
    await ed.call("play", action="stop")
    ed.check(scene_file.read_bytes() == before, "Play left Kept.scene as it was saved")


# S106 R43 to R45: an agent sees an enum's names, the range and the values' errors, sets an enum by
# name, gets a typed error naming the names for one the list lacks, and has numbers clamped
FIELDS = """local Sentinel = {
    properties = {
        { name = "speed", type = "float", default = 2, min = 0, max = 10 },
        { name = "kind", type = "enum", options = { "Grunt", "Archer" } },
        { name = "drops", type = "list", of = "enum", options = { "Key", "Coin" } },
        { name = "door", type = "entity", required = true, gizmo = "link" },
    }
}
return Sentinel
"""


def prop(script: dict, name: str) -> dict:
    return next(p for p in script["properties"] if p["name"] == name)


async def test_enum_range_and_errors(ed: Editor):
    entity = (await ed.call("create_entity", name="Sentinel", type="box"))["entity_id"]
    made = await ed.call("create_script", kind="lua", name="Sentinel", content=FIELDS, entity=entity)
    script = (await ed.call("list_scripts", entity=entity))["scripts"][0]
    kind = prop(script, "kind")
    ed.check_eq(kind["type"], "enum")
    ed.check_eq(kind["options"], ["Grunt", "Archer"])
    ed.check_eq(kind["value"], "Grunt", "no default: the first name")
    ed.check_eq(prop(script, "drops")["type"], "list:enum")
    ed.check_eq([prop(script, "speed")["min"], prop(script, "speed")["max"]], [0, 10])
    ed.check_eq(prop(script, "door")["gizmo"], "link")
    ed.check_eq([i["kind"] for i in prop(script, "door")["issues"]], ["required_unset"])

    # set by name; a number past the range is clamped; the unset required reference is the next step
    done = await ed.call("set_script_properties", entity=entity, values={"kind": "Archer", "speed": 99, "drops": ["Coin", "Key"]})
    ed.check_eq(prop(done["script"], "kind")["value"], "Archer")
    ed.check_eq(prop(done["script"], "speed")["value"], 10, "clamped to max")
    ed.check_eq(prop(done["script"], "drops")["value"], ["Coin", "Key"])
    ed.check_in("door is required and unset", done["next"])
    # set_properties takes the same rules
    await ed.call("set_properties", entity=entity, values={"script": {"scripts[0].speed": -5}})
    ed.check_eq(prop((await ed.call("list_scripts", entity=entity))["scripts"][0], "speed")["value"], 0, "clamped to min")

    # a name the list lacks: a typed error that names the fix, and nothing changes
    raw = await ed.call_raw("set_script_properties", {"entity": entity, "values": {"kind": "Wizard"}})
    ed.check_eq(raw.is_error, True)
    ed.check_in("Grunt, Archer", raw.text)
    error = raw.structured["errors"][0]
    ed.check_eq([error["kind"], error["field"]], ["invalid_enum", "values.kind"])
    ed.check_in("Grunt, Archer", error["fix"])
    await ed.check_error("set_script_properties", entity=entity, values={"drops": ["Key", "Gem"]}, contains="Key, Coin")
    script = (await ed.call("list_scripts", entity=entity))["scripts"][0]
    ed.check_eq([prop(script, "kind")["value"], prop(script, "drops")["value"]], ["Archer", ["Coin", "Key"]])

    # the script drops Archer: the stored name is kept and reported invalid
    touch_write(ed.project / made["path"], FIELDS.replace('{ "Grunt", "Archer" }', '{ "Grunt", "Mage" }'))
    script = (await ed.call("list_scripts", entity=entity))["scripts"][0]
    kind = prop(script, "kind")
    ed.check_eq([kind["value"], kind["options"]], ["Archer", ["Grunt", "Mage"]])
    ed.check_eq([i["kind"] for i in kind["issues"]], ["invalid_enum"])
    ed.check_in("Grunt, Mage", kind["issues"][0]["fix"])
