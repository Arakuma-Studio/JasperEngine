# Profiling and render diagnostics

JasperEngine measures where a frame's time goes on the CPU and the GPU, which passes the
renderer runs and what each one draws, and how much GPU memory each part of a game holds. The
design and acceptance record is `docs/specs/S15-profiling-diagnostics.md`; agents use the tools of
`docs/mcp/guide/profiling.md`.

## In the editor

**Window > Analysis > Profiler** (Ctrl+7, or a click on the FPS in the status bar):

- **Record** starts recording the frames the editor draws (in Play mode every frame). While it
  records, the views keep drawing and GPU timing runs.
- **Clear** empties the history; **Deep Profile Lua** adds a scope per Lua callback.
- The **budget** (30, 60, 90, 120, 144 or 240 fps) draws a line on the charts.
- **Load** and **Save** read and write `.jetrace.json` captures; **Target** switches between the
  live recording and loaded or captured ones.
- The frame **scrub** (arrows, slider, Current) selects a frame; **Pause on frame > X ms** stops
  recording on the first frame over X ms and selects it.
- The modules: **CPU Usage** (stacked by category: Rendering, Scripts, Physics, Animation, UI,
  Loading, Jobs, Wait, Other), **GPU Usage** (stacked by pass family, or "unavailable: reason"),
  **Rendering** (draw calls, passes, pipelines), **GPU Memory** (stacked by category),
  **Monitors** (the series you check in its detail pane) and **Asset Loading** (each frame's
  asset reads: the main thread's blocked time over the background's). A click on any chart
  selects that frame in every module; a right click hides a module.
