# S103 — Android builds with native code, from the editor

**Status.** Proposal for review, the companion of S102. Nothing here is implemented.
**Decision.** The user decided on 2026-11-29 (S102 open question 4): "we need it right from the editor, we need the users to
stop relying on android studio". S102 R9's follow-up therefore becomes this spec.
**Depends on.**
- S102: the Android engine library archive, the pinned NDK r28c, the fingerprint and the fallback.
- S30 R13: the APK/AAB repack without Gradle, its template, signing and validator.
- S34: modules and variants.
- `editor/util/NativeNeeds.cpp`: the Android compile reasons.

**Reference.** Android's documented command-line tools only:
- the NDK's CMake toolchain file ([NDK CMake guide](https://developer.android.com/ndk/guides/cmake));
- `d8` ([d8](https://developer.android.com/tools/d8));
- `aapt2`, `zipalign` and `apksigner`, which S30 already uses.

Unity builds Android through Gradle, so nothing is taken from it here.

## 1. Goal

An Android game with C++ scripts or C++ native plugins builds in the editor: Build or Build And Run, into an APK or AAB. It needs
no Android Studio, no Gradle and no exported source project. The editor compiles the game's own units with the pinned NDK and
links them with S102's prebuilt Android engine library. When no library fits, it compiles the engine in a shared tree per ABI,
as S33 does for desktop. It then packages the result through S30 R13's repack. Java/Kotlin plugins and local AARs follow in
phase 2. Only Maven dependencies still need the exported Gradle project.

## 2. Scope

**In scope**
- **Phase 1:**
  - the native library per ABI: C++ scripts, C++ native plugins (`plugins/native/cpp`) and `ProjectBuild.cmake`;
  - linking against S102's archive, or a local engine compile per ABI;
  - the repack, signing, Build And Run, CLI and MCP.
- **Phase 2:** Java plugin sources compiled with the JDK's `javac` and `d8`, and local `.aar`/`.jar` libraries (classes
  through `d8`, resources through `aapt2 compile`). Manifests are merged without `tools:` rules.

**Out of scope**
- Maven dependency resolution (`android.gradle_dependencies`, `android.gradle_repositories`) and Gradle properties. These keep
  the exported Gradle project, with the reason shown, as today.
- Kotlin sources (`kotlinc` is not part of the SDK). They keep the Gradle project.
- R8/ProGuard shrinking of plugin code. The template's dex is already shrunk.
- A Debug build type. S102 R5(c) applies, so it falls back to the shared tree, which is still in the editor.

## 3. Current state (read on `main` ca21606a68)

- `Exporter::runPlayerBuild` refuses a Compile build for any target that is not the host desktop or the web. The message
  sends Android users to "File > Build Settings > Export source, then Android Studio" (`editor/ExporterPrebuilt.cpp:310-322`).
- The Gradle template (`engine/workspaces/androidstudio/app/build.gradle`) pins `ndkVersion` 28.2.13676358 and builds with
  `-DANDROID_STL=c++_shared`. It links GameActivity and Swappy from their AARs' prefab packages:
  - `androidx.games:games-activity:3.0.5` and `games-frame-pacing:2.0.0`;
  - `engine/CMakeLists.txt:506-516` uses them as `game-activity::game-activity_static` and `games-frame-pacing::swappy_static`.
- S30 R13 already repacks the player's template without Gradle: dex, `res-flat.zip`, stable ids, the manifest written from
  `AndroidProjectSettings`, `aapt2 link`, zipalign, apksigner, and bundletool for an AAB. The release link uses ThinLTO,
  `--icf=safe`, the export map and 16 KB pages on 64-bit ABIs (S30 Shipped size).
- `NativeNeeds.cpp` (lines 89-121) lists the Android reasons: C++ native plugins, Java/Kotlin plugins, plugin libraries,
  resources and R8 rules, Gradle dependencies, repositories and properties, and `tools:` manifest rules.

## 4. Requirements

### Functional — phase 1

- **R1. Method.** For Android, `chooseBuildMethod` (S30 R5) keeps its reasons. A Compile build now runs in the editor whenever
  every reason is one this spec handles: C++ scripts, C++ native plugins, `ProjectBuild.cmake`, forced Compile, and in phase
  2 Java plugins and local libraries. Any other reason keeps today's error, which names that reason and the exported source
  project.
- **R2. Tools.** The editor finds or installs:
  - the NDK r28c with `sdkmanager "ndk;28.2.13676358"`;
  - CMake and Ninja with `sdkmanager "cmake;3.22.1"`, the version the image and template pin;
  - the tools S30 R13 already requires (JDK 17+, build-tools 35+, the platform jar).

  A missing tool shows Install in Build Settings, as S102 R11 does, and an error naming the `sdkmanager` package.
- **R3. Native build per ABI.** For each ABI in Project Settings, the editor configures `engine/CMakeLists.txt` with the NDK's
  `android.toolchain.cmake`, `ANDROID_ABI`, `ANDROID_PLATFORM=android-<minSdk>` and `ANDROID_STL=c++_shared`, as the Gradle
  template passes them. Then:
  - with S102's archive for that ABI, it configures in S102 R7's prebuilt mode and compiles only the game's units;
  - otherwise, it uses a shared compile tree per ABI under `<cache>/jasperengine/compile-builds/`, whose S33 key gains the
    ABI, the NDK revision and `minSdk`.

  The ABIs build one after another or in parallel, as the CPU budget allows (`effectiveBuildJobs`). Each yields
  `libjasperengine-android.so` with the release link of S30 (export map, ThinLTO, `--icf=safe`, 16 KB pages on 64-bit ABIs).
- **R4. Prefab dependencies.** GameActivity's and Swappy's native static libraries and their headers come from S102's Android
  archive. The archive build takes them from the same AAR versions the template pins, and records their versions and sha256
  in `enginelib-info.json`. Their Java classes are in the template's dex already. Their notices are staged as today (S30 R27).
- **R5. Package.** The editor runs S30 R13's steps on the player template of the build's variant, with one difference: each
  `lib/<abi>/libjasperengine-android.so` is the one R3 built, beside the NDK's `libc++_shared.so` for that ABI. Everything
  else is unchanged: package formats (`aab`, `apk-per-abi`, `apk`), signing, alignment, the payload validator and the atomic
  output (S30 R7).
- **R6. Symbols.** Each built library is stripped into the package. Its unstripped copy goes into the build's symbols
  (S30 R23), and a release AAB carries the native debug metadata Play accepts. Gradle's `debugSymbolLevel 'FULL'` does this
  today.
- **R7. Build And Run.** Build And Run installs on the selected device and launches, as the prebuilt path does
  (`build-and-run-on-device.md`).

### Functional — phase 2

- **R8. Java plugins.** `.java` sources are compiled with `javac --release 17` against `android.jar` and the template's
  classes jar, then dexed with `d8 --release --min-api <minSdk>` and added as a further `classes<N>.dex`. A compile error is a
  build error with file and line.
- **R9. Local libraries.** For a `.jar`, `d8` runs. For an `.aar`, `d8` runs on `classes.jar`; its `res/` goes through
  `aapt2 compile` into the link; its `jni/<abi>/*.so` are staged per ABI. Its manifest is merged into the generated one,
  element by element, and a `tools:` rule refuses the merge (NativeNeeds keeps that reason). Duplicate classes fail with both
  sources named.

### Editor UX

- **R10.** In Build Settings, Android's Build Method row reads "Compile in the editor: <reason>", next to S102's Engine
  Library row. The tool checklist adds the NDK and CMake with Install. When a reason only the Gradle project can handle
  remains, the row says so and links to Export source. No Project Settings key changes.

### Agent UX

- **R11.** `build --platform android` with C++ scripts succeeds in the editor and prints `method: compile`,
  `engine_library: ...` and the ABIs built. MCP `build_project` returns the same keys in `structuredContent`; `next` names an
  `sdkmanager` install when a tool is missing. There is no schema change.

### Performance

- **R12.** With S102's archive installed, an arm64-v8a-only release build of `tools/fixtures/prefab-runtime` takes at most
  3 min on 8 cores, the first ThinLTO link included (estimated; measured in AC6). A rebuild after a script edit takes at most
  60 s.

### Data & compatibility

- **R13.** No new project keys. The S33 key gains Android fields only for Android trees. Old projects build as before, and
  a project with only Gradle-bound reasons gets the same message as today.

## 5. Design constraints & decisions

- **D1. No Gradle in the editor's path.** S30 R13 already proved the repack. Gradle would bring a JVM build daemon, network
  dependency resolution and its own NDK and CMake discovery, which is what users asked to be rid of.
- **D2. The same CMake as the template.** The ABI list, the STL and `minSdk` are what `build.gradle` passes. An exported
  project and an in-editor build compile the same sources with the same arguments, so AC3 can compare them.
- **D3. Prefab without the prefab tool.** We consume two fixed AAR versions. Extracting their static libraries into S102's
  archive at CI time is simpler than running Google's prefab CLI on the user's machine.
- **D4. Phase 2 is bounded by what the SDK and JDK can do.** `javac`, `d8` and `aapt2` cover Java sources and local AARs.
  Kotlin and Maven need tools the SDK does not ship.

## 6. Acceptance criteria

- **AC1. In-editor Android compile, no Gradle.** A CI job runs `tools/ci/android_ac7.sh`'s stand-in approach with a Gradle
  stand-in, plus the pinned NDK and CMake. It builds `tools/fixtures/prefab-runtime` with `--platform android` in each package
  format, and checks that the Gradle stand-in never ran. Then:
  - `apksigner verify`, `zipalign -c -P 16 4` and `bundletool validate` pass;
  - `unzip -l` shows the selected ABIs;
  - the game's library is 16 KB aligned on the 64-bit ABIs.
- **AC2. Prebuilt and local.** The same build runs once with S102's Android archive (Ninja logs show only the game's units)
  and once with `--engine-library local`. Both pass AC1.
