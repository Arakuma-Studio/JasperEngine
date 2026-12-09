# Scene rendering controls

Post-processing Volumes, the Update Mode of render-texture cameras, material channel Draw Modes and
runtime decals.

## 1. Goal

Four controls a scene author reaches for daily and JasperEngine lacks. A Post-processing Volume
gives a place its own look (a cave darker, an underwater blue) blended as the camera moves, the way
Fog Zones already blend fog. A camera that renders to a texture renders only when something shows
that texture, so a level of security monitors does not pay a scene pass per monitor every frame.
Material channel Draw Modes show what a material's albedo, normals, roughness, metallic, occlusion,
emission and mip choice really are, so an artist sees a bad normal map or an over-dark albedo
without guessing from the lit image. Runtime decals put impacts, footprints and splats on meshes
and terrain from a script, in a bounded pool, on every tier.

## 2. Scope

**In scope**
- **Post-processing Volume**: a component (Global, Box, Sphere; Blend Distance, Priority, Weight)
  linking a `.postprofile` asset whose fields each carry an override tick; resolved on the CPU at
  the display camera over the scene's Post-processing settings with the Fog Zone layering; a
  throttled colour LUT rebake; editor (component and profile Inspectors, gizmo, menus, undo), Lua,
  MCP, docs, tests.
- **Render-texture camera Update Mode**: Every Frame, When Visible, Interval, Via Scripting; a
  per-camera Render Shadows toggle; `get_render_stats` per-camera rows and a `next` hint.
- **Material channel Draw Modes** in the Scene view: Unlit, Albedo, Normals, Roughness, Metallic,
  Ambient Occlusion, Emission, Mipmaps, Validate Albedo; Validate Albedo thresholds in Project
  Settings; `set_scene_camera` keys and its `next`.
- **Runtime decals**: `Decals.spawn` in Lua and C++, clipped on a job into one shared dynamic mesh
  per material, on static meshes and Terrain; a pool with Max Decals and a Device Tier cap; recycle
  and overlap replacement; lifetime and fade; `get_render_stats` and an MCP tool to spawn and list.

**Out of scope**
- Time-based volume fades, an exclusive flag or a maximum weight: a script tweens `weight`.
- Volumes for anything but post-processing (fog keeps Fog Zones).
- Runtime (scripted) `.postprofile` clones; scripts change a volume's `weight` or `profile`.
- HTML UI or a video surface showing a camera's texture: no such route exists today (§3), so When
  Visible has no such consumer to track; a later route must stamp the camera (D7).
- Draw Modes in the Game view or in players; a numeric mip read-back; Validate Metal Specular.
- Decals on skinned meshes, InstancedMesh, transparent surfaces, sprites and voxel volumes (R43);
  decals saved in scenes or save games; a depth-reading (deferred) decal.

