# Baked probes and indirect lighting: Baked Reflection Probes, Light Probes, Baked Indirect

**Wave / Depends on.** Rendering (spec-first). It builds on S105 (`docs/specs/S105-baked-dynamic-lighting.md`:
the bake, the `.lightbake` asset, the RGBA8 array texture, the Lighting window and the `lighting` tool group),
S14 (the texture cook), S03 (atomic writes), S04 (asset identity), S06 (jobs), S99 (Gradient ambient, job
estimates) and S31 (the MCP budget). No spec depends on it.

**Owner area.**
- `engine/core/lighting/`: `BakedLightingData.*` (format 2), `BakedLightingRuntime.*`, `LightProbes.*` (new).
- `engine/core/component/ReflectionProbeComponent.h`, `MeshComponent.h`, `LightProbeGroupComponent.h` (new),
  `engine/core/texture/Material.h`, `engine/core/SceneSettings.h`.
- `engine/core/subsystem/RenderSystem*.cpp` (the per-object SH, the reflection probes, the baked block),
  `engine/core/texture/IBLEnvironment.*` (the GGX prefilter as a function the cook calls).
- `engine/shaderlib/includes/baked_lighting.glsl`, `includes/lights.glsl`, `includes/ibl.glsl`, `mesh.frag`.
- `editor/lighting/`: `LightBaker.*`, `LightBakeIndirect.cpp` (new), `LightBakeProbes.cpp` (new),
  `LightBakeReflection.cpp` (new), the collector, staleness, findings, the Lighting window.
- `editor/texture/` (Convolution Type), `editor/mcp/tools/LightingTools.cpp`, `docs/baked-lighting.md`,
  `docs/mcp/guide/lighting.md`, `docs/rendering/reflections.md`.

## 1. Goal

S105 bakes what each Mixed light can see, and one grey bounce per light, onto lightmapped surfaces. Everything
else in a baked level still takes the scene's one ambient colour: a character walks into a dark cellar and
glows, an interior under an open sky is as bright as the courtyard, a glowing sign lights nothing, a red carpet
bounces grey, and every Reflection Probe renders six faces and filters them on the CPU when the level loads,
moving objects included. This spec adds the three bakes that fix it: **Baked Indirect** (sky visibility,
emissive surfaces and coloured multi-bounce light in the lightmap), **Light Probes** (the same indirect light
for moving objects, through the ambient the lit shader already takes per object), and **Baked Reflection
Probes** (cubemaps captured once in the editor from the static scene and shipped as textures). All three run
in the editor's CPU bake, cost nothing in a scene without a bake, and need no new texture unit, uniform block
or GPU feature.

## 2. Scope

**In scope**

- **Baked Indirect**: an optional part of the bake that stores, per receiver texel, the diffuse light that
  reaches it from the sky and from emissive contributors, after up to four diffuse bounces that take each
  surface's colour, and the texel's sky visibility. It lives in extra layers of S105's RGBA8 array texture.
  Settings: Baked Indirect, Indirect Bounces, Sky Samples, Indirect Resolution. A material setting,
  **Emission Global Illumination** (Baked, None), decides which emissive surfaces light the bake.
- **Light Probes**: a probe phase of the bake that writes probes into the `.lightbake`, each an L1
  spherical harmonic in the form the lit shader takes per object. Probes are placed on a sparse grid over the
  bake's bounds, in optional **Light Probe Group** boxes, dropped inside geometry and pruned when their
  neighbours reproduce them. At run time a renderer blends nearby probes on the CPU when it moves. A per-mesh
  **Light Probes** row (Blend Probes, Off), a Scene view Draw Mode, MCP sampling, a coverage finding and Lua.
- **Baked Reflection Probes**: a third Reflection Probe mode, **Baked**. The bake captures each Baked probe
  from the static contributors with the CPU tracer, runs one to three passes so reflective surfaces show the
  previous pass's probes, and writes the cubemap as a cube texture whose import prefilters it (a new
  **Convolution Type: Specular** import setting) with per-platform size and compression. A Baked probe with its
  texture does no capture at load.
- Editor UI with undo for every setting, MCP (`bake_lighting`, `get_lighting_info`), Lua, docs and the guide.

**Reverses S105's out-of-scope lines** (owner request, recorded in S105's Deviations):

- "More than one bounce, coloured bounce from the hit surface's texture, and bounce on moving objects. A
  moving object keeps the scene's ambient light." Baked Indirect bounces up to four times in colour, and
  Light Probes carry it to moving objects. S105's per-light grey bounce (R45-R49) stays as it is.
- "Light probes for moving objects." Light Probes are in.

**Out of scope**

- Probe volumes, DDGI and any run-time GI (do-not-copy list, `docs/specs/README.md`). These probes are static
  CPU-baked points blended on the CPU; nothing is traced or updated at run time.
- The sun's and the Mixed lights' light in Baked Indirect. The sun stays S10's realtime light, and a Mixed
  light keeps S105's per-light bounce, which follows its run-time colour. Their indirect light in colour is a
  later spec.
- Directional lightmaps (a dominant direction for normal maps), and baked specular.
- Light probes for particles, sprites and 2D lights: they read the frame's ambient, not a per-object one
  (R33). Probe occlusion (shadowing Mixed lights on moving objects): S105's depth tiles already do it.
- Light Probe Proxy Volumes and per-pixel probe interpolation; tetrahedral probe interpolation.
- Realtime GI, Enlighten-style precomputed visibility, baking in a player or in Play.
- HDR reflection probe textures: the cube cook stores RGBA8, as every cubemap's today (§9).

## 3. Current state (read on `main` 6c6a4a6423)

- **S105's bake** (`editor/lighting/LightBaker.cpp`, `LightBakeInput.h`, `LightBakeInternal.h`).
  - A pure CPU function of an immutable snapshot, on the Background lane, deterministic for any worker count
    (`LightBaker.cpp:4-7`). Occlusion runs against one world-space `MeshBvh` of the occluding contributors
    (`LightBakeGeometry.cpp`, `Occluders::closest`, `occluded`).
  - Its only indirect light is one bounce per Mixed light, grey: a hit's albedo is the luminance of the base
    colour (`LightBakeInput.h:68-70`, `LightBaker.cpp:832`). There is no sky, ambient or emissive term
    (`docs/baked-lighting.md:212`).
  - The bounce gather runs at a quarter resolution and is upsampled by a plane fit that never crosses a UV
    chart (`LightBaker.cpp:843-908`).