- **Worst GC Alloc** selects the kept frame whose Lua allocated the most.
- The detail pane follows the module: the CPU **Hierarchy** (Total ms, Self ms, Calls, **GC
  Alloc**, **GC Alloc Calls**, Total %, sortable; search; one thread at a time), **Flat** (every
  scope name over all threads with the same columns) and **Timeline** (a lane per thread, job workers
  included; the wheel zooms, a drag pans, a click selects the scope in the Hierarchy); the GPU
  pass table with GPU ms, CPU ms and draws; the render counters; the VRAM categories and the
  allocation table (by category or owner, sortable, filterable, with the driver's figure); the
  monitors. Under the render counters, **Objects** lists what each GameObject drew in the last
  frame (Draw Calls, Shadow Draws, Triangles, Objects, sortable; a batch is a row of its own,
  "Batch of N (first, ...)"; the draws no GameObject made,
  sky, post-processing, UI and overlays, in the last row); a click selects the GameObject.
  **Asset Loading** has two views: **Loads** lists the last eight timed loads (Startup, or the
  scene's name: Total, First Frame, Main Thread Stall, Settled), the selected one's phases as a
  waterfall (red: the main thread did nothing else; blue: frames went on) and its assets (Main
  Thread ms, Background ms, Bytes, Reads, sortable); **Asset Reads** lists every recorded read
  (Frame, Asset, Time, Blocked Main Thread, Thread, Repeat, Late; late rows in red), all of them or
  the selected frame's. When the selected frame read assets, the CPU detail says how many, with a
  **Show** button to them. The **Animation** band holds the Animators and the Animation Players' clip pass, also
  when they run under Update or FixedUpdate. Their monitors: `Animators`, `Animators sampled`,
  `Animators culled`, `Anim Prepare ms`, `Anim Wave ms`, `Anim Finalize ms` and `Clip memory`.

**Window > Analysis > Frame Debugger**: **Enable** lists the passes of the chosen view's frame in
order (repeats folded: "shadow 2048x2048 x4"), **Freeze** holds the last one, **Draw list** adds
each pass's draws, each named by the GameObject that drew it (a click selects it; a batched draw
is its first object's, "Dynamic Batch (N objects)" or "GPU Instancing (N objects)"). The selected pass shows its targets with their load and store actions, its
counts and times, and a preview of one attachment (Color, Alpha, Depth, R, G, B; depth linear
with a near/far, or through Levels).
The view **Editor** holds what the editor drew for itself (thumbnails, previews, its own window):
none of it counts as the game's or a view's, here, in the Stats overlays or in the Profiler.

The Game view's **Stats** overlay shows the frame's CPU time, and its GPU time while something
times the GPU. Next to **Draw calls** it shows **SetPass calls** (Unity's name): the pipelines the
frame applied. A draw whose pipeline is the one its pass applied last applies none, and a draw
whose buffers, textures and samplers are the ones applied last binds nothing either: every
backend skips them, which matters most on D3D11 (every state set again) and Vulkan (a pipeline
bind and a descriptor set each). The opaque queue of a 3D pass is culled first, then sorted by
sort priority, distance band (one per doubling of the distance), render state and distance, so
draws of one material and mesh run together within a band. SetPass calls well below draw calls
mean that sharing works; close to them, the scene's meshes use too many different materials or
shaders. Lua reads the count from `Profiler.frameStats().setPassCalls` and
`DebugOverlay.getStats().setPassCalls`; agents read `pipelines_applied` and `bindings_applied` of
`get_render_stats`.

The panels change no project data; their layout is kept in the editor settings.

### Attribution: what caused a cost

- **GC Alloc.** While the profiler records, every Lua allocation (a new block, or the bytes a
  block grew by) counts in the scope open when it was made, and in its frame. With **Deep Profile
  Lua** that scope is the callback (`Lua <file>:<line>`), so the Hierarchy's GC Alloc column
  names the function that makes garbage. Not recording, the allocator only tests the profiler's
  switch. Native allocations are not counted.
- **Render Cost.** While something records draws (the Frame Debugger's Draw list, the Objects
  table, the Render Cost Draw Mode, `get_render_stats top_objects`, `get_gpu_passes
  include_draws`), each draw names its GameObject. A Dynamic Batching or GPU Instancing draw is a
  batch of its own, named by its first object and counting the objects it merged: their cost
  together, never charged to that one object. Draw Calls leave the shadow maps' draws out (Shadow
  Draws). The Scene view's **Draw Mode > Render Cost** tints each mesh from blue to red by its
  **Metric** (Draw Calls, Triangles or Shadow Draws) over the most any had in the view's previous
  frame; the mode turns Dynamic Batching and GPU Instancing off, so these figures are unbatched.
- **Late Loads.** While the profiler records (or an agent asked), every whole-file asset read is
  kept (the last 2,048): the asset I/O service's reads and synchronous `Data::open` reads, with
  the main thread's blocked time. A read is **late** when it happens during gameplay outside a
  load the game asked for (a scene load, a stack `addChildScene` added while it loads,
  `preloadScene`, `AudioSystem.preload`, and what their reads' decodes read) and outside a hot
  reload of assets or scripts. Fix one by referencing the asset from the scene (it then loads with the scene and with
  `SceneManager.preloadScene`) or by preloading it from Lua before it is needed
  (`AudioSystem.preload` for sounds). Streamed files (audio streams) are not reads.
- **Load Profiler.** Each scene load is timed from its request, and the startup (a player's
  launch; in the editor, Play's start) from its first step, to **Loaded** (the scene's loads
  done), to the **first frame**: the present of the first game frame drawn after it (in the editor,
  the Game view's), and to the frame where nothing was left uploading or loading (**Settled**, or
  none after 10 s). When nothing presents the game (a hidden window or Game view, Play without
  rendering, a headless player) the load has no first frame: it says so, with the first frame
  that ran after it apart. A load Stop cuts short ends there, marked as such. Phases: `Cover` (a loading scene
  shown first), `Unload`, `Build Scenes` (a player splits it into `Read Scenes` and `Start
  Scripts`), `Load Assets`, `First Frame`; the startup adds `Engine Init`, `Project Init` and
  `Renderer Setup` (a player) or `Play Start` and `Start Scripts` (the editor). An asset's time is
  its read; decode and upload time are in the phases. The work still pending at the first frame
  (uploads, shaders, pipelines, textures) is listed apart. A release build keeps the last load's
  first-frame time only (`Profiler.lastLoadTiming()`).

## Shader cost on phones

What a shader costs on a phone's GPU, without a phone: the Inspector shows, under a material's
shader, UI, line, point, sky and post-processing shader rows, the variant an Android phone with your
main GPU draws that object with, for example **Mali-G57: 1.50 cycles, limited by special functions**.
The tooltip has the other GPUs, the work registers, the bytes spilled to memory and the share of 16-bit
arithmetic. The line fills in when the measurement ends and again after you save a fork.

- **Set it up once.** The numbers come from Arm's Mali Offline Compiler, a free program each user
  installs. **Preferences > External Tools > Mali Offline Compiler > Set Up...** shows the steps, and
  so does **Set Up Shader Cost...** at the end of a shader picker while the program is missing. From a
  shell: `jasperengine-editor shader-cost setup`. Without it nothing changes in the editor.
- **Choose the GPUs** in **Project Settings > Quality > Shader Cost**. The main one is the one shown.
  **Add From Device** adds the GPU of the last phone a build ran on. A game started with Build And Run or
  `run_build` names its phone's GPU, and `run_build` returns it as `gpu {name, core, tier}`; `core` is what
  the compiler calls it, `null` for a GPU that is not a Mali or that it does not measure.
- **The main GPU decides the device tier**, and the tier what is drawn: a Low device lights by object
  lists, and with the Recommended cuts of **Project Settings > Quality > Device Tiers** it also draws 3D at
  half resolution and has no SSAO or volumetric fog. The tooltip says it: "as an Android Low device draws
  it (Mali-G57)". The tier is found by its GPU alone, where a game also looks at the
  phone's memory if it does not know the GPU; a **Forced Tier** for mobile wins over it, and so does the
  tier Play simulates. The other GPUs are measured on the same shaders: the tooltip names those of
  another tier, whose phones may draw others.
- **Read the number** as an estimate of the shader alone: the cycles one pixel takes in the busiest
  part of the GPU. It is not a frame time, and memory traffic is not in it. A cheap shader that covers
  the screen several times can cost more than an expensive small one: the window below counts that.
- **"The longest path is unknown"** means a loop has no constant upper bound: the number is then all of
  the code, and compares only with another number of that kind.
- **"at most"** means a loop is counted at its maximum, because the compiler cannot know the value that ends it
  sooner: a setting, or the lights that reach a tile. The tooltip has the turns.

| What it says | What usually helps |
|---|---|
| limited by special functions | remove or approximate `pow`, `exp`, `sin`, divide, `sqrt` |
| limited by arithmetic | fewer operations; built-in functions |
| limited by texture | fewer samples; no explicit LOD, bias or gradients |
| limited by varyings | fewer or narrower varyings |
| limited by load/store, or bytes spilled | values that stay in use for less time, fewer indexed arrays |
| more than 32 work registers | the GPU runs fewer threads: fewer values in use at once |
| little 16-bit arithmetic | `mediump` on colours, kept only if the cycles fall (a desktop GPU does not show the precision a phone loses) |

**Window > Analysis > Shader Cost** lists every shader of the scene, the ones that weigh most first. It
draws the Game camera's frame once more for itself and counts the pixels each shader shades: what is
hidden behind something else counts nothing, two overlapping transparent sprites count twice, and a
full-screen pass counts the whole screen.

| Column | What it says |
|---|---|
| Shader, Used By | the shader and what draws with it; double-click a row to select its first GameObject |
| Screen | the pixels it shades over the screen's; more than 100% is overdraw |
| Cycles, Limited By, 16-bit, Spill | the cost of one pixel, on the chosen GPU |
| Share of Frame | screen times cycles, as a part of all the shading counted |

**Scope** is the scene, the whole project (every open scene and the project's own shaders, by cycles
alone) or one shader by name; **GPU** is remembered for you, not for the project. A row's menu forks
the shader for every GameObject of the row, opens its files, compares it with an earlier version, or
copies a prompt for an AI agent. The list measures again when you save a fork; after moving things
in the scene, press **Refresh**.

**Compare With...**, in the same menu, tells whether a change to one of the project's own shaders was
worth it. It compares the files as they are now with a version measured before (one is kept each time
its cost is measured), with the shader it was copied from, or with the last commit: the pictures of the
view that differs most and their difference x8, the cycles before and after on each GPU, and a verdict.
**Restore** puts the earlier version back as one undo step.

**unknown** is not zero: HTML UI and a few other draws cannot be counted yet, and the line above the
table says how many are left out of the total. Shadow and depth passes and vertex work are not in it.
The cycles are the worst case. **max** marks a shader with a loop that the scene ends sooner (volumetric fog,
clouds, the lights of Lit): it is counted at the loop's maximum, so it can cost far less. Point at the
shader for the turns. A lower maximum makes the count smaller, not a pixel cheaper: **Compare With...** says
so, and never calls it a gain.
The shaders are the ones the main GPU's device tier draws, and the pixels are those of the editor's own
frame, which has the Game view's whole resolution. Where the tier draws 3D at a lower render scale the line says it:
the UI and full-resolution passes then weigh more on the phone than their share says. It also names the
passes the tier does not draw, which are not in the list; a pass only the phone draws is unknown.
Voxel chunks and the live layers of Visual Effects are measured as this computer makes them.
A stopped scene has only its own GameObjects: what scripts create and a child scene that is not open, such as
a HUD, is in the list while Play runs.

The same measurement for a script or an agent, by shader, GameObject or whole scene (its shaders, the
largest share of the frame first):

```sh
jasperengine-editor call --project <dir> analyze_shader --shader shaders/water
jasperengine-editor call --project <dir> analyze_shader --entity Player
jasperengine-editor call --project <dir> analyze_shader --scene scenes/Level.scene --gpus '["Mali-G57"]'
```

To make a fork cheaper and know that it still looks the same, analyze it, change one thing, and compare
with the `snapshot` id of the first answer (or with `engine`, what it was forked from, or `committed`):

```sh
jasperengine-editor call --project <dir> analyze_shader --shader shaders/water --compare_to <snapshot>
```

The answer is **keep** (cheaper, and the same picture on every view it drew), **review** (cheaper, but
worse on another GPU or not fully checked) or **revert**, with the reasons, the cycles before and after,
and the picture of the view that differs most. `restore_shader` puts a snapshot's files back.
Cheaper is fewer cycles on the longest path or, when that one does not fall, on the cheapest path, which
every pixel takes at least: the reasons then name it.

A copy of Lit made before Lit had its variant for directional lights draws a scene without point and spot lights
with their code too. The answer, and the Shader Cost window where the mouse rests on the shader, say which line to add.

It exits 1 when the program is missing, with the setup steps. Shaders and results stay on the computer.

### Before and after on a phone

Cycles are an estimate and a desktop GPU shows no 16-bit maths. With an Android phone connected, `device`
runs both versions on it after the comparison on the computer:

```sh
# once, and again whenever something other than the shader changed: the Development Build on the phone
jasperengine-editor call --project <dir> build_project --mode player --platform android --development true --run_device auto
# the shader before the change: its `snapshot` id is the version to compare with
jasperengine-editor call --project <dir> analyze_shader --shader shaders/water
# change assets/shaders/water.frag, then
jasperengine-editor call --project <dir> analyze_shader --shader shaders/water --compare_to <snapshot> \
    --device auto --input_script assets/level.input.json
```

- The game plays the recording five times: before, after, after, before, and once with the shader hidden. Only
  the shader's compiled files differ between the runs. Without `input_script` it plays by itself for 10 seconds.
  At most the first 600 frames are timed, and a recording needs 95 or more.
- **The cycles are of that phone too**: of the variants it draws, at the device tier its last game logged, with its
  GPU as the main one when it is a Mali the compiler measures and no `gpus` are given. When the phone turns out to
  be another one, the answer says so and is a **review**: compare again.
- **GPU time**: the median of the passes the shader draws in, for each version, and the **noise**: how far the
  runs of one version are from each other. A difference inside the noise, or a phone whose driver gives no GPU
  times, is reported as **no measurable difference**, never as a gain. A phone raises and lowers its GPU's clock
  with the load, so a small gain can stay hidden: use a recording where the shader fills the screen.
- **The picture**: the same frame of each run, compared as `tolerance` says. When a version does not repeat its own
  picture (random numbers, the real clock) the pictures cannot be compared, and the answer says so.
- **`precision: "device"`** means a Mali drew both versions the same. It says nothing about time. Another
  vendor's GPU runs the comparison too and is named, but proves nothing about a Mali's 16-bit maths.
- The new version falling back to another shader, or not compiling on the phone, is a **revert**. Slower there is
  a **review**.
- Afterwards, also when it fails or is cancelled, the phone gets the build's own shader back. If it was
  unplugged, the answer says what it still has and the command that undoes it.
- Android only, with a Development Build whose content the project still matches: an old one is refused with the
  build command.

### Limits, a baseline and builds

**Project Settings > Quality > Shader Cost** has two limits per target GPU, in cycles; 0 is no limit:

- **Max Shader**: the most any one fragment shader may cost per pixel.
- **Max Frame**: the most the Game camera's frame may cost per screen pixel, every shader it draws added
  up (pixels times cycles, divided by the pixels of the screen).

What a GPU has, at best, is its clock x its shader cores / (pixels x target FPS). A Mali-G57 MC2 at 950 MHz
that draws 1920 x 1080 at 60 FPS has 950,000,000 x 2 / (2,073,600 x 60), about 15 cycles per screen pixel.
Stay well under it: vertices, memory and heat take their part.

| Where | What it checks |
|---|---|
| `check_render_budgets` with platform `mobile` or `web` | one open scene, both limits |
| `jasperengine-editor check --shader-cost`, also in `check --all` | every scene of the build; Max Shader, and the baseline |
| an Android or web build, with **When Over Budget** on Warn or Fail Build | every scene that ships, both limits |

- **A limit that cannot be checked is an error, never a pass**: without the Mali Offline Compiler, for a
  GPU it no longer supports, or for a shader that did not compile. Max Frame needs a graphics device to count
  pixels, which `jasperengine-editor check` and `jasperengine-editor build` do not have: use
  `check_render_budgets`, or build from the editor (Build Settings, `build_project`).
- **No limit set** is one "skipped" line, and starts nothing.
- What cannot be counted yet (HTML UI and a few other draws) is said as **incomplete** beside a met limit. When
  the part that is known is over the limit alone, the check fails.
- A limit is of the worst case. A shader with a loop that the scene ends sooner is checked at the loop's maximum, and
  the message says **at most**.
- Each limit is checked against the shaders a phone with that GPU draws: they depend on its Device Tier (a Mali-G57 is
  a Low device, an Immortalis-G925 a High one). While Play simulates another tier, the limit cannot be checked.
- Max Frame counts the pixels of a full resolution frame. The message says when the tier draws its 3D smaller.
- A scene without a camera draws no world, so Max Frame leaves it out when its frame is empty. When no scene that is
  checked has a camera, Max Frame cannot be checked.
- **When Over Budget** is Off by default. Warn gives `W-SHADER-BUDGET`; Fail Build stops the build before its
  long steps. A Build Profile may override both settings.

**The baseline** finds the shader that got more expensive, without choosing a limit:

```sh
jasperengine-editor check --project <dir> --shader-cost --update-baseline   # writes shader-cost.baseline.json
jasperengine-editor check --project <dir> --shader-cost                     # exits 1 when a shader rose over 5%
jasperengine-editor check --project <dir> --shader-cost --max-regression 2
```

Commit `shader-cost.baseline.json`: it has the version of the Mali Offline Compiler and, one line per shader
variant, its cycles on each target GPU. A variant that is not in it is listed and not compared, and so is one
that nothing draws any more: `--update-baseline` adds and removes them. A baseline written by another version of the
Mali Offline Compiler is "not comparable", a warning: the versions count differently, so write it again. So is a GPU
whose Device Tier changed since: it draws other variants.

## In code

```cpp
#include "profiler/Profile.h"

void Enemy::think(){
    JE_PROFILE_FUNCTION();
    {
        JE_PROFILE_SCOPE("Pathfind");
        ...
    }
    JE_PROFILE_COUNTER("Enemies alive", alive);
}
```

`JE_PROFILE_SCOPE("literal")`, `JE_PROFILE_FUNCTION()`, `JE_PROFILE_SCOPE_DYN(name)` (a run-time
name), `JE_PROFILE_THREAD(name)`, `JE_PROFILE_COUNTER(name, value)` and
`JE_GPU_ALLOC_SCOPE(Category, owner)` (what the GPU resources made in the scope are for: Textures,
RenderTargets, ShadowMaps, PostFX, Meshes, Uniforms, UI, Particles, Terrain, Editor, Other). Lua
has the `Profiler` table (`docs/mcp/guide/lua-api.md` 2.14): `Profiler.gpuTiming = true` turns GPU
timing on (the timer `get_gpu_passes` arms; false lets it go), and `Profiler.frameStats()` then
has `gpuMs` and `gpuPasses`, `{name, ms}` per pass of the newest timed frame. Where the backend
has no GPU timer, and in a release export, `gpuTiming` stays false and those fields are absent.

A scope costs one relaxed atomic load and a branch while nothing records, and two reads of the
CPU's counter (rdtsc, cntvct_el0) and two writes into the thread's own ring while it records; job workers name themselves
("Job Worker #3") and every job is a scope named by its label.

## Builds

| Build | Profiler |
|---|---|
| the editor | always |
| a Debug export | always |
| a Release export with **Development Build** (Build Settings, or `player.development_build`) | always |
| a Release export | none: the macros compile to nothing, no trace hook is installed |

`JASPERENGINE_PROFILER` (CMake) follows those defaults; `JASPERENGINE_TRACY=ON` (desktop and
Android) also sends the zones, frame marks and plots (GPU pass times as `GPU/<pass>`) to a
[Tracy](https://github.com/wolfpld/tracy) 0.11 server.

A development build and the editor take `--profile` (record from the start),
`--profile-capture=<path>` and `--profile-frames=N` (default 300): the capture starts once every
scene is loaded (logging `Profiler capture started: N frames for <path>`), runs with GPU timing,
and logs `Profiler capture written: <path>`. Mobile and
web development builds write their captures to the path given, for Load in the Profiler.

`JASPERENGINE_FRAME_STATS=1` (and `=all`, `JASPERENGINE_FRAME_STATS_ACTIONS=1`) still logs the
frame's sokol statistics and its camera pass list, unchanged, in every build.

## Performance in shipped games

A Release export has no profiler, but every build has the **Performance sampler**
(`engine/core/profiler/PerfSampler.h`, Lua `Performance`): it summarizes the frames of gameplay so a
game can tell its developer how fast it runs on players' devices. The engine sends nothing: the game
asks the player before it sends a summary anywhere. A summary holds no personal data (frame times,
the GPU, its driver, the OS family, the tier).

```lua
Performance.setSampling(true)                    -- gameplay starts
Performance.setSampling(false, "menu")           -- the main menu: excluded, named
Performance.onSample(function(s)                 -- every 5 minutes of gameplay
    MyAnalytics.send("perf", {p50 = s.fps.p50, p10 = s.fps.p10, cpu = s.mainThreadCpuMs})
end, 300)
```

Off (the default) it costs one branch per frame. On, each frame of the frame-time ring goes into a
pending second, which once a wall second is **committed** to the window or **discarded**. A second is
discarded when the app was paused or hidden in it (`paused`), within 2 s after a resume, a focus
regain or the window becoming visible (`resume`), within 1 s after a scene load or while scenes are
loading (`loading`), when a frame in it took 1 s or more (`stall`), or when the game turned sampling
off (`game`, and its reason in `excluded.reasons`; at most 8 names, then `other`). Editor frames that
ran an MCP tool are skipped. A pause menu over gameplay (`Engine.timeScale = 0`) is the game's call:
`Performance.setSampling(false, "pause_menu")`.

The summary (`Performance.getSummary{histogram = true}`, `onSample`'s argument): `seconds`, `frames`,
`fps {avg, p50, p10}` (p10 is the rate 90 % of frames reach: 1000 / `frameMs.p90`), `frameMs {p50,
p90, p99, max}`, `cpuMs {avg, p90}`, `mainThreadCpuMs`, `gpuMs {avg, frames}` (only while something
times the GPU: the sampler never starts the timer), `hitches` (frames of 250 ms to 1 s), `excluded`,
`thermal` (seconds per thermal state), `tier`, `tierChanges`, `gpu`, `driver`, `quirks`, `backend`,
`platform`, `version`, `buildId`. Frame times go into 201 fixed bins (0.5 ms below 50 ms, centred on
multiples of 0.5 ms; 2 ms to 250 ms; one above), so a percentile below 50 ms is within 0.25 ms.

**Main-thread CPU** is what the frame thread computed, from its thread clock read once a second:
`cpuMs` counts the frame's waits on the driver, locks and I/O, `mainThreadCpuMs` does not. A
`mainThreadCpuMs` far below `cpuMs` means the frame waits more than it computes.

| Platform | Thread clock |
|---|---|
| Linux, Android, macOS, iOS | `CLOCK_THREAD_CPUTIME_ID`, exact over committed seconds |
| Windows on x64 | `QueryThreadCycleTime` over the time-stamp counter's rate (measured over 2 ms at the first read), exact over committed seconds |
| Windows without an invariant time-stamp counter, Windows on ARM | `GetThreadTimes` (user + kernel), advanced at the scheduler tick (about 15.6 ms) |
| the web | none: `mainThreadCpuMs` is nil, `mainThreadCpu = "unavailable"` |

"Main thread" is the frame thread (the one that runs `Engine::runFrame`), which on Android and iOS is
not the platform's UI thread.

**On a device without code:** every player takes `--perf-summary=<path>`: sampling starts at the
frame that logs `Engine ready:` (unless the game called `Performance.setSampling`), and the summary is
written as JSON (snake_case keys) at quit and at each window end. The web prints it instead
(`?perf-summary=1`): `JASPERENGINE PERF: <json>` on the console.

In the editor the sampler works in Play (it resets at Play start; `onSample` is cleared at Stop); the
Game view's Stats show **Main Thread CPU** (the last full second) and, while the sampler runs,
**Sampling** (`63 s · p50 58 fps · p10 41 fps`); the Profiler's Monitors have `Main thread CPU ms`;
`get_frame_times` adds `main_thread_cpu_ms` and the sampler's `performance`; the benchmark's
`result.json` adds `mainThreadCpuMs {mean}` and `device {gpu, driver, tier, quirks}`.

## Measuring GPU passes from the command line

The per-pass GPU times of a scene, for budgets:

```sh
jasperengine-editor benchmark --project <dir> --scene <scene> --warmup 120 --frames 300 \
    --gpu-passes --out result.json [--profile-capture result.jetrace.json]
```

`result.json` gets `cpuMs {median, p95, mean}` and `gpu {available, reason, backend, device,
semantics, frameIsSum, frames, frameMs {median, p95, mean}, passes [{label, perFrame, medianMs,
p95Ms, meanMs}]}`: each pass label's time summed per frame (a label used by several passes, the
four cascades of a shadow map, counts them together; `perFrame` says how many). Run it on an idle
machine and compare medians.

Every run also writes `renderCpuMs {median, p95, mean}` (the scenes' draw and the commit: the
render submission) and `render {mainDrawCalls, shadowDrawCalls, depthDrawCalls, otherDrawCalls,
mainTriangles, shadowTriangles, instancedDraws, batchedInstances, visible, culled, uniformBytes,
uniformBytesKept, bufferUploadBytes, pipelinesApplied, bindingsApplied, aliveBuffers, aliveImages,
alivePipelines}`, the game frame's counters averaged over the measured frames (with `--play`, the
frame the Game view shows). `drawBatch {offered, instancedDraws, batchedInstances, splitPipeline, splitElements, splitBindings,
splitUniforms}` is GPU Instancing in the last measured frame: the draws that could batch, and why one
did not join the batch before it. `--gpu-instancing on|off` overrides the project's GPU Instancing for
the run. The mesh benchmark gate (spec S55) runs both:

```sh
python3 tools/fixtures/mesh-bench/generate.py /tmp/mesh-bench
python3 tools/perf/mesh_bench.py --editor <jasperengine-editor> --project /tmp/mesh-bench --json mesh-bench.json --check
```

In a Development player, `--profile-capture <file>` with an input script starts with the script's first frame,
so two runs of one recording capture the same frames; the capture's `Render scale` monitor is there while
Dynamic Resolution runs. On Android, a Development Build takes `--profile`, `--profile-capture` and `--log-level`
from its launch options too (`run_build` `args`); write the capture under `/data/data/<package>/files/`.

## Replaying a recording as a benchmark

`benchmark --input <file.input.json>` (implies `--play`) replays a recording unpaced at its fixed
delta after `--warmup` frames held at its frame 0, and times every replayed frame: `result.json`
adds `input`, `frameMs`, `segments` (split at the recording's checkpoints and markers) and
`worstFrames` by recording frame. `--compare <earlier result.json>` adds `compare` (each number's
delta and percent) and prints it to stderr. On a device, `--input-script <file> --quit-after-input
--perf-summary=<path>` gives the sampler's percentiles of the same recording, paced by the display.
Details, and fixed budgets in test cases: [docs/input-recording.md](input-recording.md#replay-benchmarks).

## GPU timing per backend

| Backend | Queries | Semantics |
|---|---|---|
| OpenGL 3.3 core | `GL_TIME_ELAPSED` per pass | `elapsed`: the frame is the sum of its passes |
| OpenGL ES 3 (Android) | `EXT_disjoint_timer_query` | `elapsed`; a disjoint event drops the frame |
| WebGL2 | `EXT_disjoint_timer_query_webgl2` (Chrome; Firefox and Safari: unavailable) | `elapsed` |
| Direct3D 11 | a `TIMESTAMP_DISJOINT` per commit, two `TIMESTAMP`s per pass | `pipeline_point` |
| Vulkan | timestamp pools, `vkCmdWriteTimestamp2`, host reset (`hostQueryReset`) | `pipeline_point` |
| Metal | stage-boundary counter samples per render encoder (Apple GPUs) | `encoder_span`: overlapping, never sum |

Results are never waited for: a frame's times arrive two to four frames later, or the frame is
dropped with a counted reason. With nothing timing (the Profiler not recording, no agent asking,
no dynamic resolution running) no query is issued. Running dynamic resolution (S13) keeps the
timer on in every build and steers by the game frame's GPU time (its GPU law); where the timer is
unavailable it uses its frame law. `JASPERENGINE_GPU_TIMER=off` forces "unavailable: disabled".

## The capture format

`.jetrace.json` is Chrome Trace Event JSON: `traceEvents` (`X` per scope with `args.frame` and
`args.depth`, `C` per monitor, `M` thread names, the GPU passes as a `GPU` lane) and a `jasper`
object `{version: 1, backend, device, clock, semantics, threads, frames, passes, vram}`. Perfetto
and chrome://tracing open it unchanged. A newer `jasper.version` is refused; unknown fields are
ignored.
