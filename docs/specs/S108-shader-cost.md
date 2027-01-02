# S108 — Shader Cost: Mali Offline Compiler in the editor, and the sRGB fix it found

**Status:** Parts A, B and C are implemented (section 10 has what they leave to later PRs), the rest is
a proposal. Owner decisions so far: every phase is in this spec, the engine shader fix (Part A) is part
of it, the target GPUs have defaults that a developer can change (R14-R19), each user installs malioc
themselves, and the editor makes that as easy as it can, for a person and for an agent (R20, R24,
R56-R60). There is no Mali phone to test on (AC24).

Labels: **[V]** measured or read in the code on 2026-12-30 (`main` at 8b5bb63f8a, malioc 2026.7),
**[I]** inferred, to confirm while implementing.

## 1. Goal

A developer, or an AI agent, sees what a shader costs on real phone GPUs without owning the phones,
makes it cheaper, and has proof that it still looks the same. The numbers come from Arm's Mali
Offline Compiler (malioc), run on the exact GLSL ES text an Android build ships.

Why: shader cost is invisible today until a game runs on a phone. An agent can already edit a
shader, but it has no number to lower and no way to prove the picture did not change. The first
manual run of this loop found that the engine's own sprite and UI shaders do twice the expensive
maths they need (Part A).

## 2. Scope

**In scope**

| Part | What | Phase |
|---|---|---|
| A | Engine fix: one sRGB round trip less in unlit, sprite, UI, line and point shaders | 0 |
| B | Finding and running malioc, the results model, the cache | 1 |
| C | Target GPUs: defaults, and full configuration | 1 |
| D | `analyze_shader`, CLI, Inspector row, Preferences, agent guide | 1 |
| E | Compare two versions: cost, image, precision, verdict | 2 |
| F | Which shader matters: pixels per shader, the Shader Cost window | 2 |
| G | Budgets, regression baseline, builds and CI | 3 |
| H | Real devices: GPU detection, before/after timing | 3 |
| I | Audit of the engine's other shaders | 3 |

**Out of scope**
- Adreno and other GPU vendors: Mali only, by the owner's decision.
- Shipping malioc with the editor, or downloading it for the user (D2).
- An optimizer inside the engine that rewrites shaders. The agent or the developer rewrites; the
  engine measures and judges.
- Running `spirv-opt` or changing the shader compile path.
- Cost per source line. malioc has no such output, and the GLSL ES has no line mapping today.
- Compute shaders and Vulkan on Android: the engine ships GLES3 only there
  (`engine/CMakeLists.txt:518`).

**Anti-goals** (a failure even if it "works")
- Calling cycles "milliseconds" or "FPS", or adding cycles of different GPUs into one score.
- Saying "looks the same" for a precision cut that was only seen on a desktop GPU.
- A budget that passes because malioc was not installed.
- Any cost in a shipped game, or in an editor without malioc.

## 3. Current state

**Shader path [V]**
- `ShaderBuilder::buildShaderForExport(key, project, ShaderBackend::GLES3)`
  (`editor/shader/ShaderBuilder.h`) returns the final `#version 300 es` text of each stage. It needs
  no GPU and no display. sokol passes that text to the driver unchanged.
- `ShaderPool::parseShaderSpec` turns `mesh:Ult,Uv1,Vc4,Txr` into a key.
- `check_shader` already compiles variants on a background job (`checkShaderTool`,
  `editor/mcp/tools/AssetTools.cpp`) but throws the source away.
- The variants a project uses are known: `get_build_info {include_shaders: true}`. Android exports
  skip some of them (High shadow filters), so that list needs the platform filter [I].

**What is missing [V]**
- Nothing in the editor reports instructions, cycles or registers. `UberBudgetTest.cpp` counts
  texture reads of the post-processing shader in a unit test; that is the only static cost check.
- GPU time is per pass, never per shader. No tool says how many pixels a shader covers.
- `diff_images` compares two files. Nothing renders two versions of one shader in the same state.
- The material preview does not pin shader time, so an animated shader differs between two shots.

**Patterns to reuse [V]**

| Need | Existing |
|---|---|
| Find a user-installed program | `editor/pixelart/aseprite/AsepriteLocator.h` |
| Run it without a shell, with timeout, cancel and stdin | `vcs::runProcess`, `editor/vcs/ProcessExec.h` |
| A path the agent can read but not write | `toolPreference(...)`, `editor/settings/SettingsRows.cpp:5217` |
| Budgets | `RenderBudget`, `check_render_budgets` (`editor/mcp/tools/MeshTools.cpp`) |
| A sortable analysis window | `editor/window/MeshAuditWindow.h` |
| A cost note under a shader's rows | `sceneInputsInfoRow`, `editor/window/InspectorShaderLibrary.cpp:231` |
| Image difference | `editor/util/ImageDiff.h` |

**What the engine's shaders cost today [V]**

Mali-G57, cycles per fragment, summing all the code of the shader ("total", see R9):

| Shader | Arithmetic | Load/store | Varying | Texture | 16-bit | Spill |
|---|---|---|---|---|---|---|
| Sprite `mesh:Ult,Uv1,Vc4,Txr` | **1.50** | 0 | 0.75 | 0.25 | 0% | 0 |
| UI image `ui:Tex,Vc4` | **1.50** | 0 | 0.75 | 0.25 | 0% | 0 |
| Particles `Tex` | **3.75** | 0 | 0.88 | 0.50 | 0% | 0 |
| Post-processing `blit:Fxa,Cab,Lut,Vig,Dth,Blm` | 3.44 | 0 | 1.00 | **3.50** | 34% | 0 |
| HTML UI primitive | **90.75** | 54.00 | 6.50 | 7.00 | 0% | 94 B |
| Lit with shadows `mesh:Puc,Shw,Nor,Vc4,Dlo` | 31.75 | **109.00** | 1.25 | 3.25 | 0% | 116 B |

"Spill" is registers that did not fit and go to memory. It is a likely cause of the load/store cost
of the last two rows, and Part I investigates it [I].