**Reversals of earlier specs (approved by the owner's request for these features)**
- S13 put "Post-process volumes and Volume-style blending" out of scope. This spec builds them;
  S13's Deviations records it.
- `decal-projector.md` put terrain receivers and fades out of scope. Runtime decals receive on
  Terrain and fade; the Decal Projector itself is unchanged. `decal-projector.md`'s Deviations
  records it.

## 3. Current state (read 2026-12-09, `main` at 6c6a4a6423)

**Post-processing.** One `PostProcessingSettings` per scene (`engine/core/SceneSettings.h:207-444`,
field table `SceneSettings.cpp:47`), read by the renderer at 18 places through
`scene->getPostProcessing()`. `applyPostProcessing()` (`RenderSystem.cpp:5601`) runs when
`postProcessingDirty` is set: it picks passes and uber variants (`getPostProcessingTiers`,
`RenderSystem.h:4817`) and bakes the colour LUTs (`bakePostColorLut`, `util/PostColorLut.cpp`:
exposure, tonemap, grading, LUT contribution and monochrome go into the LUT). MCP:
`apply_post_processing_preset`, `get_post_processing_status` (`editor/mcp/tools/SceneTools.cpp`).
Lua: `scene.postProcessing` copy-assign (`CoreClassesLua.cpp:4430`).

**Fog Zones** are the pattern to reuse: `FogZoneComponent` (Box, Sphere; `blendDistance`,
`priority`, `weight`, `profile`), `FogProfile.h` (`.fogprofile` JSON, a `FogFieldSet` of override
ticks, `FogFields::blend`, `FogProfileLibrary` cache with hot reload), `FogResolve.h/.cpp`
(`fogZoneDistance`, `fogZoneWeight`, layering by priority then entity id), the Inspectors
(`editor/window/InspectorFogProfiles.cpp`), `FogProfileAssetCmd`/`LinkFogProfileCmd`, the gizmo
(`SceneRender3D.cpp:412`), MCP `create_entity fog_zone`, `apply_atmosphere_preset {entity}`,
`edit_fog_profile`, `get_atmosphere_info {resolved}` (`AtmosphereTools.cpp`). There is no Global
zone.

**Render-texture cameras.** `CameraComponent.renderToTexture` plus framebuffer size and filter
(`CameraComponent.h:80-89`). `drawCameras` (`RenderSystem.cpp:20977`) renders every enabled one
every frame with its own terrain cut, foliage list and shadow maps; a disabled one keeps its last
image. Consumers are found by `samplesCameraTarget` (`RenderSystem.cpp:18638`): mesh and sprite
materials, `PointsComponent.texture`, `UIComponent.texture`. HTML UI images load only files
(`RmlRenderer::LoadTexture`), and video players only produce textures: neither can show a camera's
texture. Nothing keeps a visible set between frames; `ParticleSubsystem::markVisible` stamps a frame
number, a pattern to reuse. Reflection Probes have `updateMode` (On Load, On Move, Interval, Manual)
and `updateInterval`, timed by the scene's (scaled) `dt` (`RenderSystem.cpp:3145`).

**Draw Modes.** `ViewDrawMode` (`engine/core/render/ViewDrawMode.h`: Shaded ... Baked Bounce, saved
by name, editor-only under `JE_VIEW_DRAW_MODES`), keys in `editor/render/SceneDrawModes.cpp`, the
combo in `SceneWindow.cpp:3465`, saved in the workspace (`editor/Stream.cpp:2445`). Vertex Color is a
view variant: MESH property bits 56-59 (`ShaderPool.cpp:729`) make `ShaderVariantCompiler` rename the
shader's `main` and append one that writes the view colour, keeping every binding
(`ShaderVariantCompiler.cpp:1571`; `sameLodFadeBindings` refuses a variant whose bindings differ).
Bit 63 is the only free MESH bit. `set_scene_camera` takes `display.draw_mode`
(`ViewTools.cpp:1561`) and sets no `next`.

**Decals.** The Decal Projector clips opaque unskinned meshes in its box on the CPU
(`util/DecalGeometry.h`: `appendSurface`, scene-free; `MeshSystemDecal.cpp`) into its GameObject's
Mesh. No spawn API, pool, lifetime or fade; Terrain is never a receiver. Terrain heights:
`querySurface`, `terrainSurfaceView` (`object/TerrainEdit.h`), holes `terrain/TerrainHoles.h`.
System entities (`EntityRegistry::createSystemEntity`, used by `PixelParticles`) are never saved.
Device Tier caps: `DeviceOverride` (`device/DeviceSettings.h`, append-only), resolved by
`QualityResolver` (`ParticleBudget` is the template). `get_render_stats` lives in
`editor/mcp/tools/ProfilerTools.cpp`.

## 4. Reference

Public concepts, Unity's names: the Volume framework (Global and Local volumes, Blend Distance,
Priority, Weight, a Volume Profile with per-property override checkboxes); Camera Target Texture and
the Reflection Probe's Refresh Mode (Every Frame, Via Scripting) for the update vocabulary; the Scene
view Draw Modes (Mipmaps, Albedo, Normal, Validate Albedo) and the Rendering Debugger's material
overrides; the URP Decal Projector for decal fields. JasperEngine code it builds on: `FogResolve`,
`FogProfile`, `DecalGeometry`, the Vertex Color view variant, `samplesCameraTarget`,
`ReflectionProbeUpdateMode`. Nothing is copied from another engine.

## 5. Requirements

### A. Post-processing Volume

**Functional**
- **R1. Component.** `PostProcessingVolumeComponent` (YAML key `postprocessingvolume`):

  | Field | Type | Default | Inspector label |
  | --- | --- | --- | --- |
  | `shape` | Enum Global, Box, Sphere | Global | Mode |
  | `size` | Vector3 | (10, 10, 10) | Size (Box, Sphere) |
  | `blendDistance` | Float >= 0 | 5 | Blend Distance (Box, Sphere) |
  | `priority` | Int | 0 | Priority |
  | `weight` | Float 0..1 | 1 | Weight |
  | `profile` | AssetRef `.postprofile` | none | Profile |

  Box and Sphere use the GameObject's world transform exactly as `fogZoneDistance`/`fogZoneWeight`
  do (a Sphere of a non-uniform scale is the ellipsoid). Global weighs `weight` everywhere.
