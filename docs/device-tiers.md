# Device tiers, thermal and memory response, upload pacing

A game runs on everything from a five-year-old phone to a desktop GPU. JasperEngine identifies the
GPU at startup, gives the device a **Device Tier** (Low, Medium, High or Ultra) and applies that
tier's overrides of the project's quality settings. By default no tier overrides anything: what weak
devices give up is the project's choice (one button writes the usual cuts:
[Recommended](#the-recommended-preset)). While the game runs it reports the platform's thermal state,
reacts to memory warnings, and it spreads texture and buffer uploads from loading threads over several
frames. Spec: `docs/specs/S56-device-tiers.md`. Agent guide: `jasper://docs/device`.

## How a device gets its tier

At startup (`Engine::systemViewLoaded`) the engine reads:

- the renderer name: `GL_RENDERER`, the Vulkan device name, the DXGI adapter description,
  `MTLDevice.name`, or WebGL's unmasked renderer (`WEBGL_debug_renderer_info`) on the web;
- the backend, the platform, the physical memory and the CPU core count.

It matches the name against the GPU database, `engine/core/device/gpu_tiers.json`. The rules are
tried in this order:

1. **device**: the PCI ids, where the name carries them (ANGLE's WebGL strings on Windows:
   `ANGLE (NVIDIA, NVIDIA GeForce RTX 3060 (0x00002487) ...)`);
2. **name**: the longest database name the renderer contains between word boundaries
   (`Adreno (TM) 650`, `NVIDIA GeForce RTX 3060/PCIe/SSE2` contains `NVIDIA GeForce RTX 3060`);
3. **family**: a pattern of a GPU family (`adreno 6[3-9]\d`, `mali g7[1-9]\d`, `apple m\d`);
   software rasterizers (SwiftShader, llvmpipe, lavapipe, Microsoft Basic Render) are Low;
4. **vendor**: the vendor's default on desktops and Apple (not on the web, where Safari's
   masked "Apple GPU" says nothing about the device);
5. **heuristic**, for a GPU the database does not know: Android and iOS under 3 GB of memory are
   Low, under 6 GB Medium, otherwise High; desktops are High (Medium with 2 cores or fewer); the web
   is Medium, or Low under 4 GB of `navigator.deviceMemory`.

Detection never fails. The log says what it decided and why:

```
Device tier: Adreno (TM) 650, rule name (adreno 650), tier Medium (OpenGL ES 3 / WebGL2)
```

Names are compared normalized: lower case, `(TM)` and `(R)` dropped, every character other than a
letter or digit a space.

### The database

`tools/device/convert_forge_gpu_data.py` writes `gpu_tiers.json` from The Forge's `gpu.data`
tables (Apache-2.0: `Common_3/OS/Android/android_gpu.data`, `OS/Darwin/apple_gpu.data`,
`OS/Windows/pc_gpu.data`, `OS/Linux/steamdeck_gpu.data`) and our own rules:

- The Forge's presets are calibrated for its visibility-buffer renderer, so they are an order,
  not our tiers. The script re-maps them per platform (`REMAP`): on Android, for example, `verylow`
  becomes Low, `low` Medium and `medium` High.
- `OVERRIDES` moves single GPUs our forward renderer rates differently (the Adreno 630 to 644, the
  Apple A14 and A15, the M1 family), each with its reason in the row's `from` field.
- `FAMILIES` and `VENDOR_DEFAULTS` cover GPUs newer than the table.

```
python3 -I tools/device/convert_forge_gpu_data.py --forge /path/to/The-Forge   # convert
python3 -I tools/device/convert_forge_gpu_data.py --embed                      # after a hand edit
python3 -I tools/device/convert_forge_gpu_data.py --check                      # CI: is the embed current
```

The engine embeds the JSON (`engine/core/device/GpuTiersData.cpp`, written by `--embed`), and
parses it once at startup. The script checks its acceptance table (Adreno 530/650/740, Mali-G52/G78,
PowerVR, Apple A12/A15/M1, Intel UHD, RTX 3060, SwiftShader) before it writes anything.

## Project Settings > Quality > Device Detection

Which device gets which tier is the project's to change. It alone changes no picture: a tier lowers
only what the project's Device Tiers table says.

**Rules** is an ordered list, empty by default. The first rule that holds for a device picks its tier,
before the database above. Every condition a rule gives has to hold:

- **Platform**: Android, Apple (iOS and macOS), PC (Windows and Linux) or Web. A platform alone is a
  rule: Web, Medium.
- **GPU**: names or patterns separated by commas, as whole words of the GPU's name: `mali g57`,
  `adreno 6[0-3]\d` (`\d` a digit, `[0-3]` one of a range, `.` any character). Upper case, `(TM)` and
  dashes do not matter.
