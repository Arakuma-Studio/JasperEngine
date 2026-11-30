"""S104 baked dynamic lighting (docs/specs/S104-baked-dynamic-lighting.md), AC21's M1 part: the lighting
group is hidden until tool_groups enables it; apply_light_preset lists the presets (the effects' only
until the patterns land), creates a preset's light on the surface under the Scene view's centre (R71)
and applies one to a light, each one undo step, and an unknown id lists the ids; get_lighting_info's
sample_effect gives min < max for a candle and min == max without an effect, without Play, and a 30 Hz
strobe gets the effect_flash_rate finding with its fix; GameObject > Light > Presets runs the same
command. The bake tools join this file with M2.
"""

from __future__ import annotations

from harness import Editor

CI = True
EDITOR = {"create": True}

LIGHTING_TOOLS = ("apply_light_preset", "get_lighting_info")


async def step_ids(ed: Editor) -> list:
    return [e["id"] for e in (await ed.call("get_undo_history", limit=500))["entries"]]


async def check_one_step(ed: Editor, before: list, what: str) -> None:
    added = [i for i in await step_ids(ed) if i not in before]
    ed.check_eq(len(added), 1, f"{what}: one undo step")


async def light_info(ed: Editor, entity: int, **args) -> dict:
    info = await ed.call("get_lighting_info", lights=[entity], **args)
    ed.check_eq(len(info["lights"]), 1, f"one light read: {info}")
    return info["lights"][0]


async def test_group_hidden_until_enabled(ed: Editor):
    listed = {t.name for t in await ed.tools(groups=None)}
    for name in LIGHTING_TOOLS:
        ed.check(name not in listed, f"{name} is hidden until lighting is enabled")
    await ed.call("tool_groups", enable=["lighting"])
    listed = {t.name for t in await ed.tools(groups=None)}
    for name in LIGHTING_TOOLS:
        ed.check(name in listed, f"{name} is listed once lighting is enabled")


async def test_presets_list_create_apply(ed: Editor):
    listing = await ed.call("apply_light_preset")
    ids = [p["id"] for p in listing["presets"]]
    ed.check_eq(ids, ["candle", "fire", "flicker", "random", "strobe", "pulse", "pulsar", "generator", "lightning",
                      "fluorescent_starter", "fluorescent_clicker", "fluorescent_random", "cloudy", "overcast"],
                "the effects' presets; the patterns' wait for their milestone")
    candle = next(p for p in listing["presets"] if p["id"] == "candle")
    ed.check_eq(candle["name"], "Candle Light")
    ed.check_eq(candle["fields"], ["effect", "color"], "the fields the candle sets")
    error = await ed.check_error("apply_light_preset", preset="torch", contains="candle")
    ed.check("overcast" in error, f"the error lists every id: {error}")

    # created: on the plane under the Scene view's centre, 0.25 m off it, one undo step
    plane = (await ed.call("create_entity", type="plane", name="Floor"))["entity_id"]
    await ed.call("set_scene_camera", position=[0, 6, 6], target=[0, 0, 0])
    await ed.screenshot("scene")
    before = await step_ids(ed)
    made = await ed.call("apply_light_preset", preset="candle")
    await check_one_step(ed, before, "a created light")
    ed.check(made["created"] and made["on_surface"], f"placed on the surface: {made}")
    x, y, z = made["position"]
    ed.check(abs(x) < 0.01 and abs(y - 0.25) < 0.01 and abs(z) < 0.01, f"0.25 m above the floor's centre: {made['position']}")
    ed.check_eq(made["entity"]["name"], "Candle Light")
    ed.check_eq(made["fields"]["type"], "point")
    ed.check_eq(made["fields"]["effect"], "candle")
    ed.check("next" not in made, "a Realtime light needs no bake")
    light = made["entity"]["id"]
    await ed.call("undo")
    await ed.check_error("get_entity", entity=light)

    # at a given position, under a parent: the position is the world's
    await ed.call("set_properties", entity=plane, values={"transform": {"position": [0, 1, 0]}})
    held = await ed.call("apply_light_preset", preset="strobe", position=[2, 3, 4], parent=plane)
    ed.check(not held["on_surface"], "a given position is used as it is")
    ed.check_eq(held["position"], [2, 3, 4])
    got = await ed.call("get_entity", entity=held["entity"]["id"], components=["transform"])
    local = got["components"]["transform"]["position"]
    ed.check(abs(local[1] - 2) < 0.01, f"in the parent's space: {local}")

    # applied: the preset's fields only, one undo step
    lamp = (await ed.call("create_entity", type="point_light", name="Lamp", position=[3, 2, 0]))["entity_id"]
    before = await step_ids(ed)
    applied = await ed.call("apply_light_preset", preset="fire", entity=lamp)
    await check_one_step(ed, before, "an applied preset")
    ed.check(applied["changed"] and not applied["created"], f"applied: {applied}")
    ed.check_eq(applied["fields"]["effect"], "fire")
    ed.check_eq(applied["fields"]["effectMinimum"], 0)
    info = await light_info(ed, lamp)
    ed.check_eq(info["effect"], "fire")
    again = await ed.call("apply_light_preset", preset="fire", entity=lamp)
    ed.check(not again["changed"], "applied twice: nothing changed")
    await ed.call("undo")
    ed.check_eq((await light_info(ed, lamp))["effect"], "none", "one undo restores the light")

    # a Mixed light's result names the bake
    await ed.call("set_properties", entity=lamp, values={"light": {"bakeMode": "mixed"}})
    mixed = await ed.call("apply_light_preset", preset="pulse", entity=lamp)
    ed.check("bake_lighting" in mixed.get("next", ""), f"a Mixed light's next names bake_lighting: {mixed}")


