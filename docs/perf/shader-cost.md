# What the built-in shaders cost on phone GPUs

This is a ranked list of the engine's and the library's fragment shaders, as the project templates and the fixtures draw them, with the causes of the most expensive ones. It was measured with `analyze_shader`, which uses Arm's Mali Offline Compiler (`docs/specs/S108-shader-cost.md`, Part I). Everything from [Measured](#measured) down is generated.

## What the numbers are

- **Cycles are an estimate of the work for one pixel, not time.** They come from the compiled shader alone, and nothing here was measured on a phone. Texture cache misses, bandwidth and what the other GPU units do meanwhile are not in them.
- **There are two kinds of cycles, and they can't be compared.** *The longest path* is the most a pixel can cost, with every loop at its limit. Where a loop has no fixed limit there is no such path, and the number is *all the code* once, marked `T`. The tables keep them apart.
- **Loops at their limit have tables of their own.** Many loops of the engine stop at a uniform, such as the number of lights near the object. The compiler can't know it, and takes the constant that the count can't pass: 8 lights for Lit, 64 steps for the volumetric fog. Those rows say what they were counted at. Their cycles and their share of a frame are a ceiling, often far above what is drawn, so they are not ranked with the others. In the `T` tables such a loop counts once, or once per turn where the compiler unrolled it.
- **Neither is what a normal pixel costs.** A branch on a uniform that is off costs next to nothing when the shader runs, but its code still counts. This matters most in the `T` tables. The [causes](#causes) also give the *cheapest path*: what every pixel pays at least.
- **The share of a frame** is cycles x pixels, against all the draws of the frame that were counted. The pixels come from a software renderer, for the one camera view the scene starts with. A template's frame is an example, not a game.

How to read a cell: `108 T LS, r64, s118` is 108 cycles of all the code, limited by the load/store unit, 64 work registers, 118 bytes of spill (values that did not fit in the registers and go to memory for each pixel).

| Unit | |
| --- | --- |
| `AR` | arithmetic |
| `FMA`, `CVT`, `SFU` | its parts on GPUs after Mali-G52: multiply and add; conversions and simple arithmetic; divisions, `sin`, `exp` and 32-bit integer multiplies |
| `LS` | load/store: memory, uniform arrays and spill |
| `VAR`, `TEX` | varyings, textures |

A cell in brackets belongs to a GPU whose device tier does not draw that variant. *Tiers* are the device tiers that draw it: L, M, H.

## How they were measured

For each project, on a scratch copy in an editor of its own:

1. Open the scene, start Play, and simulate an Android device of the Low, the Medium and the High tier in turn (`set_device_simulation`). A stopped scene draws the desktop's variants, not the phone's.
2. Wait until two lists in a row name the same shaders: right after a change some are still loading.
3. Ask `analyze_shader` for the scene, once for each of the four default GPUs, because a list gives registers and spill for one GPU only. A list stops at 100 shaders; a scene with more is asked object by object.

Mali-G57 is the main GPU: the tables are ranked by it, and by what its tier draws.

To make the tables again, with a built editor and the compiler installed (`jasperengine-editor shader-cost setup` gives the steps; each user accepts Arm's licence):

```sh
uv run --no-project --with-requirements tools/mcp/requirements.txt python tools/perf/shader_cost.py
```

Not measured:

- a mesh's depth and shadow passes, which `analyze_shader` does not list;
- vertex shaders;
- shaders that belong to a project, not to the engine or the library;
- what [the last section](#what-the-numbers-leave-out) names, scene by scene.

## Causes

Found in the GLSL and checked by changing it. "Measured on a prototype" means that the generated GLSL ES was edited and compiled again: it shows where the cost comes from, and the finished change will differ. The prototypes are of engine commit `70c5cdec79`. None of these changes is in the engine of the tables below; each cause names its issue where there is one.

### Lit with shadows: the Scene view's debug views are in every game's shader

Issue [#1892](https://github.com/Arakuma-Studio/JasperEngine/issues/1892).

`mesh.frag` calls `shadowDebugColor()` (`includes/lights.glsl`), which holds a second light loop and a second shadow lookup, and `bakedLightingViewColor()` with baked light. Only the editor can turn them on. All the code, on a prototype without them:

| Variant | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
| --- | --- | --- | --- | --- |
| Lit, one directional light | 103 to 49.5 | 108 to 46.2 | 98 to 38.8 | 94.5 to 37.8 |
| Lit with baked light | 301 to 145 | 322 to 144 | 243 to 85.7 | 229 to 84.1 |
| Terrain, High | 467 to 350 | 445 to 331 | 227 to 132 | 222 to 129 |

**This is not a gain per pixel.** The shader's cost is counted over all the code, and a uniform branch already skips these views when the game runs: the cheapest path keeps its 13 load/store cycles on Mali-G57. What goes away is code to download, compile and cache, and a number that says more than the game does. The spill stays on Mali-G52 and G57. In a fork of Lit in Play, with 48 objects and shadows, no pixel changed.

### Lit with shadows: the shadow lookup runs inside the light loop

Issue [#1893](https://github.com/Arakuma-Studio/JasperEngine/issues/1893).

The lookup needs most of the registers while the material, the view and the sums of the lights are alive, so they spill on all four GPUs. The shader also has the code of Medium shadows, chosen by a uniform, although Android's default Shadow Quality is Low; and its loops end on values read from the shadow map, so its longest path has no limit. On a prototype, all the code / bytes of spill:

| Lit, one directional light | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
| --- | --- | --- | --- | --- |
| Without the debug views | 49.5 / 156 | 46.2 / 130 | 38.8 / 192 | 37.8 / 176 |
| And only Low's shadow code | 45.8 / 180 | 43.2 / 152 | 31.3 / 162 | 33.2 / 190 |
| And each light's shadow read before the material | 40.2 / 92 | 38.2 / 64 | 31.8 / 76 | 31.3 / 54 |

**These cycles are counted over all the code too, so they are not a gain per pixel.** The spill is one: on the cheapest path, load/store goes from 27 / 13 / 10 / 9 cycles today to 19 / 11 / 2 / 2 with all three steps, in the order of the table. That is much for the two newer GPUs and little for Mali-G57. No pixel changed in Play, with Shadow Quality Low. With Medium or High shadows only the last step applies. Only a prototype that also drops the check against light leaks has no spill, and that changes the picture.

### HTML UI: text and boxes share a shader with gradients and blurred shadows

Issue [#1891](https://github.com/Arakuma-Studio/JasperEngine/issues/1891).

`htmlui_prim.frag` draws every kind of primitive, and the registers and the spill are those of its worst one. A gradient on the seam of two tiles calls `gradientStops()` four times, and each call is copied in place. On a prototype, longest path / bytes of spill:

| | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
| --- | --- | --- | --- | --- |
| Today | 260 / 212 | 107 / 94 | 171 / 106 | 187 / 94 |
| Without gradients and blurred shadows | 67 / 60 | 29.3 / 0 | 12.5 / 0 | 12.5 / 0 |
| Cheapest path, load/store, today | 9 | 10 | 6 | 9 |
| Cheapest path, load/store, without them | 0 | 2 | 3 | 3 |

The longest path is a gradient's, not a word's. The cheapest path is what text and flat boxes would gain. A second shader splits batches, which costs draw calls.

### Sprite with Dissolve and a pixel outline

`library/sprite.frag` tests whether each neighbour has burnt away, and computes the dissolve's noise again for each: five 32-bit integer hashes a neighbour, and integer multiplies run on the `SFU` of Mali-G57. On a prototype, longest path:

| | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
| --- | --- | --- | --- | --- |
| Today | 97 | 117.8 | 42.3 | 30.1 |
| Without the inline, which is off by default | 55.7 | 67.8 | 23.9 | 17.2 |
| Without the test (the picture changes) | 36 | 25.3 | 17.4 | 12.7 |
| With a float hash | 95 | 67.5 | 32.8 | 32.8 |

A float hash is not the way: it helps only some GPUs, and the CPU's copy of the dissolve would no longer match.

### A fork of Lit starts at more than twice Lit's code

Issue [#1894](https://github.com/Arakuma-Studio/JasperEngine/issues/1894).

In a scene with only directional lights the built-in Lit has a variant without point and spot lights, `Dlo` in the tables. A fork never gets it: the engine can't know that its source still compiles that way. All the code / bytes of spill, measured in Play on the 3D template with 48 more objects:

| Lit | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
| --- | --- | --- | --- | --- |
| Built-in | 103 / 156 | 108 / 118 | 98 / 274 | 94.5 / 260 |
| Fork, not edited | 220 / 336 | 237 / 286 | 164 / 466 | 158 / 434 |
| Fork that defines `DIRECTIONAL_LIGHTS_ONLY` | 103 / 156 | 108 / 118 | 98 / 274 | 94.5 / 260 |

No pixel changed between the two forks. The define by hand is an experiment, not a tip: a point light added later is then drawn wrong. In this scene it did not show at all. These too are cycles over all the code, not a gain per pixel.

The same fork also lost Mesh LOD and GPU Instancing, which no cycle here shows: it drew 37,719 triangles in 48 draw calls, and the built-in 10,693 in 33. The engine turns both off for a fork, because a fork may move the vertices. That is issue [#1901](https://github.com/Arakuma-Studio/JasperEngine/issues/1901).

### Lit shaders are built for eight lights when the scene has one

Issue [#1895](https://github.com/Arakuma-Studio/JasperEngine/issues/1895).

Without shadows, the light loop is what fills the registers: the compiler copies its body for each of the 8 lights an object can have. With more than 32 work registers a Mali GPU runs half the threads, however many lights the loop meets. On a prototype whose loop goes to 1, on Mali-G57:

| Without shadows | Work registers | Cheapest path, load/store |
| --- | --- | --- |
| Toon | 63 to 31 | 13 to 0 |
| Simple Lit | 62 to 31 | 11 to 0 |
| Foliage | 60 to 31 | 3 to 0 |
| Lit, one directional light and fog | 56 to 31 | not compared |
| Lit, any light | 64 to 62, spill 34 to 0 | 8 to 0 |

Their longest path falls a lot too (Toon from 44 to 5.1 cycles), but **that is not a gain per pixel**: with one light the loop already stops after one turn. Not every GPU gets there: Toon stays at 48 on Mali-G52, and Simple Lit at 49 to 51 on Mali-G615 and Immortalis-G925. The size for 4 lights, which exists, does not get below 32 either, and shaders with shadows gain little. With one sun, no pixel changed in a fork of Lit and in one of Toon. It would cost more variants in an export.

## Checked, and not worth a change

- **Volumetric fog.** `volumetricfog` is far ahead of every other shader, and most of that is the method. Its loops stop at a uniform, and the compiler counts them at their limits: 64 steps, 8 volumes and 4 lights. A phone uses Atmosphere Quality Low: 16 steps, 2 volumes and 1 light, on a sixteenth of the pixels. The longest path with each quality's own limits built in, on a prototype / bytes of spill:

  | | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
  | --- | --- | --- | --- | --- |
  | As measured | 11400 / 88 | 17100 / 230 | 15600 / 178 | 15800 / 170 |
  | Atmosphere Quality High | 9560 / 64 | 10900 / 162 | 14300 / 178 | 11600 / 146 |
  | Medium | 2190 / 144 | 2400 / 48 | 2060 / 12 | 2160 / 22 |
  | Low | 314 / 92 | 169 / 8 | 144 / 0 | 140 / 0 |

  So its share of the frame in the tables is far too high on a phone, and so are the cycles of that scene. The same goes for `volumetricclouds`. (The three last rows are the march for the screen, without the slices that only Medium and High draw with the same shader.) Medium without volumes and lights has no spill on Mali-G57 and later, so a shader for each case would help there.
- **The fog's upsampling and its blur.** `volumetriccomposite` runs on every pixel of the screen, and half of its longest path is the edge of an object: 4 texels are read for a pixel, and 9 more only where none of the 4 fits. Without those 9, on a prototype, 99 cycles become 65 on Mali-G57, and 47 without the clouds too; the spill stays (86 and 70 bytes). The 9 texels keep thin objects from getting a halo, so they can't go. `atmospheredenoise` reads 25 texels on Low and 9 on Medium and High, on a sixteenth of the pixels: under 1% of that frame.
- **`mediump`.** 16-bit arithmetic is almost absent from the engine's shaders, but asking for it gains little. A particle stays at 1.75 cycles on Mali-G57, gets worse on G52 (2.3 to 2.58) and falls from 0.88 to 0.5 on G925. A particle with fog goes from 9.1 to 9.02 on G57. Lit without shadows gains 0 to 5% on G57, and its arithmetic gets worse on G52. The conversions cost what the smaller type saves, and Lit still needs more than 32 registers, the limit below which more threads fit.
- **Terrain at High on a phone.** The most expensive terrain here is High because the fixture's project has no Terrain Quality, and *absent means High*, so that older projects keep their picture. The project templates set Low for Android and iOS. In that fixture, all the code / bytes of spill:

  | Terrain Quality | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
  | --- | --- | --- | --- | --- |
  | High | 467 / 908 | 445 / 1074 | 227 / 1186 | 222 / 1150 |
  | Medium | 266 / 328 | 288 / 286 | 194 / 474 | 190 / 414 |
  | Low | 262 / 336 | 270 / 314 | 194 / 446 | 192 / 426 |

  An older project with a terrain gains by setting `graphics.terrainQuality.android` to `low`. Its picture changes: with stochastic tiling 1.6% of the pixels moved by more than 8 of 255, with extended Lit layers 40%.

## Measured

Mali Offline Compiler 2026.7.0, engine commit `b6a8e3d6d9`, 76 scenes, 532 variants of the engine's and the library's shaders.

### Drawn on Low, the longest path

The most a pixel can cost. Compare these rows with each other, not with those of the other tables.

| # | Variant | Tiers | Mali-G52 (Low) | Mali-G57 (Low) | Mali-G615 (Medium) | Immortalis-G925 (High) | 16-bit | Largest share of a frame | Scenes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | `atmospheredenoise` | L M H | 186.7 AR, r64, s4 | 106 FMA, r63 | 270 LS, r64, s50 | 176 LS, r64, s34 | 0% | 0.5% (fixtures/atmosphere bench.scene) | 2 |
| 2 | `volumetriccomposite` | L M H | 234 LS, r64, s116 | 99 LS, r64, s86 | 83 LS, r64, s74 | 61 LS, r64, s66 | 0% | 7.7% (fixtures/atmosphere bench.scene) | 2 |
| 3 | `mesh_library_rim_BLEND_ADDITIVE_TEXTURE_0f7e31af_UltUv1NorFogAop` | L M H | 13.13 AR, r32 | 9.438 FMA, r31 | 3.423 AR, r31 | 3.414 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 4 | `particles_library_particles_BLEND_ADDITIVE_f5232637_StrFogAna` | L M H | 12.53 AR, r32 | 9.1 FMA, r30 | 3.345 AR, r31 | 3.298 AR, r31 | 0% | not counted | 1 |
| 5 | `mesh_library_hologram_BLEND_ADDITIVE_BLEND_MODE_ADDITIVE_SCANLINE_TEXTURE_eb931185_UltNorFogAop` | L M H | 12.37 AR, r31 | 9 FMA, r30 | 3.195 AR, r29 | 3.186 AR, r29 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 6 | `mesh_library_glass_BLEND_ALPHA_NORMAL_MAP_38477b72_UltUv1Nor` | L M H | 12.42 AR, r32 | 8.625 SFU, r31 | 3.264 AR, r31 | 3.248 AR, r31 | 0% | 0.2% (fixtures/shader-library-export Phase3B.scene) | 2 |
| 7 | `mesh_library_fake_lit_AXIS_FOG_BLEND_NONE_MATCAP_212afa21_UltUv1NorVc4FogAop` | L M H | 11.83 AR, r32 | 8.475 FMA, r31 | 3.134 AR, r31 | 3.156 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 8 | `mesh_library_glass_BLEND_ALPHA_BLUR_9f5e50b5_UltNor` | L M H | 10.63 AR, r32 | 8.375 SFU, r31 | 3.75 SFU, r31 | 3.75 SFU, r31 | 0% | 0.1% (fixtures/shader-library-export Phase3B.scene) | 2 |
| 9 | `mesh_library_water_BLEND_ALPHA_WAVES_a9bf82a1_UltNorFog` | L M H | 10.8 AR, r45 | 8.375 FMA, r31 | 2.939 AR, r31 | 2.939 AR, r31 | 0% | 0% (fixtures/shader-library-export Lit.scene) | 1 |
| 10 | `mesh_library_matcap_BLEND_NONE_MATCAP_MODE_MULTIPLY_RIM_7c198e97_UltUv1NorVc4FogAop` | L M H | 11 AR, r32 | 7.85 FMA, r31 | 2.878 AR, r31 | 2.891 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 11 | `mesh:Uv1,Nor,Nmp,Vc3,Aop,Vtl` | L M H | 8.633 AR, r31 | 6.85 FMA, r31 | 2.463 AR, r31 | 2.456 AR, r31 | 0% | 0% (fixtures/unified-lighting Main Scene.scene) | 1 |
| 12 | `mesh_library_triplanar_BLEND_NONE_NOISE_MASK_SPACE_WORLD_TOP_BOTTOM_97175c4d_NorVc4FogAopVtl` | L M H | 9.467 AR, r32 | 6.65 FMA, r31 | 2.508 AR, r63 | 2.508 AR, r62 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 13 | `mesh_library_fake_lit_BLEND_NONE_EMISSION_SHADOW_TEXTURE_VERTEX_AO_243b9c51_Uv1NorVc4FogAopVtl` | L M H | 9.033 AR, r32 | 6.625 FMA, r31 | 2.461 AR, r31 | 2.477 AR, r32 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 14 | `mesh_library_triplanar_BLEND_NONE_NOISE_MASK_SPACE_WORLD_TOP_BOTTOM_97175c4d_UltNorVc4FogAop` | L M H | 9.367 AR, r32 | 6.563 FMA, r31 | 2.486 AR, r63 | 2.486 AR, r62 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 15 | `mesh_library_sprite_BLEND_ALPHA_FLASH_OUTLINE_67a424ed_UltUv1Vc4FogAop` | L M H | 9.3 AR, r32 | 6.15 FMA, r31 | 2.541 AR, r31 | 2.531 AR, r31 | 0% | 0.2% (fixtures/shader-library-export Lit.scene) | 1 |
| 16 | `mesh_library_glass_BLEND_ALPHA_058991de_UltNor` | L M H | 8.167 AR, r32 | 6.125 SFU, r31 | 2.625 SFU, r31 | 2.625 SFU, r31 | 0% | not counted | 1 |
| 17 | `mesh_library_water_BLEND_ALPHA_REFRACTION_9536adc5_UltNor` | L M H | 8 AR, r32 | 6.063 FMA, r31 | 2.227 AR, r31 | 2.22 AR, r31 | 0% | not counted | 1 |
| 18 | `mesh_library_toon_BLEND_NONE_RAMP_03d3ef69_Uv1NorVc4FogAopVtl` | L M H | 8.2 AR, r30 | 5.9 FMA, r31 | 2.194 AR, r31 | 2.184 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 19 | `mesh_library_panner_BLEND_NONE_COMBINE_ADD_DISTORTION_SECOND_LAYER_02cd7678_UltUv1Vc4FogAop` | L M H | 7.667 AR, r32 | 5.563 FMA, r31 | 2.08 AR, r31 | 2.07 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 20 | `mesh_library_directional_tint_BLEND_NONE_ebc4fbec_UltUv1NorFogAop` | L M H | 7.3 AR, r29 | 5.5 FMA, r30 | 1.944 AR, r31 | 1.938 AR, r31 | 0% | 0.2% (fixtures/shader-library-export Lit.scene) | 1 |
| 21 | `mesh_library_vertex_lit_BLEND_NONE_EMISSION_VERTEX_COLOR_3b17222a_Uv1NorVc4FogAopVtl` | L M H | 7.467 AR, r32 | 5.375 FMA, r31 | 2.063 SFU, r31 | 2.063 SFU, r31 | 0% | 0% (fixtures/shader-library-export Lit.scene) | 1 |
| 22 | `mesh_library_dissolve_BLEND_NONE_VERTEX_COLOR_c2fffb0e_UltUv1Vc4FogAop` | L M H | 7.367 AR, r30 | 5.35 FMA, r31 | 1.908 AR, r31 | 1.898 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 23 | `mesh_library_sprite_BLEND_ALPHA_COLOR_REPLACE_FLASH_GLOW_GRAYSCALE_HUE_SHIFT_OUTLINE_OVERLAY_20d778dc_UltUv1Vc4TxrSfxSfr` | L M H | 7.967 AR, r32 | 5.35 FMA, r32 | 2.283 AR, r32 | 2.264 AR, r32 | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 24 | `mesh_library_fake_lit_AXIS_FOG_BLEND_NONE_EMISSION_MATCAP_SHADOW_TEXTURE_VERTEX_AO_a710b37e_Uv1Uv2NorVc4AopVtl` | L M H | 7 AR, r57 | 5.25 SFU, r31 | 2.438 SFU, r31 | 2.438 SFU, r31 | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 25 | `skycomposite` | L M H | 6.867 AR, r32 | 5.188 FMA, r31 | 1.85 AR, r31 | 1.85 AR, r31 | 0% | 0.4% (fixtures/atmosphere bench.scene) | 2 |
| 26 | `mesh_library_foliage_ALPHA_CLIP_BLEND_NONE_WIND_MASK_HEIGHT_3fac3c60_Uv1NorVc4FogAopVtl` | L M H | 7 AR, r28 | 5 FMA, r28 | 1.82 AR, r31 | 1.82 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 27 | `mesh_library_simple_lit_BLEND_NONE_VERTEX_COLOR_6c5500c5_Uv1NorVc4FogAopVtl` | L M H | 6.833 AR, r28 | 5 FMA, r28 | 1.811 AR, r31 | 1.805 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 28 | `mesh_library_spin_bob_BLEND_NONE_VERTEX_COLOR_388bd0a6_Uv1NorVc4FogAopVtl` | L M H | 6.833 AR, r28 | 5 FMA, r28 | 1.811 AR, r31 | 1.805 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 29 | `mesh_library_vertex_color_BLEND_NONE_TEXTURE_f5299e29_Uv1NorVc4FogAopVtl` | L M H | 6.917 AR, r30 | 5 FMA, r31 | 1.811 AR, r31 | 1.805 AR, r31 | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |

312 more cost less than 5 cycles.

### Drawn on Low, the longest path with loops at their limit

A ceiling: the most a pixel could cost if the scene asked for every turn. Compare a row with rows counted at the same limit, or with itself after a change.

| # | Variant | Tiers | Mali-G52 (Low) | Mali-G57 (Low) | Mali-G615 (Medium) | Immortalis-G925 (High) | 16-bit | Loops counted at | Share of a frame, at most | Scenes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | `volumetricfog` | L M H | 11400 LS, r64, s88 | 17100 LS, r64, s230 | 15600 LS, r64, s178 | 15800 LS, r64, s170 | 0% | 64 steps, 8 volumes, 4 lights | 83.6% (fixtures/atmosphere bench.scene) | 2 |
| 2 | `volumetricclouds` | L M H | 1575 AR, r61 | 1179 FMA, r64 | 372.9 AR, r64 | 372.9 AR, r64 | 0% | 96 steps, 6 light steps | 0.8% (fixtures/atmosphere bench.scene) | 2 |
| 3 | `mesh_library_sprite_BLEND_ALPHA_DISSOLVE_FLASH_OUTLINE_OUTLINE_STYLE_PIXEL4_21605898_UltUv1Vc4TxrSfxSfr` | L M H | 97 AR, r63 | 117.8 SFU, r57 | 42.33 AR, r56 | 30.07 AR, r52 | 0% | 2 texels of outline, 32 ramp steps | 62.8% (fixtures/pixel-fx-game Main.scene) | 1 |
| 4 | `htmluiprim` | L M H | 260 LS, r63, s212 | 107 LS, r64, s94 | 171 LS, r64, s106 | 187 LS, r64, s94 | 0% | 16 gradient stops, 16 clip corners | not counted | 5 |
| 5 | `mesh_lit_Lq_PucNorVc4` | L | 146 LS, r63, s56 | 72 LS, r64, s34 | (47 LS, r64, s26) | (47 LS, r64, s26) | 0% | 8 lights | 99.1% (fixtures/lighting/bench bench.scene) | 1 |
| 6 | `mesh_library_toon_BLEND_ADDITIVE_RIM_SPECULAR_4967f23f_Uv1PucNorVc4Aop` and 4 more | L M H | 53 AR, r63 | 44 LS, r63 | 43 LS, r63 | 43 LS, r63 | 0% | 8 lights | 1.5% (fixtures/shader-library-export Blend.scene) | 1 |
| 7 | `mesh_lit_Lq_PucNorSkiMtaAop` | L | 88.67 AR, r63, s12 | 44 LS, r63 | (44 LS, r63) | (44 LS, r63) | 0% | 8 lights | 0.9% (fixtures/lighting/bench bench.scene) | 1 |
| 8 | `mesh_library_simple_lit_BLEND_ADDITIVE_EMISSION_NORMAL_MAP_6e641bdc_Uv1PucNorVc4Aop` and 3 more | L M H | 50.83 AR, r63 | 43 LS, r62 | 43 LS, r63 | 43 LS, r61 | 0% | 8 lights | 1.4% (fixtures/shader-library-export Blend.scene) | 1 |
| 9 | `mesh_library_simple_lit_BLEND_MULTIPLY_EMISSION_NORMAL_MAP_248e3a0f_Uv1PucNorVc4Aop` | L M H | 51 AR, r63 | 43 LS, r63 | 43 LS, r63 | 43 LS, r61 | 0% | 8 lights | 1.4% (fixtures/shader-library-export Blend.scene) | 1 |
| 10 | `mesh_library_foliage_ALPHA_CLIP_BLEND_ADDITIVE_WIND_MASK_VERTEX_COLOR_1a6a4f22_Uv1PucNorVc4Aop` and 3 more | L M H | 44.67 AR, r61 | 40 LS, r52 | 40 LS, r61 | 40 LS, r61 | 0% | 8 lights | 4.5% (fixtures/shader-library-export Blend.scene) | 1 |
| 11 | `mesh_library_foliage_ALPHA_CLIP_BLEND_MULTIPLY_WIND_MASK_VERTEX_COLOR_2494ad58_Uv1PucNorVc4Aop` | L M H | 45 AR, r62 | 40 LS, r60 | 40 LS, r60 | 40 LS, r60 | 0% | 8 lights | 4.6% (fixtures/shader-library-export Blend.scene) | 1 |
| 12 | `mesh:Puc,Nor,Vc4,Fog,Dlo` | L M H | 36.67 AR, r64 | 27.38 FMA, r56 | 8.553 AR, r58 | 8.553 AR, r58 | 0% | 8 lights | 0.7% (fixtures/runtime-shaders Main Scene.scene) | 1 |
| 13 | `mesh:Puc,Nor,Tan,Vc4,Dlo` | L M H | 31.33 AR, r57 | 23.38 FMA, r31 | 6.92 AR, r31 | 6.914 AR, r31 | 0% | 8 lights | 16.5% (fixtures/splines Main Scene.scene) | 1 |
| 14 | `mesh:Puc,Nor,Vc4,Dlo` | L M H | 31.33 AR, r57 | 23.38 FMA, r31 | 6.92 AR, r31 | 6.914 AR, r31 | 0% | 8 lights | 100% (fixtures/shadows-off Main Scene.scene) | 2 |
| 15 | `mesh_library_sprite_BLEND_ALPHA_OUTLINE_OUTLINE_STYLE_PIXEL4_90c0cebb_UltUv1Vc4TxrSfr` | L M H | 22.5 AR, r57 | 21 TEX, r32 | 10.5 TEX, r32 | 10.5 TEX, r32 | 0% | 2 texels of outline, 32 ramp steps | 11.2% (fixtures/pixel-fx-game Main.scene) | 1 |
| 16 | `htmlui:Tex` | L M H | 42.83 AR, r31 | 15.25 SFU, r31 | 6.875 SFU, r31 | 6.875 SFU, r31 | 0% | 16 clip corners | not counted | 5 |
| 17 | `htmlui` | L M H | 40 AR, r31 | 12.75 SFU, r31 | 6 SFU, r31 | 6 SFU, r31 | 0% | 16 clip corners | 0% (test-projects/upgrade-from-main/project scenes/Level1.scene) | 5 |
| 18 | `mesh:Ult,Uv1,Nor,Vc4,Txr,L2d` | L M H | 15 LS, r23 | 9.5 SFU, r27 | 7 LS, r27 | 7 LS, r27 | 0% | 16 2D lights | 100% (test-projects/upgrade-from-main/project scenes/Arena2D.scene) | 1 |
| 19 | `atmospheredepth` | L M H | 13.63 AR, r28 | 9.15 FMA, r21 | 3.772 AR, r24 | 3.772 AR, r24 | 0% | 16 texels | 0% (fixtures/atmosphere bench.scene) | 2 |
| 20 | `htmluigradient` | L M H | 8.467 AR, r26 | 5.375 FMA, r20 | 2.017 AR, r22 | 2.008 AR, r22 | 0% | 16 gradient stops | not counted | 2 |

1 more cost less than 5 cycles.

### Drawn on Low, all the code

The size of the code, not what a pixel costs. Compare these rows, and their spill, with each other only.

| # | Variant | Tiers | Mali-G52 (Low) | Mali-G57 (Low) | Mali-G615 (Medium) | Immortalis-G925 (High) | 16-bit | Largest share of a frame | Scenes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | `mesh:Uv1,Puc,Shw,Nor,Ter,Tpb` | L M H | 467 T LS, r63, s908 | 445 T LS, r64, s1074 | 227 T LS, r64, s1186 | 222 T LS, r64, s1150 | 0% | 99.9% (fixtures/stochastic-tiling Main Scene.scene) | 1 |
| 2 | `mesh_lit_Lq_PucShwNorVc4Bk1Bk2` | L | 301 T LS, r63, s392 | 322 T LS, r64, s306 | (243 T LS, r64, s462) | (229 T LS, r64, s446) | 0% | 98.3% (fixtures/lighting/room scenes/Room.scene) | 1 |
| 3 | `mesh_lit_TrVoSpLq_PucShwNorVc4` | L | 224 T LS, r63, s336 | 267 T LS, r64, s370 | (167 T LS, r64, s458) | (164 T LS, r64, s474) | 0% | 9.3% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 4 | `mesh_lit_HxLq_Uv1PucShwNorVc4` | L | 235 T LS, r63, s448 | 258 T LS, r64, s470 | (167 T LS, r64, s602) | (169 T LS, r64, s562) | 0% | 9.8% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 5 | `mesh_lit_Lq_PucShwNorVc4Bk1` | L | 229 T LS, r63, s288 | 251 T LS, r64, s296 | (173 T LS, r64, s474) | (171 T LS, r64, s422) | 0% | 1.7% (fixtures/lighting/room scenes/Room.scene) | 1 |
| 6 | `mesh_lit_ShLq_PucShwNorVc4` | L | 236 T LS, r63, s352 | 250 T LS, r64, s292 | (165 T LS, r64, s470) | (159 T LS, r64, s462) | 0% | 9% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 7 | `mesh_lit_CcLq_Uv1PucShwNorNmpTanAop` | L | 229 T LS, r63, s368 | 248 T LS, r64, s320 | (165 T LS, r64, s482) | (164 T LS, r64, s470) | 0% | 4% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 8 | `mesh:Puc,Shw,Nor,Aop,Vtl` | L | 215 T LS, r63, s264 | 247 T LS, r64, s278 | (161 T LS, r64, s410) | (159 T LS, r64, s370) | 0% | 1.1% (fixtures/unified-lighting Main Scene.scene) | 1 |
| 9 | `mesh_lit_AnLq_PucShwNorVc4` | L | 230 T LS, r63, s344 | 246 T LS, r64, s292 | (167 T LS, r64, s486) | (162 T LS, r64, s446) | 0% | 8.5% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 10 | `mesh_lit_SpLq_PucShwNorVc4` | L | 224 T LS, r63, s308 | 246 T LS, r64, s290 | (165 T LS, r64, s438) | (157 T LS, r64, s406) | 0% | 8.9% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 11 | `mesh_lit_CcLq_PucShwNorTanAop` | L | 222 T LS, r63, s328 | 242 T LS, r64, s282 | (164 T LS, r64, s430) | (162 T LS, r64, s422) | 0% | 2% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 12 | `mesh:Puc,Shw,Nor,Aop` | L | 222 T LS, r63, s280 | 240 T LS, r64, s244 | (160 T LS, r64, s378) | (159 T LS, r64, s346) | 0% | 2.4% (fixtures/unified-lighting Main Scene.scene) | 2 |
| 13 | `mesh:Puc,Shw,Nor,Ski,Aop` | L | 222 T LS, r63, s280 | 240 T LS, r64, s244 | (160 T LS, r64, s378) | (159 T LS, r64, s346) | 0% | 0.2% (test-projects/upgrade-from-main/project scenes/Level1.scene) | 1 |
| 14 | `mesh:Puc,Shw,Nor,Ski,Mta,Aop` | L | 222 T LS, r63, s280 | 240 T LS, r64, s244 | (160 T LS, r64, s378) | (159 T LS, r64, s346) | 0% | 5% (fixtures/shadows Main Scene.scene) | 2 |
| 15 | `mesh_lit_CcCmLq_Uv1PucShwNorVc4` | L | 227 T LS, r63, s380 | 239 T LS, r64, s334 | (168 T LS, r64, s514) | (166 T LS, r64, s474) | 0% | 9.1% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 16 | `mesh_lit_Lq_Uv1PucShwNorNmpTanAop` | L | 230 T LS, r63, s328 | 239 T LS, r64, s294 | (164 T LS, r64, s434) | (162 T LS, r64, s426) | 0% | 7.7% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 17 | `mesh:Uv1,Puc,Shw,Nor,Nmp,Vc3,Aop,Vtl` | L | 224 T LS, r63, s332 | 238 T LS, r64, s286 | (162 T LS, r64, s454) | (161 T LS, r64, s422) | 0% | 1.6% (fixtures/unified-lighting Main Scene.scene) | 1 |
| 18 | `mesh_lit_CcCmLq_Uv1PucShwNorTanAop` | L | 222 T LS, r63, s352 | 238 T LS, r64, s350 | (167 T LS, r64, s502) | (164 T LS, r64, s458) | 0% | 3.8% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 19 | `mesh_lit_Lq_PucShwNorVc4` | L | 220 T LS, r63, s336 | 237 T LS, r64, s286 | (164 T LS, r64, s466) | (158 T LS, r64, s434) | 0% | 8.1% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 20 | `mesh_lit_Lq_Uv1PucShwNorTanAop` | L | 224 T LS, r63, s332 | 237 T LS, r64, s300 | (164 T LS, r64, s434) | (162 T LS, r64, s426) | 0% | 6.5% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 21 | `mesh_lit_ThLq_Uv1PucShwNorTerTpbDlo` | L M H | 220 T LS, r63, s364 | 234 T LS, r64, s398 | 129 T LS, r64, s470 | 127 T LS, r64, s450 | 0% | 64.9% (fixtures/pbr-extended-export Hex.scene) | 1 |
| 22 | `mesh:Uv1,Puc,Shw,Nor,Vc4,Ams` | L | 222 T LS, r63, s304 | 233 T LS, r64, s262 | (163 T LS, r64, s446) | (161 T LS, r64, s406) | 0% | 0% (fixtures/stochastic-tiling Main Scene.scene) | 1 |
| 23 | `mesh:Puc,Shw,Nor,Vc4,Ist,Vtl` | L | 216 T LS, r63, s328 | 232 T LS, r64, s278 | (164 T LS, r64, s458) | (160 T LS, r64, s434) | 0% | 2.6% (fixtures/unified-lighting Main Scene.scene) | 1 |
| 24 | `mesh:Puc,Shw,Nor,Vc4,Vtl` | L | 216 T LS, r63, s328 | 232 T LS, r64, s278 | (164 T LS, r64, s458) | (160 T LS, r64, s434) | 0% | 2.1% (fixtures/unified-lighting Main Scene.scene) | 1 |
| 25 | `mesh_lit_Lq_Uv1PucShwNorTan` | L | 226 T LS, r63, s328 | 231 T LS, r64, s308 | (161 T LS, r64, s482) | (161 T LS, r64, s462) | 0% | 2.5% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 26 | `mesh:Uv1,Puc,Shw,Nor,Nmp,Vc4` | L | 215 T LS, r63, s304 | 230 T LS, r64, s286 | (166 T LS, r64, s474) | (163 T LS, r64, s426) | 0% | 0% (fixtures/stochastic-tiling Main Scene.scene) | 1 |
| 27 | `mesh_lit_Lq_PucShwNorTanAop` | L | 217 T LS, r63, s296 | 230 T LS, r64, s248 | (160 T LS, r64, s390) | (160 T LS, r64, s382) | 0% | 9.4% (fixtures/pbr-extended-export Lobes.scene) | 1 |
| 28 | `mesh:Puc,Shw,Nor,Vc4` | L | 219 T LS, r63, s324 | 228 T LS, r64, s266 | (163 T LS, r64, s466) | (158 T LS, r64, s418) | 0% | 96.5% (fixtures/shader-library Main Scene.scene) | 6 |
| 29 | `mesh:Uv1,Puc,Shw,Nor,Nmp,Vc3,Aop` | L | 220 T LS, r63, s316 | 226 T LS, r64, s260 | (163 T LS, r64, s426) | (160 T LS, r64, s414) | 0% | 3% (fixtures/unified-lighting Main Scene.scene) | 1 |
| 30 | `mesh:Uv1,Puc,Shw,Nor,Vc4` | L | 223 T LS, r63, s304 | 223 T LS, r64, s290 | (164 T LS, r64, s486) | (164 T LS, r64, s418) | 0% | 93.2% (test-projects/upgrade-from-main/project scenes/Level1.scene) | 1 |
| 31 | `mesh:Uv1,Puc,Shw,Nor,Ter,Dlo` | L M H | 124 T LS, r63, s212 | 130 T LS, r64, s198 | 100 T LS, r64, s298 | 97.8 T LS, r64, s258 | 0% | 99% (fixtures/physics-placement Pebbles.scene) | 1 |
| 32 | `mesh_lit_TrVoSpLq_PucShwNorVc4Dlo` | L M H | 115 T LS, r63, s208 | 125 T LS, r64, s182 | 98.1 T LS, r64, s306 | 96.4 T LS, r64, s298 | 0% | 49.4% (fixtures/pbr-extended-export Transmission.scene) | 1 |
| 33 | `mesh_lit_HxLq_Uv1PucShwNorVc4TxrDlo` | L M H | 123 T LS, r64, s264 | 123 T LS, r64, s238 | 101 T LS, r64, s426 | 100 T LS, r64, s394 | 0% | 35.1% (fixtures/pbr-extended-export Hex.scene) | 1 |
| 34 | `mesh:Uv1,Puc,Shw,Nor,Nmp,Vc3,Fog,Aop,Dlo` | L M H | 106 T LS, r64, s176 | 117 T LS, r64, s150 | 97.7 T LS, r64, s266 | 95.6 T LS, r64, s246 | 0% | 3.9% (fixtures/runtime-shaders Main Scene.scene) | 1 |
| 35 | `mesh:Puc,Shw,Nor,Fog,Ski,Mta,Aop,Dlo` | L M H | 101 T LS, r64, s112 | 113 T LS, r64, s98 | 97.7 T LS, r64, s226 | 96.5 T LS, r64, s212 | 0% | 1.5% (fixtures/runtime-shaders Main Scene.scene) | 1 |
| 36 | `mesh:Puc,Shw,Nor,Vc4,Fog,Dlo` | L M H | 106 T LS, r64, s168 | 112 T LS, r64, s134 | 97.9 T LS, r64, s258 | 95.1 T LS, r64, s242 | 0% | 75.9% (fixtures/runtime-shaders Main Scene.scene) | 2 |
| 37 | `mesh:Puc,Shw,Nor,Vc4,Fog,Ist,Dlo` | L M H | 106 T LS, r64, s168 | 112 T LS, r64, s134 | 97.9 T LS, r64, s258 | 95.1 T LS, r64, s242 | 0% | 1.7% (fixtures/runtime-shaders Main Scene.scene) | 1 |
| 38 | `mesh_lit_Lq_Uv1PucShwNorNmpVc4Dlo` | L M H | 107 T LS, r63, s168 | 111 T LS, r64, s142 | 98.9 T LS, r64, s290 | 95.1 T LS, r64, s262 | 0% | 98.7% (fixtures/procmat-baked Main.scene) | 1 |
| 39 | `mesh:Puc,Shw,Nor,Ibl,Aop,Dlo` | L M H | 99.5 T LS, r63, s112 | 110 T LS, r64, s98 | 96.6 T LS, r64, s218 | 94.1 T LS, r64, s194 | 0% | 11.1% (fixtures/shader-regressions Main Scene.scene) | 1 |
| 40 | `mesh:Uv1,Puc,Shw,Nor,Tan,Vc4,Txr,Dlo` | L M H | 108 T LS, r64, s164 | 110 T LS, r64, s130 | 97.9 T LS, r64, s278 | 95.2 T LS, r64, s258 | 0% | 8.8% (fixtures/shader-regressions Main Scene.scene) | 1 |
| 41 | `mesh:Uv1,Puc,Shw,Nor,Vc4,Dlo` | L M H | 108 T LS, r63, s160 | 110 T LS, r64, s130 | 97.9 T LS, r64, s278 | 95.2 T LS, r64, s258 | 0% | 5.9% (fixtures/shader-regressions Main Scene.scene) | 1 |
| 42 | `mesh_lit_Lq_Uv1PucShwNorVc4Dlo` | L M H | 110 T LS, r63, s172 | 110 T LS, r64, s130 | 99.1 T LS, r64, s298 | 95.4 T LS, r64, s262 | 0% | 50.3% (fixtures/pbr-extended-export Transmission.scene) | 1 |
| 43 | `mesh:Puc,Shw,Nor,Aop,Dlo` | L M H | 102 T LS, r63, s120 | 109 T LS, r64, s92 | 96.4 T LS, r64, s210 | 93.4 T LS, r64, s188 | 0% | not counted | 1 |
| 44 | `mesh:Puc,Shw,Nor,Ski,Aop,Dlo` | L M H | 102 T LS, r63, s120 | 109 T LS, r64, s92 | 96.4 T LS, r64, s210 | 93.4 T LS, r64, s188 | 0% | 14.3% (fixtures/pose-animation Main Scene.scene) | 1 |
| 45 | `mesh:Puc,Shw,Nor,Ski,Mta,Aop,Dlo` | L M H | 102 T LS, r63, s120 | 109 T LS, r64, s92 | 96.4 T LS, r64, s210 | 93.4 T LS, r64, s188 | 0% | 1.4% (fixtures/extra-pass Main Scene.scene) | 1 |
| 46 | `mesh:Puc,Shw,Nor,Vc4,Dlo` | L M H | 105 T LS, r63, s140 | 109 T LS, r64, s116 | 97.1 T LS, r64, s266 | 94.4 T LS, r64, s252 | 0% | 100% (fixtures/shadows Legacy.scene) | 12 |
| 47 | `mesh:Puc,Shw,Nor,Vc4,Ist,Dlo` | L M H | 105 T LS, r63, s140 | 109 T LS, r64, s116 | 97.1 T LS, r64, s266 | 94.4 T LS, r64, s252 | 0% | 1.3% (fixtures/extra-pass Main Scene.scene) | 1 |
| 48 | `mesh_lit_Lq_PucShwNorVc4Dlo` | L M H | 103 T LS, r63, s156 | 108 T LS, r64, s118 | 98 T LS, r64, s274 | 94.5 T LS, r64, s260 | 0% | 99.4% (templates/3d assets/scenes/Main.scene) | 3 |
| 49 | `mesh_library_toon_BLEND_NONE_RIM_SPECULAR_8616db49_Uv1PucShwNorVc4FogAop` | L | 95.8 T LS, r64, s240 | 102 T LS, r64, s206 | (66.7 T LS, r64, s246) | (66 T LS, r64, s262) | 0% | 0.9% (fixtures/shader-library-export Lit.scene) | 1 |
| 50 | `mesh_library_water_ABSORPTION_BLEND_ALPHA_DEPTH_FOAM_REFRACTION_e8ab487a_PucShwNor` | L M H | 85.5 T LS, r64, s244 | 101 T LS, r64, s210 | 61.4 T LS, r64, s226 | 60.2 T LS, r64, s210 | 0% | 7.9% (fixtures/shader-library-export Phase3B.scene) | 2 |
| 51 | `mesh_library_toon_BLEND_NONE_RAMP_RIM_f7806bba_Uv1PucShwNorVc4FogAopVtl` | L | 86.2 T LS, r64, s232 | 100 T LS, r64, s222 | (64.8 T LS, r64, s242) | (64.6 T LS, r64, s258) | 0% | 0.9% (fixtures/shader-library-export Lit.scene) | 1 |
| 52 | `mesh_library_simple_lit_BLEND_NONE_EMISSION_NORMAL_MAP_fa69fb5a_Uv1PucShwNorVc4FogAop` | L | 95.8 T LS, r64, s228 | 98 T LS, r64, s210 | (64.6 T LS, r64, s242) | (63.5 T LS, r64, s232) | 0% | 1.2% (fixtures/shader-library-export Lit.scene) | 1 |
| 53 | `mesh_library_simple_lit_BLEND_NONE_EMISSION_NORMAL_MAP_fa69fb5a_Uv1PucShwNorVc4FogAopVtl` | L | 89 T LS, r64, s240 | 97.2 T LS, r64, s198 | (65.9 T LS, r64, s246) | (64 T LS, r64, s248) | 0% | 0.9% (fixtures/shader-library-export Lit.scene) | 1 |
| 54 | `mesh_library_water_BLEND_ALPHA_WAVES_a9bf82a1_PucShwNorFog` | L | 82 T LS, r64, s220 | 97 T LS, r64, s186 | (65.9 T LS, r64, s238) | (64.6 T LS, r64, s220) | 0% | 0.1% (fixtures/shader-library-export Lit.scene) | 1 |
| 55 | `mesh_library_simple_lit_BLEND_NONE_NORMAL_MAP_e3b28901_Uv1PucShwNorVc3Aop` and 1 more | L | 83.5 T LS, r63, s208 | 96.5 T LS, r64, s158 | (62.4 T LS, r64, s218) | (62.2 T LS, r64, s214) | 0% | 0.6% (fixtures/shader-library Main Scene.scene) | 2 |
| 56 | `mesh_library_simple_lit_BLEND_NONE_EMISSION_2f732c42_Uv1PucShwNorVc4Vtl` | L | 83.5 T LS, r63, s232 | 96 T LS, r64, s178 | (63.7 T LS, r64, s254) | (62.2 T LS, r64, s230) | 0% | 0.3% (fixtures/shader-library Main Scene.scene) | 1 |
| 57 | `mesh_library_toon_BLEND_NONE_RIM_SPECULAR_8616db49_PucShwNorAop` and 1 more | L | 87 T LS, r63, s228 | 95.8 T LS, r64, s190 | (63.1 T LS, r64, s234) | (63.5 T LS, r64, s226) | 0% | 0.1% (fixtures/shader-library Main Scene.scene) | 1 |
| 58 | `mesh_library_toon_BLEND_NONE_RAMP_SPECULAR_9ce5954a_Uv1PucShwNorVc4` | L | 89 T LS, r63, s244 | 94.8 T LS, r64, s178 | (65.3 T LS, r64, s238) | (62.1 T LS, r64, s218) | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 59 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_Uv1PucShwNorVc4Fog` | L | 85.5 T LS, r64, s216 | 93.2 T LS, r64, s190 | (64.1 T LS, r64, s234) | (63.3 T LS, r64, s218) | 0% | 84.4% (fixtures/shader-library-export Lit.scene) | 1 |
| 60 | `mesh_library_glass_BLEND_ALPHA_058991de_PucShwNor` | L | 84.2 T LS, r64, s200 | 91.8 T LS, r64, s158 | (63.4 T LS, r64, s202) | (63.1 T LS, r64, s202) | 0% | not counted | 1 |
| 61 | `mesh_library_spin_bob_BLEND_NONE_ba71264c_Uv1PucShwNorVc4FogAop` | L | 91.2 T LS, r64, s200 | 91 T LS, r64, s158 | (61.4 T LS, r64, s202) | (61.1 T LS, r64, s190) | 0% | 1.5% (fixtures/shader-library-export Lit.scene) | 1 |
| 62 | `mesh_library_triplanar_BLEND_NONE_NOISE_MASK_SPACE_OBJECT_3a670f60_PucShwNorVc4FogAop` | L | 87.5 T LS, r64, s184 | 90.5 T LS, r64, s154 | (61.8 T LS, r64, s194) | (62.3 T LS, r64, s194) | 0% | 0.8% (fixtures/shader-library-export Lit.scene) | 1 |
| 63 | `mesh_library_dissolve_BLEND_NONE_WORLD_NOISE_ad3548b6_Uv1PucShwNorVc4FogAop` | L | 86.5 T LS, r64, s188 | 90.2 T LS, r64, s170 | (63.2 T LS, r64, s194) | (62.2 T LS, r64, s202) | 0% | 1.4% (fixtures/shader-library-export Lit.scene) | 1 |
| 64 | `mesh_library_vertex_color_BLEND_NONE_3b7cca9a_PucShwNorVc4FogAop` | L | 89 T LS, r64, s192 | 89.5 T LS, r64, s154 | (62.8 T LS, r64, s206) | (60.8 T LS, r64, s194) | 0% | 1.3% (fixtures/shader-library-export Lit.scene) | 1 |
| 65 | `mesh_library_water_BLEND_ALPHA_5c4e8648_PucShwNorAop` | L | 82.8 T LS, r63, s204 | 89.2 T LS, r64, s162 | (59.3 T LS, r64, s214) | (59.8 T LS, r64, s218) | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 66 | `mesh_library_glass_BLEND_ALPHA_REFLECTION_MAP_fe83203e_PucShwNorAop` | L M H | 82.5 T LS, r64, s208 | 89 T LS, r64, s158 | 63.1 T LS, r64, s198 | 61.6 T LS, r64, s202 | 0% | 1.3% (fixtures/shader-library-export Phase3B.scene) | 1 |
| 67 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_PucShwNorAop` | L | 81 T LS, r63, s200 | 88.8 T LS, r64, s158 | (62.9 T LS, r64, s234) | (61.4 T LS, r64, s218) | 0% | 0.3% (fixtures/shader-library Main Scene.scene) | 1 |
| 68 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_PucShwNorAopVtl` and 1 more | L | 79.8 T LS, r63, s200 | 88.8 T LS, r64, s182 | (62.1 T LS, r64, s226) | (61 T LS, r64, s226) | 0% | 0.3% (fixtures/shader-library Main Scene.scene) | 1 |
| 69 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_Uv1PucShwNorTer` and 2 more | L M H | 81 T LS, r63, s200 | 88.8 T LS, r64, s158 | 62.9 T LS, r64, s234 | 61.4 T LS, r64, s218 | 0% | 86.5% (fixtures/shader-library-export Phase3B.scene) | 5 |
| 70 | `mesh_library_water_BLEND_ALPHA_WAVES_a9bf82a1_PucShwNorAop` | L | 82.8 T LS, r63, s204 | 88.8 T LS, r64, s190 | (59.8 T LS, r64, s218) | (58.9 T LS, r64, s210) | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 71 | `mesh_library_vertex_color_BLEND_NONE_3b7cca9a_PucShwNorVc3Aop` and 1 more | L | 77.2 T LS, r63, s176 | 88.2 T LS, r64, s144 | (60.8 T LS, r64, s182) | (60.8 T LS, r64, s178) | 0% | 0.1% (fixtures/shader-library Main Scene.scene) | 1 |
| 72 | `mesh_library_triplanar_BLEND_NONE_NOISE_MASK_SPACE_WORLD_TOP_BOTTOM_97175c4d_PucShwNorVc4` | L | 77.8 T LS, r63, s168 | 88 T LS, r64, s144 | (61.7 T LS, r64, s186) | (60.6 T LS, r64, s182) | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 73 | `mesh_library_dissolve_BLEND_NONE_VERTEX_COLOR_c2fffb0e_Uv1PucShwNorVc3Aop` | L | 76.8 T LS, r63, s188 | 87.8 T LS, r64, s148 | (60.7 T LS, r64, s186) | (59.7 T LS, r64, s182) | 0% | 0.1% (fixtures/shader-library Main Scene.scene) | 1 |
| 74 | `mesh_library_dissolve_BLEND_NONE_WORLD_NOISE_ad3548b6_Uv1PucShwNorVc4` | L | 81.5 T LS, r63, s180 | 87.8 T LS, r64, s148 | (60.7 T LS, r64, s186) | (59.7 T LS, r64, s182) | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 75 | `mesh_library_spin_bob_BLEND_NONE_ba71264c_Uv1PucShwNorVc4` and 1 more | L | 77.8 T LS, r63, s176 | 87.8 T LS, r64, s144 | (61 T LS, r64, s182) | (60.4 T LS, r64, s178) | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 76 | `mesh_library_vertex_color_BLEND_NONE_TEXTURE_f5299e29_Uv1PucShwNorVc4Aop` | L | 77.8 T LS, r63, s176 | 87.8 T LS, r64, s144 | (61 T LS, r64, s182) | (60.4 T LS, r64, s178) | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 77 | `mesh_library_toon_BLEND_NONE_885a8638_Uv1PucShwNorVc4Vtl` | L | 82.5 T LS, r63, s220 | 87.5 T LS, r64, s166 | (62.9 T LS, r64, s222) | (61.1 T LS, r64, s222) | 0% | 0.1% (fixtures/shader-library Main Scene.scene) | 1 |
| 78 | `mesh_library_foliage_ALPHA_CLIP_BLEND_NONE_WIND_MASK_HEIGHT_3fac3c60_Uv1PucShwNorVc3Aop` and 2 more | L | 79.2 T LS, r63, s184 | 86.2 T LS, r64, s144 | (62.2 T LS, r64, s210) | (61.6 T LS, r64, s194) | 0% | 0% (fixtures/shader-library Main Scene.scene) | 1 |
| 79 | `mesh_library_foliage_ALPHA_CLIP_BLEND_NONE_WIND_MASK_VERTEX_COLOR_bec3b97e_Uv1PucShwNorVc4FogAop` | L | 87 T LS, r64, s196 | 86.2 T LS, r64, s162 | (62.4 T LS, r64, s214) | (63.1 T LS, r64, s202) | 0% | 3.2% (fixtures/shader-library-export Lit.scene) | 1 |
| 80 | `mesh_library_toon_BLEND_NONE_885a8638_Uv1PucShwNorVc4` | L | 85 T LS, r63, s228 | 84.5 T LS, r64, s166 | (62.1 T LS, r64, s202) | (61.1 T LS, r64, s210) | 0% | 0.1% (fixtures/shader-library Main Scene.scene) | 1 |

### Not drawn on Low, the longest path

The most a pixel can cost. Compare these rows with each other, not with those of the other tables.

None of 5 cycles or more.

2 more cost less than 5 cycles.

### Not drawn on Low, the longest path with loops at their limit

A ceiling: the most a pixel could cost if the scene asked for every turn. Compare a row with rows counted at the same limit, or with itself after a change.

| # | Variant | Tiers | Mali-G52 (Low) | Mali-G57 (Low) | Mali-G615 (Medium) | Immortalis-G925 (High) | 16-bit | Loops counted at | Scenes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | `mesh_lit_Lq_PucNorVc4Til` | M H | (895 LS, r63, s92) | (433 LS, r64, s58) | 303 LS, r64, s46 | 303 LS, r64, s46 | 0% | 32 lights | 1 |
| 2 | `mesh_lit_Lq_PucNorSkiMtaAopTil` | M H | (528 LS, r63, s48) | (247.5 SFU, r64, s14) | 100 AR, r64, s6 | 100 AR, r64, s4 | 0% | 32 lights | 1 |

### Not drawn on Low, all the code

The size of the code, not what a pixel costs. Compare these rows, and their spill, with each other only.

| # | Variant | Tiers | Mali-G52 (Low) | Mali-G57 (Low) | Mali-G615 (Medium) | Immortalis-G925 (High) | 16-bit | Scenes |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | `mesh_lit_TrVoSpLq_PucShwNorVc4Til` | M H | (218 T LS, r63, s348) | (262 T LS, r64, s392) | 158 T LS, r64, s518 | 156 T LS, r64, s518 | 0% | 1 |
| 2 | `mesh_lit_Lq_PucShwNorVc4TilBk1Bk2` | M H | (245 T LS, r63, s360) | (256 T LS, r64, s362) | 181 T LS, r64, s414 | 182 T LS, r64, s458 | 0% | 1 |
| 3 | `mesh_lit_HxLq_Uv1PucShwNorVc4Til` | M H | (233 T LS, r63, s452) | (245 T LS, r64, s452) | 162 T LS, r64, s642 | 164 T LS, r64, s614 | 0% | 1 |
| 4 | `mesh:Puc,Shw,Nor,Aop,Vtl,Til` | M H | (210 T LS, r63, s300) | (240 T LS, r64, s284) | 153 T LS, r64, s426 | 152 T LS, r64, s422 | 0% | 1 |
| 5 | `mesh_lit_CcCmLq_Uv1PucShwNorVc4Til` | M H | (229 T LS, r63, s404) | (236 T LS, r64, s416) | 160 T LS, r64, s534 | 158 T LS, r64, s528 | 0% | 1 |
| 6 | `mesh_lit_CcLq_Uv1PucShwNorNmpTanAopTil` | M H | (224 T LS, r63, s388) | (236 T LS, r64, s396) | 159 T LS, r64, s506 | 154 T LS, r64, s486 | 0% | 1 |
| 7 | `mesh_lit_SpLq_PucShwNorVc4Til` | M H | (208 T LS, r63, s324) | (236 T LS, r64, s300) | 155 T LS, r64, s486 | 153 T LS, r64, s458 | 0% | 1 |
| 8 | `mesh_lit_CcCmLq_Uv1PucShwNorTanAopTil` | M H | (221 T LS, r63, s384) | (234 T LS, r64, s352) | 158 T LS, r64, s502 | 156 T LS, r64, s494 | 0% | 1 |
| 9 | `mesh_lit_CcLq_PucShwNorTanAopTil` | M H | (217 T LS, r63, s316) | (234 T LS, r64, s334) | 155 T LS, r64, s474 | 154 T LS, r64, s454 | 0% | 1 |
| 10 | `mesh_lit_Lq_Uv1PucShwNorNmpTanAopTil` | M H | (218 T LS, r63, s336) | (234 T LS, r64, s326) | 154 T LS, r64, s454 | 153 T LS, r64, s458 | 0% | 1 |
| 11 | `mesh:Puc,Shw,Nor,Aop,Til` | M H | (200 T LS, r63, s304) | (230 T LS, r64, s274) | 149 T LS, r64, s398 | 152 T LS, r64, s406 | 0% | 2 |
| 12 | `mesh:Puc,Shw,Nor,Ski,Aop,Til` | M H | (200 T LS, r63, s304) | (230 T LS, r64, s274) | 149 T LS, r64, s398 | 152 T LS, r64, s406 | 0% | 1 |
| 13 | `mesh:Puc,Shw,Nor,Ski,Mta,Aop,Til` | M H | (200 T LS, r63, s304) | (230 T LS, r64, s274) | 149 T LS, r64, s398 | 152 T LS, r64, s406 | 0% | 2 |
| 14 | `mesh_lit_Lq_PucShwNorVc4TilBk1` | M H | (226 T LS, r63, s324) | (230 T LS, r64, s344) | 155 T LS, r64, s482 | 154 T LS, r64, s482 | 0% | 1 |
| 15 | `mesh:Uv1,Puc,Shw,Nor,Vc4,Ams,Til` | M H | (218 T LS, r63, s320) | (228 T LS, r64, s292) | 156 T LS, r64, s494 | 149 T LS, r64, s458 | 0% | 1 |
| 16 | `mesh_lit_ShLq_PucShwNorVc4Til` | M H | (218 T LS, r63, s344) | (228 T LS, r64, s340) | 158 T LS, r64, s526 | 152 T LS, r64, s490 | 0% | 1 |
| 17 | `mesh_lit_AnLq_PucShwNorVc4Til` | M H | (221 T LS, r63, s328) | (227 T LS, r64, s338) | 159 T LS, r64, s502 | 157 T LS, r64, s470 | 0% | 1 |
| 18 | `mesh:Puc,Shw,Nor,Vc4,Til` | M H | (204 T LS, r63, s288) | (225 T LS, r64, s284) | 154 T LS, r64, s454 | 151 T LS, r64, s478 | 0% | 6 |
| 19 | `mesh_lit_Lq_Uv1PucShwNorTanAopTil` | M H | (217 T LS, r63, s336) | (224 T LS, r64, s304) | 154 T LS, r64, s478 | 153 T LS, r64, s446 | 0% | 1 |
| 20 | `mesh:Puc,Shw,Nor,Vc4,Ist,Vtl,Til` | M H | (219 T LS, r63, s308) | (222 T LS, r64, s318) | 158 T LS, r64, s514 | 153 T LS, r64, s466 | 0% | 1 |
| 21 | `mesh:Puc,Shw,Nor,Vc4,Vtl,Til` | M H | (219 T LS, r63, s308) | (222 T LS, r64, s318) | 158 T LS, r64, s514 | 153 T LS, r64, s466 | 0% | 1 |
| 22 | `mesh:Uv1,Puc,Shw,Nor,Nmp,Vc4,Til` | M H | (214 T LS, r63, s292) | (222 T LS, r64, s334) | 158 T LS, r64, s538 | 154 T LS, r64, s486 | 0% | 1 |
| 23 | `mesh_lit_Lq_PucShwNorVc4Til` | M H | (215 T LS, r63, s332) | (222 T LS, r64, s312) | 154 T LS, r64, s510 | 152 T LS, r64, s462 | 0% | 1 |
| 24 | `mesh:Uv1,Puc,Shw,Nor,Nmp,Vc3,Aop,Vtl,Til` | M H | (213 T LS, r63, s324) | (220 T LS, r64, s316) | 155 T LS, r64, s478 | 153 T LS, r64, s466 | 0% | 1 |
| 25 | `mesh:Uv1,Puc,Shw,Nor,Vc4,Til` | M H | (220 T LS, r63, s348) | (220 T LS, r64, s310) | 156 T LS, r64, s514 | 155 T LS, r64, s482 | 0% | 1 |
| 26 | `mesh:Uv1,Puc,Shw,Nor,Nmp,Vc3,Aop,Til` | M H | (208 T LS, r63, s304) | (217 T LS, r64, s304) | 154 T LS, r64, s450 | 152 T LS, r64, s442 | 0% | 1 |
| 27 | `mesh_lit_Lq_PucShwNorTanAopTil` | M H | (209 T LS, r63, s272) | (216 T LS, r64, s288) | 153 T LS, r64, s414 | 150 T LS, r64, s410 | 0% | 1 |
| 28 | `mesh_lit_Lq_Uv1PucShwNorTanTil` | M H | (215 T LS, r63, s352) | (209 T LS, r64, s320) | 157 T LS, r64, s470 | 155 T LS, r64, s486 | 0% | 1 |
| 29 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_PucShwNorAopVtlTil` and 1 more | M H | (84.2 T LS, r63, s240) | (92.5 T LS, r64, s182) | 61.6 T LS, r64, s254 | 59.6 T LS, r64, s242 | 0% | 1 |
| 30 | `mesh_library_water_BLEND_ALPHA_WAVES_a9bf82a1_PucShwNorAopTil` | M H | (77.8 T LS, r63, s204) | (92.2 T LS, r64, s190) | 61 T LS, r64, s242 | 61.4 T LS, r64, s234 | 0% | 1 |
| 31 | `mesh_library_glass_BLEND_ALPHA_058991de_PucShwNorTil` | M H | (78.8 T LS, r64, s204) | (91.8 T LS, r64, s186) | 61.6 T LS, r64, s242 | 59.1 T LS, r64, s218 | 0% | 1 |
| 32 | `mesh_library_water_BLEND_ALPHA_WAVES_a9bf82a1_PucShwNorFogTil` | M H | (85.5 T LS, r64, s224) | (91.5 T LS, r64, s202) | 68.3 T LS, r64, s274 | 67.1 T LS, r64, s254 | 0% | 1 |
| 33 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_Uv1PucShwNorVc4FogTil` | M H | (83 T LS, r64, s216) | (91.2 T LS, r64, s214) | 59.9 T LS, r64, s270 | 61 T LS, r64, s258 | 0% | 1 |
| 34 | `mesh_library_simple_lit_BLEND_NONE_NORMAL_MAP_e3b28901_Uv1PucShwNorVc3AopTil` and 1 more | M H | (81.8 T LS, r63, s224) | (91.2 T LS, r64, s178) | 60.6 T LS, r64, s238 | 58 T LS, r64, s230 | 0% | 2 |
| 35 | `mesh_library_water_BLEND_ALPHA_5c4e8648_PucShwNorAopTil` | M H | (81 T LS, r63, s200) | (91.2 T LS, r64, s186) | 60 T LS, r64, s242 | 60.6 T LS, r64, s234 | 0% | 1 |
| 36 | `mesh_library_toon_BLEND_NONE_RIM_SPECULAR_8616db49_Uv1PucShwNorVc4FogAopTil` | M H | (90.8 T LS, r64, s252) | (90.5 T LS, r64, s222) | 64.8 T LS, r64, s286 | 64.6 T LS, r64, s270 | 0% | 1 |
| 37 | `mesh_library_foliage_ALPHA_CLIP_BLEND_NONE_WIND_MASK_VERTEX_COLOR_bec3b97e_Uv1PucShwNorVc4FogAopTil` | M H | (80.2 T LS, r64, s208) | (90.2 T LS, r64, s182) | 61 T LS, r64, s250 | 59.5 T LS, r64, s244 | 0% | 1 |
| 38 | `mesh_library_toon_BLEND_NONE_RAMP_RIM_f7806bba_Uv1PucShwNorVc4FogAopVtlTil` | M H | (85 T LS, r64, s252) | (90.2 T LS, r64, s238) | 64.2 T LS, r64, s286 | 60.9 T LS, r64, s278 | 0% | 1 |
| 39 | `mesh_library_water_ABSORPTION_BLEND_ALPHA_DEPTH_FOAM_REFRACTION_e8ab487a_PucShwNorTil` | M H | (88.8 T LS, r64, s232) | (90.2 T LS, r64, s202) | 60.9 T LS, r64, s254 | 60.5 T LS, r64, s246 | 0% | 1 |
| 40 | `mesh_library_toon_BLEND_NONE_RIM_SPECULAR_8616db49_PucShwNorAopTil` and 1 more | M H | (83.2 T LS, r63, s224) | (89.5 T LS, r64, s194) | 60.5 T LS, r64, s262 | 58.4 T LS, r64, s254 | 0% | 1 |
| 41 | `mesh_library_toon_BLEND_NONE_RAMP_SPECULAR_9ce5954a_Uv1PucShwNorVc4Til` | M H | (82.8 T LS, r63, s216) | (88.8 T LS, r64, s194) | 60.8 T LS, r64, s258 | 60.8 T LS, r64, s246 | 0% | 1 |
| 42 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_PucShwNorAopTil` and 1 more | M H | (77.8 T LS, r63, s212) | (87.5 T LS, r64, s182) | 59.2 T LS, r64, s238 | 57.8 T LS, r64, s238 | 0% | 3 |
| 43 | `mesh_library_simple_lit_BLEND_NONE_EMISSION_2f732c42_Uv1PucShwNorVc4VtlTil` | M H | (79.2 T LS, r63, s232) | (87.5 T LS, r64, s190) | 61.9 T LS, r64, s254 | 58.5 T LS, r64, s254 | 0% | 1 |
| 44 | `mesh_library_simple_lit_BLEND_NONE_EMISSION_NORMAL_MAP_fa69fb5a_Uv1PucShwNorVc4FogAopVtlTil` | M H | (86.8 T LS, r64, s252) | (87.2 T LS, r64, s226) | 64.9 T LS, r64, s294 | 61.8 T LS, r64, s274 | 0% | 1 |
| 45 | `mesh_library_foliage_ALPHA_CLIP_BLEND_NONE_WIND_MASK_HEIGHT_3fac3c60_Uv1PucShwNorVc3AopTil` and 2 more | M H | (76.2 T LS, r63, s192) | (87 T LS, r64, s170) | 59.6 T LS, r64, s226 | 57.8 T LS, r64, s214 | 0% | 1 |
| 46 | `mesh_library_dissolve_BLEND_NONE_WORLD_NOISE_ad3548b6_Uv1PucShwNorVc4FogAopTil` | M H | (91 T LS, r64, s208) | (85.8 T LS, r64, s174) | 63.1 T LS, r64, s242 | 60.1 T LS, r64, s236 | 0% | 1 |
| 47 | `mesh_library_toon_BLEND_NONE_885a8638_Uv1PucShwNorVc4Til` | M H | (78.8 T LS, r63, s200) | (84 T LS, r64, s170) | 59.1 T LS, r64, s246 | 58.3 T LS, r64, s230 | 0% | 1 |
| 48 | `mesh_library_toon_BLEND_NONE_885a8638_Uv1PucShwNorVc4VtlTil` | M H | (79.8 T LS, r63, s224) | (83.5 T LS, r64, s182) | 61.9 T LS, r64, s262 | 59.8 T LS, r64, s234 | 0% | 1 |
| 49 | `mesh_library_spin_bob_BLEND_NONE_ba71264c_Uv1PucShwNorVc4FogAopTil` | M H | (79 T LS, r64, s208) | (83.2 T LS, r64, s182) | 60.9 T LS, r64, s222 | 60 T LS, r64, s222 | 0% | 1 |
| 50 | `mesh_library_triplanar_BLEND_NONE_NOISE_MASK_SPACE_OBJECT_3a670f60_PucShwNorVc4FogAopTil` | M H | (87.5 T LS, r64, s204) | (83 T LS, r64, s174) | 61.4 T LS, r64, s242 | 59.6 T LS, r64, s228 | 0% | 1 |
| 51 | `mesh_library_simple_lit_BLEND_NONE_EMISSION_NORMAL_MAP_fa69fb5a_Uv1PucShwNorVc4FogAopTil` | M H | (93.2 T LS, r64, s240) | (82.8 T LS, r64, s206) | 63.9 T LS, r64, s270 | 62.1 T LS, r64, s274 | 0% | 1 |
| 52 | `mesh_library_vertex_color_BLEND_NONE_3b7cca9a_PucShwNorVc4FogAopTil` | M H | (86.5 T LS, r64, s196) | (82.5 T LS, r64, s170) | 58.1 T LS, r64, s218 | 60.2 T LS, r64, s230 | 0% | 1 |
| 53 | `mesh_library_dissolve_BLEND_NONE_WORLD_NOISE_ad3548b6_Uv1PucShwNorVc4Til` | M H | (78.2 T LS, r63, s184) | (82.2 T LS, r64, s152) | 58.6 T LS, r64, s226 | 58.4 T LS, r64, s210 | 0% | 1 |
| 54 | `mesh_library_dissolve_BLEND_NONE_VERTEX_COLOR_c2fffb0e_Uv1PucShwNorVc3AopTil` | M H | (81 T LS, r63, s204) | (80 T LS, r64, s146) | 58.6 T LS, r64, s226 | 58.4 T LS, r64, s210 | 0% | 1 |
| 55 | `mesh_library_triplanar_BLEND_NONE_NOISE_MASK_SPACE_WORLD_TOP_BOTTOM_97175c4d_PucShwNorVc4Til` | M H | (74.2 T LS, r63, s180) | (79.8 T LS, r64, s148) | 59 T LS, r64, s222 | 57.6 T LS, r64, s206 | 0% | 1 |
| 56 | `mesh_library_spin_bob_BLEND_NONE_ba71264c_Uv1PucShwNorVc4IstTil` and 1 more | M H | (75.8 T LS, r63, s176) | (79.2 T LS, r64, s144) | 58.9 T LS, r64, s218 | 58.1 T LS, r64, s210 | 0% | 1 |
| 57 | `mesh_library_vertex_color_BLEND_NONE_3b7cca9a_PucShwNorVc3AopTil` and 1 more | M H | (77.8 T LS, r63, s164) | (79.2 T LS, r64, s144) | 59.8 T LS, r64, s222 | 57.6 T LS, r64, s202 | 0% | 1 |
| 58 | `mesh_library_vertex_color_BLEND_NONE_TEXTURE_f5299e29_Uv1PucShwNorVc4AopTil` | M H | (75.8 T LS, r63, s176) | (79.2 T LS, r64, s144) | 58.9 T LS, r64, s218 | 58.1 T LS, r64, s210 | 0% | 1 |

## Scenes

Cycles of Mali-G57 for each screen pixel, by device tier, and the shader with the largest share on Low. Loops count at their limit here too: where the largest share is "at most", the cycles are a ceiling. A + marks a frame with draws that are not counted.

| Scene | Low | Medium | High | Largest share | Not counted | Shaders |
| --- | --- | --- | --- | --- | --- | --- |
| templates/2d assets/scenes/Main.scene | 0.003 | 0.003 | 0.003 | `mesh:Ult,Uv1,Vc4,Txr` 100% | 0 | 2 |
| templates/2d-pixel-art assets/scenes/Main.scene | 0.253 | 0.253 | 0.253 | `blit` 99% | 0 | 3 |
| templates/3d assets/scenes/Main.scene | 48.6 | 48.5 | 48.6 | `mesh_lit_Lq_PucShwNorVc4Dlo` 99% | 0 | 3 |
| templates/empty assets/scenes/Main.scene | - | - | - | - | 0 | 1 |
| templates/ui assets/scenes/Main.scene | 0 + | 0 + | 0 + | - | 5 | 7 |
| fixtures/android-sdk-plugins Main Scene.scene | - | - | - | - | 0 | 1 |
| fixtures/atmosphere bench.scene | 1.28e+03 | 1.28e+03 | 1.28e+03 | `volumetricfog` at most 84% | 0 | 10 |
| fixtures/audio-capture scenes/Main.scene | - | - | - | - | 0 | 1 |
| fixtures/bundles Menu.scene | - | - | - | - | 0 | 1 |
| fixtures/bundles Mini.scene | - | - | - | - | 0 | 1 |
| fixtures/cpp-cube Main Scene.scene | 9.14 | 9.14 | 9.14 | `mesh_lit_Lq_PucShwNorVc4Dlo` 95% | 0 | 3 |
| fixtures/ecs-collision Main Scene.scene | - | - | - | - | 0 | 1 |
| fixtures/extra-pass Main Scene.scene | 68.3 | 68.2 | 68.2 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 96% | 0 | 13 |
| fixtures/html-ui Main Scene.scene | - | - | - | - | 0 | 1 |
| fixtures/legacy_paths_project Closed.scene | 0 + | 0 + | 0 + | - | 2 | 4 |
| fixtures/legacy_paths_project Main.scene | - | - | - | - | 0 | 1 |
| fixtures/level-design New Scene.scene | - | - | - | - | 0 | 2 |
| fixtures/level-design scenes/Level.scene | 0.244 | 0.244 | 0.244 | `mesh:Ult,Uv1,Vc4,Ist,Tcl` 100% | 0 | 3 |
| fixtures/lighting/bench bench.scene | 70.5 | 416 | 416 | `mesh_lit_Lq_PucNorVc4` at most 99% | 0 | 3 |
| fixtures/lighting/room scenes/Room.scene | 148 | 118 | 118 | `mesh_lit_Lq_PucShwNorVc4Bk1Bk2` 98% | 0 | 3 |
| fixtures/lines-trails Main Scene.scene | 0.054 | 0.055 | 0.054 | `lines:Vc4,Rib` 51% | 0 | 7 |
| fixtures/particles/bench Main Scene.scene | 1.28 | 1.27 | 1.31 | `particles_library_particles_BLEND_ALPHA_3b699422` 100% | 0 | 2 |
| fixtures/particles-export Particles.scene | 0.699 | 0.703 | 0.693 | `particles_library_particles_BLEND_ADDITIVE_f5232637_Str` 69% | 0 | 3 |
| fixtures/particles-legacy Legacy K.scene | - | - | - | - | 0 | 2 |
| fixtures/particles-legacy Legacy Particles.scene | - | - | - | - | 0 | 2 |
| fixtures/pbr-extended-export Hex.scene | 172 | 172 | 172 | `mesh_lit_ThLq_Uv1PucShwNorTerTpbDlo` 65% | 0 | 4 |
| fixtures/pbr-extended-export Lobes.scene | 42.6 | 40.6 | 40.6 | `mesh_lit_HxLq_Uv1PucShwNorVc4` 10% | 0 | 17 |
| fixtures/pbr-extended-export Transmission.scene | 114 | 114 | 114 | `mesh_lit_Lq_Uv1PucShwNorVc4Dlo` 50% | 0 | 5 |
| fixtures/physics-placement Pebbles.scene | 103 | 103 | 103 | `mesh:Uv1,Puc,Shw,Nor,Ter,Dlo` 99% | 0 | 4 |
| fixtures/physics-placement Plates.scene | 80.2 | 80.2 | 80.2 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 100% | 0 | 3 |
| fixtures/physics-placement Ramp.scene | 70.8 | 70.8 | 70.8 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 100% | 0 | 3 |
| fixtures/physics-placement RingPeg.scene | 86.4 | 86.4 | 86.4 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 100% | 0 | 3 |
| fixtures/physics-placement Room.scene | 89.7 | 89.7 | 89.7 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 100% | 0 | 3 |
| fixtures/physics-placement Stack.scene | 19.4 | 19.4 | 19.4 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 98% | 0 | 3 |
| fixtures/physics-placement TableCrate.scene | 70.3 | 70.3 | 70.3 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 100% | 0 | 3 |
| fixtures/pixel-art scenes/Main.scene | 0.267 | 0.267 | 0.267 | `blit` 94% | 0 | 3 |
| fixtures/pixel-art-bad scenes/Fixed.scene | 0.25 | 0.25 | 0.25 | `blit` 100% | 0 | 2 |
| fixtures/pixel-art-bad scenes/Main.scene | 2.86 | 2.74 | 3.04 | `blit:Fxa` 79% | 0 | 6 |
| fixtures/pixel-art-bad scenes/Variants.scene | 0.566 | 0.566 | 0.566 | `blit` 44% | 0 | 32 |
| fixtures/pixel-fonts PixelFonts.scene | 0.059 | 0.059 | 0.059 | `ui:Tex,Vc4` 94% | 0 | 4 |
| fixtures/pixel-fx-game Level.scene | 0.705 | 0.705 | 0.705 | `mesh_library_sprite_BLEND_ALPHA_RAMP_RECOLOR_55c8bac6_UltUv1Vc4TxrSfr` 100% | 0 | 2 |
| fixtures/pixel-fx-game Main.scene | 11.9 | 11.9 | 11.9 | `mesh_library_sprite_BLEND_ALPHA_DISSOLVE_FLASH_OUTLINE_OUTLINE_STYLE_PIXEL4_21605898_UltUv1Vc4TxrSfxSfr` at most 63% | 0 | 7 |
| fixtures/pose-animation Main Scene.scene | 60.5 | 60.5 | 60.5 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 85% | 0 | 4 |
| fixtures/post-processing Main Scene.scene | 105 | 103 | 103 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_Uv1PucShwNorVc4` 53% | 0 | 10 |
| fixtures/post-processing Saved.scene | 105 | 103 | 103 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_Uv1PucShwNorVc4` 53% | 0 | 10 |
| fixtures/prefab-runtime Main Scene.scene | - | - | - | - | 0 | 1 |
| fixtures/procmat-baked Main.scene | 28.1 | 28.1 | 28.1 | `mesh_lit_Lq_Uv1PucShwNorNmpVc4Dlo` 99% | 0 | 3 |
| fixtures/reflection-parity AllComponents.scene | - | - | - | - | 0 | 17 |
| fixtures/runtime-shaders Main Scene.scene | 85.4 | 85.4 | 85.4 | `mesh:Puc,Shw,Nor,Vc4,Fog,Dlo` 76% | 0 | 8 |
| fixtures/scene-inputs Main Scene.scene | 1.02 | 1.02 | 1.02 | `mesh_shaders_si_world_grid_BLEND_NONE_6834fdbd_Ult` 43% | 0 | 12 |
| fixtures/scene-inputs Saved.scene | 1.06 | 1.06 | 1.06 | `mesh_shaders_si_world_grid_BLEND_NONE_6834fdbd_Ult` 41% | 0 | 10 |
| fixtures/shader-library Main Scene.scene | 221 | 218 | 219 | `mesh:Puc,Shw,Nor,Vc4` 96% | 0 | 140 |
| fixtures/shader-library-export 2D.scene | 1.94 | 1.94 | 1.94 | `sky_library_gradient_sky_BLEND_ALPHA_4ceec919` 71% | 0 | 17 |
| fixtures/shader-library-export Blend.scene | 4.96 | 4.96 | 4.96 | `sky_library_panoramic_sky_BLEND_ALPHA_d43cb21e` 41% | 0 | 107 |
| fixtures/shader-library-export Lit.scene | 59.6 | 58.1 | 58.1 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_Uv1PucShwNorVc4Fog` 84% | 0 | 37 |
| fixtures/shader-library-export Phase3A.scene | 1.42 | 1.42 | 1.42 | `mesh_library_unlit_BLEND_NONE_5583b404_UltUv1Vc4` 50% | 0 | 15 |
| fixtures/shader-library-export Phase3B.scene | 50.8 | 50.8 | 50.8 | `mesh_library_simple_lit_BLEND_NONE_3e5b831e_Uv1PucShwNorVc4` 86% | 0 | 12 |
| fixtures/shader-library-export Stencil.scene | 1.08 | 1.08 | 1.08 | `mesh_library_unlit_BLEND_NONE_5583b404_UltUv1Vc4` 68% | 0 | 18 |
| fixtures/shader-library-export UI.scene | 1.81 | 1.81 | 1.81 | `ui:Tex,Vc4` 42% | 0 | 11 |
| fixtures/shader-regressions Main Scene.scene | 30.6 | 31.7 | 31.7 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 53% | 0 | 13 |
| fixtures/shadows Legacy.scene | 102 | 102 | 102 | `mesh:Puc,Shw,Nor,Vc4,Dlo` 100% | 0 | 2 |
| fixtures/shadows Main Scene.scene | 293 | 290 | 290 | `mesh:Puc,Shw,Nor,Vc4` 95% | 0 | 3 |
| fixtures/shadows-off Main Scene.scene | 21.8 | 21.8 | 21.8 | `mesh:Puc,Nor,Vc4,Dlo` at most 100% | 0 | 2 |
| fixtures/splines Main Scene.scene | 23.6 | 23.6 | 23.6 | `mesh:Puc,Nor,Vc4,Dlo` at most 84% | 0 | 3 |
| fixtures/stencil Main Scene.scene | 0.64 | 0.64 | 0.64 | `mesh_library_unlit_BLEND_NONE_5583b404_UltUv1Vc4` 58% | 0 | 8 |
| fixtures/stochastic-tiling Main Scene.scene | 266 | 266 | 266 | `mesh:Uv1,Puc,Shw,Nor,Ter,Tpb` 100% | 0 | 8 |
| fixtures/textures Main.scene | - | - | - | - | 0 | 1 |
| fixtures/title3d-fixed scenes/Title3D.scene | 0.302 | 0.302 | 0.302 | `ui:Tex,Vc4` 100% | 0 | 3 |
| fixtures/tween-curve TweenCurve.scene | - | - | - | - | 0 | 3 |
| fixtures/unified-lighting Main Scene.scene | 140 | 152 | 152 | `mesh:Puc,Shw,Nor,Vc4` 85% | 0 | 12 |
| fixtures/vfx/smoke VfxSmoke.scene | - | - | - | - | 0 | 7 |
| test-projects/upgrade-from-main/cpp-project scenes/Main.scene | - | - | - | - | 0 | 3 |
| test-projects/upgrade-from-main/project scenes/Arena2D.scene | 0.964 | 0.964 | 0.964 | `mesh:Ult,Uv1,Nor,Vc4,Txr,L2d` at most 100% | 0 | 2 |
| test-projects/upgrade-from-main/project scenes/HUD.scene | 0.011 | 0.011 | 0.011 | `ui:Vc4` 94% | 0 | 3 |
| test-projects/upgrade-from-main/project scenes/Level1.scene | 209 + | 206 + | 206 + | `mesh:Uv1,Puc,Shw,Nor,Vc4` 93% | 2 | 12 |
| test-projects/upgrade-from-main/project scenes/Title.scene | 0 + | 0 + | 0 + | - | 3 | 5 |

## What the numbers leave out

- Fluid Simulations are not listed: fixtures/reflection-parity AllComponents.scene.
- No cost: its scene stopped drawing it before every GPU was asked: `mesh_library_unlit_ALPHA_CLIP_BLEND_NONE_a1d0c131_UltUv1Aop`.
- No share of the frame: this kind of draw is not counted: `htmlui:Tex`, `htmluigradient`, `htmluipost:Blr`, `htmluipost:Pas`, `htmluiprim`.
- Not measured: no scene file, its scenes are made by code: fixtures/shader-globals.
- The frame drew nothing: fixtures/android-sdk-plugins Main Scene.scene, fixtures/audio-capture scenes/Main.scene, fixtures/bundles Menu.scene, fixtures/bundles Mini.scene, fixtures/ecs-collision Main Scene.scene, fixtures/html-ui Main Scene.scene, fixtures/legacy_paths_project Main.scene, fixtures/level-design New Scene.scene, fixtures/particles-legacy Legacy K.scene, fixtures/particles-legacy Legacy Particles.scene, fixtures/prefab-runtime Main Scene.scene, fixtures/reflection-parity AllComponents.scene, fixtures/textures Main.scene, fixtures/tween-curve TweenCurve.scene, fixtures/vfx/smoke VfxSmoke.scene, templates/empty assets/scenes/Main.scene, test-projects/upgrade-from-main/cpp-project scenes/Main.scene.
- The gradients and filters of HTML UI documents are not listed: fixtures/legacy_paths_project Closed.scene, fixtures/reflection-parity AllComponents.scene, templates/ui assets/scenes/Main.scene, test-projects/upgrade-from-main/project scenes/Level1.scene, test-projects/upgrade-from-main/project scenes/Title.scene.
- Title Art is not listed: fixtures/reflection-parity AllComponents.scene, fixtures/title3d-fixed scenes/Title3D.scene.
