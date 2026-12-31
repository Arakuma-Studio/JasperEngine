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

Found in the GLSL and checked by changing it. "Measured on a prototype" means that the generated GLSL ES was edited and compiled again: it shows where the cost comes from, and the finished change will differ. The prototypes are of engine commit `70c5cdec79`. None of these changes is in the engine.

### Lit with shadows: the Scene view's debug views are in every game's shader

`mesh.frag` calls `shadowDebugColor()` (`includes/lights.glsl`), which holds a second light loop and a second shadow lookup, and `bakedLightingViewColor()` with baked light. Only the editor can turn them on. All the code, on a prototype without them:

| Variant | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
| --- | --- | --- | --- | --- |
| Lit, one directional light | 103 to 49.5 | 108 to 46.2 | 98 to 38.8 | 94.5 to 37.8 |
| Lit with baked light | 301 to 145 | 322 to 144 | 243 to 85.7 | 229 to 84.1 |
| Terrain, High | 467 to 350 | 445 to 331 | 227 to 132 | 222 to 129 |

**This is not a gain per pixel.** The shader's cost is counted over all the code, and a uniform branch already skips these views when the game runs: the cheapest path keeps its 13 load/store cycles on Mali-G57. What goes away is code to download, compile and cache, and a number that says more than the game does. The spill stays on Mali-G52 and G57. In a fork of Lit in Play, with 48 objects and shadows, no pixel changed.

### Lit with shadows: the shadow lookup runs inside the light loop

The lookup needs most of the registers while the material, the view and the sums of the lights are alive, so they spill on all four GPUs. The shader also has the code of Medium shadows, chosen by a uniform, although Android's default Shadow Quality is Low; and its loops end on values read from the shadow map, so its longest path has no limit. On a prototype, all the code / bytes of spill:

| Lit, one directional light | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
| --- | --- | --- | --- | --- |
| Without the debug views | 49.5 / 156 | 46.2 / 130 | 38.8 / 192 | 37.8 / 176 |
| And only Low's shadow code | 45.8 / 180 | 43.2 / 152 | 31.3 / 162 | 33.2 / 190 |
| And each light's shadow read before the material | 40.2 / 92 | 38.2 / 64 | 31.8 / 76 | 31.3 / 54 |

**These cycles are counted over all the code too, so they are not a gain per pixel.** The spill is one: on the cheapest path, load/store goes from 27 / 13 / 10 / 9 cycles today to 19 / 11 / 2 / 2 with all three steps, in the order of the table. That is much for the two newer GPUs and little for Mali-G57. No pixel changed in Play, with Shadow Quality Low. With Medium or High shadows only the last step applies. Only a prototype that also drops the check against light leaks has no spill, and that changes the picture.

### HTML UI: text and boxes share a shader with gradients and blurred shadows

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

In a scene with only directional lights the built-in Lit has a variant without point and spot lights, `Dlo` in the tables. A fork never gets it: the engine can't know that its source still compiles that way. All the code / bytes of spill, measured in Play on the 3D template with 48 more objects:

| Lit | Mali-G52 | Mali-G57 | Mali-G615 | Immortalis-G925 |
| --- | --- | --- | --- | --- |
| Built-in | 103 / 156 | 108 / 118 | 98 / 274 | 94.5 / 260 |
| Fork, not edited | 220 / 336 | 237 / 286 | 164 / 466 | 158 / 434 |
| Fork that defines `DIRECTIONAL_LIGHTS_ONLY` | 103 / 156 | 108 / 118 | 98 / 274 | 94.5 / 260 |

No pixel changed between the two forks. The define by hand is an experiment, not a tip: a point light added later is then drawn as a sun. These too are cycles over all the code, not a gain per pixel.

The same fork also lost Mesh LOD and GPU Instancing, which no cycle here shows: it drew 37,719 triangles in 48 draw calls, and the built-in 10,693 in 33. The engine turns both off for a fork, because a fork may move the vertices.

### Lit shaders are built for eight lights when the scene has one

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