- **Vendor**, as the database names it (`qualcomm`, `arm`, `apple`...).
- **Memory (MB)** and **CPU Cores**, from and to, both included. Memory is what the device reports to
  the game, less than its box says: a phone sold with 4 GB reports about 3600 MB. Firefox and Safari
  report none; a range holds for no device that does not say.

A rule that is wrong (an unfinished pattern, a range the wrong way round) shows why in red, and one
that never holds because an earlier rule takes its devices says so. In a game a wrong rule is skipped
with one error in the log, and the others apply. **Test** shows the tier a device would get, by name,
memory and cores, and which rule picks it.

The editor's previews follow the rules too: the Game view's simulated phone with its tier on Auto, and the
tier Shader Cost measures at. They know a phone by its GPU alone. A rule with a memory or core range holds
for none of them, and where it could give the phone another tier they say so beside it; **Test** takes
the numbers.

**Unknown Phone**, **Unknown Web GPU** and **Unknown PC** are the thresholds of a GPU neither a rule
nor the database knows. Their defaults: on phones Low under 3072 MB, Medium under 6144 MB and when no
memory is reported, else High; in a browser Low under 4096 MB, else Medium; on computers Medium up to
2 cores, else High.

Forced Tier, `Device.setTier` and `--device-tier` win over the rules. The GPU quirks read the real GPU,
whatever a rule says. The log and `Device.tierReason` name the rule: `Adreno (TM) 650, project rule 2
(adreno 6[4-5]\d), tier Low`. Agents: `quality.device_detection.rules` (the whole list) and
`quality.device_detection.thresholds.*`, and `get_device_info {test: {gpu, platform, memory_mb, cores}}`.

## Project Settings > Quality > Device Tiers

One table per platform family (Desktop, Mobile, Web): a row per setting, a column per tier. An
empty cell (`-`) inherits the project's (or the scene's) value. Click it to override; right-click
an overridden cell to inherit again. Every edit is one undo step (Edit > Undo with the Project
Settings window focused, MCP `undo` scope `project`).

**A tier never raises quality.** The cells cap the value the project or the scene sets:

