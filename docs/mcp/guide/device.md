# Device tiers for agents

The full reference is `docs/device-tiers.md`. This page is what an agent needs to read and test it.

## What a device gets

- At startup the engine matches the GPU's renderer name against the GPU database
  (`engine/core/device/gpu_tiers.json`): PCI ids, then the longest contained name, then a family
  pattern, then a vendor default, else a heuristic from memory and cores. The result is a tier,
  Low, Medium, High or Ultra, and a one-line reason.
- A player applies that tier's overrides (Project Settings > Quality > Device Tiers). By default there
  are none, and heat changes nothing. For the usual cuts on weak and hot devices set
  `quality.device_preset` `recommended`, then change the cells that need it.
- **The editor applies none by itself**: in edit mode and in Play without a simulation, the project's
  values render. `get_device_info` still reports what this machine detects.
- A tier only lowers quality. Its cells cap the project's or the scene's value; an empty cell
  (`null`) inherits. An empty table draws the same on every tier.
- Four cells replace the platform's default of an automatic setting instead, and never a value the
  scene or the project chose: `lighting_quality` (Light Mode `automatic`), `contact_shadows`,
  `vfx_quality` (Render Mode Auto), `title_art_quality` (Quality auto). To draw the same on every
  device leave them `null`.

## Tools (group `device`)

- `get_device_info`: `gpu`, `backend`, `vendor`, `memory_mb`, `cores`, `detected_tier`, `rule`
  (`project` a rule of the project, `device`, `name`, `family`, `vendor`, `heuristic`), `reason`, `tier`, `tier_applied`,
  `tier_source` (`none`, `simulated`, `forced`, `simulated_phone`, `set`, `detected`), `platform` (the family whose table
  applies), `quality_platform` (the platform whose quality defaults apply), `thermal_state`, `thermal_response`, `thermal_response_enabled`, `recovery_seconds`,
  `low_memory_warnings`, `texture_mip_drop`, `applied_overrides` (`{setting, value | factor |
  extra_mips, source: tier | thermal | memory}`), `lod_bias`, `shadow_lod_bias`, `upload_budget_mb`,
  `deferred_uploads`, `playing`, `simulation`, `driver`, `quirks` (`{name, reason, source: rule |
  forced_on}`), `quirks_forced_off`. GPU quirks are driver workarounds that change how a frame is made,
  never what it shows; force one with `JASPERENGINE_GPU_QUIRKS=<name>:on|off` (an editor's environment)
  or a player's `--gpu-quirk`. With a platform or tier simulated, `differences` (`{id, kind: missing |
  gameplay | look | memory | speed, here, there, setting, not_in_play}`) lists what the game does
  differently there than on this computer.
- `set_device_simulation`: `tier` (`auto`: the project's `quality.forced_tier` of the platform, else the
  simulated phone's, else none), `platform` (`windows`, `macos`,
  `linux`, `android`, `ios`, `web`; `auto` is the simulated phone's, else this computer's; `desktop` is this
  computer, `mobile` the simulated phone's, else `android`), `thermal_state` (`device` is the machine's). It is
  an editor preference (not undoable), applied in Play. While playing it replies with
  `get_device_info`'s fields two frames later.

A simulated platform also brings, with no tier, the quality the project gives it: shadows, Light Mode's
Automatic, fog and clouds, foliage, terrain layers, Mobile PBR Tier, HTML UI MSAA's Auto and 3D titles.

## Platform Defaults

`quality.platform_defaults` is what a quality setting nobody set is worth: `equal` (new projects: one value on
every platform, chosen with phones in mind) or `per_platform` (projects from before it: phones and the web get less
than computers). To make an existing game look the same everywhere, set `equal`: one undo step, and what
the project set itself stays. A row of `differences` that names a `setting` can be equalized alone: give that key
the value this computer's key has. Memory limits stay per platform; build_project names the scenes over them.

## Editing the table

`get_project_settings` / `set_project_settings`, each change one undo step (`undo` scope `project`):

| Key | Value |
|---|---|
| `quality.device_preset` | `off` (default: every cell empty, no thermal response, no mip on low memory) or `recommended` (fills the empty cells on every family: cuts on Low and Medium, the automatic settings on each tier, thermal response on for mobile, `quality.low_memory_mips` 1; cells already set stay); reads `custom` otherwise |
| `quality.device_tiers.<desktop|mobile|web>.<low|medium|high|ultra>` | object of cells, merged in; `null` inherits |
| `quality.device_detection.rules` | the whole ordered list; the first rule that holds picks the tier, before the engine's GPU list: `{"tier": "low", "platform": "android", "gpu": "adreno 6[0-3]\\d, mali g57", "vendor": "qualcomm", "memory_from_mb": 0, "memory_to_mb": 3800, "cores_from": 0, "cores_to": 0}`; only `tier` is required, with a platform or a condition. Check it with `get_device_info` `test` |
| `quality.device_detection.thresholds.*` | an unknown GPU: `mobile_low_mb` 3072, `mobile_medium_mb` 6144, `mobile_unknown` `medium`, `web_low_mb` 4096, `desktop_medium_cores` 2 |
| `quality.lod_bias`, `quality.shadow_lod_bias` | 0.05..8, default 1 |
| `quality.thermal_response.<family>` | bool; default off |
| `project_notices.<id>` | answers a notice of an upgrade (`notices` in `editor_status`, `open_project`) once the user chose: `restore` presses its button (if it has one), `dismiss` leaves the project as it is |
| `quality.fixed_resolution.height`, `.width`, `.filter` | pixels every scene without a `fixed_resolution_enabled` of its own draws at; height 0 (default) is off, width 0 follows the view; `linear` or `nearest` |
| `quality.low_memory_mips` | 0..2, default 0: mips streamed textures give up at most after low-memory warnings |
| `graphics.upload_budget_mb.<family>` | 1..1024 MB; 32 desktop, 8 mobile, 6 web |

Cells: `render_scale` (0.1..1), `msaa_samples` (1, 2, 4), `shadow_quality` (`low`..`ultra`),
`shadow_distance` (m), `lod_bias`, `shadow_lod_bias` (factors), `lit_quality` (`standard`, `high`),
`texture_quality` (mips dropped, 0..3), `bloom`, `ssao`, `volumetrics` (`false` turns off; `true` is
refused), `target_frame_rate`, `max_pixel_lights`, `particle_budget`, `cavity_samples` (4, 8, 16:
caps Cavity's World samples), `max_decals` (1..4096: caps the runtime decals' pool), `lighting_quality` and `title_art_quality`
(`low`, `medium`, `high`), `contact_shadows` (`off`, `half`, `full`), `vfx_quality` (`baked`, `live`).

For CORTAO, `ssao_quality` caps the scene's request at `low`, `medium` or `high`
(8, 12 or 16 samples, reported as 0, 1 or 2 in `applied_overrides`). The preset sets
`low` on Low and `medium` on Medium. On Low it also sets `ssao:false`, disabling Classic and CORTAO.
To allow CORTAO at 8 samples on mobile Low, inherit `ssao` and keep that cap.

```json
{"values":{"quality.device_tiers.mobile.low":{"ssao":null,"ssao_quality":"low"}}}
```

Check what ran with `get_render_stats {view:"game"}` under `ssao` (`jasper://docs/lighting`).