- **The `.lightbake`** (`engine/core/lighting/BakedLightingData.h`, `.cpp`): version 1, the RGBA8 array of mask
  layers then bounce layers (`BakedLightingData.h:18-25`), the depth atlas, lights, receivers, an editor
  section of contributor hashes and a settings hash. A newer version is refused naming both
  (`BakedLightingData.cpp:363-366`).
- **Runtime** (`engine/core/lighting/BakedLightingRuntime.*`, `engine/core/subsystem/RenderSystemBakedLighting.cpp`):
  a receiver's variant is MESH bits 60-61 (`ShaderPool.cpp:745-760`); its block holds three vectors
  (`bakedPlacement`, `bakedLayers`, `bakedParams`, `includes/lights.glsl:147`). A receiver needs mask layers to
  be one (`BakedLightingRuntime.cpp:142`), and `bakedLayers.y == 0` means "moved off its baked transform"
  (`baked_lighting.glsl:240-243`).
- **The per-object ambient** (`RenderSystem.cpp:2278-2293`, `2411-2413`, `2606`, `2647`, `2802-2822`).
  - Each lit mesh gets an L1 SH (`shR`, `shG`, `shB`: `rgb(n) = dot(sh.xyz, n) + sh.w`, light to multiply by
    albedo, `includes/lights.glsl:197-199`, `462-467`): the scene ambient (Color: flat; Gradient: projected,
    `AmbientGradient::project`) plus the lights over the object's cap, folded in by `selectMeshLights`.
  - It is recomputed when the mesh's world bounds, the light list or the ambient change (`RenderSystem.cpp:2361-2363`).
  - Lit clamps it from below at the flat ambient (`mesh.frag:521`: `flat + max(ambientLight(n) - flat, 0)`),
    and with IBL takes its diffuse from the sky's irradiance map and only the folded lights from the SH
    (`mesh.frag:504-515`). In Gradient mode the flat part is 0 (`RenderSystem.cpp:2285-2286`).
  - `counts.zw` of the lights block are unused (`RenderSystem.cpp:2604`).
  - Particles read `frame.ambient` (`includes/particles_vs.glsl:218`); the legacy `u_fs_lighting` forks read a
    per-object `globalIllum` (`RenderSystem.cpp:2814-2822`).
- **Reflection probes** (`engine/core/component/ReflectionProbeComponent.h`, `RenderSystem.cpp:3145-3446`).
  - Modes `STATIC` (an authored cubemap, else one run-time capture on load) and `DYNAMIC`; serialized by name
    (`editor/reflect/Enums.cpp:788-791`). One probe per renderable, box projected (`includes/ibl.glsl:41-85`).
  - A capture renders six faces, one a frame, of every mesh with Render In Probes, moving ones included.
  - An authored cube is prefiltered on the CPU on the main thread when it loads
    (`IBLEnvironment::generate`: a 128-texel GGX chain of 8 levels, `engine/core/texture/IBLEnvironment.cpp:313`).
  - The local probe is sampled at `roughness * 7`, clamped to its levels (`ibl.glsl:54-57`, `115-121`).
  - No editor code bakes a probe to an asset.
- **Cube textures** (`editor/texture/TextureImportSettings.h:39-40`, `TextureCooker.cpp:164-224`, `374-430`):
  a 4:3 or 3:4 cross with Texture Shape Cube cooks per platform family (max size, format) to a KTX2 with
  box-filtered mips and a 256-texel RGBA8 CPU copy that IBL reads.
- **Materials** (`engine/core/texture/Material.h:300-386`): `emissiveFactor` (linear), `emissiveTexture`,
  `emissiveStrength`. Nothing says whether emission lights a bake. Serialized in `editor/Stream.cpp:6605`, `6806`.
- **No light probe** exists anywhere (`grep -ri lightprobe engine editor`: nothing).
- **Agents**: `bake_lighting {scene?, mode?, quality?, settings?}`, `get_lighting_info {scene?, lights?,
  sample_effect?}` (`editor/mcp/tools/LightingTools.cpp:698-760`).

## 4. Reference

Public concepts, by their Unity manual page names; no other engine's source was read.

- **"Lighting window"**, **"Lightmapping: Baked Global Illumination"**: the settings Max Bounces,
  Environment Samples and Indirect Resolution, and the rule that lightmapped objects take their indirect light
  from the lightmap. Taken: the names (shortened to Indirect Bounces, Sky Samples, Indirect Resolution).
- **"Material: Emission" / "Global Illumination" dropdown** (Realtime, Baked, None). Taken: Baked and None.
- **"Light Probes"**, **"Light Probe Group"**, **"Mesh Renderer: Light Probes"** (Off, Blend Probes). Taken: the
  L2 idea at our L1 order, the group as a box, the Mesh row. Improved on: Unity places probes by hand; ours are
  placed automatically and pruned, with the box adding density.
- **"Reflection Probe: Type"** (Baked, Realtime, Custom), **"Reflection Bounces"**, **"Texture Importer:
  Cubemap Convolution"** (None, Specular). Taken: the names and the idea that a baked probe is a cube texture
  prefiltered by its import.
- JasperEngine code it builds on: §3.

## 5. Requirements

### Functional: Baked Indirect

