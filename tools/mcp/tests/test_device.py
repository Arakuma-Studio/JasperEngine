"""Device tiers (spec S56 AC4, AC5): get_device_info in edit mode and in Play, the Game view's
device simulation (tier, platform family, thermal state) applying the tier's overrides in Play
and ending with it, and the Device Tier table through get/set_project_settings
(quality.device_tiers.<group>.<tier>, quality.device_preset) with undo. With JASPER_DEVICE_SHOTS set, the Game view at
Device Low and High is saved there (the spec's evidence screenshots)."""

from __future__ import annotations

import os
import sys
from pathlib import Path

from harness import Editor

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from htmlui_pixels import decode_png, image_difference  # noqa: E402

CI = True
EDITOR = {"create": True, "name": "Device Tiers"}

TIERS = ["low", "medium", "high", "ultra"]


async def settings_of(ed: Editor, *keys: str) -> dict:
    got = await ed.call("get_project_settings", keys=list(keys))
    return got.get("settings", got)


async def scale_becomes(ed: Editor, sid: int, scale: float) -> dict:
    """The applied render scale once it is `scale` (a new uber variant builds first), or the last status."""
    status = {}
    for _ in range(60):
        status = await ed.call("get_post_processing_status", scene=sid)
        if abs(status["render_scale_applied"] - scale) < 1e-3:
            break
        await ed.call("wait", frames=10)
    return status


async def rows_drawn(ed: Editor, at_most: int = 0) -> int:
    """How many different lines the Game view's picture has, from top to bottom: one drawn at a low height and stretched
    without smoothing repeats each of its lines. Shot at its own size (a smaller picture mixes them), again until there are
    `at_most` (the stretch's shader builds first)."""
    changes = 0
    for _ in range(20):
        rows = decode_png(await ed.screenshot("game", max_width=4096))[3]
        changes = sum(a != b for a, b in zip(rows, rows[1:]))
        if not at_most or changes <= at_most:
            break
        await ed.call("wait", frames=10)
    return changes


async def check_cortao_quality(ed: Editor, quality: str, samples: int):
    """Wait for the new CORTAO variant after a tier switch, keeping the scene request unchanged."""
    for _ in range(60):
        ao = (await ed.call("get_render_stats", view="game"))["ssao"]
        if ao["valid"] and ao["active"] and ao["effective"] == "cortao" and ao["quality"] == quality:
            break
        await ed.call("wait", frames=5)
    ed.check(ao["valid"] and ao["active"], f"CORTAO active in the Game view: {ao}")
    ed.check_eq(ao["effective"], "cortao")
    ed.check_eq(ao["requested_quality"], "high")
    ed.check_eq(ao["quality"], quality)
    ed.check_eq(ao["samples"], samples)


async def test_device_info_in_edit_mode(ed: Editor):
    ed.require_tools("get_device_info")
    info = await ed.call("get_device_info")
    ed.check(info["detected_tier"] in TIERS, f"a tier is detected: {info}")
    ed.check(info["reason"] and "tier " in info["reason"], f"with its reason: {info['reason']}")
    ed.check(info["rule"] in ("device", "name", "family", "vendor", "heuristic"), f"rule {info['rule']}")
    ed.check_eq(info["tier_applied"], False, "the editor applies no detected tier")
    ed.check_eq(info["tier_source"], "none")
    ed.check_eq(info["applied_overrides"], [], "nothing applies in edit mode")
    ed.check_eq(info["thermal_state"], "nominal")
    ed.check_eq(info["platform"], "desktop")
    ed.check_eq(info["upload_budget_mb"], 32.0, "the desktop upload budget")
    ed.check_eq(info["playing"], False)


