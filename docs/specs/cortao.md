# Screen Space Ambient Occlusion with CORTAO

**Proposal.** Keep Classic as the default. Prototype CORTAO as a second method in the existing
Scene Inspector. In six synthetic views the split-filter prototype cut still-image error by
27–52%. On a one-pixel camera pan, it showed 2.4 times the variation of Classic on stairs
and 3 times on rails.
No runtime, project format or tool has changed in this study.

[Evidence](#measured-outside-the-engine) · [Artist workflow](#artist-workflow) ·
[Agent trial](#how-an-agent-tries-it) · [Shipping checks](#7-acceptance-criteria-for-a-port)

## 1. Goal

Give an artist better contact shading on stairs, thin railings and angled faces, with one way
for both an artist and an agent to answer “What did this camera actually draw?” A project
that already uses AO keeps its look until its author chooses another method.

CORTAO stands for Circular Occluder Ray-Traced Ambient Occlusion. It turns nearby points
in the depth buffer into small disks. A lookup table tells which directions each disk
blocks. When two disks block the same direction it counts only once. The result estimates
how much ambient light reaches the surface. This works without hardware ray tracing.

## 2. Scope

- Keep the existing screen-space visibility texture and the rules for lighting, cameras and
  Device Tiers. Deliver scalar visibility first. White means fully open.
- Start with a fixed 16-ray table and 12 geometry samples. Measure 8 and 16 samples before
  exposing more presets. A sample tests one disk against all 16 directions.
- Leave Cavity, contact shadows, material AO, baked lighting, vertex painting, Title Art AO
  and Post-processing Volumes independent. An AO change must leave a user's post stack intact.
- Defer bent normals, temporal accumulation, a depth pyramid, half resolution and any
  backend-specific optimization. Bent normals need an indirect-light consumer, filtering,
  fallback rules for fully blocked pixels and a material budget. Screen space still misses
  hidden and offscreen geometry.

### Pairing with baked AO

For static contacts, [Baked Ambient Occlusion](../baked-lighting.md#baked-ambient-occlusion)
traces rays against geometry and stores visibility per vertex. A camera's depth buffer
misses hidden surfaces, so saving a CORTAO frame would tie the result to that view.
Keep the bake usable with screen AO disabled. Use real-time AO for moving contacts and
compare the two effects together on a static crease, where multiplying both visibility
terms can darken it twice.

For finer detail on sparse geometry, a future texture baker could trace the same scene
from each covered UV texel. Exporting interpolated vertex colors to a texture retains
the original vertex spacing. A texture bake would need charts without overlaps, padding
and a material assignment step. It can be evaluated independently of the CORTAO port.

## 3. Current state

**Inferred from JasperEngine `fc5f9ab367`.** The current producer can be replaced without
changing how the lighting model interprets occlusion.

| Where | Consequence |
| --- | --- |
| [SceneSettings.h](../../engine/core/SceneSettings.h#L599), [Scene.cpp](../../engine/core/Scene.cpp#L724), [InspectorWindow.cpp](../../editor/window/InspectorWindow.cpp#L15282) | Off by default. Radius 0.5, Intensity 1, Bias 0.025. Enabling AO reloads mesh variants. The Inspector currently nests AO under Lights. |
| [RenderSystem.cpp](../../engine/core/subsystem/RenderSystem.cpp#L22749), [QualityResolver.cpp](../../engine/core/device/QualityResolver.cpp#L286) | Each camera starts with a white AO binding. The view's main world camera can render AO before colour. Low disables it by default. AO runs independently of the view's Post-processing toggle. |
| [renderSSAO](../../engine/core/subsystem/RenderSystem.cpp#L13372), [ssao.frag](../../engine/shaderlib/ssao.frag), [ssao_blur.frag](../../engine/shaderlib/ssao_blur.frag) | A 32-point rotated hemisphere kernel uses SSR depth and normals when available. Otherwise it reconstructs the normal from four neighbouring depths. A 4×4 box over offsets −2 through +1 can mix across silhouettes. This baseline differs from GTAO. |
| [Mesh variant selection](../../engine/core/subsystem/RenderSystem.cpp#L5163), [mesh.frag](../../engine/shaderlib/mesh.frag#L670) | Eligible Lit surfaces multiply indirect diffuse and specular by visibility after material, vertex and terrain AO. Baked bounce participates. Direct lights are added later. Unlit, manifest and transmission paths can have no receiver even when an AO pass ran. |
| [composite.frag](../../engine/shaderlib/composite.frag#L313), [user pass binding](../../engine/core/subsystem/RenderSystem.cpp#L15554) | SSR uses the same visibility for the reflection replacement. Custom post shaders can read `u_ssaoTexture` including RGB. A late full-screen darkening pass would also darken direct light and break this agreement. |

## 4. Reference and evidence

### What to reuse

[Daniel Isheden's CORTAO 1.0.3](https://github.com/theagentd/CORTAO/tree/420b168d88dd6f9276077ba62f3711cac9d7b46c)
is [MIT licensed](https://github.com/theagentd/CORTAO/blob/420b168d88dd6f9276077ba62f3711cac9d7b46c/LICENSE).
The [published comparisons](https://github.com/theagentd/CORTAO/blob/420b168d88dd6f9276077ba62f3711cac9d7b46c/README.md#benchmarks)
use GTAO, an RX 7900 XT at 4K and temporal filtering. Upstream supplies no temporal resolver.
No equivalent scene TAA path was found in Jasper. Those timings cannot price this port.

| Reference at `420b168` | Decision |
| --- | --- |
| [CORTAOMainPass.h](https://github.com/theagentd/CORTAO/blob/420b168d88dd6f9276077ba62f3711cac9d7b46c/src/shaders/CORTAOMainPass.h#L185-L339) | Adapt the projected spiral, disk sizing, slope correction, inward offset, tangent-space mask lookup and bit union. Retain the analytic ray test as a development comparison. Quantized table cells need their own exact test. |
| [Occluder tables](https://github.com/theagentd/CORTAO/tree/420b168d88dd6f9276077ba62f3711cac9d7b46c/tables/occluder) | Use only `24x24x16x16_R16_UINT.bin`, 18,432 bytes, SHA-256 `d1796d1b1596f3681745d109940ad5f3d1b74d12ec2c8e81e0b3a077747e23b5`. The generator assigns each ray its nearest cell even at very small radii. Preserve those bits. |
| [Parameters](https://github.com/theagentd/CORTAO/blob/420b168d88dd6f9276077ba62f3711cac9d7b46c/src/CORTAOParameters.h#L130-L179), [prepass](https://github.com/theagentd/CORTAO/blob/420b168d88dd6f9276077ba62f3711cac9d7b46c/src/shaders/CORTAOPrepass.h#L73-L116) | Take the projected pixel bias and screen cap. Use Jasper's projection and explicit sky check. Start at LOD 0. The reference packs normal bits into linear depth and selects a child when reducing mips. Averaging those words destroys them. |
| [Filter](https://github.com/theagentd/CORTAO/blob/420b168d88dd6f9276077ba62f3711cac9d7b46c/src/shaders/CORTAOFilterPass.h#L130-L235) | Reuse the idea of rejecting taps at surface breaks. Its sparse gathers, four outputs per invocation and assumed later temporal filtering do not fit the first port. |

For a port, keep the full upstream copyright and permission notice beside the adaptations and
table, record the pin, paths and transformations in `NOTICE.md`, and cover both notice writing
and `copyLicenses` in [Exporter.cpp](../../editor/Exporter.cpp#L8912). If every prebuilt player
links table bytes, every such distribution needs the notice even when the project omits AO
shaders. Follow `tools/gen_ltc_lut.py` for a pinned, reproducible conversion with a hash check.
This proposal adds no upstream code or data to the repository.

### Measured outside the engine

**Verified in isolated software tests.** A scratch C++ ray caster supplied matched depth, normals
and reference visibility to Chrome 156 WebGL2 on ANGLE/SwiftShader. Jasper's
[shadercompiler](../../engine/libs/shadercompiler/CMakeLists.txt) compiled the actual
`fullscreen.vert`, `ssao.frag` and `ssao_blur.frag` and experimental GLSL 450 passes.
The test bound their emitted ES 300 programs directly. This checks shader arithmetic in
isolation. It does not exercise sokol submission, editor state, a real game's shading or
hardware speed.

- Three arrangements of analytic boxes and spheres, each perspective and orthographic,
  512×288, 666,632 visible pixels total. Single layer of packed RGBA8 depth with near/far
  0.1/100, 8-bit octahedral normal coordinates, RGBA8 intermediate targets. Classic uses the
  GCC kernel sequence seeded with 1337 and its normal-texture path. All main comparisons use
  radius 0.5, intensity 1 and Classic bias 0.025. CORTAO also caps screen radius at 20% of
  height, which can shorten the search in the foreground.
- For each visible point, the reference counts unblocked cosine-weighted directions among
  1,024 deterministic rays up to 0.5 world units against the full geometry. Surfaces are
  convex, so the originating primitive is excluded. Score linear visibility in [0,1] before
  lighting, with sky excluded. Lower root mean square error (RMSE) is better.
- **Classic + edge** keeps the original estimator and uses the centered 5×5 surface filter.
  **C12** uses 12 samples, 16 rays, fixed per-pixel hash and a 3×3 surface filter.
  **Tiled** uses a repeating 4×4 pattern with the centered 5×5 filter. **Split** uses the
  tiled estimator and two five-tap passes. All are experiments.

| View | Classic | Classic + edge | C12 | Tiled | Split |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stairs and spheres | .17003 | .16952 | .12625 | .12383 | .12387 |
| Thin rails | .23210 | .23279 | .14462 | .13914 | .13914 |
| Angled walls | .17434 | .17533 | .08657 | .08314 | .08312 |
| Orthographic stairs | .19498 | .19559 | .13596 | .13186 | .13185 |
| Orthographic rails | .19045 | .19701 | .11395 | .11092 | .11091 |
| Orthographic walls | .18183 | .18560 | .11395 | .11070 | .11070 |

The split prototype reduced still RMSE by 27–52% against default Classic in these views.
A separate art adjustment to Classic (radius 1.5, intensity 1.5) scored .12175 on stairs,
narrowly beating Split there, and .26433 on rails. A single stronger look did not transfer.
An empty plane remained fully open with Split. All 23 shader outputs of the stairs case
repeated byte-for-byte when the camera stayed still.

**Motion is the release risk.** Shift the orthographic camera along its right axis, compare
the same points after reprojection, exclude a 64-pixel border and reject changed primitive IDs
or depth differences above 0.0001. Values are RMS change of visibility, lower is steadier.

| Movement | Matched points | Classic | C12 | Tiled | Split |
| --- | ---: | ---: | ---: | ---: | ---: |
| Stairs, 1 pixel | 61,421 | .00712 | .03749 | .01662 | .01702 |
| Stairs, 3 pixels | 61,418 | .00694 | .05751 | .01674 | .01711 |
| Rails, 1 pixel | 60,190 | .00821 | .05951 | .02420 | .02444 |

A stable seed kept the idle camera steady. Movement still exposes a different pattern at
each point. Contrast explains part of the gap on stairs. Dividing one-pixel RMS change
by mean foreground darkness (1 minus mean visibility) gives .122 for Classic and .149 for
Split on stairs, .101 and .332 on rails. The rails remain the harder case even after that
adjustment. Test matched-brightness results, fractional movement and the finished Lit frame
before judging perceptual shimmer. These small synthetic views cannot predict a production win.

**Verified portability checks.** Eleven shader pairs including the two Classic controls
cross-compiled and reflected for GLSL 410, ES 300, SPIR-V, HLSL 5 and MSL 2.1 for macOS
and iOS, 66/66. Only the ES programs ran in the comparison. A separate table test read
9,216 cells on each of Mesa GL 4.1, Mesa ES 3.0 and WebGL2, with zero RGBA8 mask or
population-count mismatches. The negative control storing normalized masks in R16F on
ES changed 1,753 of 9,216 masks. Backend code generation gives no native device timings or
guarantee that every target driver accepts the output.

## 5. Requirements

These are proposed contracts for implementation.

### Rendering and platform

- **R1.** Keep `ssaoEnabled`, Classic key zero, `USE_SSAO` (mesh property `Sao`, bit 21),
  `currentSSAOTexture` and its `(V,V,V,1)` output. Choose a producer before opaque colour
  shading at [renderCameraPass](../../engine/core/subsystem/RenderSystem.cpp#L22749).
  Nonparticipating cameras bind white. Count actual draws separately from requested settings.
- **R2.** Resolve colour dimensions, viewport origin and GL flip consistently for AO, Lit,
  SSR and custom passes. [lightingViewportInfo](../../engine/core/subsystem/RenderSystem.cpp#L2068)
  and `renderSSAO` use view or fixed dimensions. The
  [colour viewport](../../engine/core/subsystem/RenderSystem.cpp#L22784) also considers render
  scale, RTT and letterboxing. At 0.85 scale, dividing by the unscaled width could map
  the centre to 0.425. The expected coordinate is 0.5. Reproduce this risk before
  changing any shared Classic mapping.
- **R3.** Require depth and normals for the same visible geometry, view and dimensions.
  Reuse [Cavity's matching logic](../../engine/core/subsystem/RenderSystem.cpp#L22653)
  even when no user shader requests scene depth. Use valid SSR attachments 0 (depth),
  1.rg and 3.gb (view-space `octDecode16`) when no visible G-buffer mismatch exists.
  Otherwise share one opaque depth prepass with the `Cvn` normal attachment. Decode its
  [world-space normals](../../engine/shaderlib/includes/depth_normals.glsl), transform
  by `mat3(view)` and check alpha validity. Rebuild missing normals from the nearer
  valid neighbour on each axis using [cavity.frag](../../engine/shaderlib/cavity.frag#L68).
  Skip unusable occluders and emit white for invalid receivers. Measure a separate normal
  preparation draw if a per-tap fallback becomes expensive.
- **R4.** Share `Cvn` program readiness, prepass demand and release with Cavity. Today
  [updateCavity and releaseCavityTargets](../../engine/core/subsystem/RenderSystem.cpp#L13550)
  own them. A method switch may change depth programs once. A quality switch must leave
  mesh programs alone. Never enable Cavity shading just to request normals. Coordinate
  allocation with the depth readers in [renderPostProcess](../../engine/core/subsystem/RenderSystem.cpp#L15554).
  A created framebuffer can contain a previous frame. Track which pass wrote it this frame.
- **R5.** Use fullscreen triangles through sokol on GL 4.1, GLES3/WebGL2, D3D11, Metal and
  Vulkan. Cover Windows, Linux, macOS, Android, iOS and HTML5. Use explicit `textureLod`,
  float-only parameter blocks and high-precision integer locals. No compute, storage image,
  gather, subgroup, push constant, FP16 or temporal history requirement.
- **R6.** On disable or tier suppression, perform no AO draw, allocation, upload, readback
  or per-object work. Retire held AO resources across primary and secondary views. Preserve
  depth or normals still in use elsewhere. Clear stale state on resize, context loss and
  camera replacement. Only switch to a complete, ready producer and filter. While pending,
  redraw using a compatible ready method or use white. On failure report Classic fallback
  if available, otherwise inactive. Never reuse visibility from a previous frame or silently change
  an authored value.

### Performance

- **R7.** Budget the prototype at full *internal* resolution. One evaluation plus a single
  25-tap filter or two five-tap passes. Count geometry and input preparation separately.
  Use an R8 nearest raw target, optional R8 intermediate and RGBA8 linear-filtered final,
  unblended and depthless. At 1920×1080 these total 9.89 or 11.87 MiB per view, plus
  a 36 KiB table per shared owner. A new RGBA8 normal attachment adds 7.91 MiB. Include
  geometry depth, Z and alignment separately in hardware measurements. Use the
  [dynamic pipeline pattern](../../engine/core/subsystem/RenderSystemLighting.cpp#L745).
  [PIP_EFFECT](../../engine/renders/sokol/SokolObject.cpp#L1109) assumes RGBA8 and depth.
  Avoid calling [ensureSSAOFramebuffers](../../engine/core/subsystem/RenderSystem.cpp#L13323)
  just for depth because it also allocates the Classic outputs.
- **R8.** Proposed promotion gate at 1280×720 on a mid-tier mobile device and a WebGL2
  laptop, and at 1920×1080 on desktop. Compare against Classic on the same captured path
  with SSR on and off, fixed exposure, fixed scale and warmed shaders. Target no increase
  over Classic in full-frame p95 at a preset that cuts reference RMSE by at least 20% in
  the rails and angled scenes. Budget zero steady-state CPU allocations and at most
  0.1 ms additional CPU submission time per view at p95. Report absolute times and device
  details. Hardware results are still needed to evaluate these proposed thresholds. Ten
  filter taps across two passes and 25 in one pass refer to spatial locations. A tap can
  fetch depth, normal and visibility separately.

### Artist workflow

For a staircase, compare the floor at each riser and the open space behind the handrail.
Set the reach with Radius, adjust darkness with Intensity, then pan the camera. Increase
Quality only if the moving image improves at an acceptable cost. Leave the scene on
Classic if its steadier result suits the shot better.

- **R9.** Keep the Scene Inspector section discoverable for a 3D scene, including when
  Lights is Off. Show `Screen Space Ambient Occlusion (SSAO)`, an Enabled checkbox and the
  rows below. Keep the existing reset controls. One drag or preset selection is one undo
  step through [ScenePropertyCmd](../../editor/command/type/ScenePropertyCmd.h).
  Switching methods preserves hidden values. Never change lights, a volume or a tier for
  the artist.

| Inspector row | Artist intent | Scene key and initial value |
| --- | --- | --- |
| Enabled | Pay for the effect only when wanted | `ssao_enabled = false` |
| Method | Classic preserves the current look. CORTAO targets angled contacts and thin geometry. | `ssao_method = classic` |
| Radius | Reach in world units. Larger values include more distant geometry. | `ssao_radius = 0.5` |
| Intensity | Strength of the contact shading | `ssao_intensity = 1` |
| Bias, Classic only | Move the rejection threshold to reduce self-shadowing | `ssao_bias = 0.025` |
| Quality, CORTAO only | Low / Medium / High trial presets use 8 / 12 / 16 geometry samples with 16 mask rays. Expose only presets that pass the motion and device checks. | `ssao_quality = medium` |
| In Use | Show view, method, resolution and measured activity, or a specific reason | Read-only, from the last matching frame |

- **R10.** Give the artist a momentary **Hold to compare** that bypasses screen AO in
  that view using neutral white for every consumer. Release, lost focus or a view change
  restores it. Label this a look comparison since it need not save GPU time. **Inspect AO**
  opens the matching raw or resolved pass in the existing Frame Debugger. Neither action
  dirties the scene or records undo. Keep `ssao_debug` compatible. It shows the filtered
  texture on receiving Lit surfaces and is unsaved, though the existing property command
  can dirty the scene. The [Material draw mode](../../editor/render/SceneDrawModes.cpp#L65)
  shows material AO. SSR's Occlusion preview combines occlusion sources.
- **R11.** Explain [Low tier suppression](../../engine/core/device/DeviceSettings.cpp#L235)
  inline, for example “Game · Off on Low · Check Game → Device”. Differentiate an
  unavailable frame from a valid white mask. Only claim “No Lit receiver” if counted.
  If active Cavity valleys also darken a crease, suggest comparing with that effect off.
  Render no advice for unrelated inactive effects.

### Agent workflow and data

- **R12.** Extend the existing scene settings, Lua and CLI. Keep AO at scene scope. Use
  [Catalog.h](../../editor/Catalog.h#L899) for get/default/set, enum options in
  `editor/mcp/McpValues.cpp` and [SceneTools.cpp](../../editor/mcp/tools/SceneTools.cpp#L1108)
  for validation and readback. Expose options and applicability through `detail`. Validate
  the whole AO edit before one `MultiPropertyCmd`. Reject bad enum names and nonfinite
  parameters with the offending key and valid choices. Require positive CORTAO radius and
  exponent. Preserve existing Classic values outside slider ranges.
- **R13.** Add `ssao` to [get_render_stats](../../editor/mcp/tools/ProfilerTools.cpp#L352)
  using the view-tag lookup used by LOD. Feed the Inspector from that same snapshot.
  Include frame, camera, requested method, effective method, sample count, actual draws,
  dimensions, normal source, raw and final pass labels, and a reason when suppressed,
  pending or using a fallback. Once the view changes, invalidate its old data. Distinguish
  a ready buffer from an actual Lit draw consuming it. No new MCP tool.
- **R14.** Bind `scene.ssaoMethod = SSAOMethod.CORTAO` and
  `scene.ssaoQuality = SSAOQuality.MEDIUM` beside
  [scene.ssaoEnabled](../../engine/core/script/binding/CoreClassesLua.cpp#L4995).
  Preserve the existing properties. Register enums, Lua conversions and API metadata.
  CLI `call` shares the registry. Use a single live editor session or `batch` for a trial.
- **R15.** Add optional `ssaoMethod` and `ssaoQuality` with explicit missing-field resets
  to Classic and Medium on load, including Play restore. Keep the four existing saved
  keys unchanged in [Stream.cpp](../../editor/Stream.cpp#L5875), leave debug unsaved,
  register enum keys in `editor/StreamSchema.cpp` and preserve unknown values. No YAML
  version bump. The [cooked settings](../../engine/core/serialization/SceneSettingsCodec.cpp#L198)
  are positional. Append bounded enums after the last tail with an `atEnd()` guard on read.
  Never insert between Bias and SSR. Follow the [cooked layout convention](../../engine/core/serialization/CookedScene.h#L42)
  for the next free format and content minor (1.16 at the studied commit). Leave the
  prefab GUID floor at 1.15. Check player metadata and both export modes.

## 6. Design decisions

### The candidate to take into Jasper

1. Reconstruct view position using the logical inverse projection, `2 × depth − 1` and
   [depth_util.glsl](../../engine/shaderlib/includes/depth_util.glsl). Reject UV outside
   [0,1), background depth ≥1 and invalid homogeneous divides explicitly. Use the direction
   to the camera for perspective and +Z for orthographic. Signed or zero orthographic view
   depth can be valid. Do not copy the sign-based upstream sky inference. Clamp radius for
   both projections and offset the receiver along its normal by the projected half-pixel
   diagonal. Preserve `ssao_bias` exclusively for Classic.
2. Spiral over the projected neighbourhood. For sample `i` of `S`, the ring boundaries
   are `u = (i/S)^1.75` and `v = ((i+1)/S)^1.75`. Dither between them. Reject samples
   behind the receiving plane, at zero separation or beyond the effective world radius
   `R`. Scale the apparent disk radius by
   `R × sqrt(v²−u²) / (distance × sqrt(max(dot(sampleNormal, viewDirection), 0.25)))`.
   Use the reference inward offset with backface threshold 0.5 and boost 0. Guard the
   tangent basis and sphere-map south pole.
3. For each disk, look up the mask using its tangent-space direction and apparent radius.
   Use [createTexture3D](../../engine/renders/sokol/SokolTexture.cpp#L613), linear RGBA8,
   nearest sampling and clamp. Store low and high bytes in R and G, round after multiplying
   by 255, then combine with shifts. OR all masks to count each blocked direction once.
   Use explicit integer population count by shifts and masks on ES 300. Apply the existing
   intensity exponent to saturated `1 − popcount(mask) / 16`. Track the 36 KiB texture
   explicitly in VRAM accounting.
4. Start with the tiled experiment. For local pixel `(x,y)` modulo 4, use `k = x + 4y`.
   The sample rotation (turns), radial dither and ray rotation (turns) use the fractional
   parts of `(7k + 0.5)/16`, `(5k + 0.5)/16` and `(3k + 0.5)/16`. Alternate spiral
   handedness by checkerboard parity in perspective. Filter horizontally then vertically
   with weights `[0.5, 1, 1, 1, 0.5]`. Multiply each by
   `exp2(−2 × e² − 16 × max(0, 1 − dot(n0,n1)))`, where `e` is the larger absolute
   distance to either tangent plane in local pixel widths. Renormalize valid taps.
   Test thin gaps, corners and visible repeating patterns. Keep the one-pass filter
   as a benchmark, since a second pass costs bandwidth on tile GPUs.

### How an agent tries it

**Available now.** Read `get_scene_settings` with explicit names to include defaults.

~~~json
{"names":["ssao_enabled","ssao_radius","ssao_intensity","ssao_bias","ssao_debug"],"detail":true}
~~~

**Proposed.** Add `ssao_method` and `ssao_quality` to that query once supported.
Keep radius and intensity when switching an existing scene. One `set_scene_settings` call
for a trial would take the following arguments.

~~~json
{"settings":{"ssao_enabled":true,"ssao_method":"cortao","ssao_quality":"medium"}}
~~~

**Proposed readback.** After a new frame, `get_render_stats {"view":"game"}` could return
this fragment when the selected device tier suppresses AO.

~~~json
{
  "ssao": {
    "frame": 217, "camera": 42, "requested": "cortao", "quality": "medium",
    "effective": "off", "reason": "tier_disabled", "draws": 0,
    "next": "Check get_device_info for the active tier and simulation."
  }
}
~~~

**Verification with existing tools.** Bring the intended view forward with `screenshot`.
Check `get_gpu_passes` for that view. Capture the matching pass, for example
`capture_pass_output {"view":"game","pass":"ssao blur","mode":"r"}` for Classic.
Use distinct labels such as `ssao cortao` and `ssao cortao resolve` for the new path.
A preview samples a subsequent draw and can be downscaled. Use full-resolution readback
for pixel scoring. Compare the shaded view too. If the goal was a trial, use the returned
`undo.id` as `expect_top_id` on `undo` with the same scene. If the next step changed,
stop and inspect history. Device simulation applies in Play. Capture and restore the
previous `get_device_info.simulation` when testing multiple tiers. Never silently change
a project's tier policy to force a successful screenshot.

## 7. Acceptance criteria for a port

| ID | Requirements | Check before shipping |
| --- | --- | --- |
| AC1 | R1, R3, R6 | Extend `SSRCompositeGpu.ScreenOcclusionWeighsTheSwap` and terrain-hole coverage. Same visibility for Lit, custom RGB post input and SSR. No change to direct-only light, emission, UI or unrelated cameras. Compare Classic goldens byte-for-byte. |
| AC2 | R2–R6 | Extend `CavityGpu.ScaledAndFixedResolutionsApplyAlongTheWholeEdge` with asymmetric geometry, 0.5 and 0.85 scale, odd sizes, nonzero origins, off-centre and orthographic cameras, RTT and MSAA. Toggle SSR and Cavity, including a mismatching depth fork. One matching prepass, valid normals, no inverted Y or stale frames. |
| AC3 | R4–R8 | Extend `CavityGpu.DisabledCostsNothing` and `PrepassGainsTheNormalsAttachmentOnlyWithCavity` with separate Classic and CORTAO cases. Verify no AO work when off, no duplicate classic allocations, correct cleanup on tier switches, failed shader creation and view destruction. Round-trip all 9,216 masks on hardware. |
| AC4 | R7–R8 | Repeat the table and motion checks in engine using linear readback. Include foreground rails, grazing walls, terrain, foliage, silhouettes, zoom, camera cuts and slow pans. At a floor/wall corner, compare against `1 − (acos(t) − t sqrt(1−t²))/π` for `t = clamp(distance/R,0,1)` away from boundaries. Require unchanged static images, no visible repeating pattern and matched-brightness Lit motion no worse than Classic before promoting a default. |
| AC5 | R7–R8 | Record at least 120 valid frames after warm-up per condition. Use `capture_profile {"frames":120,"gpu":true}`, `get_gpu_passes` with the returned `capture_id` and `get_vram_report {"group_by":"owner"}`. Include added input cost. Preserve unavailable timings as unknown. Metal encoder spans overlap. Check GL/Vulkan goldens, actual GLES/WebGL2, D3D11 and Metal devices, web and Android builds, and prebuilt and Compile smoke exports. |
| AC6 | R9–R14 | In a scratch editor, compare Scene and Game and capture both. Test drag undo, reset, bypass cancellation, Low and a visible fallback. Extend `tools/mcp/tests/test_scene.py`, `test_profiler.py` and `test_device.py` for atomic rejection, active view, pass inspection, tier explanation and guarded undo. Test Lua in Play and a stripped export. |
| AC7 | R14–R15 | Extend `CookedSceneTest.cpp`, `DeviceTierVariantsTest.cpp` and closed-scene shader key tests. Load pre-change and new records, restore Play, round-trip both methods, switch via Lua and C++ with runtime compilation disabled, check credits and unchanged old scenes. |

## 8. Dependencies and implementation order

1. **Renderer experiment.** Reuse the Cavity and SSR inputs above and instrument the
   existing frame passes. Resolve the motion and device gates before committing to presets.
2. **Shader reachability and persistence.** The [mesh key](../../engine/core/pool/ShaderPool.cpp#L898)
   already uses 64 bits. Put method and compile-time sample choices on `SSAO` and filter
   choices on `SSAO_BLUR`. Give each property a short name and count or normalization
   strips it. Route through [ShaderVariantCompiler.cpp](../../engine/core/shader/ShaderVariantCompiler.cpp#L707)
   and invalidate affected caches. Collect fallback and reachable variants in both
   [Project.cpp](../../editor/Project.cpp#L5069) and
   [ShaderVariantCollector.cpp](../../editor/shader/ShaderVariantCollector.cpp#L1801).
   Extend script discovery to AO enable, method and quality in Lua and C++. Account for
   both depth states and all reachable quality settings in closed scenes and prefabs.
   Keep the existing `ssao` tier override off/inherit. New tier caps would need collector
   signatures and closed-scene cache invalidation.
3. **Authoring and verification.** Land the tested choices with Inspector, Lua, MCP,
   screenshots and export evidence. Add an MCP eval that catches a material AO capture
   or an agent overriding Low to hide suppression. Update the agent guide and regenerate
   tool docs if definitions change. Check the existing tool budget.

## 9. Risks and default decision

**Proceed with the port experiment. Keep Classic as the compatibility path.** A wider
radius alone can improve some scenes today. The strongest reason to add CORTAO is how it
handled thin and angled geometry across views. The strongest reason to wait on making
it standard is motion. If the measured advantage disappears at mobile cost, keep the
current default and defer the public selector. If movement remains distracting, evaluate
the sampling and spatial filter before taking on a new temporal renderer.