- **R2. Profile asset.** `.postprofile` (JSON, `AssetType::PostProcessingProfile`, sidecar `.meta`):
  `{"version":1,"name","description"?,"fields":{<field>:<value>}}`, field names those of
  `PostProcessingSettings`; a field present is ticked (overridden). Written canonically through
  `io::writeFileAtomic`. Unknown keys are kept on rewrite and reported; a bad value is an error
  naming the field.
- **R3. Blendable and base-only fields.** Blendable: every Float, Vector3 (colour or vector) field of
  `PostProcessingSettings` that `getPostProcessingTiers` does not read. Base-only: every Bool, enum,
  integer and asset field, `renderScale`, `msaaSamples`, the dynamic resolution fields, and every
  field `getPostProcessingTiers` reads. A profile may hold a base-only field (from a hand edit or
  `set`); the resolve ignores it and the volume Inspector, `edit_post_processing_profile` and
  `get_post_processing_status` warn "`<field>` is taken from the scene's settings only: a volume
  cannot change which passes run".
- **R4. Resolve.** Each frame, when at least one active volume with a profile exists, the base
  (the scene's settings, including script writes) is copied and the volumes are applied in order of
  ascending priority, ties by entity id: each ticked blendable field is lerped toward the profile's
  value by the volume's weight at the display camera (R5). Volumes of weight 0 or without a profile
  are skipped. The result and, per field, its source (`scene` or `volume:<entity>`) are kept.
- **R5. Display camera.** The resolve uses the scene's main camera (the Game view's and the
  player's camera). The Scene view shows that same resolved look.
- **R6. Effect off in the base.** A volume's blendable value for an effect whose pass the base
  settings leave off has no effect; the volume Inspector and `get_post_processing_status` say
  "`<Effect>` is off in the scene's settings: turn it on there (at zero strength) to let volumes
  blend it".
- **R7. Consumers.** Every renderer read of the post-processing values (the 18 sites of §3) reads
  the resolved settings when a resolve ran this frame, the scene's otherwise. The pass and variant
  set is always computed from the base.
- **R8. LUT rebake throttle.** When the resolved LUT inputs (exposure, grading, LUT contribution,
  monochrome intensity) change, the LUT is rebaked at most 15 times per second; when they stop
  changing, a final bake of the exact values follows within 100 ms. Other resolved values reach
  their uniforms every frame without a bake. No volume: no resolve, no extra bake.

**Editor UX**
- **R9.** Add Component > Effects > Post-processing Volume (beside Fog Zone); GameObject > Effects >
  Post-processing Volume (3D scenes). Inspector: Mode, Size, Blend Distance, Priority, Weight, a
  "Weight now" readout in Play, and a Profile row with New, Clone and the profile's users, as Fog
  Zone's. The R3 and R6 warnings show there.
- **R10.** Assets > Create > Post-processing Profile. The `.postprofile` Inspector lists the
  blendable fields grouped by effect (Color Grading, Monochrome, Vignette, Chromatic Aberration,
  CRT, Edge Detect, Cavity, Film Grain, VHS, Film Damage, Sharpen, Bloom, Blur, Depth of Field,
  Halation, Palette, Glitch) with an override tick per row and All/None per group. Every edit is
  one undo step (drags merge); hot reload of an external edit applies on the next frame.
- **R11.** Gizmo: the Box or Sphere shape and its blend shell, drawn as Fog Zone's; none for Global.

**Agent UX**
- **R12. MCP.** `create_entity {type: "post_processing_volume"}`.
  `apply_post_processing_preset {entity, preset}` links a profile to a volume (a `.postprofile`
  path, or a built-in preset or Look, copied on first use to
  `PostProcessingProfiles/<id>.postprofile` with its non-default blendable fields ticked);
  `{entity, unlink: true}` unlinks; one undo step. New `edit_post_processing_profile {path,
  from?: {preset|scene|profile}, set?, clear?}` (group `rendering_fx`) shaped like
  `edit_fog_profile`, one undo step, returns the profile, its users and the warnings of R3.
  `get_post_processing_status` gains `volumes: [{entity, name, shape, priority, weight, profile}]`
  (the volumes with a weight above 0 at the display camera) and, with `resolved: true`,
  `resolved: {<field>: {value, source}}`; its `next` carries the R3/R6 warnings.
- **R13. Lua.** `PostProcessingVolume(scene, entity)`: `shape`, `size`, `blendDistance`,
  `priority`, `weight`, `profile` (path or nil), read-only `currentWeight`;
  `scene.resolvedPostProcessing` (read-only `PostProcessingSettings` copy of the last resolve, the
  base when none ran); enum `PostProcessingVolumeShape`.

**Data & compatibility**
- **R14.** A new component and asset type, appended: old scenes load unchanged. The cooked scene
  reads the component through `RuntimeFields.gen.inc`; export ships the referenced profiles.

### B. Render-texture camera Update Mode

**Functional**
- **R15. Fields** on `CameraComponent` (shown only when it renders to a texture):

  | Field | Type | Default | Inspector label |
  | --- | --- | --- | --- |
  | `updateMode` | Enum Every Frame, When Visible, Interval, Via Scripting | Every Frame | Update Mode |
  | `updateInterval` | Float seconds > 0 | 1 | Interval (Interval only) |
  | `renderShadows` | Bool | true | Render Shadows |

  Old scenes have none of these keys and behave as today.
- **R16. Every Frame** renders each frame (today's behaviour).
- **R17. When Visible** renders in frame N when (a) a consumer of its texture was drawn by any camera
  pass or the editor's Scene or Game view in frame N-1, or (b) a consumer that samples its texture
  has world bounds inside a display camera's frustum in frame N (checked before the render-texture
  cameras draw, so a consumer coming into view never shows a stale image), or (c) the camera has
  never rendered. Consumers: meshes and sprites whose material samples the texture, Points, UI
  components. A camera texture bound as a shader global counts as always visible.
- **R18. Interval** renders when `updateInterval` seconds of scene time passed since its last
  render (the first frame included); time scale applies, as for Reflection Probes.
- **R19. Via Scripting** renders only on the frame after `camera:render()`; several calls in one
  frame render once. `render()` on a camera of another mode also forces a render that frame.
- **R20.** A skipped camera keeps its last image and costs no pass, shadow map, terrain cut or
  foliage list that frame.
- **R21. Render Shadows** off: the camera's pass draws lit surfaces without shadows and allocates
  no shadow map; the main camera's shadow maps are never sampled in its place.

**Agent UX**
- **R22.** `get_render_stats` gains `render_texture_cameras: [{entity, name, update_mode, rendered,
  skip_reason, frames_without_consumer}]`; `skip_reason` is `null`, `"no_consumer"`,
  `"interval"`, `"not_requested"` or `"disabled"`. When an Every Frame camera had no consumer
  drawn for 120 consecutive frames, `next` says to set its `camera.updateMode` to `when_visible`.
- **R23. Lua.** `camera.updateMode` (`CameraUpdateMode.EVERY_FRAME`, `WHEN_VISIBLE`, `INTERVAL`,
  `VIA_SCRIPTING`), `camera.updateInterval`, `camera.renderShadows`, `camera:render()`.

**Editor UX**
- **R24.** Camera Inspector, Render Target section: Update Mode, Interval, Render Shadows (undoable
  rows), and a greyed line "Skipped last frame: nothing visible shows this texture" when When Visible
  skipped it.

### C. Material channel Draw Modes

**Functional**
- **R25. Modes** appended to `ViewDrawMode` (saved by name), Scene view keys and labels:
  `unlit` Unlit, `albedo` Albedo, `normals` Normals, `roughness` Roughness, `metallic` Metallic,
  `ambient_occlusion` Ambient Occlusion, `emission` Emission, `mipmaps` Mipmaps,
  `validate_albedo` Validate Albedo.
- **R26. Output.** Unlit: base colour times vertex tint plus emission, no lighting, the material's
  alpha blending kept. Albedo: the base colour (texture, factor, vertex tint), opaque. Normals: the
  world-space shading normal (after the normal map) as `n * 0.5 + 0.5`. Roughness, Metallic,
  Ambient Occlusion: the material's value as grey. Emission: the emissive colour. Values shown as
  sRGB display colours. Terrain (drawn by the Lit path) shows its layers' values.
- **R27. Mipmaps.** The base colour texture's mip level `log2(max(|d(uv*size)/dx|,
  |d(uv*size)/dy|))` from `dFdx`/`dFdy` and `textureSize` (no `textureQueryLod`, so GLES3/WebGL2 and
  every backend run it) tints its luminance: level below -0.5 blue (the texture could be larger),
  -0.5..1 untinted, above 1 red rising to full at 3 (the texture is larger than the view needs).
  Untextured surfaces draw mid grey.
- **R28. Validate Albedo.** For a dielectric (metallic below 0.5) the albedo's sRGB luminance below
  the minimum is red, above the maximum blue, else its grey luminance; metals draw dark grey.
  Thresholds: Project Settings > Graphics > Material Checks, Validate Albedo Min Luminance (default
  30/255) and Max Luminance (240/255); a change shows on the next frame without a shader rebuild
  being visible to the user.
- **R29. One editor-only variant.** The modes are one view variant of the MESH shaders (property
  bit 63 with the channel in bits 56-59), compiled on first use, only in builds with
  `JE_VIEW_DRAW_MODES` (editor and tests); players compile and ship none of it. The Lit path
  (`mesh.frag`, and library shaders built on it) carries the hook. A shader without it (a custom or
  library shader that does not run the Lit path, sprites) draws a flat stand-in colour (slate,
  0.25, 0.28, 0.33) and is listed (R31). Play shows Shaded, as the existing modes do.

**Editor UX**
- **R30.** The Scene view Draw Mode combo gains a "Material" group (Unlit ... Emission) and a
  "Texture" group (Mipmaps, Validate Albedo), with tooltips; Mipmaps and Validate Albedo show a
  colour legend under the combo. View state, saved in the workspace; no undo.

**Agent UX**
- **R31.** `set_scene_camera {display: {draw_mode}}` accepts the R25 keys (its error lists them).
  With a material mode on, the result's `next` lists the shaders drawn in the stand-in colour
  (`"<shader>: no material channel hook, drawn slate"`), or says the variants are still compiling.
  The thresholds are `set_project_settings` keys.

### D. Runtime decals

**Functional**
- **R32. Spawn.** `Decals.spawn(material, point, normal, size, options)` (Lua) and
  `RuntimeDecals::spawn(Scene*, const DecalSpawn&)` (C++) place a decal box centred on `point`, its
  -Z along `-normal`, `size` a number (square, depth = size) or a Vector3 (width, height, depth).
  Options: `rotation` (degrees about the normal, 0), `lifetime` (seconds of scene time, 0 = until
  recycled), `fade` (seconds at the end of the lifetime, 0), `permanent` (false), `maxAngle` (80),
  `scene` (Lua: default the calling script's scene). `material` is a material asset path, or a
  texture path that gets the projector's default look (built-in Lit, alpha blended). It returns
  an integer handle, or nil (with a reason in the log) when nothing can receive it.
- **R33. Clipping on a job.** The main thread gathers the receivers' triangles in the decal's
  world bounds (R34) and returns; a worker clips them with `DecalGeometry` and the main thread
  appends the result in a later frame (the same frame when no job system runs). At most 1,024
  vertices per decal (more: the decal is refused with a warning).
- **R34. Receivers.** Opaque, unskinned MeshComponents with geometry of their own (the projector's
  rule, R2 of `decal-projector.md`), and Terrain: the heightfield is sampled at its own resolution
  over the box's footprint, holes left out; a Terrain World uses its resident tiles.
- **R35. Shared mesh.** All decals of one material are one dynamic mesh (32-bit indices) on a
  system entity per scene and material, never saved: one draw per material, no shadows, the
  projector's surface offset (0.002) and polygon offset (-2).
- **R36. Pool.** `Max Decals` (Project Settings > Graphics > Decals, default 256, 1..4096) capped
  by the Device Tier override `max_decals` (Project Settings > Quality > Device Tiers). A spawn into
  a full pool recycles the oldest non-permanent decal; when every decal is permanent the spawn is
  refused.
- **R37. Overlap.** A new decal replaces each older non-permanent decal of the same material whose
  box lies inside the new one (every corner, 1 % tolerance) and whose face area is smaller.
- **R38. Lifetime and fade.** A decal past its lifetime is removed; during its last `fade` seconds
  its vertex alpha falls linearly from 1 to 0. Fading updates the vertex buffer of that material's
  mesh once per frame, only while one fades.
- **R39. Removal.** `Decals.remove(handle)`, `Decals.clear(scene?)`; leaving Play and unloading the
  scene drop every decal.
- **R40. Read.** `Decals.count(scene?)`, `Decals.max()`, `Decals.isAlive(handle)`.

**Receivers that do not hold still**
- **R41. Moving receivers.** A decal records each receiver it was clipped on and that receiver's
  world matrix. When one of them moves, is deactivated or is destroyed, the decal is removed on the
  next frame (no decal floats in the air or stays on a door that opened). A Terrain receiver is
  checked the same way, and an edit of its heights removes the decals on the edited area.
- **R42. Skinned meshes** are never receivers: a decal over only skinned surfaces returns nil.
- **R43. InstancedMesh, transparent surfaces, sprites, voxel volumes** are never receivers.

**Agent UX**
- **R44.** `get_render_stats` gains `decals: {max, used, recycled, recycled_last_frame,
  by_material: [{material, count, vertices}]}` when the scene has decals; `next` says to raise Max
  Decals or shorten lifetimes when decals were recycled in each of the last 30 frames.
- **R45.** New tool `edit_decals {scene?, spawn?: {material, point?, normal?, ray?: {origin,
  direction}, size, rotation?, lifetime?, fade?, permanent?}, remove?: [handles], clear?}` (group
  `rendering_fx`), Play only (an error outside Play names `play_mode`): `ray` casts physics and
  terrain to find the point and normal; the result lists every live decal `{handle, material,
  point, normal, size, age, lifetime, permanent, vertices}`. With no operation it only lists.

**Editor UX**
- **R46.** Project Settings > Graphics > Decals: Max Decals; the Device Tiers table gains Max
  Decals. Undoable as every settings row is; `set_project_settings` keys.

### E. Shared

- **R47. Platforms.** Every runtime part works on GL 4.1, GLES3/WebGL2, Metal, D3D11 and Vulkan and
  on all six export targets: CPU resolves, existing passes, ordinary mesh draws, a fragment-only
  editor variant. No compute, SSBO, bindless or indirect draws.
- **R48. Cost when unused.** No volume: no resolve and no rebake. Every render-texture camera on
  Every Frame: only the consumer stamp (a pointer compare per drawn material slot while such
  cameras exist). No material Draw Mode: no variant built. No decal: no entity, no buffer, no
  per-frame work.
- **R49. Budgets** (desktop reference server, release build): resolve of 16 volumes <= 0.05 ms per
  frame; a LUT bake <= 10 ms, at most 15 per second; When Visible bookkeeping <= 0.1 ms per frame
  for 4 cameras over 5,000 meshes; decal spawn gather <= 0.5 ms on the main thread and clip <= 2 ms
  on a worker for a 1 m decal on terrain and a 10,000-triangle mesh; 256 decals of one material:
  one draw. Mobile and web inherit the same work; Low tiers should cap Max Decals.
- **R50. Docs.** `docs/features.md`, the MCP guide (`post-processing.md`, `camera.md`,
  `materials.md`, the Draw Modes in `meshes.md`), Lua API stubs and docs, `docs/mcp/TOOLS.md`.

## 6. Design constraints & decisions

- **D1. Volumes reuse Fog Zone's code, not a generic volume framework.** `fogZoneDistance` and
  `fogZoneWeight` take the shape and size, so Box and Sphere share them; Global is weight alone.
  The post-processing field table follows `FogFields` (name, label, kind, blend) and
  `PostProcessingProfileLibrary` follows `FogProfileLibrary` (cache, `reload`, `generation`).
- **D2. One resolved copy per frame.** `RenderSystem` keeps `framePostProcessing` and a
  `postSettings()` accessor the 18 sites use; `getPostProcessingTiers` takes the base only, so a
  blend never creates or destroys a pass or compiles a variant mid-blend.
- **D3. One resolve point** (the main camera), so a frame bakes at most one LUT and the Scene and
  Game views never fight over it.
- **D4. Update Mode vocabulary.** `CameraUpdateMode {EVERY_FRAME, WHEN_VISIBLE, INTERVAL,
  VIA_SCRIPTING}`, tokens `every_frame`, `when_visible`, `interval`, `via_scripting`; `updateInterval`
  is the Reflection Probe's name and unit.
- **D5. Consumer stamp.** The draw paths that call `samplesCameraTarget` stamp the sampled camera's
  `lastConsumerFrame` (a frame counter, as `ParticleSubsystem::markVisible`), through a map from
  framebuffer to camera built in the camera loop; built only while render-texture cameras exist.
- **D6. Render Shadows off** prepares the camera's `CameraShadows` with no shadow slots, so the pass
  never falls back to the main camera's maps.
- **D7. HTML UI and video.** Neither can sample a camera texture today; adding that route is not
  this spec's. Whoever adds one stamps the camera in its draw (D5) and adds it to R17.
- **D8. Material view variant.** Property bit 63 (`Mcv`) marks the variant; bits 56-59 (Vertex
  Color's, unused when bit 63 is on) hold the channel index. `ShaderVariantCompiler` wraps the
  shader as for Vertex Color and defines `MATERIAL_CHANNEL_VIEW`; `mesh.frag` writes the channel
  and returns at the point its material values are known and defines the hook marker; the appended
  `main` writes the stand-in colour when the marker is absent and records the shader as lacking it.
  The thresholds reach the shader packed into a uniform block the Lit path already binds (as the
  baked-lighting view values are), so bindings stay identical.
- **D9. Decals in world space** on per-material system entities with DYNAMIC buffers; the
  clipper is `DecalGeometry::appendSurface` fed with world-space triangles; a decal owns a vertex
  range, and removal compacts that material's mesh once per frame.
- **D10. Tool count.** `rendering_fx` holds 11 tools; this spec adds `edit_post_processing_profile`
  and `edit_decals`, so `tools/mcp/budget.json` gets a `rendering_fx` entry of 13 tools with this
  spec as its reason.

**API sketches**

```cpp
// engine/core/render/PostProcessingProfile.h
enum class PostField : uint16_t { /* one per PostProcessingSettings field */ };
struct PostProcessingProfileData { std::string name, description; PostFieldSet set; PostProcessingSettings values; };
struct PostProcessingResolve { PostProcessingSettings resolved; std::array<int32_t, POST_FIELD_COUNT> source; };
void resolvePostProcessing(const PostProcessingSettings& base, std::span<const PostVolumeSample> volumes, PostProcessingResolve& out);