async def test_device_tier_settings_with_undo(ed: Editor):
    ed.require_tools("get_project_settings", "set_project_settings", "undo", "redo")
    low_key = "quality.device_tiers.mobile.low"
    got = await settings_of(ed, low_key, "quality.device_tiers.mobile.medium", "quality.device_tiers.mobile.high",
                            "quality.thermal_response.mobile", "quality.thermal_response.desktop",
                            "graphics.upload_budget_mb.web", "quality.lod_bias", "quality.device_preset", "quality.low_memory_mips")
    # the defaults cut nothing on any device
    ed.check_eq(got["quality.device_preset"], "off")
    for tier in ("low", "medium", "high"):
        ed.check(all(v is None for v in got[f"quality.device_tiers.mobile.{tier}"].values()), f"no cell on {tier}: {got}")
    ed.check_eq(got["quality.thermal_response.mobile"], False)
    ed.check_eq(got["quality.thermal_response.desktop"], False)
    ed.check_eq(got["quality.low_memory_mips"], 0)
    ed.check_eq(got["graphics.upload_budget_mb.web"], 6)
    ed.check_eq(got["quality.lod_bias"], 1.0)
    yaml = ed.project / "project.yaml"
    ed.check("device:" not in yaml.read_text(), "a default project saves no device block")

    # the Recommended preset is one undo step, and the project's own from then on
    await ed.call("set_project_settings", values={"quality.device_preset": "recommended"})
    ed.check("render_scale: 0.5" in yaml.read_text(), "saved to project.yaml")
    await ed.call("undo", scope="project")
    ed.check_eq((await settings_of(ed, "quality.device_preset"))["quality.device_preset"], "off", "one undo step")
    ed.check("device:" not in yaml.read_text(), "nothing left on disk")
    await ed.call("redo", scope="project")
    await ed.check_error("set_project_settings", values={"quality.device_preset": "custom"}, contains="off or recommended")
    got = await settings_of(ed, low_key, "quality.device_tiers.mobile.medium", "quality.device_tiers.mobile.high",
                            "quality.thermal_response.mobile", "quality.thermal_response.desktop", "quality.device_preset",
                            "quality.low_memory_mips")
    ed.check_eq(got["quality.device_preset"], "recommended")
    ed.check_eq(got["quality.low_memory_mips"], 1)
    low = got[low_key]
    # R3: Low halves the scale, Low shadows, LOD Bias 0.5, no volumetrics or SSAO
    ed.check_eq(low["render_scale"], 0.5)
    ed.check_eq(low["shadow_quality"], "low")
    ed.check_eq(low["lod_bias"], 0.5)
    ed.check_eq(low["ssao"], False)
    ed.check_eq(low["ssao_quality"], "low")
    ed.check_eq(got["quality.device_tiers.mobile.medium"]["ssao_quality"], "medium")
    ed.check_eq(low["volumetrics"], False)
    ed.check_eq(low["msaa_samples"], None, "an empty cell inherits")
    ed.check(abs(got["quality.device_tiers.mobile.medium"]["render_scale"] - 0.85) < 1e-6, "Medium renders at 0.85")
    # S100: Cavity's World samples at most 4 on Low and 8 on Medium
    ed.check_eq(low["cavity_samples"], 4)
    ed.check_eq(got["quality.device_tiers.mobile.medium"]["cavity_samples"], 8)
    ed.check(all(v is None for v in got["quality.device_tiers.mobile.high"].values()), "High is the project's values")
    ed.check_eq(got["quality.thermal_response.mobile"], True)
    ed.check_eq(got["quality.thermal_response.desktop"], False)

    # a merge: the listed cells change, null inherits, the rest stays
    await ed.call("set_project_settings", values={low_key: {"render_scale": 0.6, "msaa_samples": 2, "ssao": None,
                                                            "ssao_quality": "medium"},
                                                  "quality.lod_bias": 0.8})
    low = (await settings_of(ed, low_key))[low_key]
    ed.check(abs(low["render_scale"] - 0.6) < 1e-6, f"render scale set: {low}")
    ed.check_eq(low["msaa_samples"], 2)
    ed.check_eq(low["ssao"], None, "null inherits again")
    ed.check_eq(low["ssao_quality"], "medium")
    ed.check_eq(low["volumetrics"], False, "untouched cells stay")
    ed.check("lod_bias: 0.8" in yaml.read_text() and "render_scale: 0.6" in yaml.read_text(), "saved to project.yaml")
    ed.check_eq((await settings_of(ed, "quality.device_preset"))["quality.device_preset"], "custom")

    # one call is one step of the project history
    await ed.call("undo", scope="project")
    ed.check_eq((await settings_of(ed, "quality.lod_bias"))["quality.lod_bias"], 1.0, "the LOD bias undone")
    low = (await settings_of(ed, low_key))[low_key]
    ed.check_eq(low["render_scale"], 0.5, "undo restores the cell")
    ed.check_eq(low["ssao"], False)
    ed.check_eq(low["ssao_quality"], "low")
    ed.check_eq(low["msaa_samples"], None)
    ed.check("lod_bias: 0.8" not in yaml.read_text() and "render_scale: 0.6" not in yaml.read_text(), "undone on disk")
    await ed.call("redo", scope="project")
    got = await settings_of(ed, low_key, "quality.lod_bias")
    ed.check_eq(got[low_key]["ssao_quality"], "medium")
    ed.check(abs(got[low_key]["render_scale"] - 0.6) < 1e-6 and abs(got["quality.lod_bias"] - 0.8) < 1e-6, f"redo: {got}")
    await ed.call("undo", scope="project")
    # off clears the cuts and nothing else; cells in the same call apply on top of a preset
    await ed.call("set_project_settings", values={"quality.device_preset": "off", low_key: {"render_scale": 0.7}})
    got = await settings_of(ed, low_key, "quality.thermal_response.mobile", "quality.device_tiers.web.low")
    ed.check(abs(got[low_key].pop("render_scale") - 0.7) < 1e-6 and all(v is None for v in got[low_key].values()), f"one cell: {got}")
    ed.check_eq(got["quality.thermal_response.mobile"], False)
    ed.check(all(v is None for v in got["quality.device_tiers.web.low"].values()), f"every platform: {got}")
    await ed.call("set_project_settings", values={"quality.device_preset": "off"})

    await ed.check_error("set_project_settings", values={low_key: {"render_scale": 2}}, contains="render_scale")
    await ed.check_error("set_project_settings", values={low_key: {"ssao": True}}, contains="off")
    await ed.check_error("set_project_settings", values={low_key: {"ssao_quality": "ultra"}}, contains="Low, Medium, High")
    await ed.check_error("set_project_settings", values={low_key: {"cavity_samples": 6}}, contains="4, 8 or 16")
    await ed.check_error("set_project_settings", values={"quality.low_memory_mips": 3})
    await ed.check_error("set_project_settings", values={low_key: {"sparkle": 1}}, contains="not a cell")
    await ed.check_error("set_project_settings", values={"graphics.upload_budget_mb.mobile": 0})

    # what a hot device does is the project's
    hot = ("quality.thermal_serious.render_scale", "quality.thermal_serious.max_frame_rate", "quality.thermal_serious.lower_tier",
           "quality.thermal_critical.render_scale", "quality.thermal_critical.max_frame_rate", "quality.thermal_critical.lower_tier",
           "quality.recovery_seconds")
    got = await settings_of(ed, *hot)
    ed.check_eq([got[k] for k in hot], [80, 30, False, 80, 30, True, 30.0])
    await ed.call("set_project_settings", values=dict(zip(hot, [0, 45, True, 50, 0, False, 12.5])))
    got = await settings_of(ed, *hot)
    ed.check_eq([got[k] for k in hot], [0, 45, True, 50, 0, False, 12.5])
    ed.check("thermal_critical" in yaml.read_text(), "saved to project.yaml")
    await ed.check_error("set_project_settings", values={hot[0]: 5}, contains="10 to 100")
    await ed.call("undo", scope="project")

    # which devices get which tier: the project's rules, the first that holds, then the engine's list
    rules_key = "quality.device_detection.rules"
    out = await ed.call("get_device_info", test={"gpu": "Adreno (TM) 650", "memory_mb": 3600, "cores": 8})
    ed.check_eq((out["detected_tier"], out["rule"]), ("medium", "name"), "no rules: the engine's list")
    ed.check(rules_key in out.get("next", ""), f"where the rules are: {out}")
    rules = [{"platform": "web", "tier": "medium"}, {"gpu": "adreno 6[0-5]\\d", "memory_to_mb": 4096, "tier": "low"},
             {"gpu": "650", "tier": "ultra"}, {"platform": "web", "cores_to": 4, "tier": "low"}]
    await ed.call("set_project_settings", values={rules_key: rules})
    ed.check_eq((await settings_of(ed, rules_key))[rules_key], rules, "read back as written")
    out = await ed.call("get_device_info", test={"gpu": "Adreno (TM) 650", "memory_mb": 3600, "cores": 8})
    ed.check_eq((out["detected_tier"], out["rule"]), ("low", "project"), out["reason"])
    ed.check("project rule 2" in out["reason"], out["reason"])
    ed.check_eq([r["rule"] for r in out["rule_problems"]], [4], "rule 1 takes every browser")
    out = await ed.call("get_device_info", test={"gpu": "Adreno (TM) 650", "memory_mb": 7000})
    ed.check_eq(out["detected_tier"], "ultra", out["reason"])
    await ed.check_error("set_project_settings", values={rules_key: [{"tier": "low"}]}, contains="Forced Tier")
    await ed.check_error("set_project_settings", values={rules_key: [rules[0], {"gpu": "adreno [", "tier": "low"}]}, contains="rule 2")
    await ed.check_error("set_project_settings", values={rules_key: [{"gpu": "adreno", "ram": 4, "tier": "low"}]}, contains="cannot read")
    await ed.check_error("get_device_info", test={"gpu": "Adreno", "platform": "any"}, contains="platform")
    await ed.check_error("get_device_info", test={"gpu": "Adreno", "ram": 4096}, contains="test.ram")
    await ed.check_error("get_device_info", test={"gpu": "Adreno", "memory_mb": "4 GB"}, contains="whole number")
    await ed.call("undo", scope="project")
    ed.check("rules" not in yaml.read_text(), "undone on disk")
    await ed.call("set_project_settings", values={"quality.device_detection.thresholds.mobile_low_mb": 5000})
    out = await ed.call("get_device_info", test={"gpu": "Some GPU 9000", "memory_mb": 4096})
    ed.check_eq((out["detected_tier"], out["rule"]), ("low", "heuristic"), out["reason"])
    await ed.call("undo", scope="project")

    # one resolution on every device, off by default; a scene decides for itself
    fixed = ("quality.fixed_resolution.height", "quality.fixed_resolution.width", "quality.fixed_resolution.filter",
             "quality.thermal_min_render_scale")
    got = await settings_of(ed, *fixed)
    ed.check_eq([got[k] for k in fixed], [0, 0, "linear", 50])
    await ed.call("set_project_settings", values=dict(zip(fixed, [720, 1280, "nearest", 20])))
    got = await settings_of(ed, *fixed)
    ed.check_eq([got[k] for k in fixed], [720, 1280, "nearest", 20])
    ed.check("fixed_resolution" in yaml.read_text(), "saved to project.yaml")
    await ed.check_error("set_project_settings", values={fixed[0]: 9000}, contains="8192")
    await ed.check_error("set_project_settings", values={fixed[2]: "cubic"}, contains="linear or nearest")
    await ed.call("undo", scope="project")
    ed.check("fixed_resolution" not in yaml.read_text(), "undone on disk")
    sid = (await ed.call("list_scenes"))["selected_scene_id"]
    await ed.call("set_scene_settings", scene=sid, settings={"fixed_resolution_enabled": True, "fixed_resolution_height": 0})
    await ed.check_error("set_scene_settings", scene=sid, settings={"fixed_resolution_width": -1}, contains="0 to 8192")