- **AC3. Behaviour.** The x86_64 APK of each AC2 build passes the emulator check with `--relaunch`
  (`tools/android-emulator-test.sh --forbid E/JasperEngine`). Its frames match the exported Gradle project's build of the
  same commit, at S30 AC5's bar.
- **AC4. Refusals.** `BuildMethod.*` editor tests and `test_build_method.py`:
  - a project with Maven dependencies, Kotlin sources or a `tools:` manifest rule gets today's source-project error, naming
    the reason;
  - a project with only C++ scripts gets an in-editor Compile;
  - a missing NDK, an NDK of another revision, or a missing CMake fails with the `sdkmanager` package.
- **AC5. Phase 2.**
  - A fixture with one Java plugin class and one local `.aar` (classes, a resource, a manifest permission, a `jni/arm64-v8a`
    library) builds in the editor. The emulator run calls the Java plugin through the native bridge and logs its result.
  - A duplicate class fails with both sources named.
  - A compile error reports file and line.
- **AC6. Payoff.** `tools/perf/build-bench.sh` scenario `android-compile` on server F records the R12 times, against the
  exported Gradle project's first build of the same fixture.

## 7. Dependencies & conflicts

- Depends on S102 (the Android archive with the prefab libraries, R4) and S30 R13.
- Merge hotspots: `editor/ExporterPrebuilt.cpp` (method and staging), `editor/Exporter.cpp` (the key),
  `editor/util/NativeNeeds.cpp`, `tools/ci/android_ac7.sh`, the Android player jobs and `build.gradle`. `build.gradle` stays
  the exported project's.

## 8. Risks & defaults

- **The Gradle template and the editor's CMake call drift apart** (D2). Default: one source of truth. `build.gradle` reads its
  CMake arguments from a new file that the editor also reads (`engine/workspaces/androidstudio/cmake-args.txt`), and AC3
  compares the two builds.
- **Build time for four ABIs.** Each ABI links with ThinLTO. Default: Build Settings shows the ABIs and their cost, and a
  Development Build defaults to one ABI (the device's, or arm64-v8a), as Gradle's single-ABI developer builds do.
- **Play's native symbol upload format.** Default: the AAB's
  `BUNDLE-METADATA/com.android.tools.build.debugsymbols/<abi>/*.so.sym` layout that AGP writes. AC1's `bundletool validate`
  covers its validity.
- **Phase 2 manifest merging is a subset of Gradle's merger.** Default: a rule we cannot apply refuses the build with the
  element named. It never merges approximately.

## Deviations

None yet.