// engine/core/render/RuntimeDecals.h
struct DecalSpawn { std::string material; Vector3 point, normal, size; float rotation = 0, lifetime = 0, fade = 0, maxAngle = 80; bool permanent = false; };
class RuntimeDecals { public: static uint32_t spawn(Scene*, const DecalSpawn&); static bool remove(Scene*, uint32_t);
    static void clear(Scene*); static size_t count(Scene*); static uint32_t maxDecals(); static void finishPending(Scene*); };
```

```lua
local id = Decals.spawn("Decals/BulletHole.material", hit.point, hit.normal, 0.2, {lifetime = 20, fade = 2})
local cam = Camera(scene, monitorCam); cam.updateMode = CameraUpdateMode.WHEN_VISIBLE
PostProcessingVolume(scene, cave).weight = 0.5
print(scene.resolvedPostProcessing.exposure)
```

## 7. Acceptance criteria

| AC | Requirement | Check |
| --- | --- | --- |
| AC1 | R1, R4 | `PostProcessingResolve.*` (engine unit): Global, Box and Sphere weights, priority then entity order, blend distance linear, weight 0 and missing profile skipped, sources reported |
| AC2 | R3, D2 | `PostProcessingResolve.BlendableFieldsNeverChangeThePassSet`: blending each blendable field from default to its range ends leaves `getPostProcessingTiers` unchanged; every Bool, enum and int field is base-only |
| AC3 | R2 | `PostProcessingProfile.*`: parse, canonical write, round trip, unknown keys kept, bad value error, base-only field kept and reported |
| AC4 | R7, R8 | `PostProcessingVolumeGpu.*`: a Global volume's exposure darkens the frame; moving the camera through a Box's blend region bakes at most 15 LUTs a second and the last frame matches the exact resolved values; no volume, no bake after the first |
| AC5 | R9-R11, R12 | MCP `test_post_processing_volumes.py`: `create_entity`, link a preset (copy created), edit with undo, status `volumes` and `resolved` follow the game camera's Transform, the base-only and effect-off warnings in `next`; Inspector rows found by `find_ui_item` |
| AC6 | R13 | `LuaPostProcessingVolume.*`: fields, `currentWeight`, `scene.resolvedPostProcessing` |
| AC7 | R14 | `CatalogSnapshot`, `ReflectParity` and RuntimeFields regenerated; an old fixture scene loads and re-saves unchanged |
| AC8 | R16-R20 | `RenderTextureCameraGpu.*`: per mode, the count of `"camera rtt"` passes per frame; When Visible renders on the frame its monitor enters the frustum (the read-back shows the new image that frame) and not while it is outside; Interval renders every `updateInterval`; Via Scripting only after `render()` |
| AC9 | R21 | `RenderTextureCameraGpu.RenderShadowsOffDrawsNoShadow`: a caster's shadow shows in the target with it on and not with it off; no shadow pass for that camera |
| AC10 | R22 | MCP `test_render_stats.py`: `render_texture_cameras` rows and skip reasons; the `next` hint after 120 frames with no consumer |
| AC11 | R23, R15 | `LuaCamera` tests of the fields and `render()`; `CameraFramebuffer` field round trip; old scenes default Every Frame |
| AC12 | R25-R29 | `MaterialChannelViewGpu.*`: per mode a golden (`material_view_<key>`), on glcore and Vulkan; Mipmaps blue near, red far; Validate Albedo red/blue/grey for three albedos; a shader without the hook draws slate |
| AC13 | R29 | `ModuleUsage`/player build check: the player library has no `MATERIAL_CHANNEL_VIEW` string; `tools/build.sh web` and `android` build |
| AC14 | R30, R31 | MCP `test_meshes.py`: each key accepted, a screenshot differs from Shaded, `next` names a stand-in shader; workspace keeps the mode by name |
| AC15 | R32-R35 | `DecalGeometry`/`RuntimeDecals.*` (unit): terrain lattice with holes, mesh receivers, refused over skinned-only, 1,024-vertex cap |
| AC16 | R36-R40 | `RuntimeDecals.*`: recycle oldest non-permanent, all-permanent refusal, overlap replacement, lifetime removal and fade alpha, tier cap |
| AC17 | R41 | `RuntimeDecals.MovingReceiverDropsItsDecals`, `...TerrainEditDropsDecals` |
| AC18 | R35, R49 | `RuntimeDecalsGpu.*`: a decal on terrain and on a wall is drawn; 256 decals of one material are one draw call |
| AC19 | R44-R46 | MCP `test_decals.py`: `edit_decals` spawn by ray in Play, list, remove, clear, error outside Play; `get_render_stats.decals` and its `next`; Max Decals through `set_project_settings` |
| AC20 | R32, R39 | `LuaRuntimeDecals.*`: spawn, count, isAlive, remove, clear, nil on no receiver |
| AC21 | R49 | `[bench]` lines in `PostProcessingResolve.Bench` and `RuntimeDecals.Bench` recorded in Deviations |
| AC22 | R12, R45, D10 | `tool_budget.py --check`, `test_tool_conventions.py`, `test_tool_coverage.py`, `gen_tool_docs.py --check`; eval cases for the new tool text in `tools/mcp/eval/cases.py` |

## 8. Dependencies & conflicts

- Builds on S13 (post-processing), S101 (Fog Zones), S15 (`get_render_stats`), S56 (Device Tiers),
  V1 (the view variant), `decal-projector.md` (`DecalGeometry`).
- Merge hotspots: `RenderSystem.cpp`/`.h`, `ViewDrawMode.h` and `SceneDrawModes.cpp` (another spec
  of this batch appends Render Cost: both append, names are what is saved), `AssetType.h` (appended
  values), `DeviceOverride` (appended), `ComponentType`, `RuntimeFields.gen.inc` (regenerated),
  `ProfilerTools.cpp`, `tools/mcp/budget.json`, `docs/features.md`.

## 9. Risks & defaults

- **LUT bake cost on low-end CPUs during long blends**: the 15 Hz cap bounds it; the bake time is
  measured (AC21).
- **A forked Lit shader without the hook**: drawn slate and named, never shown with wrong colours.
- **Decals dropped by a moving receiver** may surprise: documented; a decal that should follow a
  moving object belongs on a Decal Projector child of it.
- **When Visible checks frustum, not occlusion**: a monitor behind a wall still renders; documented.
- **Interval cameras** whose interval exceeds the 120-draw shadow-map release recreate their maps
  on each render; accepted.

## Deviations (implementation)

- None yet.
