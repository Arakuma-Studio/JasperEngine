# S102 — Prebuilt engine library for C++-script games

**Status.** Proposal for review. Nothing here is implemented.
**Supersedes.** S33 D6 ("A shared compile tree, not a relocatable package") and S33 Deviations (g). S33 R8-R11
(the shared compile tree) stay as written: they become this spec's fallback.
**Depends on.** S30 (players, runtime archives, the hash table compiled into the editor, `chooseBuildMethod`), S33 R5 (project
settings off the engine library) and R8-R11, S34 (modules, variants, `compiledModules()`), the release workflow
(`.github/workflows/build-release.yml`).
**Reference.** Unity's documented build layout (section 4), as a general approach only. No Unity code or file format is taken.
Nothing here touches the do-not-copy list in `README.md` (vcpkg and package managers stay out: the archive is our own
release asset, in the shape S30's player archives already have).

## 1. Goal

A game with C++ scripts (S30's Compile method) compiles only its own code and links an engine library that CI built and the
release ships. Today its first build compiles the whole engine on the user's machine (687 s on 8 cores, 1,630 units, S33 M11).
That compile happens again for every new kit, every module set and every editor update.
The library links safely because the toolchain is pinned or bounded per platform. Android and the web pin the exact NDK and
emsdk, which the editor installs. Windows and Apple use the vendor's documented binary compatibility from the oldest
toolset we support. Linux uses libstdc++'s backward compatibility, gated by a CI link matrix. When no prebuilt library fits,
the build uses today's shared compile tree (S33 R8), unchanged.

## 2. Scope

**In scope**
- One static engine library archive per platform × backend × variant (S34) × flavour, built by the same CI jobs as the players.
- How the archive is packaged, hashed, downloaded and selected.
- The per-platform toolchain rule that guarantees a match, and the editor's install of the pinned NDK and emsdk.
- The game's CMake configure in "prebuilt engine" mode, a fingerprint that proves headers and flags match, and the fallback.
- CI tests of both paths on every platform.
- The nightly MCP suite's compile tests, which then link the run's own archives.

**Out of scope**
- A shared-library engine (`UnityPlayer.so` style). Our C++ scripts use the engine's C++ API (classes, `std::` types), not a C
  ABI, so a DLL boundary needs the same toolchain match and also loses `--gc-sections`, LTO and the S34 module stripping.
- Linking a game on a machine without a compiler. That is still S30's prebuilt-player path; S34 D1 still holds.
- Raising the toolchain floor of engine contributors (README: GCC 11, Clang 16, Xcode 15, VS 2022).
- C++20 modules (S33 §2).

## 3. Current state (read on `main` ca21606a68)

- **The Compile key.** `Exporter::getSharedBuildCacheDir()` (`editor/Exporter.cpp:1668-1692`) hashes these into
  `<cache>/jasperengine/compile-builds/<16 hex>/`: mode, generator, C/C++ compilers, emsdk path, build type, backend, Development
  flag, extra CMake arguments, C++ standard, 2D/3D physics, navigation, runtime shaders, crash handler, hang watchdog, and the VS
  platform. `prepareCacheTarget()` (`:1778-1830`) takes the tree's lock, or uses the project's own tree when the lock is busy or a
  `ProjectBuild.cmake` exists.
- **Modules are not in the key** (inferred from the code). `compiledModules()` (`:1646`) writes 14 module switches into the
  generated CMakeLists.txt (`:5417`): HTML UI, video, sound layer, voxel, Terrain World and the rest. Most of them change the
  engine library's sources and definitions. Two projects with different module sets therefore share one tree and recompile the
  affected engine units each time they alternate.
- **`SceneMaxValues` capacities no longer exist** (commit 6cf53eff4d, "components hold what they use"). S33's key list still
  names them. `chooseBuildMethod` (`editor/ExporterPrebuilt.cpp:186`) only refuses a player built before that commit.
- **Where Compile runs.** It runs in the editor only for the host desktop and the web (`ExporterPrebuilt.cpp:310-322`). Android
  and iOS with native code export a source project for Android Studio or Xcode. That project's
  `engine/workspaces/androidstudio/app/build.gradle` already pins `ndkVersion` 28.2.13676358 (r28c), as
  `docker/android.Dockerfile` notes.
- **Per-game units inside the engine target.** `core/pool/ShaderPool.cpp` and `core/shader/ShaderVariantCompiler.cpp` include
  the game's generated shader headers (`glsl410.h` and the others, stubs in `engine/shaders/`). S33 R8 already compiles them
  per game.
- **Linux release Compile links with GCC LTO by default** (`JASPERENGINE_RELEASE_LTO`, `engine/CMakeLists.txt:1093-1100`). Its
  comment puts that link at "a quarter of an hour"; S34 M9 measured 4.4 min for the player link on server B. S33 M11's 38 s
  second build was measured before S34 added LTO.
- **The player CI already compiles every combination.** The nightly-20261129 release lists 5 variants × (Windows d3d11/glcore/vulkan,
  Linux glcore/gles3/vulkan, macOS metal/glcore universal, Android gles3 with 4 ABIs, iOS metal, web) release players. The
  full Windows glcore player's engine compile took 10 min on CI (job 141168190779, log timestamps 00:20:05 to 00:30:05).
- **What those objects are, per platform** (from `engine/CMakeLists.txt:975-1160`):

  | Platform | Code generation of the players' engine objects | Usable as shipped? |
  |---|---|---|
  | Windows | `/MT`, `/Gy /Gw`, `/OPT:REF,ICF`, no `/GL`, and `/Z7` debug information in every object | Code yes. Size no: `jasperengine.lib` alone is 2,785,170,248 bytes (full) to 1,793,778,932 (lite2d), measured in the nightly log, against lib.exe's 4 GiB limit (LNK1248; `/Zc:inline`, PRs #196, #205) |
  | Linux | GCC 11 `-flto=auto`: slim GIMPLE objects | No: GCC bytecode links only with the exact GCC version that wrote it (§4) |
  | Android | NDK r28c Clang ThinLTO bitcode | Yes, with the same NDK |
  | macOS, iOS | Apple Clang, no LTO, dSYM split | Yes. iOS already ships a static library: `libJasperEnginePlayer.a` in the iOS player archive, which the user's Xcode links (S30 R14, AC8) |
  | Web | emcc 6.0.10 (`docker/web.Dockerfile`), no LTO | Yes, with the same emsdk |

## 4. Reference

Unity's documented build layout. Every quote is from Unity's own manual.
- **IL2CPP.** "The IL2CPP back end converts all managed assemblies into standard C++ code", and "the C++ compiler compiles the
  generated C++ code and the runtime part of IL2CPP with a native platform compiler"
  ([Introduction to IL2CPP](https://docs.unity.com/en-us/engine/current/manual/programming-environment/scripting-backends/il2cpp/il2cpp-introduction)).
- **The engine is prebuilt.** On Linux, "`UnityPlayer.so` ... contains all the native Unity engine code. It's signed with the
  Unity Technologies certificate", and `GameAssembly.so` holds the converted scripts
  ([Build for Linux](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/linux/build-for)).
  On iOS, "the libiPhone-lib.a file is the Unity runtime static library", and the Libraries folder holds `libil2cpp.a`
  ([Structure of a Unity Xcode project](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/iphone/ios-introducing/structure-of-xcode-project)).
  Desktop and Android link the scripts as a separate shared library. iOS and the web link them statically with the engine.
- **The NDK is pinned.** "Each version of Unity requires a specific version of the Android NDK"; for example 6000.0.38f1+ uses
  r27c (27.2.12479018)
  ([Supported dependency versions](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/android/getting-started/sdksetup/supported-dependency-versions)).
- **Emscripten is bundled and pinned.** "Unity bundles the Emscripten compiler with the Web platform package". Its version is
  fixed per Unity version (4.0.19-unity from 6000.5). "The version of Emscripten that's used to compile the plug-ins must match
  the version of Emscripten that Unity uses", because "the LLVM compiler project doesn't guarantee binary compatibility of build
  artifact files across compiler versions"
  ([Native plug-ins with Emscripten](https://docs.unity.com/en-us/engine/6000.6/manual/platform-specific/webgl/develop/native-plugins-with-emscripten)).
- **Linux uses Unity's own toolchain and sysroot.** "The Linux IL2CPP cross-compiler is a set of sysroot and toolchain packages",
  which "Unity automatically installs". "Unity provides a sysroot to build with which works on all supported Linux platforms"
  (462 MB to 2 GB per host;
  [Linux IL2CPP cross-compiler](https://docs.unity.com/en-us/engine/current/manual/programming-environment/scripting-backends/il2cpp/linux-il2cpp-crosscompiler)).
- **Windows and iOS use the user's Visual Studio and Xcode.** Unity recommends Xcode 15+ for iOS
  ([iOS requirements](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/iphone/ios-introducing/ios-requirements-and-compatibility)).

What we take is the shape: a prebuilt engine library per release; the NDK and Emscripten pinned and installed by the editor;
and the user's own compiler where the vendor guarantees compatibility. What differs: our script boundary is C++ itself, so
the library is static and links with the game's units into one binary, with no C ABI layer.

## 5. Requirements

### Functional — the archive

- **R1. Archive.** CI writes `jasperengine-enginelib-<platform>-<arch>-<backend>-<flavour>[-<variant>]-<version>.zip` next to
  each player archive. Its id is the player's id with `enginelib` in place of `player`. It holds:
  - `lib/`: the static engine library without the per-game units (R6), and every vendored static library it links
    (`rmlui`, `joltphysics`, `lexbor` and the rest). The libraries carry no debug information: line tables only where they
    keep the archive within budget (R14). The full debug information is in a `-symbols.zip` beside it, as for the players.
  - `enginelib-info.json` (D3): the build id, the toolchain that built it, the CMake cache values that shaped it, the
    fingerprint (R7) and the sha256 of every file.
  - No headers. The editor's own engine tree (`FileUtils::getEngineDir()`, which every Compile build already copies) is the
    header source. It is the same commit by construction, and R7 proves it.
- **R2. Coverage.** Archives exist for the release players' combinations: every backend; every S34 variant of the release
  flavour; the full Development flavour; build type Release; C++20; the crash handler and hang watchdog as the players build
  them. Apple archives are universal (macOS arm64+x86_64) or an xcframework (iOS device and simulator), as the players are.
  Android archives hold the four ABIs.
- **R3. Integrity.** Each archive's sha256 goes into the table compiled into the editor, `PlayerRuntimeHashes.gen.h` (S30 D5),
  and into the release's `SHA256SUMS`. Install refuses a mismatch and installs atomically to
  `<user-data>/jasperengine/enginelibs/<editorVersion>/<id>/`. This is S30 R9's player-install code, reused.
- **R4. Download on demand.** A build downloads only the archive its target, backend, variant and flavour need, the first time,
  with progress and cancel. Nothing is bundled in the editor installer. `JASPER_ENGINE_LIBS_DIR` and `--engine-libs-dir` point a
  dev editor at locally built archives, as `JASPER_PLAYERS_DIR` does for players.

### Functional — the build

- **R5. Selection.** A Compile build (S30 R5) uses a prebuilt library when all of these hold. Otherwise it uses the shared
  compile tree (S33 R8-R11) exactly as today, and says why (R11):
  - (a) the editor has an exact version tag with a hash table, or a libs dir is given;
  - (b) the project has no `ProjectBuild.cmake` (it may change how anything compiles; S33 R9 already treats it this way);
  - (c) build type Release, C++ standard 20, and no extra CMake arguments beyond the variant's own (the threaded web build);
  - (d) an archive's variant covers `compiledModules()`. The smallest such variant is used, the way S34 R6 picks a player, and
    S30 R5(d)'s rule that a superset is allowed applies;
  - (e) the toolchain passes its platform's rule (R8);
  - (f) the fingerprint matches (R7).
- **R6. Per-game units.** The archive's engine library leaves out `ShaderPool.cpp`, `ShaderVariantCompiler.cpp`, the platform
  `main` and launcher sources, and every source that reads the per-project definitions of S33 R5. The game compiles those with
  its scripts and generated scenes. `engine/CMakeLists.txt` names this list in one place, and both the archive build and the
  game build read it.
- **R7. Fingerprint.** CMake computes it the same way in CI and in the game's configure. It is the sha256 of:
  - the engine tree's headers and CMake files (contents, not times);
  - the compile definitions, include directories (relative to the engine root) and compile options of one engine C++ unit and
    one vendored C unit, from the configure;
  - the R8 toolchain identity.

  The game's configure runs `engine/CMakeLists.txt` with `-DJASPERENGINE_PREBUILT_ENGINE=<dir>`. That configures everything
  as today but replaces the engine and vendored library targets with IMPORTED ones from the archive. Then it compares
  fingerprints. A mismatch fails the configure with the first differing input. The editor reports that failure as a fallback
  reason and reconfigures in the shared tree.
- **R8. Toolchain rule per platform** (D2 has the sources):

  | Platform | The archive is built with | The user's build may use | Editor action |
  |---|---|---|---|
  | Android | NDK r28c (28.2.13676358), as today | exactly that NDK | installs `ndk;28.2.13676358` with the SDK's `sdkmanager` (S30 already requires the SDK) |
  | Web | emsdk 6.0.10, as today | exactly that emsdk version | installs it in `<user-data>/jasperengine/toolchains/emsdk-6.0.10` (`emsdk install/activate 6.0.10`). A user's own emsdk is used for the shared tree only |
  | Windows | MSVC v143 at the floor toolset CI pins (`vcvars_ver`, D2), no `/GL` | any MSVC v14x whose `link.exe` is that version or newer, `/MT` | checks `cl`/`link` versions; too old falls back with "install VS 2022 17.N or newer" |
  | macOS | the oldest supported Xcode (D2), deployment target 12.0 | that Xcode or newer | checks `xcodebuild -version` |
  | iOS | the same, deployment target 15.0 | that Xcode or newer, in the exported Xcode project | as macOS |
  | Linux | GCC 11.4 (Ubuntu 22.04 image), `-flto=auto -ffat-lto-objects`, glibc 2.35 | the compilers CI's link matrix proves (AC4): GCC ≥ 11 and Clang ≥ 16 with libstdc++ | links with LTO only when the compiler is exactly GCC 11.4; otherwise `-fno-lto` with the fat objects' machine code (D4) |
- **R9. Android and iOS source projects.** The exported Android Studio and Xcode projects link the archive when the NDK and
  Xcode rules hold, and compile the engine sources as today when they do not. The in-editor Compile stays host desktop and
  web (§3). An in-editor Android Compile (pinned NDK plus S30 R13's repack, no Gradle) is a follow-up, not this spec.
- **R10. Unchanged outputs.** The game links the same libraries with the same release link (S30) as a shared-tree build of the
  same commit. Exceptions: Linux without exact GCC 11.4 has no LTO (D4); Windows objects carry no `/Z7` debug information
  (R1). AC6 checks behaviour and sections.

### Editor UX (human)

- **R11.** Build Settings shows an **Engine Library** row. It reads "Prebuilt (downloaded)", "Prebuilt (download NN MB)" or
  "Compiled locally: <reason>", with an override (Auto / Prebuilt / Compile Locally). Preferences > External Tools lists
  installed engine libraries (size, Remove, Install from file…) and the pinned toolchains (Android NDK r28c, emsdk 6.0.10)
  with Install. Settings rows go through the existing settings commands, so they have undo. There is no scene edit.

### Agent UX (MCP, CLI, Lua)

- **R12.** `jasperengine-editor build` prints `engine_library: prebuilt <id>` or `engine_library: local (<reason>)`.
  `--engine-library auto|prebuilt|local` sets the choice; `prebuilt` fails with every reason when it cannot be used, as
  `--method prebuilt` does. MCP `build_project` returns `engine_library` and `engine_library_reasons` in `structuredContent`,
  with `next` naming the install command when a download or toolchain is missing. There is no new schema field. If one is
  needed later, it follows `docs/mcp/conventions.md` and `tools/mcp/budget.json`. `players download` gains
  `enginelib-<id>`. There is no Lua API: this is build-time only.

### Performance

- **R13.** A first C++-script build with an installed archive takes at most 2× a second build in a warm shared tree (S33 M11:
  38 s on server F, 8 jobs), plus the download. A Linux release build without LTO links in under 30 s. The budgets are checked
  by `tools/perf/build-bench.sh` (AC7).
- **R14.** An archive is at most 150 MB zipped. The measured reference is the iOS full engine library: 156.7 MB, 45.2 MB
  zipped (M2).

### Data & compatibility

- **R15.** New optional keys only: `project.yaml` `build.engineLibrary` (default `auto`); `enginelib-info.json` schema v1; the
  build result's `engineLibrary`. No version bump. Old projects build as before, and a project that cannot use a prebuilt
  library builds exactly as S33 does.

## 6. Design constraints & decisions

- **D1. Why D6 is superseded.** D6 said a CI-built static engine "links safely only with the exact toolchain that built it". Per
  platform that is either avoidable or untrue:
  - Android and the web: we make the user's toolchain the exact one, by installing it. Unity does the same.
  - Windows and Apple: the vendors document compatibility from an older toolset to a newer one.
  - Linux: the risky case (D4).

  D6's second objection, that a package must re-derive every definition, goes away with R7's design. The game configures the
  same `engine/CMakeLists.txt` of the same commit, so the definitions are equal by construction, and the fingerprint proves it.
- **D2. Sources for R8.**
  - **Windows.** Microsoft: "Binaries created with different versions of the v140, v141, v142, v143, and v145 build tools can
    be combined. The key rule is that the linker should only work with inputs built by build tools that are the same version
    (or earlier) as itself"; and "Static libraries or object files compiled using the /GL ... or linked using /LTCG aren't
    binary-compatible across versions, including minor version updates"
    ([C++ binary compatibility 2015-2026](https://learn.microsoft.com/en-us/cpp/porting/binary-compat-2015-2017)).
    - Our engine has no `/GL` (`engine/CMakeLists.txt:1118-1123`, `/Gy /Gw /OPT:REF,ICF`; verified by reading).
    - `/std:c++20` is ABI-stable from VS 2019 16.11, with the last library ABI changes in 16.11.14 and 17.2
      ([MSVC C++20 and the /std:c++20 switch](https://devblogs.microsoft.com/cppblog/msvc-cpp20-and-the-std-cpp20-switch/),
      [MSVC's STL completes /std:c++20](https://devblogs.microsoft.com/cppblog/msvcs-stl-completes-stdc20/)).
    - A CRT mismatch (`/MT` against `/MD`, debug against release) or an `_ITERATOR_DEBUG_LEVEL` mismatch fails the link with
      LNK2038 rather than running (inferred: MSVC's `detect_mismatch` records). R7 makes it unreachable anyway.
    - The floor toolset is the oldest one CI pins and builds the engine warning-free with. The editor then refuses anything
      older (open question 2).
  - **macOS and iOS.** libc++'s ABI version 1 is "the stable default"
    ([libc++ ABI versioning](https://libcxx.llvm.org/DesignDocs/ABIVersioning.html)). Features behind `-fexperimental-library`
    "are neither API nor ABI stable" ([libc++ user documentation](https://libcxx.llvm.org/UserDocumentation.html)), so the
    archive build refuses that flag. On Apple, libc++ is the OS's dylib, gated by the deployment target
    ([libc++ availability markup](https://www.llvm.org/releases/9.0.1/projects/libcxx/docs/DesignDocs/AvailabilityMarkup.html)).
    The archive is built with the oldest supported Xcode, so a newer linker reads its objects. Apple requires Xcode 26 for App
    Store uploads since 2026-04-28
    ([SDK minimum requirements](https://developer.apple.com/news/upcoming-requirements/)), so Xcode 26.0 is the natural iOS
    floor. Today's precedent: S30's iOS player is a static library that the user's Xcode links.
  - **Android.** The NDK: "While we attempt to maintain ABI compatibility across NDK releases, this is not always possible ...
    you should use ... the same version of the NDK whenever possible"
    ([NDK C++ library support](https://developer.android.com/ndk/guides/cpp-support)). Our player objects are ThinLTO bitcode,
    which needs the identical LLVM, so the NDK is pinned exactly.
  - **Web.** Emscripten: "there is *no* ABI compatibility guarantee between versions ... You should also rebuild object files
    and libraries in your project when you upgrade emscripten"
    ([Emscripten ChangeLog](https://github.com/emscripten-core/emscripten/blob/main/ChangeLog.md)). So the emsdk is pinned
    exactly, as Unity pins it.
  - **Linux.**
    - libstdc++ guarantees that "program binaries linked with the initial release of a library binary will still run
      correctly" with later ones, but "the reverse ... is not true"
      ([libstdc++ ABI policy](https://gcc.gnu.org/onlinedocs/libstdc++/manual/abi.html)).
    - The dual ABI has existed since GCC 5.1, and the new one is the default
      ([dual ABI](https://gcc.gnu.org/onlinedocs/libstdc++/manual/using_dual_abi.html)). A distribution that defaults to the
      old ABI fails at link time (`std::__cxx11` symbols), not at run time.
    - glibc keeps old symbol versions, so objects built against glibc 2.35 link and run on newer glibc
      ([how glibc handles backward compatibility](https://developers.redhat.com/blog/2019/08/01/how-the-gnu-c-library-handles-backward-compatibility/)).
- **D3. `enginelib-info.json` v1.** `{schemaVersion, id, engineVersion, gitSha, flavour, variant, modules[], backend, buildType,
  cxxStandard, toolchain{kind, version, linkerMin, ndk?, emsdk?, xcode?, deploymentTarget?, glibcFloor?}, lto{kind, fat?},
  fingerprint, perGameUnits[], files{path: {sha256, size}}}`. Readers refuse a newer major and name the editor version needed
  (S30 R34).
- **D4. Linux: the risky platform.** GCC's own status page says C++20 support "was experimental and the ABI of C++20 features
  was not stable until GCC 16" ([C++ standards support in GCC](https://gcc.gnu.org/projects/cxx-status.html)). Our engine is
  C++20 built with GCC 11. Also, "bytecode files generated in one version of GCC do not work with an older or newer version
  of GCC", while objects built with `-flto -ffat-lto-objects` suit "both LTO optimization and usual linkage"
  ([GCC optimize options](https://gcc.gnu.org/onlinedocs/gcc/Optimize-Options.html)). The decision:
  - The archive is built with fat LTO objects. An exact GCC 11.4 links with LTO, so its game equals the player's code. Any
    other allowed compiler links machine code with `-fno-lto`: about 16 % larger (S34 M9), the same behaviour.
  - A compiler counts as allowed only after CI's link matrix (AC4) builds and runs the fixture with it, against the GCC 11
    archive. Others fall back to the shared tree.
  - The alternative, a pinned Clang toolchain plus a glibc 2.35 sysroot downloaded by the editor (Unity's approach, 0.5-2 GB
    per host), gives an exact match. But the Linux players would have to move to that Clang too, or the parity of R10 breaks.
    It is open question 1.
- **D5. Windows archives are a separate compile, not a repack.** Shipping `/Z7` objects would mean 2.8 GB per full library
  (§3). They need their own objects without `/Z7`, or the player objects stripped with `llvm-objcopy --strip-debug`
  (supports COFF; to be proven in AC2 before relying on it). Linux needs its own build too, with fat objects instead of the
  players' slim ones; S34's measured slim-LTO players stay as they are. Apple, Android and web libraries are archive steps
  over the players' existing objects. So "mostly an archive step" holds for four of six targets.
- **D6. The per-game units stay compiled per game** (R6). They embed the game's shaders, or read per-project settings, which
  S33 R5 already moved off the library.
- **D7. The key gains the modules.** For the fallback path too, `getSharedBuildCacheDir()` adds `compiledModules()` and drops
  nothing. This fixes the thrashing of §3. That is a behaviour change of S33 R8, recorded in Deviations.

## 7. Acceptance criteria

- **AC1. Selection and fallback, unit level.** `EngineLibrary.*` editor tests, on synthetic archives and fake toolchain probes.
  Each R5 condition alone makes the choice `local` with its own reason:
  - no tag;
  - `ProjectBuild.cmake`;
  - Debug;
  - C++23;
  - extra CMake arguments;
  - a module outside every variant;
  - each R8 toolchain rule broken (NDK r28b, emsdk 6.0.9, `link.exe` older than the floor, Xcode older than the floor, an
    unlisted GCC);
  - a fingerprint mismatch.

  A good archive selects the smallest covering variant. `--engine-library prebuilt` fails listing every reason. A sha256
  mismatch, or a `..` entry, is refused and leaves no partial directory (S30 AC15's cases).
- **AC2. Archives build.** The `players-*` jobs of `build-release.yml` produce the archive of every R2 combination. A check
  fails the job when an archive exceeds R14, when it holds a per-game unit (R6), or when (Windows) an object holds a
  `.debug$S` section. The sizes are recorded in section M.
- **AC3. Prebuilt link per platform.** A `prebuilt-enginelib-<platform>` job per target builds `tools/fixtures/prefab-runtime`
  (C++ scripts) against that run's archive. Ninja's log (Xcode/Gradle logs on iOS/Android) shows only the game's units:
  scripts, generated scenes, R6. Then:
  - Linux, Windows, macOS: S30's `test_player_cli.py` checks on the result, with headless frames against the shared-tree
    build's golden (`pngdiff.py --tolerance 8 --max-fraction 0.002`, S30 AC5's bar);
  - web: the browser gate;
  - Android: the emulator check;
  - iOS: the simulator launch to `Engine ready:`.
- **AC4. Linux link matrix.** The GCC 11 archive links and passes AC3's run with each compiler that R8 lists. Each one runs in
  its own container: Ubuntu 24.04 GCC 13 and Clang 18 with libstdc++, and the newest GCC on a rolling image. A compiler is
  added to R8's list only with this job green. A deliberately mismatched case (an old-ABI `_GLIBCXX_USE_CXX11_ABI=0` build)
  must fail at link, never at run time.
- **AC5. Windows and Apple floors.** `windows-latest`'s newest MSVC links an archive built with the floor toolset. The newest
  Xcode on the Mac runner links an archive built with the floor Xcode. Both pass AC3.
- **AC6. Unchanged behaviour.** For each platform, the AC3 build and a shared-tree build of the same commit (`--engine-library
  local`) are compared:
  - the same frames (AC3's bar);
  - the same exported dynamic symbols;
  - the same linker (`readelf -p .comment` on Linux);
  - section sizes within 1 %, except Linux without LTO (D4: reported, not failed).
- **AC7. Payoff measured.** `tools/perf/build-bench.sh` gains the scenario `compile-prebuilt`. On server F (8 jobs, ccache off)
  it measures prefab-runtime's first build with a fresh cache and an installed archive, against S33 M11's 687 s. It also
  measures a Linux release rebuild against the LTO link. R13's budgets must hold; the result goes into section M.
- **AC8. Fallback stays tested.** The MCP files that check the compile path itself (`test_build.py` with `lto=True`,
  `test_compile_without_modules`, `test_build_parity`) force `JASPER_ENGINE_LIBRARY=local`. Every other compile test links
  the run's archives (`JASPER_ENGINE_LIBS_DIR` from the run's player jobs). `test_build_method.py` gains the reasons of AC1
  end to end.

## 8. Dependencies & conflicts

- Depends on S30 (archives, install, hash table, `chooseBuildMethod`), S33 R5 and R8-R11, and S34 (variants,
  `compiledModules()`).
- Merge hotspots: `engine/CMakeLists.txt` (the R6 list, `JASPERENGINE_PREBUILT_ENGINE`, the R7 fingerprint),
  `editor/Exporter.cpp`, `editor/ExporterPrebuilt.cpp`, `editor/players/PlayerRuntimes.*`, `build-release.yml`, `nightly.yml`,
  `tools/ci/players-*.sh`, `tools/players/package_player.py`, `tools/mcp/harness.py`, and the Gradle and Xcode templates.
- The Xcode template's source lists (S34 Deviations (g)) gain an "engine from the xcframework" mode. The `xcode_sync` checks
  must cover it.

## 9. Risks & defaults

- **Linux C++20 ABI drift** (D4). Default: only CI-proven compilers use the archive. Everything else, and every failure, falls
  back to the shared tree.
- **Release asset volume.** Estimated at 5-8 GB more per release from ~66 archives (R2 combinations × 45-150 MB). The
  nightly keeps 14 releases. Default: stable releases publish every archive; nightlies publish the full variant only (open
  question 3).
- **The first Android link runs ThinLTO code generation for the whole engine.** Estimated at minutes, cached by
  `--thinlto-cache-dir` in the shared tree. Default: ship the bitcode for parity with the player. The alternative of
  non-LTO Android objects is measured in AC7.
- **A pinned toolchain the user must download.** NDK r28c (~0.7 GB download, estimated) and emsdk 6.0.10 (~0.4 GB, estimated).
  Default: on demand, the first time the platform builds C++, with the size shown.
- **A user who installed another emsdk or NDK.** That one keeps working, but only through the shared tree, and the fallback
  reason names the pinned version.
- **The fingerprint is too strict** (a harmless definition order change in CMake). Default: definitions are sorted before
  hashing. A mismatch only costs today's build time, never correctness.
- **The archive and the editor disagree after an editor update.** The version lock (S30 R10) applies: an archive of another
  version is never selected, and old ones are removed with the editor version's players.

### Open questions for review

1. **Linux.** Choose between: (a) the GCC 11 archive with the CI-proven compiler list (the default above); (b) a pinned Clang
   toolchain plus a glibc 2.35 sysroot that the editor downloads, as Unity does, which also moves the Linux players to
   Clang; or (c) no Linux archive, so Linux keeps the shared tree.
2. **Windows floor.** The current runner's toolset (14.44, VS 17.14) is easy to keep but asks users for a recent VS 2022. An
   older pinned toolset (`vcvars_ver=14.3x`) admits more users but must build the engine warning-free.
3. **Asset volume.** Should nightlies publish every archive, or only the full variant? Should the Development flavour get
   archives at all?
4. **Android in the editor.** Should R9's follow-up (pinned NDK plus S30's repack, no Gradle) come next, so a C++ Android game
   needs no Android Studio?
5. **Apple floor.** Xcode 26.0 for both macOS and iOS, or an older floor for macOS only?

## 10. CI impact

Estimates from this spec and the CI of `main` at the time of writing (`ci.yml`, `nightly.yml`, `build-release.yml`, the
Namespace runner limits); nothing here is measured yet. AC7 and the first nightlies replace them with measurements.

**Nightly and release (`build-release.yml`, `nightly.yml`)**

- **Archives (R1, AC2).** Android, iOS and macOS archives repack the player jobs' objects. Windows (no `/Z7`) and Linux (fat
  LTO objects) need different objects (Deviation (c)). Default: change the player builds so that one compile yields both,
  rather than compiling the engine twice:
  - Windows players move from `/Z7` to `/Zi`, so the debug information goes to a PDB and the objects carry none; the
    `-symbols.zip` is then built from the PDB;
  - Linux players compile with `-ffat-lto-objects`, which the archive needs and the players' LTO link accepts.

  Cost: packaging and uploading only, about 5-15 min per nightly.
- **New jobs:**
  - AC3: one `prebuilt-enginelib-<platform>` job per target. Each compiles about 15 units and links, so a few minutes each.
    The Android emulator and iOS simulator runs are the longest.
  - AC4: 3+ small Linux link jobs (GCC 13, Clang 18, the newest GCC).
  - AC5: one Windows and one macOS job with the newest toolchain.
  - AC6, the largest addition: the shared-tree comparison build compiles the engine once per platform. It reuses the
    nightly's own cache volumes (`jasperengine-nightly-<id>`, PR #625), so it runs mostly warm.
- **Savings (M4, AC8).** Five of the eight MCP files that compile cold link the run's archives instead, which saves an
  estimated 100-300 min of compile per nightly. That is more than the jobs above add, so the nightly gets shorter overall.
- **Ordering.** The MCP shards and AC3-AC6 need the run's archives, so they wait for the player jobs. The player jobs run
  first in the nightly today, so this adds little wall time.

**Pull requests and the merge queue**

- **Unchanged by default.** A PR that touches the engine cannot use `main`'s archive (R7), so its compile tests keep the
  shared tree. Only AC1's editor unit tests are added, and they are cheap.
- **Gap and default.** The prebuilt path is then tested only nightly, so a PR that breaks it is found the next morning.
  Default: add a path-filtered PR lane, `prebuilt-enginelib-linux`. It runs only when the R6 unit list, the R7 fingerprint or
  the `JASPERENGINE_PREBUILT_ENGINE` path change in `engine/CMakeLists.txt`, the archive packaging, or the editor's selection
  code. It builds the Linux archive on its own cache volume and runs AC3 on Linux.
- **Possible saving (not a requirement).** Most PRs change only the editor. Their MCP compile tests could link the last
  nightly's archive whenever R7's fingerprint matches, which needs a CI-only override of R5(a)'s version lock (for example
  `JASPER_ENGINE_LIBS_DIR` plus a flag the harness sets). The fingerprint keeps that safe: a mismatch falls back to the
  shared tree. This would cut the PR and queue MCP compile lanes considerably. Decide it after the nightly path is proven.

**Costs and constraints**

1. **Release storage.** About 5-8 GB more per release (§9). With 14 nightlies kept, that is 70-110 GB on GitHub Releases.
   - A public repository has no total release storage limit, but every asset must stay under 2 GB. AC2 must check the
     Windows archive against that limit.
   - Publishing only the full variant on nightlies (open question 3) cuts the volume by about 80 %.
2. **macOS runner capacity.** The Namespace macOS quota is 48 vCPU, six 8x14 jobs at once. The nightly already runs four
   macOS jobs: two players, the macOS editor and iOS. AC3 (macOS, iOS simulator) and AC5 add more. Default: they run after
   the release's Apple jobs, so the nightly queues behind itself instead of starving the merge queue's macOS lane.
3. **Pinned toolchain floors on the runners.**
   - **Windows:** a floor older than the runner's MSVC (open question 2) means installing that toolset on the Namespace
     Windows image, and building warning-free with it.
   - **Apple:** an Xcode floor (open question 5) must exist on the Namespace macOS images, which run Xcode 26.1.1 today.
   - **Linux:** the archive builds in the `linux` image, Ubuntu 22.04 with GCC 11.4. That matches R8, so nothing changes.
4. **Coverage gap.** Until the PR lane above lands, the prebuilt path is covered only by the nightly.

## M. Measurements and estimates

- **M1. Today** (measured, S33 M11, server F, 8 jobs, ccache off): prefab-runtime's first Compile build takes 687 s
  (1,630 units). A second project of the same kit, or a Player setting change, takes 38 s (15 units). Before S33 it was
  872 s. The Linux LTO link since S34 is 4.4 min (S34 M9, player link, server B). The code's comment puts a game's at about
  15 min. The MCP harness puts an engine compile at "20 to 60 minutes" on CI runners (`tools/mcp/build_cache.py`).
- **M2. Archive size** (measured, nightly-20261129): the iOS full player's `ios-arm64/libJasperEnginePlayer.a` is 156,665,568
  bytes with 1,993 members, no `__debug_info` and no bitcode, zipped to 45,212,250. The simulator slice (arm64+x86_64) is
  311,753,760 bytes, zipped to 89,881,602. Windows `jasperengine.lib` with `/Z7` is 2.79 GB (full) and 1.79 GB (lite2d). That
  excludes the vendored libraries, so it cannot ship as is (D5).
- **M3. With a prebuilt library** (estimated):
  - first build: download 45-90 MB (about 10 s at 50 Mbit/s), plus configure, plus the 15 game units, plus the link. That is
    about 40-60 s on 8 cores, against 687 s: roughly 11-17× faster;
  - Linux release rebuild without LTO: about 10-30 s, against 4.4-15 min;
  - nothing to recompile after an editor update, a kit change or a module change, where today's shared tree recompiles the
    engine.
- **M4. Nightly** (the brief reports 73-116 min per MCP shard; the 2026-11-29 nightly's shards ran 107-142 min, from job
  timestamps of run 46205781375, failures included). Eight MCP files start from an empty compile home (`compile_env`), and
  each pays a cold engine compile. With AC8, five of them link the run's archives instead, saving an estimated 5 × 20-60 min
  of CI build time per nightly. Three keep the cold compile on purpose.

## Deviations

- **(a) Headers are not in the archive** (the brief listed them). The editor already ships the engine tree that every Compile
  build copies. R7's fingerprint proves it equals the archive's, and a second copy would be a second thing to keep in sync.
- **(b) S33 R8's key gains the S34 modules** (D7). This is a behaviour change of the fallback, which no longer shares one tree
  between projects of different module sets.
- **(c) Windows and Linux archives are not pure repacks of the player objects** (D5). Windows needs objects without `/Z7`.
  Linux needs fat LTO objects.