- **R1** `SceneSettings` gains `bakeIndirect` (bool, default false; the Lighting window's **Baked Indirect**),
  `bakeIndirectBounces` (int 0..4, default 2; **Indirect Bounces**), `bakeSkySamples` (int 16..1024, default
  128; **Sky Samples**) and `bakeIndirectResolution` (float 0.5..32 gather points a metre, default 4;
  **Indirect Resolution**). Out-of-range writes snap to the nearest allowed value, as S105's do.
- **R2** `Material` gains `emissionGI` (`MaterialEmissionGI`: `BAKED`, `NONE`; default `BAKED`; stored as a
  name, omitted when default). The Inspector labels it **Global Illumination** under Emission. Only a `BAKED`
  material's emission lights a bake; it changes nothing at run time.
- **R3** With Baked Indirect on, a final bake computes for each receiver texel:
  - **sky visibility** `V`: the cosine-weighted fraction of the hemisphere whose rays leave the scene's
    geometry (0..1);
  - **indirect light** `I` (RGB, light to multiply by albedo, i.e. irradiance divided by pi) from three
    sources: the **sky**, the **emission** of contributors whose material is `BAKED`, and the **bounces** of
    both off the contributors.
- **R4** The sky's radiance in a direction is the scene's ambient as Lit shows it at bake time: Color mode the
  Global Illumination colour times its intensity in every direction; Gradient mode the sky, equator and ground
  colours as `AmbientGradient` evaluates them; with a skybox that lights the scene (IBL), the skybox cube's
  colour in that direction times the environment colour.
- **R5** A surface's **albedo** is its base colour factor times its base colour texture's average colour,
  linear RGB, per submesh. Its **emission** is `emissiveFactor x emissiveStrength x` the emissive texture's
  average colour, linear RGB, for `BAKED` materials, else 0. Blended materials neither occlude nor bounce;
  alpha-tested ones do by their cutoff, as S105 R19.
- **R6** `I` is gathered by path tracing from sample points on each receiver: `bakeSkySamples` cosine-weighted
  paths a point. A path that leaves the geometry adds the sky; a hit adds the surface's emission and, while
  bounces remain, continues from the hit with its throughput times the albedo. `bakeIndirectBounces` 0 keeps
  only the sky and the emission seen directly.
  - Sample points are spaced `1 / bakeIndirectResolution` metres, chosen per UV chart as S105's bounce does,
    and upsampled to every texel by the same chart-bounded plane fit (S105 R48).
  - Paths are deterministic (hashes of the receiver, texel and sample), so the bytes do not depend on the worker
    count (S105 R24).
- **R7** Storage: one more RGBA8 layer per atlas page, after the bounce layers: RGB the square root of `I`
  over the bake's `indirectScale` (the largest `I` component of any texel), A `V` in 8 bits. The layers are in
  S105's one array texture: no texture unit is added.
- **R8** At run time a receiver that samples (S105 R35) and whose bake has indirect layers:
  - takes `I` as its diffuse environment light, in place of the scene ambient (and in place of the sky's
    irradiance map with IBL); the lights folded into its SH still add;
  - multiplies its environment specular (the sky's or a reflection probe's prefiltered light with IBL) by `V`;
  - draws exactly as today where it does not sample (a receiver that moved).
- **R9** A preview bake skips Baked Indirect, as it skips bounce, and keeps the previous bake's indirect
  layers and probes only when nothing they depend on changed (R26).

### Functional: Light Probes

- **R10** `SceneSettings` gains `bakeLightProbes` (`LightProbeBakeMode`: `OFF`, `GROUPS`, `AUTO`; default
  `OFF`; **Light Probes**), `bakeProbeSpacing` (float 0.5..16 m, default 2; **Probe Spacing**) and
  `bakeMaxProbes` (int 64..16384, default 2048; **Max Light Probes**).
- **R11** A new component **Light Probe Group** (`LightProbeGroupComponent`: `size` Vector3, default
  (10, 4, 10) m; `spacing` float 0.25..16 m, default 1): a box centred on its entity, scaled by its world scale,
  axis-aligned in world space. GameObject > Light > Light Probe Group creates one (undoable), the Scene view
  draws its box, and the Inspector edits it with undo.
- **R12** Placement, deterministic:
  - `AUTO`: candidates on a grid of `bakeProbeSpacing` over the bounds of every contributor, raised 0.5 m
    above them, plus every Light Probe Group's grid of its own spacing inside its box;
  - `GROUPS`: the groups' candidates alone;
  - when the candidates exceed `bakeMaxProbes`, the automatic grid's spacing doubles until they fit; a group
    is never thinned, and when the groups alone exceed the cap the bake fails at once with `probes_over_max`
    naming the groups.
- **R13** A candidate is **inside geometry** when more than a quarter of 64 rays from it first hit a back face
  (S105's hits are double sided; this test looks at the face's winding). Such candidates are dropped.
- **R14** Each kept probe stores an L1 SH of the light arriving at its position: the same paths as R6 over the
  whole sphere, `bakeSkySamples` x 2 of them, projected so that `dot(sh.xyz, n) + sh.w` is the light to
  multiply by albedo for a surface of normal `n` (§6.4). It also stores its sky visibility over the sphere.
- **R15** Pruning: in a fixed order, a probe is removed when the blend of its remaining neighbours (R17) at its
  position gives, for the six axis normals, a light within 5 % of its own (or within 0.002 absolute). A probe
  of a Light Probe Group is never pruned.
- **R16** `MeshComponent` gains `lightProbeUsage` (`LightProbeUsage`: `BLEND_PROBES`, `OFF`; default
  `BLEND_PROBES`; omitted when default; the Inspector's **Light Probes** in the Lighting group). A mesh **uses
  probes** when the scene's bake has probes, its usage is Blend Probes, and it is not a sampling receiver of a
  bake with indirect layers.
- **R17** Blending: the up to 8 probes nearest the mesh's world bounds centre within `2 x` the bake's grid
  spacing, weighted `1 / (d^2 + (0.1 s)^2)` and normalised. With none in reach the mesh keeps the scene
  ambient (and R44 names it).
- **R18** A mesh that uses probes takes the blended SH as its ambient, in place of the scene's, and the
  lights over its cap fold in on top as today. The blend runs on the CPU in the existing light selection, which
  runs only when the mesh's world bounds, the light list or the ambient change: a still mesh costs nothing.
  Its environment specular is scaled by the blended sky visibility, as R8's.
- **R19** The SH reaches every per-object consumer the engine already has: Lit and every library shader
  through `ambientLight` (`includes/lights.glsl`), terrain and instanced meshes (Mesh components), and the
  legacy `u_fs_lighting` forks through their per-object `globalIllum` (the SH's constant term). The vertex
  stage of a material with Lighting Vertex takes it too.
- **R20** Lit stops clamping such a mesh's ambient at the flat ambient: `counts.z` of its lights block says the
  SH is its whole environment, `counts.w` carries the specular scale. No uniform, block member or variant is
  added.
- **R21** A scene whose bake has indirect layers or probes counts as lit (Light State Auto with no light draws
  the Lit variant), so a room lit only by its sky and emission shows its bake.

### Functional: Baked Reflection Probes

- **R22** `ReflectionProbeMode` gains `BAKED` (appended; saved as `baked`; the Inspector's Mode lists Static,
  Dynamic, Baked). `ReflectionProbeComponent` gains `bakedTexture` (a cube Texture; an asset reference the
  bake writes, read only in the Inspector, omitted when empty).
- **R23** `SceneSettings` gains `bakeReflectionBounces` (int 1..3, default 1; **Reflection Bounces**).
- **R24** The bake captures every Baked probe, in entity order, with the CPU tracer, from the probe's world
  position, at its `resolution` (16..512, rounded to a power of two), seeing only contributors whose mesh has
  **Render In Probes** on and whose layer is in the probe's culling mask, between its near and far clip, and
  the sky when **Include Sky** is on (R4's radiance, else black). A texel's colour is the hit surface's
  emission plus its diffuse light (albedo times: the Baked Indirect at the hit when the hit is on a receiver of
  this bake, else the scene ambient; plus every enabled light's direct light at its resolved intensity, its
  effect at time 0, with shadows traced against the contributors), plus its specular reflection of the
  previous pass's probe. Effects run at time 0; patterns, fog and post-processing are not captured.
- **R25** Passes: pass 1 captures every probe with no probe to reflect (reflections are black). Each further
  pass, up to `bakeReflectionBounces`, captures again with reflective surfaces showing the previous pass's
  probe that contains the hit (the nearest by centre, else none), prefiltered to the surface's roughness.
- **R26** The result is written per probe to `assets/<scene dir>/<Scene>/ReflectionProbe-<entity>.png`, a 3:4
  cross of 8-bit sRGB faces, through `io::writeFileAtomic`, with a `.meta` whose import settings are Texture
  Shape Cube, Convolution Type Specular, Max Size the probe's resolution, and per-platform overrides
  (Mobile, Android ETC2 and Web: half the resolution, at least 32). It is imported for its GUID and set as the
  probe's `bakedTexture`, not as an undo step, like the `.lightbake`. A cancelled or failed bake leaves every
  file and field as it was (S105 R27).
- **R27** Texture import gains **Convolution Type** (`TextureConvolution`: `NONE`, `SPECULAR`; default `NONE`;
  only for Texture Shape Cube). With Specular the cook replaces the box mips with a GGX-prefiltered chain:
  level `k` of `L` levels prefiltered at roughness `k / (L - 1)`, by the same function `IBLEnvironment` uses at
  load. The cooked file is flagged `ggx`; no CPU copy is written.
- **R28** At run time a `BAKED` probe with a `bakedTexture`:
  - does no capture and no prefilter: a `ggx` cook's texture is used as the probe's prefiltered map as it
    loads, its level count giving the shader's maximum level;
  - an uncooked texture (a raw path) falls back to the load-time prefilter authored Static probes use;
  - without a texture it draws as an unready probe (none selected), never captures, and is
    `reflection_probe_stale`.
  - The local probe is sampled at `roughness x` its maximum level, so any level count reads right.
- **R29** The `.lightbake` records each baked probe: entity, capture position, a hash of its capture inputs
  (resolution, near and far clip, include sky, culling mask), the texture's path, and one bake-wide hash of
  everything a capture sees (lights, ambient, sky). The editor reports a probe **stale** with reasons
  `not_baked`, `probe_moved` (more than 1 cm), `probe_changed`, `lighting_changed` (a light, the ambient or
  the sky changed) and `scene_changed` (a contributor changed).

### Functional: the bake

- **R30** New phases after S105's bounce: `indirect`, `probes`, `reflection probes`, each with progress, cancel
  and its seconds in the report. The estimate (S99 R13) counts the paths of each.
- **R31** `bake_lighting`'s `reflection_probes` (default true): false keeps every probe's previous texture and
  entry. The Lighting window's menu gains **Bake Reflection Probes**, a bake of the probes alone that keeps the
  rest of the `.lightbake` (it runs the indirect phase first when the bake has none and Baked Indirect is on).
- **R32** Dirty bakes (S105 R25): indirect layers and probes are kept when no contributor, material, ambient
  or indirect/probe setting changed; otherwise a dirty bake runs in full and says why. Reflection probes are
  captured again when stale (R29), the others kept.
- **R33** The bake refuses up front, as S105 does: Play, a light without a range, `atlas_full`, and
  `no_contributors` when Mixed lights exist and nothing contributes. Indirect, probes and reflection probes
  need no Mixed light.
- **R34** The bake is deterministic for any worker count, and byte-identical between runs (S105 R24),
  textures included.

### Functional: staleness and findings

- **R35** A contributor's **material hash** (each submesh's albedo, emission and Emission Global Illumination)
  is stored beside S105's contributor hash; the scene's ambient (mode, colours, intensity, the skybox and its
  environment colour) is hashed once. Neither enters S105's hashes, so an old bake stays fresh.
- **R36** `indirect_stale` (warning): the bake's indirect layers or probes no longer match. `details.reasons`:
  `mesh_moved`, `mesh_changed`, `mesh_added`, `mesh_removed`, `material_changed`, `ambient_changed`,
  `settings_changed`, `not_baked` (Baked Indirect or Light Probes are on and the bake has none). Fix: Generate
  Lighting, `bake_lighting`.
- **R37** `reflection_probe_stale` (warning, per probe): R29's reasons. Fix: Generate Lighting or the
  probe's Bake, `bake_lighting`.
- **R38** `probe_coverage_gap` (warning): meshes that use probes (R16) with no probe in reach (R17), named
  with their positions. Fix: a Light Probe Group over them, or a smaller Probe Spacing, then a bake.
- **R39** `probes_over_max` (error, R12), `memory_over_budget` (S105 R59) counts the indirect layers and the
  probes.

### Platform & backends

- **R40** Everything runs on GL 4.1, GLES3/WebGL2, Metal, D3D11 and Vulkan, and in every export target. The
  indirect layers are layers of S105's RGBA8 array; probes are CPU data and per-object SH values the lights
  block already has; a baked reflection probe is a cube texture in the slot reflection probes already take.
  No compute, SSBO, integer texture or new texture unit.
- **R41** A receiver variant gains one vector, `bakedIndirect` (x the first indirect layer + 1, 0: none or
  moved; y `indirectScale`), at the end of the baked members. The heaviest GLES3 Lit variant stays within 224
  fragment uniform vectors and 16 textures.

### Performance

Reference machines and bench scene as S105 (`tools/fixtures/lighting/bench/bench.scene`).

- **R42** Zero cost when unused: a scene without Baked Indirect, probes or Baked reflection probes draws the
  same passes, binds the same textures, uploads the same values and compiles the same variants as on `main`;
  every existing golden is unchanged; an S105 bake of version 1 loads and draws as before.
- **R43** Memory: an indirect layer is `pageSize^2 x 4` bytes a page; a probe 64 bytes. Both count in the bake
  report's memory per family and in `memory_over_budget` (S105 R59). A baked reflection probe's texture
  counts in the texture cook's sizes (`build_project`).
- **R44** CPU per frame: the probe blend costs at most 2 µs a moving mesh (desktop), nothing for a still one;
  a scene without probes does no probe work.
- **R45** GPU: Baked Indirect adds one texture read per receiver fragment: ≤ 0.05 ms full-screen on the
  mobile and web references, ≤ 0.02 ms on desktop.
- **R46** Bake wall time on 8 desktop cores, bench scene: indirect at the defaults ≤ 60 s; 2,048 probes ≤ 10 s;
  each reflection probe at 128 texels ≤ 3 s a pass. The editor keeps drawing.

### Editor UX (human)

- **R47** **Lighting window** (undoable settings, stored in the scene):
  - **Baked Indirect**: Baked Indirect, Indirect Bounces, Sky Samples, Indirect Resolution;
  - **Light Probes**: Light Probes (Off, Groups, Auto), Probe Spacing, Max Light Probes;
  - **Reflection Probes**: Reflection Bounces, and **Bake Reflection Probes** in the Generate menu;
  - **Status** adds the indirect layers' memory, the probes kept, dropped and pruned, the baked reflection
    probes, and each phase's seconds; **Findings** lists R36-R39.
- **R48** **Mesh Inspector** > Lighting: **Light Probes** (Blend Probes, Off).
- **R49** **Material Inspector** > Emission: **Global Illumination** (Baked, None).
- **R50** **Reflection Probe Inspector**: Mode gains Baked; when Baked, a status line (Baked, Not baked, Needs
  a bake: moved 0.4 m) with a **Bake** button (Bake Reflection Probes), and the Baked Texture as a read-only row.
- **R51** **Texture import settings**: Convolution Type (None, Specular), shown for Texture Shape Cube.
- **R52** **Scene view Draw Mode Light Probes** (appended to `ViewDrawMode`): the scene shaded as normal, with
  each probe drawn as a small sphere marker in its ambient colour, and each Light Probe Group's box. Editor
  only.
- **R53** **GameObject > Light > Light Probe Group** (R11).

### Agent UX (MCP, Lua)

- **R54** `bake_lighting` gains `reflection_probes` (bool, default true) and these `settings`:
  `indirect` (bool), `indirect_bounces`, `sky_samples`, `indirect_resolution`, `light_probes`
  (`off`, `groups`, `auto`), `probe_spacing`, `max_probes`, `reflection_bounces`. Its report gains
  `indirect` {`layers`, `bytes`, `scale`}, `probes` {`kept`, `dropped_inside`, `pruned`, `spacing`} and
  `reflection_probes` [{`entity`, `resolution`, `file`, `bytes`}].
- **R55** `get_lighting_info` gains:
  - in `scene`: `indirect`, `probes` counts, `reflection_probes` states, `bake_seconds`, and `memory` against
    S105's budgets (`budget`, `over`);
  - `sample_probe {position | entity}`: the blended SH, the light it gives for the six axis normals, the sky
    visibility, and the probes weighed in with their weights (none: `in_reach: false`);
  - `sample_lightmap {entity, position | uv}`: the receiver texel's indirect light, sky visibility, mask
    coverage per Mixed light and bounce, read from the bake;
  - findings R36-R39, each with `next`.
- **R56** `set_properties` reaches every new field through reflection (Mesh `lightProbeUsage`, Reflection
  Probe `mode: baked`, Light Probe Group, Material `emissionGI`); `create_entity` takes `LightProbeGroup`;
  `set_scene_camera` takes `display.draw_mode: "light_probes"`; `set_texture_import_settings` takes
  `convolution`.
- **R57** Lua:
  - `LightProbes.sample(scene, position [, normal])` returns the Vector3 light the probes give a surface of
    that normal (default up), or the scene ambient where no probe reaches; `LightProbes.count(scene)`;
  - `Mesh.lightProbeUsage` (read and write) and the namespace `LightProbeUsage` (`BLEND_PROBES`, `OFF`);
  - `ReflectionProbeMode.BAKED`.
- **R58** The guide's Baked lighting section and `docs/baked-lighting.md` cover the three features; eval
  cases guard the new tool text (§7 AC20).

### Data & compatibility

- **R59** Every new component, material, scene and import field is optional with the defaults above: no scene,
  material or meta version is bumped and no migration is needed. They are editor data except
  `lightProbeUsage`, `emissionGI`, `bakedTexture` and the Light Probe Group, which the cooked scene keeps.
  The new bake settings are not in the cooked scene record: a player never bakes.
- **R60** `.lightbake` version 2 (§6.3) appends settings, the indirect layers' count and scale, the probes, the
  reflection probe entries and an editor section of material and ambient hashes. Version 1 files load (no
  indirect, probes or reflection entries); a version 3 file is refused naming both versions.
- **R61** The cook strips the editor-only parts (hashes) as S105 R86 does, and ships each baked reflection
  probe's texture with its scene through the probe's `bakedTexture` reference.
- **R62** New reflected keys get rows in the `ReflectParity` goldens, the frozen asset reference schema and
  `RuntimeFields.gen.inc`; `python3 tools/check_stream_keys.py` passes.

## 6. Design constraints & decisions

### 6.1 Decisions

- **Path tracing, not radiosity.** One deterministic path per sample handles the sky, emission, any surface
  (receiver or occluder only) and N bounces with no surface cache. Its noise is removed by S105's chart-bounded
  plane fit. The same tracer serves the texels, the probes and the reflection captures, so the three agree.
- **Baked Indirect replaces the ambient on receivers** (Unity's rule for lightmapped objects); `V` is kept for
  the specular, so a room's floor stops reflecting the open sky.
- **One flag in the lights block** (`counts.z`) tells Lit that the SH is the object's whole environment. The
  SH form, the block and the variants stay as they are; Gradient mode already works this way.
- **IDW blending, not tetrahedra.** Probes are points on a grid plus groups; blending the nearest eight by
  inverse distance needs no tetrahedralisation, handles pruned and dropped probes, and is cheap. Leaks through
  thin walls are limited by the drop of inside probes and by spacing; Light Probe Groups add density.
- **CPU reflection captures.** The editor's bake is headless and deterministic (S105 R18, R24); a GPU capture
  would need the renderer, a device and read-back, and would differ per driver. The CPU capture shades with
  Lit's diffuse model, the bake's indirect light and traced shadows, which is what a static probe should show.
- **The prefilter is the texture cook's.** A Baked probe's file is an ordinary cube texture: per-platform size
  and compression come from S14, the GGX chain is made once at cook time, and the runtime only binds it.
- **Bake results are not undo steps** (S105 §6.1): `bakedTexture` and the `.lightbake` reference are set by the
  landing; the settings, modes and groups are undoable.
- **Hash compatibility.** S105's settings hash folds the new settings in only when one differs from its
  default, and material and ambient hashes are separate fields, so a version 1 bake is not reported stale.

### 6.2 Run-time data flow

```
bake (editor)                         run time
-----------------------------------   ------------------------------------------------------
indirect layers  RGBA8 array          sampling receiver: env diffuse = I, env specular x V
probes           .lightbake           moving mesh: blended SH -> lights block sh, counts.zw
reflection       cube PNG -> ggx KTX2 Baked probe: bound as its prefiltered map, no capture
```

### 6.3 `.lightbake` version 2

Appended to version 1 (§6.3 of S105), little endian:

```
settings      + indirect (u8), indirect bounces, sky samples, indirect resolution (f32),
                light probes mode (u8), probe spacing (f32), max probes, reflection bounces
atlas         + indirect layers per page (0 or 1), indirectScale (f32)
... lights, receivers as version 1 ...
probes[]      position (3 f32), sh (12 f32: rgb rows of x y z w), sky visibility (f32), group (u8)
probeGrid     spacing used (f32)
reflection[]  entity, capture position (3 f32), inputs hash (u64), texture path (u32 length + bytes)
captureHash   u64
[editor]      + material hashes {entity, u64}, ambient hash (u64), bake seconds (f64),
                probes dropped and pruned (u32 x 2)
payload       layers (masks, bounce, then indirect of every page), depth atlas
```

### 6.4 The probe SH

For `N` paths in uniformly spread directions `w_i` returning radiance `L_i`: `sh.w = (1/N) sum L_i` and
`sh.xyz = (2/N) sum L_i w_i`, per colour channel. Then `dot(sh.xyz, n) + sh.w` is the irradiance divided by
pi of L1's cosine convolution (uniform radiance L gives L for every n; a uniform upper hemisphere gives 1 for
n up and 0 for n down).

### 6.5 Shader sketch

```glsl
// includes/baked_lighting.glsl, receiver variants: indirect light and sky visibility
vec4 bakedIndirect();                      // rgb I, a V; (0,0,0,1) without indirect layers
// mesh.frag, after the environment light is computed:
//   counts.z > 0.5: envLight = ambientLight(n) (+ bakedIndirect().rgb); no clamp at the flat ambient;
//                   with IBL the irradiance map is not read; env specular *= counts.w (* V)
```

### 6.6 C++ and Lua sketch

```cpp
namespace jasperengine {
    enum class MaterialEmissionGI : int { BAKED, NONE };
    enum class LightProbeUsage : int { BLEND_PROBES, OFF };
    enum class LightProbeBakeMode : uint8_t { OFF, GROUPS, AUTO };
    struct BakedLightProbe { Vector3 position; Vector4 sh[3]; float skyVisibility; bool group; };
    namespace lightprobes {   // engine/core/lighting/LightProbes.h
        struct Blend { Vector4 sh[3]; float skyVisibility; int count; uint32_t probes[8]; float weights[8]; };
        bool blend(const BakedLightingData& data, const ProbeIndex& index, const Vector3& at, Blend& out);
    }
}
```

```lua
local light = LightProbes.sample(self.scene, Vector3(0, 1, 0))   -- the probes' ambient for an up normal
mesh.lightProbeUsage = LightProbeUsage.OFF
```

## 7. Acceptance criteria

Each test fails on `main` (the API or the data is absent) and passes with the change. Analytic tests state
their expected value and tolerance; Monte Carlo tolerances are at least four standard errors of the sample
count used.

- **AC1** Settings and data (R1, R2, R10, R11, R16, R22, R23, R27, R59). `StreamLightingTest.IndirectAndProbeSettingsRoundTrip`
  (omitted when default, snapped when out of range), `StreamLightingTest.ProbeAndEmissionFieldsRoundTrip`
  (`lightProbeUsage`, `emissionGI`, the Light Probe Group and `mode: baked`); `TextureImportSettings.ConvolutionRoundTrip`
  and `TextureImportSettings.CanonicalFormChangesWithEveryField` (Specular changes a cube's key, None adds nothing);
  `ReflectParity` and `AssetRefSchemaFrozen` with the new rows; a scene saved on `main` loads unchanged.
- **AC2** Format (R60, R61). `BakedLightingDataTest.Version2RoundTrip`, `.Version1StillLoads`,
  `.NewerVersionRefusedWithBothVersions` (now version 3), `.CookStripsMaterialAndAmbientHashes`,
  `.RemapCoversReflectionProbesAndMaterials`, `.IndirectAndShConventions` (the layer after the bounce layers, the
  encodings).
- **AC3** Analytic: **closed box, every wall emissive** (`LightBakerIndirectTest.ClosedEmissiveBoxBounces`).
  A 2 m box whose six walls emit radiance `E = 0.5` with albedo `rho = 0.6`: every texel's `I` is
  `E (1 - rho^(N+1)) / (1 - rho)` for `N` = 0..4 bounces, within 1.5 % (every path sees the same radiance: the
  only error is the 8-bit storage); `V` is 0 within 1/255.
- **AC4** Analytic: **closed box, one emissive wall** (`LightBakerIndirectTest.ClosedBoxOneEmissiveWall`). A
  1 m cube, ceiling radiance 1, other walls albedo 0, 0 bounces: the floor centre's `I` equals the view factor
  from a floor element to the ceiling (the corner-rectangle formula, 0.2394 for a unit cube) within 5 % at 512
  sky samples, and the floor's corner is darker than its centre.
- **AC5** Analytic: **open box under a uniform sky** (`LightBakerIndirectTest.OpenBoxUnderUniformSky`). A
  1 m box without a lid, black walls, sky radiance 1, 0 bounces: the floor centre's `V` and `I` equal the view
  factor to the opening (0.2394) within 5 %; a floor far outside the box has `V = 1`, `I = 1` within 2 %.
- **AC6** Analytic: **red wall beside a white floor** (`LightBakerIndirectTest.RedWallTintsWhiteFloor`). A
  40 x 20 m wall of albedo (0.8, 0.1, 0.1) standing on a 400 x 400 m floor (an occluder), the receiver a
  white 2 x 2 m patch of the floor beside the wall's middle, sky radiance 1, 1 bounce. A floor point at the
  wall's foot sees the sky over half its cosine-weighted hemisphere and the wall over the other half, and the
  wall (seeing half sky, half floor) sends back `0.5 rho_wall`: `I = 0.5 + 0.25 rho_wall` per channel, i.e.
  (0.70, 0.525, 0.525), within 5 % at 0.1 m from the wall; R over G there > 1.25; at 1 bounce the floor's own
  albedo plays no part.
- **AC7** Emission switch and determinism (R2, R5, R34). `LightBakerIndirectTest.EmissionNoneDoesNotLight`,
  `.BlendedNeitherOccludesNorBounces`, `.SameBytesWithOneAndEightWorkers`, `.PreviewSkipsIndirect`.
- **AC8** Probes (R12-R15, R17). `LightBakerProbesTest.ProbeInEmissiveBoxIsUniform` (the AC3 box: `sh.w` the
  same value within 1.5 %, `|sh.xyz|` under 1 %), `.ProbeUnderOpenSkyFacesUp` (a probe on a floor under a
  uniform sky of 1: light for an up normal 1, for a down normal 0, within 5 %), `.ProbesInsideGeometryDropped`
  (a probe grid through a closed solid box keeps none inside it), `.RedundantProbesPruned` (a uniform sky over
  an empty plane keeps fewer than half, and the blend at every candidate position gives the analytic light
  within 8 %: R15's 5 % plus the probes' sampling noise),
  `.GroupsAreNeverPruned`, `.OverMaxDoublesSpacing`, `.GroupsOverMaxFail`,
  `LightProbesTest.BlendWeightsNormaliseAndPreferNear`, `.NoProbeInReachFallsBack`.
- **AC9** Probes at run time (R16-R21). `LightProbesCore.MovingMeshTakesBlendedSh` (the SH and the
  environment flag), `.OffKeepsSceneAmbient`, `.ReceiverWithIndirectIgnoresProbes`, `.IndirectAloneMakesReceivers`,
  `.SceneWithoutProbesDoesNoWork`; golden `BakedIndirectGpu.ProbeDarkensRoom` (a sphere in a probed dark room is
  darker than the same sphere outside; the blend counter does not move while nothing moves, and does once the
  sphere moves).
- **AC10** Indirect at run time (R7, R8, R41). Golden `BakedIndirectGpu.IndirectRoom`;
  `BakedIndirectGpu.IndirectMatchesSceneAmbient` (a receiver whose decoded `I` equals the flat ambient draws
  as the same mesh lit by that ambient); `BakedIndirectGpu.SpecularScaledBySkyVisibility`;
  `ShaderVariantLimitsTest.BakedLitFitsGles3UniformVectors` with the new vector.
- **AC11** Reflection captures (R24, R25). `LightBakerReflectionTest.CaptureInEmissiveBoxIsUniform`,
  `.SkyThroughOpening` (the up face shows the sky, the side faces the wall), `.OnlyRenderInProbesContributors`,
  `.SecondPassShowsPreviousProbeInMirror` (a mirror floor is black in pass 1 and shows the other probe's colour
  in pass 2), `.DirectLightShadowed`.
- **AC12** Reflection assets and runtime (R26-R28). `TextureCook.SpecularConvolutionWritesGgxChain`
  (every level down to one texel, the `ggx` flag, not streamable, no CPU copy, a key of its own),
  `LightBakeEditorTest.BakedProbeWritesCubeAndMeta` (the file, the meta's settings, `bakedTexture` set, not an
  undo step), `.CancelKeepsProbeTextures`, golden `BakedReflectionGpu.BakedProbeDoesNoCapture` (a mirror sphere
  reflecting the baked cube; no capture face drawn), `BakedReflectionGpu.BakedWithoutTextureIsNotSelected`.
- **AC13** Staleness and findings (R29, R35-R39). `LightBakeEditorTest.OldBakeStaysFresh` (a version 1 file and
  hashes), `.MaterialChangeStalesIndirect`, `.AmbientChangeStalesIndirect`, `.ProbeMovedIsStale`,
  `.LightChangeStalesReflectionProbes`; `LightBakeFindingsTest.EachCodeFiresAndCarriesAFix` with the new codes;
  the MCP test of AC17 checks that `probe_coverage_gap` names the mesh.
- **AC14** Dirty bakes (R32). `LightBakeEditorTest.DirtyKeepsIndirectWhenOnlyLightsChanged` (layers
  byte-identical), `.MaterialChangeRunsFull`, `.StaleReflectionProbeRecapturedAlone`.
- **AC15** Zero cost (R42). Every existing golden unchanged; `BakedLightingGpu.NoBakeSamePassesAndBindings`
  still passes; `LightProbesCore.SceneWithoutProbesDoesNoWork`.
- **AC16** Editor UX (R47-R53). `LightingWindowTest.SettingsEditsAreUndoable` over the new rows,
  `LightingWindowTest.LightProbeGroupCreatesInOneStep`; the MCP test of AC17 draws `light_probes`;
  screenshots from a scratch copy of `tools/fixtures/lighting/room`: the Lighting window's new sections, the
  Light Probes Draw Mode, the Reflection Probe Inspector in Baked, the Mesh and Material rows.
- **AC17** MCP (R54-R56). `tools/mcp/tests/test_baked_lighting.py` gains: a bake with `indirect`, `light_probes:
  "auto"` and a Baked probe returns the report blocks; `get_lighting_info` `sample_probe` is in reach with a sky
  visibility, `sample_lightmap` returns the floor's indirect texel with part of the sky hidden; an unbaked and a
  moved probe give `reflection_probe_stale` with `next`, and mode `reflection_probes` recaptures it alone; a mesh
  far from the probes gives `probe_coverage_gap` naming it; `set_scene_camera` takes `light_probes`
  (`test_indirect_probes_and_baked_reflection_probe`); `jasperengine-editor call bake_lighting` returns the same
  report (`test_cli_bake_wait_job`).
- **AC18** Lua (R57). The AC17 test's `eval_lua`: `LightProbes.count` equals the bake's probes and
  `LightProbes.sample` gives light; the Lua API data and stubs regenerated.
- **AC19** Budgets (R43-R46). The bake report's seconds and bytes on the bench scene, printed by
  `tools/performance/baked_lighting_bench.py` with the machine; rows not measurable on a reference machine are
  listed under Deviations with what was measured.
- **AC20** Eval cases in `tools/mcp/eval/cases.py`, each failing without the text it guards:
  `guard_indirect_needs_bake` ("make the room darker inside": sets `indirect` and calls `bake_lighting`, not a
  script), `bad_probe_coverage_gap` (the finding leads to a Light Probe Group, then one bake),
  `bad_reflection_probe_stale` (leads to `bake_lighting`, not a Dynamic probe).

## 8. Dependencies & conflicts

- **Depends on:** S105, S14, S03, S04, S06, S99, S31. All have landed.
- **Merge hotspots:** `BakedLightingData.*`, `LightBaker.cpp`, `LightingTools.cpp`, `LightingWindow.cpp`,
  `RenderSystem.cpp` (`selectMeshLights`, the lights blocks, the reflection probes), `mesh.frag`,
  `includes/lights.glsl`, `includes/ibl.glsl`, `ReflectionProbeComponent.h`, `MeshComponent.h`, `Material.h`,
  `SceneSettings.h`, `Stream.cpp`, `StreamSchema.cpp`, `Catalog.h`, `ViewDrawMode.h`, `HierarchyWindow.cpp`,
  `TextureImportSettings.*`, `TextureCooker.cpp`, `tools/mcp/budget.json`, `docs/mcp/guide/lighting.md`.

## 9. Risks & defaults

- **Path tracing noise at low Sky Samples.**
  - Default: 128 samples a point and S105's plane-fit denoise; the analytic tests pin the error at the sample
    counts they use.
- **Probe leaks through thin walls** (IDW does not know about walls).
  - Default: drop inside probes, spacing 2 m, Light Probe Groups for density; `probe_coverage_gap` only
    reports absence, not leaks.
- **LDR probe textures.** Cubes cook to RGBA8 (S14), so a probe's bright highlights clip at 1.
  - Default: as every cubemap today; the probe's Intensity scales it. An HDR cube cook is a follow-up.
- **The CPU capture is not the renderer.** No fog, post-processing, patterns, transparent materials, normal maps
  or specular highlights of lights appear in a Baked probe.
  - Default: accepted for a static environment reflection; the guide says to use a Dynamic probe for anything
    else.
- **Vertex-lit materials in Color ambient mode** clamp at the flat ambient in the fragment stage, which has no
  lights block to read the flag from.
  - Default: such a material's probe ambient can brighten but not darken below the flat ambient in Color mode;
    in Gradient mode it follows the probes fully. Documented.
- **Bake time on large scenes** with four bounces.
  - Default: 2 bounces and 128 samples; the estimate reports it before the bake runs.

## Deviations

- **R26:** the probe texture is a 4:3 horizontal cross (four faces across, three down), the layout the texture
  importer already reads for Texture Shape Cube, not 3:4. Max Size is the probe's resolution but at least 32,
  the importer's smallest.
- **R31:** Bake Reflection Probes (`bake_lighting` mode `reflection_probes`, an addition to R54's modes) keeps
  the rest of the `.lightbake` as it is, indirect layers included; it does not run the indirect phase first.
  Captures then see the scene ambient where the bake has no indirect light; a full bake gives them both.
- **R32:** with Reflection Bounces 2 or 3 a dirty bake captures every Baked probe again, not only the stale
  ones: a probe's later passes reflect the others' earlier passes.
- **R33:** `no_contributors` keeps S105's rule (refused when nothing contributes, Mixed lights or not), except
  when a Baked Reflection Probe exists: a probe captures the sky without contributors.
- **R54:** the report's `indirect` adds `baked` and `kept`; `reflection_probes` is
  `{captured, kept, files: [{entity, resolution, file, bytes}]}` so a run that keeps the probes says so.
- **R55:** the scene block's budget is `memory_budget {mobile, web, desktop, over}` beside S105's `memory`,
  whose shape stays as it was.
- **R15:** a probe is pruned only when, without it, its own place and every place pruned before it within the
  blend's reach still get their own light within the tolerance. Locking a pruned probe's whole blend set
  instead kept about nine probes in ten on an open plane.
- **AC1-AC18:** test names follow the files they extend (`StreamLightingTest`, `TextureImportSettings`,
  `TextureCook`, `BakedReflectionGpu`, `LightingWindowTest`); AC10's red-bleed golden is covered by the
  analytic `RedWallTintsWhiteFloor` instead, AC9's legacy `globalIllum` path and AC16's draw-mode name check are
  covered by reading and the MCP test, and AC18's Lua checks run through `eval_lua` in the AC17 test rather than
  a gtest. Each is listed in §7 under its real name.
- **AC19, R44-R46:** not measured: this work had no reference machine. The bake report prints each phase's seconds and
  the memory per family, so a run on the bench scene measures them.