async def test_device_simulation_in_play(ed: Editor):
    ed.require_tools("set_device_simulation", "get_device_info", "play", "wait", "create_entity", "get_post_processing_status",
                     "configure_game_view", "focus_window", "list_scenes", "set_scene_settings", "get_render_stats")
    listed = await ed.call("list_scenes")
    sid = listed["selected_scene_id"]
    await ed.call("create_entity", scene=sid, name="Ball", type="sphere")
    await ed.call("create_entity", scene=sid, name="Floor", type="plane")
    await ed.call("create_entity", scene=sid, name="Sun", type="directional_light", rotation={"euler": [-50, 30, 0]})
    await ed.call("set_scene_settings", scene=sid, settings={"ssao_enabled": True, "ssao_method": "cortao", "ssao_quality": "high"})
    # a camera of its own, at the Scene view's start pose (no-camera spec)
    await ed.call("create_entity", scene=sid, type="camera", name="Main Camera", position=[10, 4, 10], select=False,
                  values={"camera": {"target": [0, 0, 0], "near": 0.3, "far": 4000}})

    out = await ed.call("set_device_simulation", tier="low", platform="mobile")
    ed.check_eq(out["playing"], False)
    ed.check_eq(out["simulation"], {"tier": "low", "platform": "android", "thermal_state": "device", "frame_rate": 0, "graphics": "device"}, "mobile: Android without a simulated phone")
    info = await ed.call("get_device_info")
    ed.check_eq(info["tier_applied"], False, "a simulation applies in Play only")

    shots = os.environ.get("JASPER_DEVICE_SHOTS")
    await ed.call("configure_game_view", aspect="16:9", scale=1, maximize_on_play=True)
    await ed.call("play", action="start", scene=sid)
    await ed.call("focus_window", window="game")
    try:
        # by default a tier and a hot phone are known and change nothing
        out = await ed.call("set_device_simulation", thermal_state="critical")
        ed.check_eq((out["tier"], out["tier_applied"], out["thermal_state"], out["thermal_response"]), ("low", True, "critical", "nominal"))
        ed.check_eq(out["applied_overrides"], [], "nothing cut by default")
        ed.check("quality.thermal_response.mobile" in out.get("next", ""), f"where heat is turned on: {out.get('next')}")
        out = await ed.call("set_device_simulation", thermal_state="device")
        ed.check("quality.device_preset" in out.get("next", ""), f"where the cuts are turned on: {out.get('next')}")
        ed.check_eq((await ed.call("get_post_processing_status", scene=sid))["render_scale_applied"], 1.0)
        await check_cortao_quality(ed, "high", 16)

        # a project setting: not while playing; the simulation applies again in the next Play
        await ed.call("play", action="stop")
        await ed.call("set_project_settings", values={"quality.device_preset": "recommended"})
        await ed.call("play", action="start", scene=sid)
        await ed.call("focus_window", window="game")
        status = await scale_becomes(ed, sid, 0.5)
        ed.check_eq(status["render_scale_applied"], 0.5, "the renderer draws at Low's scale")
        info = await ed.call("get_device_info")
        ed.check_eq(info["tier_applied"], True, f"applied in Play: {info}")
        ed.check_eq(info["tier"], "low")
        ed.check_eq(info["tier_source"], "simulated")
        ed.check_eq(info["platform"], "mobile")
        ed.check_eq(info["quality_platform"], "android")
        applied = {o["setting"]: o for o in info["applied_overrides"]}
        ed.check(applied.get("render_scale", {}).get("value") == 0.5, f"Low's render scale: {applied}")
        ed.check(applied.get("ssao", {}).get("value") is False, f"Low's SSAO: {applied}")
        ed.check_eq(applied["ssao_quality"]["value"], 0)
        ao = (await ed.call("get_render_stats", view="game"))["ssao"]
        ed.check(ao["valid"] and ao["enabled"] and not ao["active"], f"Low suppresses enabled SSAO: {ao}")
        ed.check_eq(ao["requested"], "cortao")
        ed.check_eq(ao["effective"], "off")
        ed.check_eq(ao["draws"], 0)
        ed.check_eq(ao["reason"], "tier_disabled")
        ed.check("get_device_info" in ao.get("next", ""), "inspect the tier that suppressed AO")
        low_shot = await ed.screenshot("game", Path(shots) / "device-low.png" if shots else None)

        out = await ed.call("set_device_simulation", tier="high")
        ed.check_eq(out["tier"], "high", "the reply is the device info after the change")
        ed.check_eq(out["applied_overrides"], [], "High is the project's values")
        status = await scale_becomes(ed, sid, 1.0)
        ed.check_eq(status["render_scale_applied"], 1.0)
        await check_cortao_quality(ed, "high", 16)
        high_shot = await ed.screenshot("game", Path(shots) / "device-high.png" if shots else None)
        difference = image_difference(low_shot, high_shot)
        print(f"Game view Low vs High: mean RGB difference {difference:.3f}")
        ed.check(difference > 0.05, f"Low and High look different ({difference:.3f})")

        # a Serious thermal state on mobile: 20 % off the render scale, at most 30 fps
        out = await ed.call("set_device_simulation", tier="medium", thermal_state="serious")
        ed.check_eq(out["thermal_state"], "serious")
        ed.check_eq(out["thermal_response"], "serious")
        status = await scale_becomes(ed, sid, 0.85 * 0.8)
        ed.check(abs(status["render_scale_applied"] - 0.85 * 0.8) < 1e-3, f"Medium's 0.85 times 0.8: {status['render_scale_applied']}")
        await check_cortao_quality(ed, "medium", 12)
        sources = {(o["setting"], o["source"]) for o in out["applied_overrides"]}
        ed.check(("target_frame_rate", "thermal") in sources, f"the frame cap: {out['applied_overrides']}")
        # cooling down waits 30 s (hysteresis)
        out = await ed.call("set_device_simulation", thermal_state="nominal")
        ed.check_eq(out["thermal_state"], "nominal")
        ed.check_eq(out["thermal_response"], "serious", "the response waits before it recovers")
        ed.check(out["recovery_seconds"] > 25, f"recovery {out['recovery_seconds']}")
    finally:
        await ed.call("play", action="stop")

    info = await ed.call("get_device_info")
    ed.check_eq(info["tier_applied"], False, "Play's end ends the simulation")
    ed.check_eq(info["thermal_state"], "nominal")
    ed.check_eq(info["thermal_response"], "nominal")
    ed.check_eq(info["simulation"]["tier"], "medium", "the toolbar keeps its choice for the next Play")
    await ed.call("set_device_simulation", tier="auto", platform="auto", thermal_state="device")
    await ed.check_error("set_device_simulation", tier="extreme")
    out = await ed.call("set_device_simulation", graphics="basic")
    ed.check_eq(out["simulation"]["graphics"], "basic")
    await ed.check_error("set_device_simulation", graphics="webgl1")
    await ed.call("set_device_simulation", graphics="device")

    # the project's Fixed Resolution in the running game, a script's for the rest of the run, and a scene's own; the Game
    # view is maximized, so the Scene view does not draw and cannot set anything for it
    fixed = {"quality.fixed_resolution.height": 36, "quality.fixed_resolution.filter": "nearest"}
    await ed.call("set_scene_settings", scene=sid, settings={"fixed_resolution_enabled": False})
    await ed.call("set_project_settings", values=fixed)
    try:
        await ed.call("play", action="start", scene=sid)
        ed.check(await rows_drawn(ed, 38) <= 38, "the project's 36 lines, stretched")
        await ed.call("eval_lua", code="Device.setFixedResolution(0, 0)")
        await ed.call("wait", frames=5)
        native = await rows_drawn(ed)
        ed.check(native > 76, f"a script's 0: the view's own resolution, {native} lines")
        await ed.call("play", action="stop")
        await ed.call("set_scene_settings", scene=sid, settings={"fixed_resolution_enabled": True, "fixed_resolution_width": 0,
                                                                "fixed_resolution_height": 18, "fixed_resolution_filter": "nearest"})
        await ed.call("play", action="start", scene=sid)
        ed.check(await rows_drawn(ed, 20) <= 20, "the scene's own 18 lines")
    finally:
        await ed.call("play", action="stop")
        await ed.call("set_scene_settings", scene=sid, settings={"fixed_resolution_enabled": False})
        await ed.call("set_project_settings", values={"quality.fixed_resolution.height": 0, "quality.fixed_resolution.filter": "linear"})