| Row | Cell | Applied as |
|---|---|---|
| Render Scale | 0.1..1 | at most (also the dynamic resolution's maximum) |
| MSAA | Off, 2x, 4x | at most |
| Shadow Quality | Low..Ultra | the shadow tier at most |
| Shadow Distance | metres | at most |
| LOD Bias | factor | multiplies the project's LOD Bias, which multiplies each mesh's |
| Shadow LOD Bias | factor | multiplies the project's Shadow LOD Bias |
| Lit Quality | Standard, High | at most |
| Texture Quality | mips dropped 0..3 | at least |
| Bloom, SSAO, Volumetrics | Off | turns the effect off |
| CORTAO Quality | Low, Medium, High | caps [CORTAO](rendering/lighting.md#screen-space-ambient-occlusion) at 8, 12 or 16 samples. Classic keeps its own sampling. |
| Target Frame Rate | fps | at most (the platform's default rate counts as above it) |
| Max Pixel Lights | lights | at most |
| Particle Budget | particles | at most |
| Cavity Samples | 4, 8, 16 | Cavity's World samples at most (Screen lines unchanged; never turns Cavity off) |
| Simulation Distance | factor 0.25..1 | multiplies every Simulation Culling distance (not thermal-adjusted); the component's Inspector shows the result per tier |
| Spring Bones | Off | Spring Bones hold: hair, tails and cloth chains show the animation alone |
| Max Decals | decals 1..4096 | runtime decals alive in a scene at most (caps Project Settings > Graphics > Decals > Max Decals) |

Every cell is empty by default, on every platform, and an empty table draws the same on every tier: no
feature reads the tier by itself.

Four rows are no caps. They say what an **automatic** setting picks on that tier, instead of the
platform's default; a value the scene or the project chose itself always wins:

| Row | Cell | Decides | Empty |
|---|---|---|---|
| Lighting Quality | Low, Medium, High | what Light Mode Automatic draws (Low per object, Medium and High in screen tiles, High in finer ones) and the filter of baked shadows (one sample on Low) | the Platform Default: with Per Platform High on desktop, Medium on the web, Low on Android and iOS; with Equal Medium |
| Contact Shadows | Off, Half, Full | the resolution of the lights' [contact shadows](rendering/lighting.md#contact-shadows) | the same: Full, Half, Off; with Equal Half |
| Visual Effects | Baked, Live | effects whose Render Mode is Auto; Baked needs a current bake | Live |
| Title Art Quality | Low, Medium, High | titles whose Quality is Auto | the project's Realtime 3D Quality of the platform |

### Fixed Resolution

**Project Settings > Quality > Fixed Resolution** draws every scene at the same resolution on every
device; off by default:

- **Height**: this many pixels high, as wide as the screen's shape asks for (720 on a 2400 x 1080
  screen: 1600 x 720).
- **Width x Height**: this exact size.

The picture is stretched to the screen (**Fixed Resolution Filter**: Linear, or Nearest for crisp
pixels), and the main camera's UI is drawn at that size too; scene layers stay at the screen's own
resolution on top. It wins over every Render Scale: neither a tier, nor heat, nor dynamic resolution
changes it. A size over 8192, or over the largest texture the device takes, is drawn smaller in the same
shape. A scene decides for itself in the Inspector's **Fixed Resolution > Resolution**: Project
Default, Off (the screen's own resolution), or Custom. A script changes it for the rest of the run,
for a graphics menu: `Device.setFixedResolution(0, 720)`, `Device.setFixedResolution(0, 0)` for the
screen's own, `Device.resetFixedResolution()` for the project's. It applies in Play and in builds, not
in the Scene view. Agents: `quality.fixed_resolution.height`, `.width` and `.filter`.

### The Recommended preset

**Preset > Recommended**, above the table, writes the usual cuts for weak devices as the project's own,
in one undo step. It fills the empty cells of every platform family, turns **Thermal Response** on for
Mobile and sets **Lower Textures on Low Memory** to Half Size; a cell the project already set stays.
**Off** empties every cell and turns the thermal responses and the texture drop off. Agents: `quality.device_preset` `recommended` or `off` (it reads `custom` for a table of
the project's own).

| Tier | Recommended overrides |
|---|---|
| Low | Render Scale 0.5, Shadow Quality Low, LOD Bias 0.5, no Volumetrics, no SSAO, CORTAO Quality Low, Cavity Samples 4, Simulation Distance 0.6, Max Decals 64; Lighting Quality Low, Contact Shadows Off, Visual Effects Baked, Title Art Quality Low |
| Medium | Render Scale 0.85, CORTAO Quality Medium, Cavity Samples 8, Simulation Distance 0.8; Lighting Quality Medium, Contact Shadows Half, Title Art Quality Medium |
| High, Ultra | no cut: Lighting Quality High, Contact Shadows Full, Title Art Quality High |

**SSAO Off** disables both methods. To allow screen AO on Low, right-click Low's **SSAO**
cell to inherit the scene setting. Leave **CORTAO Quality** at Low for an 8-sample cap.
The tier leaves baked AO visible even with SSAO off.

The table, the LOD biases, the thermal response and the upload budget are saved in `project.yaml`'s
`device` block, only where they differ from the defaults.

### Projects saved before the cuts were off by default

Until project format 3 the Recommended values were the defaults, Thermal Response was on for Mobile and
a memory warning dropped a mip. A project was saved without the cells it left at those defaults, a value
typed equal to one included, so **an existing game loses these cuts when it is built with this engine**:
more GPU and CPU work on Low and Medium devices, no frame cap on hot phones, and more texture memory
after a warning. The editor says so under the menu bar until somebody answers: **Use Recommended** brings
back what the project had, in one undo step, for everyone who works on it; **Dismiss** hides the notice
for you alone. Saving the project answers nothing: the open notice stays in `project.yaml` (`notices`),
with what the project had. A command-line build prints it and goes on. What the project did write keeps
its meaning: its own values, a cell it emptied, a Thermal Response it turned off. A game already exported
does not change.

Until project format 4 the lighting, contact shadows, Visual Effects and Title Art followed the detected
tier by themselves. A project of an older format gets a cell wherever that drew better than the platform's
default (Medium, High and Ultra on Mobile, High and Ultra on the web), so strong phones keep their picture; weak
devices now draw the platform's default, never less than before. Empty those cells to draw the same on
every device.

The row above the table shows the tier this machine detects (its reason in the tooltip).

Next to the table:

- **LOD Bias** and **Shadow LOD Bias** (`quality.lod_bias`, `quality.shadow_lod_bias`, default 1):
  the project-wide LOD multipliers, Unity's `QualitySettings.lodBias`.
- **Thermal Response** per platform family (`quality.thermal_response.<family>`): off by default.
- **Forced Tier** per platform family (`quality.forced_tier.<family>`: `detect`, `low`, `medium`,
  `high` or `ultra`; default `detect`): a game that ships one tier makes every player of that
  family use it from `Device::configure` on, before any system starts, whatever its GPU. Detection
  still runs and is logged; `--device-tier` and `Device.setTier` still pick another.

## The tier at runtime

- A player applies the tier it detects, or the project's Forced Tier. The generated `main.cpp` calls `Device::configure` with the
  project's settings; the prebuilt player reads them from `game.json`'s `device` object.
- `--device-tier=low` (or `--device-tier low`; `?device-tier=low` on the web) picks a tier instead.
- Lua `Device.setTier(DeviceTier.Low)` picks one for the rest of the run (a graphics menu);
  `Device.resetTier()` goes back to the detected one.
- **The editor applies no tier by itself**, so its views and tests never depend on the machine's
  GPU. Its Game view simulates one in Play (below); `Device.setTier` works in Play too.

## Game view: Device simulation

The Game view toolbar's **Device** menu: Auto, Low, Medium, High or Ultra, a platform (Windows,
macOS, Linux, Android, iOS or Web; Auto is the simulated phone's, else this computer's) and a thermal
state (This Machine, Nominal, Fair, Serious, Critical). In Play the chosen tier's overrides apply, from
the table of the platform's family. Auto is what an exported game does there: the project's Forced Tier of
that family, else the tier the simulated phone detects from its GPU (the project's Device Detection rules, then the database), else none. With no tier too, Play takes the quality the project gives that
platform: shadow tier, Light Mode's Automatic, Atmosphere Quality, Foliage Quality and Distance,
Terrain Quality, Mobile PBR Tier, HTML UI MSAA's Auto and Realtime 3D Quality (`Device::getQualityPlatform`;
a game always reads its own platform). It is the platform's quality, not its GPU or speed. A simulated phone whose platform is
Web also gets the web game's resolution: its screen's pixels up to Project Settings > Player > Web > Max Pixel
Ratio, which is what a tier's Render Scale then multiplies. The Stats
overlay shows the tier in effect, the platform and the thermal state. Play's end
ends the simulation; the toolbar keeps its choice for the next Play.

Beside the menu, a label says what that changes: `Full quality` with nothing simulated, or for example
`As Android: 14 differences`. It opens **Window > General > Device Preview**.

## Device Preview: the differences between platforms

The window lists what the game does differently on the device the Game view simulates than on this
computer: what a player notices, both values, whether Play shows it, and a button that opens the project
setting behind it (a lock where no setting changes it). Its Platform and Tier menus are the Game view's.

- **Can Be Missing** comes first: content that is refused, or not all there (a Voxel Volume over its
  memory, particles over the budget, foliage).
- **Changes the Game**: what the player stands on, hits or walks through.
- **Look**, **Memory** and **Speed** follow.
- **Show All** lists what is the same too.

A setting left at its default means a value per platform (shadows, foliage, fog, budgets): the row shows
the one of the platform. The values come from the functions the engine itself asks, so the list and the
game agree. It cannot show the device's speed, driver differences, or features its GPU lacks: test those
on the device.

Nor does it show one difference of macOS: a game exported with **Graphics API** OpenGL has more saturated
colours on a wide-gamut screen, because macOS's OpenGL layer cannot be told that the colours are sRGB. Metal,
the default, shows them right.

The same rows are in the Build window (**Different on Android**), the Build Report's **Device** tab and
`get_device_info`. The Build Report adds each scene's memory against the platform's limits:
a build notes a scene from 80% of one, and warns of a scene over it ([shipping](shipping.md)).

A new per-platform default in the engine needs a row in `editor/device/DeviceDifferences.cpp`; a unit test
fails for a project setting with a value per platform and no row.

**Equalize**, in the toolbar, sets Platform Defaults to Equal (below). The equals button of a row gives the
device this computer's value of that one setting. Each is one undo step. Memory and speed rows have none:
a phone cannot take them from a computer.

## Platform Defaults

**Project Settings > Quality > Platform Defaults** (`quality.platform_defaults`) is what a quality setting
nobody set is worth:

- **Equal**: one value on every platform, chosen with phones in mind. Every new project and template has it.
- **Per Platform**: phones and the web get less than computers. Every project from before the setting has
  it: `project.yaml` without the `platformDefaults` key means Per Platform, and a save never adds the key.

A value the project sets itself wins in both. Changing the choice is one undo step and moves only the
values that were still the default.

| What | Per Platform: desktop / Android / iOS / web | Equal |
|---|---|---|
| Shadow Tier | High / Low / Low / Medium | Medium |
| Atmosphere Quality | High / Low / Low / Low | Low |
| Foliage Quality | High on all, no caps | Medium |
| Terrain Quality | High on all | Medium |
| Lights and contact shadows | High / Low / Low / Medium | Medium |
| Mobile PBR Tier | Full / Reduced / Reduced / Reduced | Full |
| HTML UI MSAA, Auto | 4 / 1 / 1 / 1 | 1 |
| Realtime 3D Quality | High / Low / Medium / Low | Medium |
| Title Art Effects Quality | Full / Mobile / Mobile / Mobile | Mobile |
| Particle World Budget, 0 | 262,144 / 65,536 / 65,536 / 131,072 | 65,536 |
| Water wake map, Auto | 256 / 128 / 128 / 128 | 128 |
| Voxel Volume quality, Automatic | High / Low / High / Low | Medium |
| Terrain World detail distance | 1 / 0.5 / 1 / 0.5 | 0.5, 6 near tiles |
| Terrain World collision | 128 / 96 / 128 / 64 m | 128 m |
| Carve Tiles Per Tick, Auto | 4 / 2 / 2 / 2 | 2 |

(The editor of an earlier version wrote High, Low, Low foliage and High to Low terrain tiers into each new
project. Equalize moves those too, and empties the Lighting Quality, Contact Shadows and Title Art Quality
cells an upgrade wrote, unless you changed them.)

Equal asks more of a phone than Per Platform did: three shadow cascades instead of two, the general
shadow variants instead of the Low tier's own ([shadows](rendering/shadows.md)), the variants of Lit
with every material effect, 75% of the terrain details. No phone was measured for the table, so try the
game on the weakest device it has to run on. To give weak devices less, use a Device Tier: it lowers what
one kind of device draws, on every platform alike.

**Memory is not in the table.** The limits for textures, voxels and resident ground stay per platform, because
a phone does not have the memory. Device Preview lists them, and the export says which scene goes over.

The table is `equaldefaults` in `engine/core/device/EqualDefaults.h`.

## The order a value is decided in

1. The scene's or component's own value, else the project's value for the platform, else its Platform Default.
2. The active Device Tier's cell caps it: the lower of the two (a bias multiplies, Off turns it off).
3. The Thermal Response lowers it further while the device is hot.
4. A memory warning lowers Texture Quality further, for the rest of the run.

So a tier never raises a value you set, and Equal does not undo a tier you filled in. The four automatic rows
(Lighting Quality, Contact Shadows, Visual Effects, Title Art Quality) take the place of the Platform Default in
step 1, so their cell can be the higher one.

## Thermal response

The thermal state comes from the platform:

| Platform | Source |
|---|---|
| Android | `PowerManager.addThermalStatusListener` (API 29+), polled every 2 s with `getThermalHeadroom(10)` from API 30 (a forecast at or above 1 counts as Serious, 0.85 as Fair) |
| iOS, macOS | `NSProcessInfo.thermalState` and its change notification |
| Windows, Linux, web | none: always Nominal |

Android's statuses map to Nominal (none), Fair (light), Serious (moderate) and Critical (severe and
above).

The state is always known to the game (`Device.thermalState`); by default nothing acts on it. With the
family's Thermal Response on:

| Row | Serious | Critical | |
|---|---|---|---|
| Render Scale % | 80 | 80 | per cent of the render scale (dynamic resolution's maximum); 0 leaves it |
| Max Frame Rate | 30 | 30 | frames per second at most, with vsync too; 0 caps nothing |
| Lower Tier Effects | off | on | the shadow and post-processing cells of the tier below (Shadow Quality, Shadow Distance, Shadow LOD Bias, Bloom, SSAO, CORTAO Quality, Volumetrics); on the project's values (no tier), High's |

These are the defaults; every value is the project's (`quality.thermal_serious.render_scale`,
`.max_frame_rate`, `.lower_tier`, and `quality.thermal_critical.*`), one set for all platforms.

A render scale went no lower than 0.5 before, and now goes to 0.1. A scene from before that says less
(only a hand edit could) keeps the 0.5 it drew at, as does a tier's cell in project.yaml. A script
that asked for less than 0.5 got 0.5 before, and now gets what it asks for. In the same way a scene's Fixed
Resolution with a width of 0 was off before: an old scene stays off, and a script that sets that width now
gets the view's aspect (a height of 0 is off).

**Lowest Render Scale %** (`quality.thermal_min_render_scale`, 50): heat lowers no render scale under it, and
one a scene or a tier already has lower stays as it is.

**Recovery Time** (`quality.recovery_seconds`, 30 s): a state steps down one level after that long spent
below it; heating up again restarts the wait. Stepping up is immediate.

The response changes only what is safe to change at runtime (scale, frame cap, shadow and post
quality), never content. Every change is logged. Lua sees the platform's state as
`Device.thermalState` and gets `Device.onThermalStateChanged(state)`.

## Memory pressure

A low-memory warning comes from Android's `onTrimMemory` (RUNNING_LOW and above, every level of a
backgrounded app but UI_HIDDEN), iOS's `didReceiveMemoryWarning`, or on the web from a heap
heuristic: the wasm heap above 90% of its budget (and again for each further 10%), or Chromium's
`performance.memory` above 90% of its limit. A phone's browser reloads a page that uses too much and
tells it nothing first, so the budget is Project Settings > Web > Memory Budget (`web.memory_budget_mb`;
Automatic: 768 MB on phones and tablets, an estimate, elsewhere all a page may have). At the next
frame the engine:

- clears the pools' unused entries: the model and texture CPU copies that can be loaded again,
  unused shaders, sounds and fonts (`Engine::clearUnusedPools`),
- fires `Device.onLowMemory` (and `Engine.onLowMemory`, as before).

Textures do not change by default. **Lower Textures on Low Memory** (Project Settings > Quality,
`quality.low_memory_mips`: Off, Half Size or Quarter Size) lets each warning keep one more mip off
streamed textures, up to that size: they look softer, their memory falls to a quarter, and the system is
less likely to close the game. One mip comes back after each Recovery Time without another warning; if a
warning comes after one did, the game needs that memory, and the mip stays away for the rest of the run. In
Play, the Game view's Tier menu has **Send Low Memory Warning**.

## Upload pacing

Textures and buffers that loading threads create or update go through the render command queue.
**Project Settings > Graphics > Upload Budget** (`graphics.upload_budget_mb.<family>`, default 32
MB on desktops, 8 on mobile, 6 on the web) is how much of their data a frame uploads:

- the rest waits for the next frames, in order;
- a single item larger than the budget goes alone in its frame;
- what refers to a waiting resource (its views, updates, destroy) waits with it; the commands that
  mark an object loaded never overtake it, so nothing draws with a resource that does not exist yet;
- a second update of the same resource in one frame waits for the next (sokol's rule);
- the cleanups that free a load's pixels run after the upload that reads them.

Objects loaded on the main thread (Async Loading off, as in projects from before it was on by default) share the frame's
bytes, the queue's uploads counted first: the textures and buffers of the meshes, the textures of
the UI elements, points and sky, and the images of HTML UI documents. Past them an object's load
waits for the next frame, as for a texture still loading, and the files of the textures that wait
are not read or decoded either, so a scene's first frame does not make everything at once (an Image
whose Rect Transform has no size still decodes at once: its layout takes the texture's). The main
thread's first upload of a frame goes whatever its size and whatever the queue uploaded: an object
spawned while something else streams for seconds still loads, one upload a frame. What another object
already has on the GPU (a second copy of a model) needs no upload and does not wait.

A frame's uploads also stop once they took 50 ms, for a device whose driver or decodes are too slow
for the bytes. There is no time limit with a fixed frame delta (`Engine.fixedDeltatime`), whose
frames do not depend on the clock.

The UI a scene starts with may take more: until it is there nothing useful is on screen, and in the
bytes of a frame of play a menu of large images comes many frames later. The images of its visible UI
components (Async Loading off) and HTML UI documents load for up to 250 ms a frame, whatever their
bytes, until that UI is drawn; a document also gets the images it was drawn without, because they were
still being decoded, that way. Nothing else gets more: the rest of the scene keeps to the
budget, as does all that is shown later, and a pause ends it. Each scene has it for its own UI alone.
The longest upload of a frame does not count against the 250 ms: some drivers wait in it for what the
GPU still draws, and the frame has that wait whether it uploads more or not.

A frame can exceed the budget, in bytes and in time, by one upload: the main thread's first of a
frame always goes, also after the queue used the frame's budget, and an upload or a decode that
started is not cut short. A single 4096 x 4096 texture (64 MB uncompressed, more with its mips) is
such a frame whatever the budget: compress it, or stream it.

A UI appears whole: its images spread over frames, nothing of it is drawn before the ones it started
with are uploaded. The UI components and the HTML UI documents a scene starts with wait for each
other. What is shown or created later waits for its own images only: those of its root, the top object of the
UI's hierarchy (an ordinary GameObject above it is not part of it), or the UI Document's. Only the drawing waits: layout, input, events and scripts go on, and a UI whose images
fit in one frame's budget is drawn in its first frame. Nothing waits for an image that is missing or
broken, is not visible, was changed or removed, or is still decoding on a loading thread. A paused app loads
nothing, so its UI components are drawn with the images they have, and the rest come after the resume;
the scene behind the UI, Text Meshes and documents in the world or in a texture
do not wait for it either. What was drawn once stays: an image a script sets later comes when it is
uploaded.

An object on screen that loads again (a setting that changes its shaders) does so whole in one
frame, whatever the budget, so it does not disappear.

A monotonic readiness token (`SystemRender::getUploadToken`, `isUploadTokenComplete`) says when
everything queued so far has run. `Engine::areScenesLoaded` and the editor's screenshots wait for
the queue to be empty. An empty queue costs nothing.

What an explicit call creates (`mesh:load()`), render targets, and the textures a draw makes for
itself (particles, terrain detail arrays, baked lighting) are not paced: they are created in the
call that needs them. sokol-gfx creates an image from all its mips at once and updates every
mip together, so a large texture is not split per mip; progressive cooked textures (S14) already
arrive small first.

## Lua

```lua
-- a graphics menu
local function onQualityPicked(choice)
    if choice == "auto" then
        Device.resetTier()
    else
        Device.setTier(choice == "low" and DeviceTier.Low or DeviceTier.High)
    end
    Log.print("Device tier: " .. tostring(Device.tier) .. " (" .. Device.tierReason .. ")")
end

Device.onThermalStateChanged = function(state)
    if state >= ThermalState.Serious then
        Log.print("the device is hot: " .. Device.gpuName)
    end
end

Device.onLowMemory = function()
    -- drop what the game caches itself
end
```

| Name | Kind | Notes |
|---|---|---|
| `Device.tier` | ro `DeviceTier` | the tier in effect: set, simulated or detected |
| `Device.gpuName` | ro | the renderer name detection read |
| `Device.tierReason` | ro | why: `"Adreno (TM) 650, rule name (adreno 650), tier Medium"` |
| `Device.tierApplied` | ro | whether a tier's overrides apply (false in the editor until simulated or set) |
| `Device.tierForced` | ro | whether the tier is the project's Forced Tier, not the detected one |
| `Device.thermalState` | ro `ThermalState` | the platform's state |
| `Device.setTier(tier)`, `Device.resetTier()` | fn | a tier for the rest of the run, and back |
| `Device.setFixedResolution(width, height)`, `Device.resetFixedResolution()` | fn | a graphics menu's resolution for the rest of the run (width 0: the view's aspect; height 0: the view's own resolution), and back to the project's; a scene's own Fixed Resolution stays |
| `Device.onThermalStateChanged` | event | `function(state)` |
| `Device.onLowMemory` | event | after the caches were cleared |
| `Device.gpuQuirks` | ro `string[]` | the names of the GPU quirks in effect ("GPU quirks" below) |
| `Device.gpuDriver` | ro | the driver's version as the quirk rules read it (`""` on WebGL) |

Read what describes the GPU (`tier`, `gpuName`, `tierReason`, `tierApplied`, `gpuQuirks`, `gpuDriver`) in a
script's `start` or later. The first scene's `init` and `onEnable` run before the game's view exists: the GPU is
not known yet, so they get defaults (`DeviceTier.High`, empty texts) and one warning in the log. A tier that is
set or forced is known from the start. A C++ game asks after `Engine::isViewLoaded()` is true; `Device`,
`Engine::isTextureFormatSupported` and `SystemRender` do not know the device before.

Enums: `DeviceTier.Low`, `Medium`, `High`, `Ultra`; `ThermalState.Nominal`, `Fair`, `Serious`,
`Critical`.

## MCP

The `device` group (`tool_groups enable: ["device"]`; callable either way):

- `get_device_info`: the GPU, its driver and GPU quirks (`quirks: [{name, reason, source}]`,
  `quirks_forced_off`), the detected tier and its reason, the tier in effect and where it comes
  from, the thermal and memory state, the overrides in effect, the upload queue.
- `set_device_simulation`: `tier`, `platform`, `thermal_state` of the Game view's simulation.

The table goes through `get_project_settings` / `set_project_settings`: one key per family and tier
(`quality.device_tiers.mobile.low`), whose value is an object of cells merged in (`null` inherits).
For screen AO, `ssao:false` turns both methods off. `ssao_quality` accepts `low`, `medium`
or `high` for the CORTAO cap (0, 1 or 2 in `get_device_info` under `applied_overrides`).

## GPU quirks

A GPU quirk is a named driver workaround: it changes **how** a frame is made, never **what** it
shows. Tiers answer "how much quality can this device afford" and may change the image within the
project's settings; quirks answer "how must this driver be fed" and must not change it. They are
separate files, separate code and separate reports.

| Quirk | What it does | Where it applies |
|---|---|---|
| `gl_no_worker_context` | GL: no shared worker context; programs are made on the render thread (parallel or deferred) | a software GL (llvmpipe, softpipe, SwiftShader, Apple's Software Rasterizer) |
| `gl_no_compile_threads` | GL: the driver's compile threads stay off in parallel mode | the same renderers |
| `gl_no_warm_draws` | GL: the worker context never draws a new program before the frame does | every GLES device, until an Adreno/Mali run verifies warm draws |
| `gl_no_program_binary` | GL: programs are always compiled from source, never loaded from the compiled-shader cache | Android Emulator GL Translator on SwiftShader with ANGLE 2.1.17841 (5fa2e61da947), which refuses its own program binaries |

**Levers in C++, rules in data.** `enum class GpuQuirk` (`engine/core/device/GpuQuirks.h`) lists what
a quirk can do; each lever is read in exactly one place (`GpuQuirks::active(GpuQuirk::...)`). The
rules saying where one applies are `engine/core/device/gpu_quirks.json`, embedded by
`python3 -I tools/device/convert_forge_gpu_data.py --embed` (`--check` verifies it):

```json
{"version": 1, "rules": [
  {"quirk": "gl_no_warm_draws", "reason": "what goes wrong without it (20+ characters)",
   "issue": "the spec, deviation or issue with the device run", "check": ["the test proving the same image"],
   "match": {"api": "gles3"}}]}
```

Match keys (every key present must match; a list matches any element): `api` (`glcore`, `gles3`,
`metal`, `d3d11`, `vulkan`), `platform` (`android`, `apple`, `pc`, `web`), `vendor` (a vendor of
`gpu_tiers.json`), `renderer` (family patterns, the tier database's syntax, against the normalized
renderer; on the web the unmasked WebGL renderer), `driver` (a family pattern against the
normalized driver string), `driver_at_least` / `driver_below` (dotted numbers compared
component-wise with the driver's version; a driver string without one never matches a range; on GL
the version after `GL_VERSION`'s API version, so `OpenGL ES 3.2 V@415.0` reads `415.0`),
`os_at_least` / `os_below` (the Android API level on Android, the OS version elsewhere).

The driver string (`SystemRender::getDriverVersion`, Lua `Device.gpuDriver`): GL and GLES
`GL_VERSION`; Vulkan the driver name and info (Vulkan 1.2), else the decoded `driverVersion`; D3D11
the user-mode driver as `a.b.c.d`; Metal the OS version; WebGL `""`.

**Resolved once.** The set is resolved when the render system is set up, after the device exists and
before the shader creation mode is chosen, and logged in one line (`GPU quirks: gl_no_worker_context
(rule: ...), gl_no_warm_draws (forced on)` or `GPU quirks: none`). It does not change for the run.

**Overrides** (the command line wins over the environment; later items win):

| Where | Form |
|---|---|
| a player | `--gpu-quirk=<name>:on\|off` (repeatable, or comma-separated); an unknown name exits 2 naming the known ones |
| the web page | `?gpu-quirk=<name>:off` |
| the editor, tests, players | `JASPERENGINE_GPU_QUIRKS=<name>:on\|off,...` (an unknown name is a warning) |
| the benchmark | `jasperengine-editor benchmark --gpu-quirk <name>:on\|off` |

`JASPER_GL_SOFTWARE_WORKER=1` and `JASPER_GL_WARM_DRAWS=1` remain deprecated aliases of
`gl_no_worker_context:off` and `gl_no_warm_draws:off`.

Reports: `get_device_info` (`driver`, `quirks`, `quirks_forced_off`), the benchmark's `device`, the
Performance summary's `driver` and `quirks` (`docs/profiling.md`), Lua `Device.gpuQuirks`, and Project
Settings > Quality > Device Tiers (`GPU Quirks:` beside this machine's tier, the reason in the tooltip).

**How, never what.** A quirk may change object creation and its thread, contexts, upload method and
timing, synchronization, buffer and texture usage flags, and pass and draw submission order where
the result does not depend on it. It may not change shader arithmetic or precision, formats of
different precision, sampling, blending, culling, LOD, what is drawn or quality settings: drawing
cutout foliage opaque for a tile GPU is a quality setting or a tier cell, not a quirk.

**Adding a rule** (a device to an existing lever): a reproduced issue, its device run in `issue`, and
a `check` naming the test that renders a scene with the lever forced on and compares it with the same
scene without it (`GpuQuirksGpu.CompileThreadsLeverDrawsTheLitCube`,
`test_async_shaders.py::test_forced_gpu_quirks_draw_the_same_image`). `GpuQuirks.EmbeddedTableIsValid`
fails a rule whose check names no test. **Adding a lever** is a code change: a `GpuQuirk` value, its
one consumer and its equivalence test. `tools/check_gpu_vendor_branches.py` fails on a string literal
naming a GPU vendor or renderer in `engine/renders`, `engine/core/render` or `engine/shaderlib`.

## C++

`QualityResolver` (`engine/core/device/QualityResolver.h`) is the one place the resolved values come
from: `renderScale(sceneScale)`, `msaaSamples`, `shadowTier`, `shadowDistance`, `lodBias()`,
`shadowLodBias()`, `litQuality`, `textureQuality`, `bloom`, `ssao`, `ssaoQuality`, `volumetrics`,
`targetFrameRate`, `maxPixelLights`, `particleBudget`, `uploadBudgetBytes()`. Each takes the
project's or the scene's value and returns it unchanged when no tier, thermal step or memory warning
applies. `getRevision()` goes up with every change. `Device` (`engine/core/device/Device.h`) holds
detection, the signals and the simulation.

The platform layers report through `Device::reportThermalState` and `Device::reportLowMemory`, from
any thread. The main thread applies them in `Device::update` at the start of the next frame.