## Testing a tier in Play

1. `set_device_simulation {tier: "low", platform: "mobile"}`
2. `play {action: "start"}`, wait a few frames
3. `get_device_info`: `tier_applied` true, `applied_overrides` lists the cells
4. `get_post_processing_status`: `render_scale_applied` is the tier's scale (a new uber variant
   builds first: poll)
5. `screenshot {view: "game"}`; change the tier and compare
6. `play {action: "stop"}` ends the simulation (the toolbar keeps it for the next Play)

Thermal: with `quality.thermal_response.<family>` on, `set_device_simulation {thermal_state: "serious"}` applies `quality.thermal_serious.*`,
`critical` `quality.thermal_critical.*`: `render_scale` (per cent, default 80; 0 leaves it),
`max_frame_rate` (default 30; 0 caps nothing), `lower_tier` (bool, on at Critical: the tier below's shadow
and post-processing cells); heat never goes under `quality.thermal_min_render_scale` (per cent, default
50). Going back to `nominal` recovers one state per `quality.recovery_seconds`
(default 30), and so does a mip lost to a memory warning.

## Lua

```lua
Device.setTier(DeviceTier.Low)
local reason = Device.tierReason
Device.onThermalStateChanged = function(state)
    if state == ThermalState.Critical then
        Log.print("critical: " .. Device.gpuName)
    end
end
```

`Device.tier`, `Device.gpuName`, `Device.tierReason`, `Device.tierApplied`, `Device.tierForced`, `Device.thermalState`,
`Device.setTier`, `Device.resetTier`, `Device.setFixedResolution`, `Device.resetFixedResolution`, `Device.onThermalStateChanged`, `Device.onLowMemory`.

## Players and builds

- `--device-tier=low` (a player's command line, `?device-tier=low` on the web) picks a tier.
- A player's log has the decision: `Device tier: <gpu>, rule <kind> (<rule>), tier <Tier>`.
- Thermal and memory changes are logged: `Thermal state: ...`, `Thermal response: ...`,
  `Low memory (warning n): ...`.