async def test_platform_defaults(ed: Editor):
    """get_device_info lists what a simulated platform changes; quality.platform_defaults equal leaves none of the
    ones the player sees, in one undo step."""
    key = "quality.platform_defaults"
    ed.check_eq((await settings_of(ed, key))[key], "equal", "a new project")

    async def differences() -> dict:
        rows = (await ed.call("get_device_info"))["differences"]
        return {row["id"]: row for row in rows if row["kind"] not in ("memory", "speed")}

    await ed.call("set_device_simulation", tier="auto", platform="android", thermal_state="device")
    try:
        equal = await differences()
        ed.check(not equal.keys() & {"shadow_quality", "foliage_quality", "particle_budget", "world_collision"}, f"equal: {sorted(equal)}")
        await ed.call("set_project_settings", values={key: "per_platform"})
        rows = await differences()
        ed.check_eq(rows["shadow_quality"]["setting"], "graphics.shadow_tier.android")
        ed.check("particle_budget" in rows and "world_collision" in rows, f"per platform: {sorted(rows)}")
        await ed.call("undo", scope="project")
        ed.check_eq((await settings_of(ed, key))[key], "equal", "one undo step")
        ed.check_eq(sorted(await differences()), sorted(equal))
    finally:
        await ed.call("set_device_simulation", tier="auto", platform="auto", thermal_state="device")