async def test_menu_creates_through_the_same_command(ed: Editor):
    before = await step_ids(ed)
    await ed.call("run_command", id="gameobject.create.lightPresets.candleLight")
    await check_one_step(ed, before, "GameObject > Light > Presets > Candle Light")
    selected = (await ed.call("get_selection"))["entities"][0]
    entity = selected["id"] if isinstance(selected, dict) else selected
    info = await light_info(ed, entity)
    ed.check_eq(info["effect"], "candle")
    ed.check(info["entity"]["name"].startswith("Candle Light"), f"named after the preset: {info['entity']}")


async def test_sample_effect_and_flash_rate(ed: Editor):
    candle = (await ed.call("create_entity", type="point_light", name="Wick"))["entity_id"]
    plain = (await ed.call("create_entity", type="point_light", name="Plain"))["entity_id"]
    await ed.call("set_properties", entity=candle, values={"light": {"effect": "candle"}})
    info = await ed.call("get_lighting_info", lights=[candle, plain], sample_effect={"seconds": 5})
    ed.check(not info["playing"], "sampled in edit mode")
    by_id = {item["entity"]["id"]: item for item in info["lights"]}
    lit = by_id[candle]["sample"]
    ed.check(lit["min"] < lit["max"], f"a candle moves: {lit}")
    ed.check(0.25 - 1e-3 <= lit["min"] and lit["max"] <= 1.0 + 1e-3, f"between its minimum and 1: {lit}")
    ed.check(lit["changes_per_second"] > 0, f"and changes: {lit}")
    ed.check_in("effectMinimum", by_id[candle]["effect_fields"], "the fields the effect reads")
    still = by_id[plain]["sample"]
    ed.check(still["min"] == still["max"] == 1, f"no effect: a steady 1: {still}")

    listed = await ed.call("get_lighting_info")
    names = [item["entity"]["name"] for item in listed["lights"]]
    ed.check("Wick" in names and "Plain" not in names, f"by default the lights with an effect, a pattern or Mixed: {names}")
    ed.check(not [f for f in listed["findings"] if f["entity"]["id"] == candle], "a candle is no strobe")

    await ed.call("set_properties", entity=candle, values={"light": {"effect": "strobe"}})
    flashing = await ed.call("get_lighting_info", lights=[candle])
    findings = [f for f in flashing["findings"] if f["code"] == "effect_flash_rate"]
    ed.check_eq(len(findings), 1, f"a 30 Hz strobe flashes 15 times a second: {flashing['findings']}")
    finding = findings[0]
    ed.check_eq(finding["severity"], "info")
    ed.check_eq(finding["entity"]["id"], candle)
    ed.check(finding["details"]["flashes_per_second"] > 3, f"{finding}")
    ed.check("set_properties" in finding["fix"] and "effectRate" in finding["fix"], f"the fix names the call: {finding['fix']}")
    await ed.call("set_properties", entity=candle, values={"light": {"effectMinimum": 0.5}})
    calm = await ed.call("get_lighting_info", lights=[candle])
    ed.check(not calm["findings"], f"never below half brightness: no finding: {calm['findings']}")
