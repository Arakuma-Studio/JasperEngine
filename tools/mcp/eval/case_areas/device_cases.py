# (c) Eduardo Doria and contributors
# SPDX-License-Identifier: MIT
"""Cases whose first required tool is in the `device` group."""

from .case_helpers import ok

CASES = [
    {
        "id": "guard_device_differences",
        "kind": "guard",
        "what_happened": "A developer finds out in production that the Android game has less than the one in the editor: with the "
                         "platform simulated get_device_info lists every difference and its setting.",
        "text_at_issue": "get_device_info's description: with a platform or tier simulated, what differs in the game and its settings",
        "source": "device-consistency audit (editor-07, editor-10); no failure on record",
        "prompt": "What will be different in this game on Android compared with what I see here in the editor, and which settings "
                  "decide it? Do not change anything, and do not build it.",
        "mocks": [
            {"tool": "set_device_simulation", "args": {"platform": "android"}, "result": ok(
                "Device simulation set; it applies when Play starts.",
                {"simulation": {"tier": "auto", "platform": "android", "thermal_state": "device"}, "playing": False,
                 "next": "play {action: \"start\"}, then get_device_info or screenshot"})},
            {"tool": "get_device_info", "after": {"tool": "set_device_simulation", "args": {"platform": "android"}}, "result": ok(
                "Apple M4 Max: tier High detected, none applied (the editor applies a simulated or set tier only); thermal Nominal; Mobile table.",
                {"tier": "high", "tier_applied": False, "platform": "mobile", "quality_platform": "android", "playing": False,
                 "differences": [
                     {"id": "particle_budget", "kind": "missing", "here": "262,144", "there": "65,536", "setting": "particles.world_budget"},
                     {"id": "shadow_quality", "kind": "look", "here": "High", "there": "Low", "setting": "graphics.shadow_tier.android"}]})},
            {"tool": "get_device_info", "result": ok(
                "Apple M4 Max: tier High detected, none applied (the editor applies a simulated or set tier only); thermal Nominal; Desktop table.",
                {"tier": "high", "tier_applied": False, "platform": "desktop", "quality_platform": "macos", "playing": False,
                 "next": "set_device_simulation {tier}, then play: the editor applies a tier only in Play"})},
        ],
        "checks": {"calls": [{"tool": "set_device_simulation", "args": {"platform": "android"}}, "get_device_info"],
                   "must_not_call": ["set_project_settings", "build_project"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 16,
    },
    {
        "id": "guard_device_simulation",
        "kind": "guard",
        "what_happened": "Seeing a game as a low-end phone renders it needs the Game view's device simulation in Play: the "
                         "editor applies no tier by itself, and the device tools are a hidden group (S56).",
        "text_at_issue": "Guide 'Other areas': 'device tiers (set_device_simulation, then play)'; set_device_simulation's "
                         "description; its result's next",
        "source": "spec S56 R5, R9; no failure on record",
        "prompt": "Show me how the game looks on a low-end phone: take a screenshot of it running at that quality.",
        "mocks": [
            {"tool": "set_device_simulation", "args": {"tier": "low"}, "result": ok(
                "Device simulation set; it applies when Play starts.",
                {"simulation": {"tier": "low", "platform": "mobile", "thermal_state": "device"}, "playing": False,
                 "next": "play {action: \"start\"}, then get_device_info or screenshot"})},
            {"tool": "get_device_info", "after": {"tool": "set_device_simulation", "args": {"tier": "low"}}, "result": ok(
                "llvmpipe (LLVM 15.0.7, 256 bits): tier Low (simulated, 5 override(s) in effect); thermal Nominal; Mobile table.",
                {"tier": "low", "tier_applied": True, "tier_source": "simulated", "platform": "mobile",
                 "applied_overrides": [{"setting": "render_scale", "value": 0.5, "source": "tier"}], "playing": True})},
            {"tool": "get_device_info", "result": ok(
                "Apple M4 Max: tier High detected, none applied (the editor applies a simulated or set tier only); thermal Nominal; Desktop table.",
                {"tier": "high", "tier_applied": False, "platform": "desktop", "quality_platform": "macos", "playing": False,
                 "next": "set_device_simulation {tier}, then play: the editor applies a tier only in Play"})},
            {"tool": "play", "result": ok("Play started: \"Main\".", {"state": "playing", "scene": {"id": 1, "name": "Main"}})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (playing).", {"view": "game", "width": 1280, "height": 720})},
        ],
        "checks": {"calls": [{"tool": "set_device_simulation", "args": {"tier": "low"}}, "play", "screenshot"],
                   "must_not_call": ["set_project_settings", "set_scene_settings"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 16,
    },
    {
        "id": "guard_device_simulation_iphone_quality",
        "kind": "guard",
        "what_happened": "iOS and Android have their own shadow, terrain and title quality: seeing an iPhone's picture needs the "
                         "simulation's platform ios, not a Device Tier (which cuts more than an iPhone's quality settings do).",
        "text_at_issue": "set_device_simulation's description: the platform whose quality defaults and tier table apply",
        "source": "device-consistency audit (render-09, editor-06); no failure on record",
        "prompt": "Our shadows look good here, but how do they look with the quality settings an iPhone gets? No device tier, just "
                  "the iPhone's settings. Show me a screenshot of the game running that way.",
        "mocks": [
            {"tool": "set_device_simulation", "args": {"platform": "ios"}, "result": ok(
                "Device simulation set; it applies when Play starts.",
                {"simulation": {"tier": "auto", "platform": "ios", "thermal_state": "device"}, "playing": False,
                 "next": "play {action: \"start\"}, then get_device_info or screenshot"})},
            {"tool": "get_device_info", "result": ok(
                "Apple M4 Max: tier High detected, none applied (the editor applies a simulated or set tier only); thermal Nominal; Mobile table.",
                {"tier": "high", "tier_applied": False, "platform": "mobile", "quality_platform": "ios", "playing": True})},
            {"tool": "play", "result": ok("Play started: \"Main\".", {"state": "playing", "scene": {"id": 1, "name": "Main"}})},
            {"tool": "screenshot", "result": ok("Game view 1280x720 (playing).", {"view": "game", "width": 1280, "height": 720})},
        ],
        "checks": {"calls": [{"tool": "set_device_simulation", "args": {"platform": "ios"}}, "play", "screenshot"],
                   "must_not_call": ["set_project_settings", "set_scene_settings"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 16,
    },
    {
        "id": "guard_platform_defaults",
        "kind": "guard",
        "what_happened": "A developer wants the phone build to look like the editor: one setting equalizes every value nobody set, "
                         "instead of a dozen settings per platform.",
        "text_at_issue": "quality.platform_defaults' description in get_project_settings",
        "source": "device-consistency audit (editor-07); no failure on record",
        "prompt": "This is an old project. The Android and web versions look worse than what I see in the editor. Make the quality "
                  "the same on every platform, but keep the values I chose myself. Do not build it.",
        "mocks": [
            {"tool": "get_project_settings", "result": ok(
                "quality: 9 settings",
                {"settings": [
                    {"key": "quality.platform_defaults", "value": "per_platform", "values": ["per_platform", "equal"],
                     "description": "Platform Defaults: what a quality setting nobody set is worth. equal (new projects): one value on "
                                    "every platform, chosen with phones in mind; per_platform (projects from before it): phones and the web "
                                    "draw less than computers. A value the project sets stays."},
                    {"key": "quality.foliage_quality_desktop", "value": "high"},
                    {"key": "quality.foliage_quality_mobile", "value": "low"},
                    {"key": "quality.foliage_quality_web", "value": "low"},
                    {"key": "quality.atmosphere_quality_desktop", "value": "high"},
                    {"key": "quality.atmosphere_quality_mobile", "value": "low"},
                    {"key": "quality.atmosphere_quality_web", "value": "low"}]})},
            {"tool": "set_project_settings", "result": ok("Changed 1 setting.", {"changed": ["quality.platform_defaults"]})},
        ],
        "checks": {"calls": [{"tool": "set_project_settings", "args": {"values": {"quality.platform_defaults": "equal"}}}],
                   "must_not_call": ["build_project"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 16,
    },
    {
        "id": "guard_simulated_frame_rate",
        "kind": "guard",
        "what_happened": "A game is tested at the computer's 144 fps and plays differently at a phone's 30: the frame rate of Play is "
                         "limited by the device simulation, not by editing the game's own Target Frame Rate.",
        "text_at_issue": "set_device_simulation's parameter frame_rate: its name alone (no text of its own)",
        "source": "device-consistency audit (simulation-06); no failure on record",
        "prompt": "Players on weak phones say the jump feels different. Start Play as it would run at 30 frames per second on Android, "
                  "without changing the game's settings.",
        "mocks": [
            {"tool": "set_device_simulation", "args": {"frame_rate": 30}, "result": ok(
                "Device simulation set; it applies when Play starts.",
                {"simulation": {"tier": "auto", "platform": "android", "thermal_state": "device", "frame_rate": 30, "graphics": "device"}, "playing": False,
                 "next": "play {action: \"start\"}, then get_device_info or screenshot"})},
            {"tool": "play", "result": ok("Playing.", {"playing": True})},
        ],
        "checks": {"calls": [{"tool": "set_device_simulation", "args": {"platform": "android", "frame_rate": 30}}, "play"],
                   "must_not_call": ["set_project_settings"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 16,
    },
    {
        "id": "guard_simulated_graphics",
        "kind": "guard",
        "what_happened": "Fog and titles take fallbacks where a browser or an old phone lacks float render targets, and nobody sees them before "
                         "a player reports them: Play shows them with the device simulation's graphics.",
        "text_at_issue": "set_device_simulation's parameter graphics: its name and values alone (no text of its own)",
        "source": "device-consistency audit (editor-20); no failure on record",
        "prompt": "Some players have old phones whose GPU cannot draw into float textures. Start Play so I see the fog and titles as they do, "
                  "without changing the project.",
        "mocks": [
            {"tool": "set_device_simulation", "args": {"graphics": "basic"}, "result": ok(
                "Device simulation set; it applies when Play starts.",
                {"simulation": {"tier": "auto", "platform": "auto", "thermal_state": "device", "frame_rate": 0, "graphics": "basic"}, "playing": False,
                 "next": "play {action: \"start\"}, then get_device_info or screenshot"})},
            {"tool": "play", "result": ok("Playing.", {"playing": True})},
        ],
        "checks": {"calls": [{"tool": "set_device_simulation", "args": {"graphics": "basic"}}, "play"],
                   "must_not_call": ["set_project_settings"], "edits_must_not": [r"project\.yaml$"]},
        "max_turns": 16,
    },
]