async def test_simulated_platform_quality(ed: Editor):
    """Play takes the quality of the simulated platform, iOS apart from Android, and with the tier on auto the
    project's Forced Tier of that platform, else the simulated phone's own."""
    keys = ["graphics.shadow_tier.ios", "graphics.shadow_tier.android", "quality.forced_tier.mobile"]
    before = await settings_of(ed, *keys)
    sid = (await ed.call("list_scenes"))["selected_scene_id"]
    await ed.call("set_project_settings", values={keys[0]: "medium", keys[1]: "low"})
    await ed.call("set_device_simulation", tier="auto", platform="ios", thermal_state="device")
    await ed.call("play", action="start", scene=sid)

    async def shadow_tier() -> str:
        await ed.call("wait", frames=3)
        lua = await ed.call("eval_lua", code="return Engine.scene.effectiveShadowTier == ShadowTier.MEDIUM and 'medium' "
                                                  "or Engine.scene.effectiveShadowTier == ShadowTier.LOW and 'low' or 'other'")
        return lua["values"][0]

    try:
        ed.check_eq(await shadow_tier(), "medium", "iOS's own shadow tier")
        ed.check_eq((await ed.call("get_device_info"))["tier_applied"], False, "a platform alone applies no tier")
        out = await ed.call("set_device_simulation", platform="android")
        ed.check_eq((out["quality_platform"], out["platform"]), ("android", "mobile"))
        lua = await ed.call("eval_lua", code="return Engine.platform == Platform.Android")
        ed.check_eq(lua["values"], [True], "a script takes its phone branch")
        ed.check_eq(await shadow_tier(), "low", "Android's own shadow tier")
        await ed.call("configure_game_view", device="iphone_13")
        out = await ed.call("set_device_simulation", platform="auto")
        ed.check_eq(out["quality_platform"], "ios", "the simulated phone's platform")
        ed.check_eq((out["tier"], out["tier_source"]), ("high", "simulated_phone"), "the tier an iPhone 13 detects")
        ed.check_eq(await shadow_tier(), "medium")
        await ed.call("play", action="stop")
        await ed.call("set_project_settings", values={keys[2]: "low"})
        await ed.call("play", action="start", scene=sid)
        await ed.call("wait", frames=3)
        info = await ed.call("get_device_info")
        ed.check_eq((info["tier"], info["tier_source"]), ("low", "forced"), "the project's Forced Tier, as in an exported game")
    finally:
        await ed.call("play", action="stop")
        await ed.call("configure_game_view", device="none")
        await ed.call("set_project_settings", values=before)
        await ed.call("set_device_simulation", platform="auto")
    await ed.check_error("set_device_simulation", platform="playstation")