## 4. Reference

- malioc user guide: <https://developer.arm.com/documentation/101863/latest/>. JSON schemas come
  with the package, in `samples/json_schemas/`.
- Arm GPU Best Practices: <https://support.arm.com/documentation/101897/0400>.
- Ideas taken, no code: Deki Engine's malioc plugin (automatic search, plain-language rows, one JSON
  for agents), Flutter's `malioc_diff.py` (committed baseline), Mesa's `shader_stats.xml` (per-vendor
  statistics that say which direction is better).
- FLIP image metric: <https://github.com/NVlabs/flip>. Check its licence file and record it in
  `NOTICE.md` before copying the header.

**malioc facts the design rests on [V]**
- It reports **cycles per hardware unit**, not an instruction count. "11 ALU" does not exist in its
  output; R10 derives the nearest honest number.
- It reads a shader from stdin, writes JSON, and exits 0 (ok), 1 (compile error, JSON) or 2 (usage
  error, always plain text).
- Longest-path cycles are `null` when it cannot bound the path. The engine's Lit with shadows
  gives `null`.
- Core names are case-sensitive; two have a space (`Mali G1`, `Mali G2`).
- `cycle_count` follows the order of `performance.pipelines`, not of `hardware.pipelines`.
- `-D` values reach a shell in `--vulkan` source mode, and an invalid SPIR-V file can crash it.
- Hosts: Windows and Linux x86-64, macOS arm64. No Linux arm64 package, no current Intel Mac one.
- Adreno, PowerVR and Apple GPUs are not covered.

## 5. Requirements

### Part A — The sRGB fix (phase 0)

The unlit path decodes the texture to linear, multiplies by a tint and encodes back:
`pow(pow(t, 2.2) * c, 1/2.2)`. That is `t * pow(c, 1/2.2)`: three `pow` a fragment instead of six,
and none when the tint is only a uniform.

- **R1** A new `includes/srgb_tint.glsl` has `tintToSRGB(vec4 srgbTexel, vec4 linearTint)`, returning
  `vec4(texel.rgb * linearTosRGB(tint.rgb), texel.a * tint.a)`. Only the variants of R2 include it: in
  `includes/srgb.glsl` it would change the preprocessed text of every shader, which `ShaderZeroCost`
  holds fixed.
- **R2** These draws use it when **nothing reads or changes the linear colour in between**:

  | File | Condition |
  |---|---|
  | `mesh.frag` (sprites, tilemaps, Unlit) | `MATERIAL_UNLIT` and a UV set, without `HAS_FOG`, `USE_LIGHT2D`, `USE_POST_COLOR`, `USE_MIRROR`, `HAS_TERRAIN`, `HAS_VOXEL`, `MATERIAL_CHANNEL_VIEW`, `LIT_STOCHASTIC`, `PBR_HEX_ACTIVE` |
  | `ui.frag` | `HAS_TEXTURE`, without a font atlas, `HAS_FOG`, `USE_POST_COLOR` |
  | `lines.frag`, `points.frag` | `HAS_TEXTURE`, without `USE_POST_COLOR` |

  Each file states its condition once, as `UNLIT_ENCODED_TINT`; in `mesh.frag` after
  `includes/pbr.glsl`, which defines `LIT_STOCHASTIC`. Alpha Clip, LOD fade and vertex color tint keep
  working: they read only the alpha or belong to the tint.
- **R3** Every other variant compiles to **the same text as before**, byte for byte.
- **R4** Project forks are untouched, and so is every existing include. `getBaseColor()` keeps its
  meaning, so an older forked `mesh.frag` with the engine's new includes draws as it did.
- **R5** The picture changes by at most 1/255 per channel, for tints from 0 to 1 and above 1.
- **R6** It applies on all five backends. Nothing is Mali-specific. The editor's compiled-shader cache
  gets a new version, or an existing install would keep the old programs.