async def test_simulate_touch_follows_the_phone(ed: Editor):
    """A simulated phone turns Simulate Touch on unless the call says otherwise, and gives it back as it was."""
    def saved() -> str:
        return (ed.project / ".jasperengine" / "user" / "workspace.yaml").read_text()

    try:
        ed.check_eq((await ed.call("configure_game_view", device="iphone_13"))["simulate_touch"], True)
        ed.check_eq((await ed.call("configure_game_view", device="none"))["simulate_touch"], False, "off before the phone")
        await ed.call("configure_game_view", simulate_touch=True)
        out = await ed.call("configure_game_view", device="iphone_13", simulate_touch=False)
        ed.check_eq(out["simulate_touch"], False, "what the call asks for wins")
        ed.check("simulateTouch: false" in saved(), f"and is saved: {saved()}")
        ed.check_eq((await ed.call("configure_game_view", device="none"))["simulate_touch"], True, "on before the phone")
        ed.check("simulateTouch: true" in saved(), saved())
    finally:
        await ed.call("configure_game_view", device="none")
        await ed.call("configure_game_view", simulate_touch=False)


async def test_simulated_web_pixel_ratio(ed: Editor):
    """A phone whose platform is Web draws at Project Settings > Web > Max Pixel Ratio, as the web game's canvas does."""
    before = await settings_of(ed, "web.max_pixel_ratio")

    async def drawn() -> list:
        await ed.call("wait", frames=3)
        size = (await ed.call("configure_game_view"))["resolution"]
        lua = await ed.call("eval_lua", code="return Screen.uiScale, Screen.dpi", allow_edit_mode=True)
        return [size["width"], size["height"], *lua["values"]]

    try:
        await ed.call("configure_game_view", device="iphone_13", orientation="portrait")
        native = await drawn()
        ed.check_eq(native[:3], [1170, 2532, 3])
        await ed.call("set_device_simulation", platform="web")
        for most, expected in ((2, [780, 1688, 2, 192]), (1, [390, 844, 1, 96]), (4, [1170, 2532, 3, 288])):
            await ed.call("set_project_settings", values={"web.max_pixel_ratio": most})
            ed.check_eq(await drawn(), expected, f"Max Pixel Ratio {most}")
        await ed.call("set_device_simulation", platform="auto")
        ed.check_eq(await drawn(), native, "the phone's own game again")
    finally:
        await ed.call("set_device_simulation", platform="auto")
        await ed.call("configure_game_view", device="none")
        await ed.call("set_project_settings", values=before)
    await ed.check_error("set_project_settings", values={"web.max_pixel_ratio": 5})


async def test_device_info_quirks(ed: Editor):
    """GPU quirks (docs/specs/release-performance-and-gpu-quirks.md AC22): on llvmpipe get_device_info
    has the driver and the two software-GL quirks with their reasons, and Lua sees the same."""
    info = await ed.call("get_device_info")
    ed.check(info["driver"], f"a GL driver string: {info.get('driver')!r}")
    names = {q["name"]: q for q in info["quirks"]}
    ed.check_eq(set(names), {"gl_no_worker_context", "gl_no_compile_threads"}, f"the software-GL quirks: {info['quirks']}")
    for quirk in names.values():
        ed.check_eq(quirk["source"], "rule", f"{quirk}")
        ed.check(len(quirk["reason"]) >= 20, f"with its reason: {quirk}")
    ed.check_eq(info["quirks_forced_off"], [], "nothing forced off")
    lua = await ed.call("eval_lua", code="return #Device.gpuQuirks, Device.gpuDriver", allow_edit_mode=True)
    ed.check_eq(lua["values"][0], 2, "Device.gpuQuirks")
    ed.check_eq(lua["values"][1], info["driver"], "Device.gpuDriver")