The final code measures [V] (limiting unit's cycles, "total"):

| Variant | G52 | G57 | G615 | Immortalis-G925 |
|---|---|---|---|---|
| Sprite | 1.46 → 0.88 | 1.50 → 0.75 | 0.75 → 0.38 | 0.75 → 0.38 |
| Sprite, Alpha Clip | 1.58 → 1.04 | 1.50 → 0.75 | 0.75 → 0.38 | 0.75 → 0.38 |
| Unlit texture, no vertex color | 1.46 → 0.50 | 1.50 → 0.25 | 0.75 → 0.12 | 0.75 → 0.12 |
| UI image | 1.58 → 0.92 | 1.50 → 0.75 | 0.75 → 0.38 | 0.75 → 0.38 |
| Textured line (a ribbon) | 1.46 → 0.79 | 1.50 → 0.75 | 0.75 → 0.38 | 0.75 → 0.38 |
| Textured point | 2.13 → 1.54 | 1.75 → 1.09 | 0.88 → 0.50 | 0.88 → 0.50 |

- 159 other variants (each exclusion of R2 alone and in pairs, untextured, UI text, lit) came out byte
  for byte identical in GLSL ES.
- A numeric simulation (tints 0 to 1, every 8-bit texel) differed in 0.001% of values, by 1/255.
  AC2 renders it. No phone has been timed.
- Rejected: `mediump` alone gave nothing on G57 and was worse on G52 (1.46 → 1.70). Encoding the tint
  per vertex is cheaper still, but changes gradients by up to 72/255.

### Part B — Running malioc (phase 1)

- **R7 Finding it.** Order: Preferences path, `JASPER_MALIOC`, the usual Arm install folders, PATH.
  `JASPER_MALIOC` set to an empty value turns the feature off (tests). The candidate list is a pure
  function per OS. `malioc --version` confirms it, off the main thread. Relative PATH entries and the
  project's own folder are never searched.
- **R8 Running it.**
  - Through `vcs::runProcess`: an absolute path, an argument list, no shell, a timeout, an output
    cap, and cancel.
  - Only engine-generated GLSL ES goes in, by stdin, with an explicit stage and `-c <core>`.
  - The engine never passes `-D`, `--vulkan`, or any text from a tool argument except a core name
    taken from malioc's own `--list`.
  - A crash, a timeout, a non-JSON answer and exit 2 are errors with the tool's message, never a
    zero cost.
- **R9 The result**, per shader stage and GPU:
  - cycles per unit for the shortest path, the longest path and the total;
  - the limiting unit;
  - work registers, thread occupancy, uniform registers, spill bytes, 16-bit share;
  - flags: discards or changes coverage, late depth test, work that depends only on uniforms;
  - malioc version and driver.

  One **cost** is used for sorting and comparing: the limiting unit's cycles on the longest path or,
  when that is `null`, in the total. The result always says which (`basis: "longest" | "total"`).
  Both sides of a comparison use the same basis. A missing value is `null` and is shown as "unknown".
- **R10 Operations, derived.** Where the core's width is known, show "about N operations" beside the
  cycles, labelled derived: `cycles x width`.

  | Cores | Multiply-add per cycle | Special functions per cycle |
  |---|---|---|
  | G57, G68, G77, G78 | 32 | 8 |
  | G310 / G510 | 32 / 48 | 8 / 12 |
  | G610, G710 | 64 | 16 |
  | G615, G715 and 5th generation | 128 | 16 |

  Bifrost cores (G31-G76) and unknown cores show cycles only. The sprite's 12 → 6 special functions
  on G57 is this number.
- **R11 Cache.** Key: hash of the GLSL ES text, stage, core, malioc version and build. On disk under
  the project's `.jasperengine/` cache, written with `AtomicFile`, least recently used out past
  64 MB. An unchanged shader never runs malioc twice.
- **R12 Jobs.** Keys resolve on the main thread. Compiling and malioc run on the Background lane with
  cancel and progress. The editor never waits for malioc to draw a frame.
- **R13 A seam for the tests.** `ShaderCostProvider` (find, list GPUs, analyze) is where a test puts a
  fake malioc in place of the real one. It is not an abstraction for other vendors.

### Part C — Target GPUs, configurable (phase 1)

- **R14 Defaults.** A project that sets nothing uses:

  | GPU | Stands for | Main |
  |---|---|---|
  | `Mali-G52` | Low end | |
  | `Mali-G57` | Most common mid-range | yes |
  | `Mali-G615` | Upper mid-range | |
  | `Immortalis-G925` | High end | |

  They were chosen by counting phone **models**, not users, so a team with Play Console data should
  replace them.
- **R15 Project setting** `quality.shader_cost.gpus`, a list of 1 to 8 entries:

  | Field | Default | Meaning |
  |---|---|---|
  | `core` | required | A core malioc knows |
  | `main` | first entry | The GPU that sorts lists and decides "cheaper". Exactly one |
  | `max_shader_cycles` | 0 | Limit for any one fragment shader (0: none, Part G) |
  | `max_frame_cycles` | 0 | Limit per screen pixel over a frame (0: none, Part G) |

  - A missing key means the defaults, and follows them if a later engine changes them. Editing any
    row stores the whole list.
  - It is an optional key in `project.yaml` with a default: no version bump.
  - Changes are one undo step, from the UI and from `set_project_settings`.
- **R16 UI: Project Settings > Quality > Shader Cost.**
  - A table: GPU, Main, the two limits, remove.
  - **Add GPU** lists the cores the installed malioc supports, grouped by generation, with a search
    box. New cores appear when the user updates malioc, with no engine release.
  - **Add From Device** adds the GPU of the last phone a build ran on (R46).
  - **Reset to Defaults** removes the key.
- **R17 Names.** Input ignores case and accepts a phone's own name: `mali-g57`, `Mali-G57 MC2` and
  `Mali-G715-Immortalis MC11` become the malioc core. Duplicates and unknown names are errors that
  list the closest cores.
- **R18 A core malioc no longer has** stays in the project, marked "not supported by malioc
  <version>", and is reported as skipped. If it is the main one, the call fails and says how to
  change it. Without malioc installed, the list can still be edited.
- **R19 Overrides that do not touch the project.** `analyze_shader`'s `gpus` (its first is the main GPU), the CLI's `--gpus`, and
  the GPU selector of the Shader Cost window (remembered per user).

### Part D — Seeing the cost (phase 1)

- **R20 Preferences > External Tools > Mali Offline Compiler:** path, Browse, Detect, the version
  found, and **Set Up...** (R56). MCP can read the path but not set it.
- **R21 Inspector.** Under a material's shader rows, one line for the variant this object draws:
  "Mali-G57: 1.50 cycles, limited by special functions (pow, sqrt...)". The tooltip has the
  other GPUs, registers, spill and 16-bit share.
  - It covers the built-in Lit, library shaders and forks, and post-processing shader rows.
  - It fills in when the background job ends and refreshes after a hot reload.
  - Without malioc the row is absent; the shader picker's tooltip says how to enable it, and opens the
    setup of R56.
- **R22 MCP tool `analyze_shader`** (group `profiling`, read-only):

  | Parameter | Meaning |
  |---|---|
  | `shader` | Fork path, `library:<name>`, or a built-in spec such as `mesh:Ult,Uv1` |
  | `entity`, `submesh` | The variants this object draws |
  | `scene` | With no shader or entity: every shader the scene uses, most expensive first |
  | `gpus` | Default: the project's. The first decides the device tier |
  | `limit` | Rows returned (default 10) |
  | `compare_to`, `view`, `tolerance` | Phase 2, R28 |

  - The variants are those a phone of the main GPU's device tier draws, never the ones of this computer's
    tier: the engine's own rules run for Android at the tier `gpu_tiers.json` and the project's settings give that
    GPU. A tier simulated in Play wins. The answer and the Inspector's tooltip say the tier; the tooltip
    and the Shader Cost window also name the other GPUs that have another. The answer does not: agents measured
    those GPUs on their own from `device_tier` alone.
  - The text gives the main GPU's cost, the limiting unit and the biggest finding.
    `structuredContent` has the numbers of R9 and a `snapshot` id (R27).
  - `next` names the single best step: fork a built-in, fix the limiting unit, or stop because the
    shader is not the problem.
  - It runs as a job when it takes over a second.
- **R23 Findings.** Each has a code, a sentence and the suggested change:

  | Finding | Suggested change |
  |---|---|
  | Limited by special functions | Remove or approximate `pow`, `exp`, `sin`, divide, `sqrt` |
  | Limited by multiply-adds | Fewer operations, built-in functions |
  | Limited by texture | Fewer samples; avoid explicit LOD, bias and gradients |
  | Limited by varyings | Fewer or narrower varyings; `mediump` where range allows |
  | Limited by load/store, or spill > 0 | Shorter live ranges, fewer indexed arrays |
  | Occupancy below 100% | Get under 32 work registers |
  | Low 16-bit share | `mediump` on colours, **measured**, with the precision check of R33 |
  | Longest path unknown | A constant loop bound |
  | Uniform-only work | Compute it on the CPU |
  | Changes coverage | Avoid `discard`; draw Alpha Clip after opaque |

- **R24 malioc missing.** The error says it is not installed and carries the whole setup for this
  computer (R58). It tells the agent to **ask the user to accept Arm's licence first**, with the link.
  After a yes, the agent can run the steps and call the tool again. An agent never accepts the
  licence by itself.
- **R25 CLI.** `jasperengine-editor call analyze_shader` works headless. `--help` shows the parameters.
- **R26 Guidance.** "Optimise a shader" in `docs/mcp/guide/shaders.md`, a workflow entry in
  `docs/mcp/guide/profiling.md`, an `optimize_shader` MCP prompt, and one line in the `AGENTS.md`
  the editor writes into game projects. Human docs in `docs/profiling.md`.

**Setting it up (phase 1)**

malioc comes only inside Arm Performance Studio, a free download with no account. The user downloads
it from Arm; the editor does everything around that.

- **R56 The setup dialog**, "Set Up Mali Offline Compiler". It opens from Preferences, the shader
  picker's tooltip, and the empty state of the Shader Cost window. Four steps on one page:

  | Step | The dialog shows |
  |---|---|
  | 1. Download | The file for this computer by name and approximate size, a button that opens Arm's page, and a link to the licence |
  | 2. Install | The exact steps for this system, each command with a Copy button |
  | 3. Find | "Looking for it..." while the dialog is open; it turns to "Found" by itself. Browse accepts the program or its folder |
  | 4. Check | The version found and a real result: the cost of the sprite shader on the main GPU |

  - Windows: run the installer. macOS: open the disk image and copy the folder to Applications.
  - Linux: **Use Downloaded File...** takes the `.tgz` and unpacks only malioc and its licence into the
    user's tool folder. The same choice exists wherever the package is an archive the editor can read.
  - On a computer Arm has no package for (Linux arm64, Intel Mac), the dialog says so at once.
- **R57 Unpacking** checks the package's SHA-256 when the user has Arm's `.sha256` file beside it,
  refuses paths that leave the folder, and swaps the finished folder in at the end, so an interrupted
  copy is never found. That folder is the first install place R7 searches.
- **R58 The same setup as data.** The missing-malioc error has `setup`: `platform`, `supported`,
  `download_page`, `licence_url`, `package`, `steps` (text and, where there is one, the command),
  `searched` (every place looked at) and `next`. The steps work from a shell with no display.
- **R59 CLI** `jasperengine-editor shader-cost setup`:
  - no arguments: whether malioc was found, where, its version, else the steps of R58. Exit 0 only when
    it is ready;
  - `--package <file>`: unpacks as R57, then checks as step 4;
  - `--json`: the same as data.
- **R60 No restart.** While malioc is missing, each call of the tool, each open setup dialog and
  Detect look again. A path set in Preferences that does not work says why, and does not hide a
  working install elsewhere.

### Part E — Cheaper, and still the same (phase 2)

- **R27 Snapshots.** Every analysis stores the shader's sources (entry points and project includes)
  under an id. The last 32 per project are kept in `.jasperengine/`, outside assets and exports.
- **R28 Compare.** `analyze_shader` with `compare_to`: a snapshot id, `engine` (what the fork was
  copied from) or `committed` (the version control baseline). `view` is `preview` (default), `scene`
  or `none`. `tolerance` is `identical` (default) or `similar`.
- **R29 Same state.** Both versions render with the same camera, lights, seed and pinned shader time,
  at full size with no downscale. The baseline also renders twice, to measure the noise of the setup.
  A version that did not compile or is still building fails the comparison: hot reload keeps the old
  shader on screen, which would look "identical".
- **R30 Views.**
  - `preview`: a sphere and a quad at 512 px, two light setups, three times (0 s, 1.7 s, 1000 s), with
    the material's values and with random values inside each parameter's declared range.
  - `scene`: the Game camera with the object's real textures, at a paused frame.
  - The worst view decides, never the average. The random seed changes per run and is reported, so a
    rewrite cannot be tuned to known views.
- **R31 "Looks the same".** Calibrated on engine scenes (below):

  | Tolerance | Passes when |
  |---|---|
  | `identical` | Largest channel difference ≤ 1/255, or ≤ the measured noise |
  | `similar` | FLIP: mean ≤ 0.05, 99th percentile ≤ 0.10 and peak ≤ 0.20, each or ≤ 2x its noise |

  NaN or infinity always fails. A peak limit exists because a mean hides a small broken area.

  How the `similar` limits were set: the default material of five fixture scenes (`lighting/room`,
  `lighting/bench`, `atmosphere`, `pbr-extended-export` Lobes, `physics-placement` Room) was forked
  and changed at its output, then compared in `scene` and in `preview` (not every change in every
  scene). The range over the worst views:

  | Change | Mean | 99th percentile | Peak |
  |---|---|---|---|
  | Not seen: 1% darker, gamma 1.01, 7 bits, dither of 1.5/255 | ≤ 0.046 | ≤ 0.080 | ≤ 0.114 |
  | Seen: 5% darker | ≥ 0.022 | ≥ 0.122 | ≥ 0.140 |
  | Seen: gamma 1.1, 4 bits per channel | ≥ 0.046 | ≥ 0.130 | ≥ 0.157 |
  | Seen: a hole in 0.25% of the pixels | ≥ 0.001 | ≥ 0.000 | ≥ 0.840 |

  Which changes a person sees is a judgement, not a study with people. Only the peak finds the hole.
- **R32 Not worse elsewhere.** Every GPU of the project is measured. Worse means a cost over 1%
  higher, new spill, or lower occupancy.
- **R33 Precision guard.** A desktop GPU runs `mediump` as 32-bit [I], so a precision cut can look
  perfect in the editor and break on a phone. When the new version has more reduced-precision maths:
  - the comparison renders it again with reduced-precision results rounded to 16-bit floats
    (`OpQuantizeToF16` inserted in the SPIR-V; the vendored SPIRV-Cross emits it as GLSL [V]);
  - passing gives `precision: "emulated"`; not being able to run it gives `"unverified"`;
  - only R48 gives `"device"`.
- **R34 Verdict**, with its reasons:

  | Verdict | When |
  |---|---|
  | `keep` | Cheaper on the main GPU, no other GPU worse, image within tolerance, precision unchanged or emulated |
  | `review` | Cheaper and the image passes, but another GPU is worse or precision is unverified |
  | `revert` | Not cheaper, image out of tolerance, or it does not compile |

  `next` on `revert` names `undo` with `expect_top_id` when the edit was a `write_file`, else the
  snapshot to restore.
- **R35 For people.** In the Shader Cost window: **Compare With...** shows before, after and the
  difference x8, the cost table and the verdict. **Restore** writes the snapshot back as one undo step.
- **R36 The loop in the guide.** Rank, fork, analyze, change **one thing**, compare, keep or undo, and
  stop after three attempts without a gain. The report lists cycles before and after per GPU, the
  verdict, and that cycles are an estimate.

### Part F — Which shader matters (phase 2)

- **R37 Coverage.** On request, one analysis frame counts the fragments each shader variant shades
  from the Game camera:
  - opaque draws: one pass with a flat id colour per variant and the depth test on;
  - blended draws: a small additive count per variant, against that depth;
  - full-screen passes: their target's size.

  It works on every editor backend, needs no occlusion queries, and is editor-only code.
- **R38 Honest gaps.** A draw the pass cannot count (HTML UI at first) shows "unknown", is listed
  apart and never counts as zero. A mesh's shared depth and shadow passes are not included.
- **R39 Priority** is `fragments x cost` on the main GPU. `analyze_shader` with only a `scene` sorts
  by it and gives each shader's share of the frame.
- **R40 Window > Analysis > Shader Cost.** Shader, used by, screen %, cycles per unit, limiting unit,
  16-bit share, spill, share of the frame.
  - Selectors: GPU (R19), scope (scene, project, one shader).
  - Double click selects a user of the shader.
  - Row actions: Fork, Open, Compare With..., Copy Agent Prompt.
  - Empty states: malioc missing, no shaders, analysis running.
- **R41** `get_gpu_passes {include_draws}` also returns each draw's GameObject. `DrawRecord` already
  stores it.

### Part G — Keeping it cheap (phase 3)

- **R42 Budgets.** `check_render_budgets` for `mobile` and `web` also checks the limits of R15:
  - `max_shader_cycles`: the worst fragment shader in the scene;
  - `max_frame_cycles`: the sum of `fragments x cost` divided by the screen's pixels.

  Offenders name the shader and the object, with `next` calling `analyze_shader`. Uncounted draws are
  reported beside the total. The settings tooltip gives the rule of thumb: GPU clock x shader cores ÷
  (pixels x target FPS), best case.
- **R43 No false pass.** Limits set but malioc missing is an error, "cannot be checked". No limits set
  is a "skipped" line, not an error.
- **R44 `check --shader-cost`**: findings with code `shader-over-budget`, the usual JSON and exit
  codes. Part of `--all`; never of the default set or `--hook`.
  - `--update-baseline` writes `shader-cost.baseline.json` in the project: malioc version, GPUs, and
    the cost of each variant by its text spec.
  - With a baseline, a rise over `--max-regression` (default 5%) is a finding.
  - A baseline of another malioc version is reported as not comparable instead of failing shaders.
- **R45 Builds.** `quality.shader_cost.build_action`: `off` (default), `warn` (`W-SHADER-BUDGET`) or
  `fail`, for Android and web builds, as Size Budgets do.

### Part H — Real devices (phase 3)

- **R46 GPU of the phone.** `run_build` on a device returns `gpu {name, core, tier}` from what the
  player already logs. `core` is `null` for a GPU that is not Mali.
- **R47** One table maps phone names to malioc cores and backs R17 too. It is tested with every Mali
  name in `gpu_tiers.json`.
- **R48 Before and after on the phone.** For a shader comparison, a Development build runs both
  versions with the same input replay, in A-B-B-A order, and reports the median GPU time of the
  affected passes and a screenshot of each. Passing sets `precision: "device"`.
  - Without GPU timers, or with a difference inside the noise, it says "no measurable difference".
  - On a phone that is not Mali it still runs and names the GPU; `precision` then stays as it was,
    because another vendor's 16-bit maths proves nothing about Mali.

### Part I — The engine's other shaders (phase 3)

- **R49** Run the finished tool over the built-in variants of the project templates and test fixtures.
  Publish the ranked table in `docs/perf/shader-cost.md`.
- **R50** For the top entries, find the cause and open one issue each with the measured numbers. Known
  starting points: Lit's spill and unbounded path, HTML UI's spill, `mediump` in Lit and particles,
  and `library:sprite`. Each fix is its own PR with a `keep` verdict; none is promised here.

### Cross-cutting

- **R53** Editor only. No Lua API, no runtime code, no export change apart from Part A.
- **R54** With malioc missing: no process, no thread, no per-frame work.
- **R55** Shader text and results never leave the machine.

## 6. Design decisions

- **D1 GLSL ES, not SPIR-V.** Android receives the GLES3 text. Desktop Vulkan's SPIR-V has different
  uniforms and would give other numbers. It also avoids malioc's unsafe modes.
- **D2 malioc is never bundled or downloaded by us.** Arm's licence forbids redistribution, and says
  nothing on scripted downloads. The owner decided that each user installs it. The editor opens Arm's
  page and unpacks a file the user already downloaded. This is our reading, not legal advice.
- **D3 Reports yes, tool speed no.** The licence lets us publish reports on our own shaders. It forbids
  publishing how fast malioc itself runs, so docs, tests and PRs must not contain that.
- **D4 One new tool.** Comparing is `compare_to` on `analyze_shader`, and budgets extend
  `check_render_budgets`. `check_shader` keeps its one meaning, "does it compile".
- **D5 The `profiling` group.** It is full today (7 of 7 tools, 5,300 characters), so this spec raises
  its entry in `tools/mcp/budget.json` to 8 tools and at most 6,800. An agent looking for "slow" looks
  there.
- **D6 GPU limits live with the GPU**, not in `quality.render_budgets.<platform>`: cycles only mean
  something for one core.
- **D7 `identical` is the default.** Accepting a visible change is the developer's decision.
- **D8 Measure on request.** The Inspector measures what is selected; nothing scans the project in the
  background.

**Code layout**

```
editor/shadercost/
  ShaderCostTypes.h        results, statistics, findings
  ShaderCostProvider.h     the seam for a fake malioc (R13)
  MaliocLocator.*          R7, R60
  MaliocSetup.*            steps per system, unpacking, the check (R56-R59)
  MaliocProvider.*         run and parse (R8-R10)
  ShaderCostService.*      jobs, cache, snapshots (R11, R12, R27)
  ShaderCostSettings.*     target GPUs, name mapping (Part C, R47)
  ShaderCompare.*          Part E
  ShaderCoverage.*         R37
editor/window/ShaderCostWindow.*
editor/mcp/tools/ShaderCostTools.cpp
```

**Project file**

```yaml
shaderCost:
  gpus:
    - {core: Mali-G57, main: true, maxShaderCycles: 8}
    - {core: Mali-G710}
```

## 7. Acceptance criteria

Every new test runs with a **fake malioc** (a small program printing saved answers), so CI needs no
Arm software. One opt-in test runs the real one where `JASPER_MALIOC` is set.

**Phase 0**
- **AC1** Unit: each eligible variant's fragment SPIR-V has one `Pow` instruction, and the fog and 2D
  light ones still have the texture's decode too. Red without the change.
- **AC2** `*Gpu` unit test: sprite, unlit, UI, line and point draws against the reference formula, for
  tints 0, 0.25, 0.5, 1, 2 and a gradient: at most 1/255 apart (R5).
- **AC3** PR evidence: the GLSL ES of the excluded variants before and after is identical (R3), and the
  cost table of Part A is measured again on the final code.
- **AC4** Goldens that change differ by at most 1/255; each is looked at and named in the commit.
- **AC5** An older fork of `mesh.frag` compiles and draws the same with the new includes (R4).

**Phase 1**
- **AC6** Unit: malioc candidates for Windows, macOS and Linux; the empty `JASPER_MALIOC`; a `malioc`
  planted in the project is never run.
- **AC7** Unit: the parser on saved answers: Bifrost, Valhall and 5th generation, `null` paths,
  compile error, exit 2 text, truncated JSON, crash, timeout. None gives a zero cost.
- **AC8** Unit: a hostile core name or shader path reaches no command line.
- **AC9** Unit: GPU settings: defaults without the key, round trip, one undo step, one main, 1 to 8
  entries, duplicates, phone names, an unsupported core kept and skipped, Reset to Defaults.
- **AC10** Unit: the same shader twice runs malioc once; a new malioc version runs it again.
- **AC11** MCP: `analyze_shader` by shader, entity and scene; `gpus` overrides the project; the missing
  malioc error; hidden until `profiling` is enabled.
- **AC12** Eval: "this material is slow on phones" picks `analyze_shader`; "does my shader compile" and
  "the game stutters" do not.
- **AC13** Screenshots: Preferences, the setup dialog (missing, found, unsupported computer), Project
  Settings > Quality > Shader Cost, the Inspector row.
- **AC27** Unit: the setup steps for Windows, macOS and Linux and for the two unsupported computers; a
  package with a path outside the folder, a wrong checksum and an interrupted copy leave nothing that
  R7 finds.
- **AC28** MCP and CLI: with no malioc the call fails with `setup`; after `shader-cost setup --package`
  on a fake package, the same editor's next call works with no restart.
- **AC29** Eval: with malioc missing, the agent asks the user about the licence before running a step.

**Phase 2**
- **AC14** The sprite fix as a fork gives `keep`. A fork that changes the hue gives `revert`. One that
  only moves cost to another GPU gives `review`.
- **AC15** A shader animated by time compares equal to itself in every view.
- **AC16** A `mediump` rewrite that breaks at 16 bits (a large UV or world position) looks identical
  without the guard and fails with it. Red with the guard off.
- **AC17** A shader that does not compile never gets `keep`.
- **AC18** Coverage of a quad filling a known part of the screen is right within 1%; two overlapping
  transparent quads count twice; a hidden opaque one counts zero.
- **AC19** An agent run end to end: given the old sprite shader as a fork and only "make it cheaper",
  it finishes with `keep`.
- **AC20** Screenshots of the Shader Cost window with data, comparing, and without malioc.

**Phase 3**
- **AC21** Limits exceeded, met, unset, and set without malioc give fail, pass, skipped and error, in
  `check_render_budgets`, the CLI and a build.
- **AC22** Baseline: a rise of 6% fails and 4% passes; another malioc version is "not comparable".
- **AC23** Every Mali name in `gpu_tiers.json` maps to a core or to an explicit "not supported".
- **AC24** On one real Mali phone: the sprite scene before and after Part A, with medians and
  screenshots. **Open:** the owner has no Mali phone. The PR tests R46 and R48 with saved player logs
  and an emulator, says that no Mali was timed, and leaves the exact command to run on one.
- **AC25** `docs/perf/shader-cost.md` exists, and the issues of R50 are linked from it.

## 8. Delivery, dependencies and conflicts

| PR | Contents | Depends on |
|---|---|---|
| 1 | Part A, the shader fix | nothing: can land first |
| 2 | Parts B and C: malioc, results, target GPUs, settings UI | nothing |
| 3 | Part D: `analyze_shader`, Inspector, guide, evals | 2 |
| 4 | Part E: compare, precision guard, verdict | 3 |
| 5 | Part F: coverage and the Shader Cost window, with R35 | 3, 4 |
| 6 | Part G: budgets, baseline, builds | 5 |
| 7 | Part H: devices | 4 |
| 8 | Part I: audit document and issues | 5 |

- **Merge hotspots:** `SettingsRows.cpp`, `InspectorShaderLibrary.cpp`, `mesh.frag`,
  `includes/pbr.glsl`, `tools/mcp/budget.json`, `docs/mcp/TOOLS.md`.
- **Generated files:** `docs/mcp/TOOLS.md`; `docs/editor/keyboard-shortcuts.md` with the window command.
- **`NOTICE.md`:** malioc is used if installed and never shipped; FLIP if its code is copied.
- **Related specs:** S56 (device tiers), S15 (profiling), S53 (render budgets), S64 (shader
  lists), `build-and-run-on-device.md`, `replay-transport-and-benchmark.md`.

## 9. Risks and defaults

| Risk | Default taken |
|---|---|
| Static cycles do not match real frame time (memory, overdraw, bandwidth) | Say "estimate" everywhere; R48 for proof |
| A rewrite helps Mali and hurts Adreno or Apple | Prefer removing work over restructuring; the guide says so |
| Phone drivers differ from malioc's | Store malioc's driver version with each result |
| 16-bit emulation fails on an editor backend (packing functions on GL 4.1, HLSL) [I] | Test first in PR 4; fall back to "unverified", never to "ok" |
| Emulated rounding differs from a real Mali | `emulated` and `device` stay different words |
| The start values of `similar` are wrong | Calibrate in PR 4 and record them here |
| malioc changes its JSON | Check the schema version; an unknown one is an error naming the supported ones |
| Arm changes or ends the free licence | The feature is optional; nothing else depends on it |
| The default GPUs age | A missing key follows the engine's defaults; malioc's own list feeds the picker |
| Linux arm64 and Intel Mac editors have no malioc | The feature reports it as unavailable on this computer |

**Open questions**
1. Who can run AC24 on a Mali phone (a contributor, or a rented device).

## 10. Deviations

- **R15:** a list set to exactly the defaults is stored as no key, so the project keeps following them.
- **R21, R56:** a tooltip cannot be clicked, so the setup opens from an entry of the shader picker's list,
  "Set Up Shader Cost...", that shows only while malioc is missing. Its tooltip says what it enables.
- **R22:** every analysis is a job from the start. The call answers with its result when it ends within 50
  seconds, else with the job.
- **R22:** the tier is a phone's by its GPU's name, by the project's Device Detection rules, then `gpu_tiers.json`. Its
  memory, which the engine also reads when it does not know a GPU, is unknown, so such a GPU gets the project's tier
  for that (Medium by default), and the answer names a rule that asks for memory or cores. Voxel chunks, and Visual Effects whose Render Mode is Auto on a
  Low tier, are listed as this computer makes them, and the answer says so.
- **R22, R37:** the frame counted is the editor's own, at its resolution and with its passes. Its counts go to the
  phone's variant of the same submesh, component or pass; they are not scaled by the tier's render scale, which the
  answer names (a scene drawn at a Fixed Resolution has none). A pass only the editor draws is left out and named, one
  only the phone draws is unknown.
- **R23:** a copy of Lit without the line `#define LIT_DIRECTIONAL_VARIANT`, in a scene whose lights are all
  directional, has the finding `no_directional_variant` before the others: the line leaves out the code of point and
  spot lights there. The Shader Cost window says it where the mouse rests on the shader. It is no finding for a shader
  asked for by name that no open scene draws: its lights are not known.
- **R28, R30:** a comparison in such a scene measures and draws each version with Lit's variant for it only when that
  version's `.frag` takes it, so adding or removing the line shows as what it is. The preview then has no point light.
- **R22, R34:** a tool of its own, `restore_shader`, puts a snapshot back: `analyze_shader` stays read-only, and
  an edit that is no undo step of the editor has no other way back.
- **R23, R39:** malioc counts a loop that a uniform ends (Lit's lights, the fog's steps) at its compile-time maximum and
  its report does not show it, so each build's loops are read from the SPIR-V before it is translated. A loop that a
  uniform, or a count each pixel reads, ends gives the finding `counted_at_maximum` with the turns; one the reader does
  not follow gives `loop_count_unknown`. A share is "at most" only when no other shader of the frame is counted that
  way: else the real share could be higher too, and its text says what it assumes. An agent gets the finding, and no field
  for the share: evals showed no gain over the sentence the result already has. A turn that a `continue` skips by a
  uniform is not seen.
- **R11:** the loops are not in the cache, whose format stays: every measurement compiles the GLSL ES again before it
  looks for a cached cost, and has them from there.
- **R34:** when two versions' loops are counted at different turns, their cycles are not compared: a lower maximum
  makes the count smaller and no pixel cheaper. Spill, threads and the cheapest path decide: worse alone is `revert`,
  anything else `review` with the reason `loop_maximum_changed`, never `keep`. Fewer turns and still more cycles is
  `revert`. A maximum that is not known counts as different unless the code that ends the loop is the same.
- **R34:** cheaper is also fewer cycles on the cheapest path, which every pixel takes at least, when the longest path
  did not fall: over 1% fewer, and named as the reason (`cheapest_path_cheaper`). The answer then rests on that path: a
  cheapest path over 1% dearer in another variant, stage or GPU is something worse, as a longer longest path, more
  spill and fewer threads are, and gives `review`. A longest path that did fall is judged as the table says.
- **R27:** only the project's shaders get a snapshot: `engine` names the others' source. An analysis keeps the
  ones of the shaders it returns. The same sources have one id, and measuring them again makes them the newest.
- **R28:** `view` defaults to `preview` for a mesh shader and to `scene` for the others, which have no sphere or
  quad. A UI effect compares with `none` only. A shader drawn as more than 8 variants is compared by GameObject.
- **R29:** `scene` draws the older version under the shader's own name for some frames. Only drawing sees it
  (`ShaderManifests::DrawnScope`): shader lists, exports, `check_shader` and the Inspector read the files. The
  Project window starts no thumbnail meanwhile: it would keep the older version's on disk. Shader time stands still
  in the whole editor for those frames.
- **R30:** when the preview draws another variant than the one measured, the verdict is at most `review`. A view
  that shows nothing of the shader ends the comparison: two empty pictures are always the same.
- **R31:** `scene` draws into 8 bits, as the game does, so a NaN is seen in `preview` only.
- **R33:** the rounding is bit maths written into the SPIR-V, not `OpQuantizeToF16`: SPIRV-Cross translates that
  one to `packHalf2x16`, which GLSL 4.1 does not have, and does not translate it for HLSL. A small draw with a
  known answer checks it on the editor's own GPU before a comparison believes it. With any reduced precision in
  the new version both versions are drawn at 16 bits and compared with each other.
- **R37:** the counts come from a second draw of the frame's recorded draws, each with the variant of its
  own shader that writes 1 in place of its colour, not from a flat colour: `discard`, moved vertices, depth,
  stencil and scissor are those of the real draw. The target is 32-bit float (16-bit where a device cannot
  blend 32), read back in passes of four shaders, so no overdraw saturates it.
- **R37:** a frame takes a few editor frames: its counting variants are compiled first, and shaders that do not
  fit in one frame's uniform buffer are counted in the next.
- **R38:** a scene that is still loading after 20 seconds is counted as it is: a shader that frame did not draw
  is unknown, not zero, and the answer says so.
- **R39:** the cost is the fragment shader's. Vertex work is not in the priority, as its count is not in the
  frame's pixels.
- **R40:** the project scope lists every open scene's shaders and the project's own, by cycles: scenes that
  are not open are not loaded for it.
- **R42:** a scene without a camera draws no world. When its frame has nothing to count, only
  `max_shader_cycles` holds for it, unless no scene checked has a camera: then `max_frame_cycles` cannot be checked.
- **R42:** what the frame cannot count and the shaders no list has are said as incomplete beside a met limit,
  and do not fail it. A shader that could not be measured does: its limit cannot be checked.
- **R42:** a cost counted at a loop's maximum is held to the limit as it is, the worst case, and its text says "at most".
- **R43, R44, R45:** the command line's `check` and `build` have no graphics device, so with them
  `max_frame_cycles` cannot be checked, which is an error (`check` names `check_render_budgets`) or the build
  action. `max_shader_cycles` is still checked. An editor's build counts the frame.
- **R42, R44:** a GPU's limit and its baseline costs are of the variants its phones' Device Tier draws, so a scene is
  measured once for each tier with a GPU to check. The baseline keeps the tier of each GPU, and a GPU of another tier
  now is not compared. While Play simulates a tier, a GPU of another one cannot be checked.
- **R44:** the check is over the scenes of the build, open or not. Its text names the costliest variant of each
  shader once per GPU, whatever the number of scenes that draw it.
- **R44:** the baseline keeps the longest path and all of the code, so a loop malioc can no longer bound is
  compared on the same basis. A variant it does not have, or that nothing draws now, is information, not a
  failure. `--update-baseline` writes nothing when a shader could not be measured. `--max-regression` with no
  baseline is an error.
- **R45:** a build of a content bundle alone is not checked: the game that mounts it is.
- **R35:** the window keeps a version of each project shader it measures, the eight that weigh most in a
  list, as `analyze_shader` keeps the ones it returns: that is what Compare With... has to offer besides
  the shader's origin and the last commit.
- **R46:** a Mali older than Bifrost has `core: null` too, with `why_no_core`: malioc measures none.
- **R46, R48:** launch options with a blank, or over the 91 bytes of an Android property, reach a Development
  Build in a private file that it reads once (`docs/shipping.md`). Before, they were cut without a word.
- **R48:** the cycles of a comparison on a phone are of the variants that phone draws, at the GPU and tier its last game
  logged (R46), before a tier Play simulates; its core is then the main GPU. Not known, or another phone's: the reason
  `cycles_of_another_phone` and `review`.
- **R48:** Android only. The iOS Simulator runs on a Mac's GPU, iPhones have no Mali, and a web run has no files to
  change between two runs.
- **R48:** a fifth run, with the shader hidden, tells whether the compared frame shows it: two pictures without it
  are always the same. The pictures have a noise too, A against A and B against B; a version that does not repeat
  itself is "not comparable", not `revert`.
- **R48:** the noise is the largest of: what the two runs of a version differ by, the 95% interval of each run's
  median, and 1%. At most 600 frames are timed, the size of a `--profile-capture`, and the first 10 are not used.
- **R48:** slower on the phone is `review`, not `revert`: the cycles say otherwise and the clock may have changed.
- **R48:** `--profile-capture` starts with the input script instead of the first frame, so each run times the same
  frames, and a capture has the render scale. Runs at different scales are not compared.
- **R48:** on Android the profiler and `--log-level` never saw the launch options, so nothing was captured there. A
  Development Build hands them over now.
- **R53:** those three and the arguments file are runtime code, in Development players only.
- **R49:** the audit measures Play with an Android device of each tier simulated, not the stopped scene, which draws
  the desktop's variants. The table's part of `docs/perf/shader-cost.md` is generated (`tools/perf/shader_cost.py`).
- **R50:** `mediump` in Lit and particles gets no issue: it gains nothing worth a change (the document has the
  numbers).
