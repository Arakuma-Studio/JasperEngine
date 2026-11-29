# S103 — Android builds with native code, from the editor

**Status.** Proposal for review, the companion of S102 (draft PR #628). Nothing here is implemented.
**Decisions.**
- **Round 1.** The user decided on 2026-11-29 (S102 open question 4): "we need it right from the editor, we need the users to
  stop relying on android studio". S102 R9's follow-up became this spec.
- **Round 2.** The same day, the user asked that Maven dependencies, Kotlin and manifest merging be covered too, with
  "Export as project" kept. Users must never install Android Studio or Gradle themselves. D1 records the design chosen: a
  fast path without Gradle, plus a pinned Gradle run headless by the editor.

**Depends on.**
- S102: the Android engine library archive, the pinned NDK r28c, the fingerprint and the fallback rules.
- S30 R13: the APK/AAB repack without Gradle, its template, signing and validator.
- S34: modules and variants.
- `editor/util/NativeNeeds.cpp`: the Android compile reasons.
- The exported Android Studio project (`engine/workspaces/androidstudio/`).

**Reference.** Unity's Android build, from Unity's manual (§4), and Android's documented command-line tools. No Unity code
or file is taken.

## 1. Goal

Every Android game builds in the editor, with Build or Build And Run, into an APK or AAB. That includes games with C++
scripts, C++ native plugins, Java or Kotlin plugins, AARs, Maven dependencies and manifest merge rules. Nobody installs
Android Studio, Gradle, a JDK, the SDK or the NDK by hand: the editor installs pinned versions on demand. There are two
routes:
- **The common case** (C++ native code, no Java-side changes) takes the fast route. The editor compiles the game's native
  library with the pinned NDK, links it with S102's prebuilt engine library, and repacks the player template as S30 R13
  does, without Gradle.
- **Anything that needs the Java-side build** runs a pinned Gradle headless, managed by the editor. The editor still builds
  the native library itself.

**Export as project** keeps producing the Android Studio project for those who want it.

## 2. Scope

**In scope**
- **The fast route:** the native library per ABI (C++ scripts, C++ native plugins, `ProjectBuild.cmake`), on S102's archive or
  a local engine tree, then S30 R13's repack. Signing, Build And Run, CLI and MCP.
- **The Gradle route:** Java and Kotlin plugin sources, local `.aar`/`.jar` libraries, Maven dependencies and repositories,
  Gradle properties, and manifest merge rules (`tools:`). It is built by an editor-managed Gradle and JDK, with the native
  library from the fast route's step.
- **Managed tools:** the editor installs the Android SDK command-line tools, build-tools, platform, NDK, CMake, a JDK and
  Gradle, each pinned and verified.
- **Export as project:** today's Android Studio project, unchanged.

**Out of scope**
- A Gradle or Maven resolver written by us (D1).
- R8/ProGuard on the fast route. The template's dex is already shrunk; the Gradle route runs R8 as the template configures
  it.
- A Debug build type for the native library. S102 R5(c) applies: it uses the shared tree, still in the editor.

## 3. Current state (read on `main` ca21606a68)

- `Exporter::runPlayerBuild` refuses a Compile build for any target that is not the host desktop or the web. The message
  sends Android users to "File > Build Settings > Export source, then Android Studio" (`editor/ExporterPrebuilt.cpp:310-322`).
- **The exported project** (`engine/workspaces/androidstudio/`):
  - Gradle 9.6.0 through the wrapper (`gradle/wrapper/gradle-wrapper.properties`, with no `distributionSha256Sum`), and AGP
    9.4.1 (`build.gradle`);
  - `ndkVersion` 28.2.13676358 and `-DANDROID_STL=c++_shared` (`app/build.gradle`);
  - GameActivity and Swappy from their AARs' prefab packages (`androidx.games:games-activity:3.0.5`,
    `games-frame-pacing:2.0.0`, used at `engine/CMakeLists.txt:506-516`).
- The Android build image uses Temurin JDK 21 (`docker/android.Dockerfile`).
- S30 R13 already repacks the player template without Gradle: dex, `res-flat.zip`, stable ids, the manifest written from
  `AndroidProjectSettings`, `aapt2 link`, zipalign, apksigner, and bundletool for an AAB. S30 R28 budgets a prebuilt build
  at ≤ 20 s.
- S30 R13 asks the user to have a JDK 17+ and Android SDK build-tools 35+ and a platform installed. Nothing installs them
  for the user.
- `NativeNeeds.cpp` (lines 89-121) lists the Android reasons: C++ native plugins, Java/Kotlin plugins, plugin libraries,
  resources and R8 rules, Gradle dependencies, repositories and properties, and `tools:` manifest rules.

## 4. Reference (Unity, from its manual)

- "Unity uses Gradle for all Android builds. You can either build the output package .apk, or .aab file in Unity or export a
  Gradle project from Unity and build it with an external tool such as Android Studio"
  ([Gradle for Android](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/android/introducing/gradle-overview)).
  Each Unity version pins its Gradle and AGP; for example 6000.0.85f1+ uses Gradle 9.3.1 with AGP 9.1.1
  ([version compatibility](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/android/introducing/gradle-overview/version-compatibility)).
- The SDK, NDK and JDK are Hub modules: "The three modules to install are: Android Build Support, Android SDK & NDK Tools,
  OpenJDK", installed under the editor's `PlaybackEngines/AndroidPlayer/`
  ([Install dependencies](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/android/getting-started/sdksetup/install-dependencies)).
- External Tools lists "JDK, SDK, NDK, and Gradle", each with an "Installed with Unity (recommended)" choice, and "Unity
  only supports versions of the OpenJDK, SDK, or NDK provided through the Unity Hub"
  ([Customize dependencies](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/android/getting-started/sdksetup/customize-dependencies)).
- "Export Project" writes a Gradle project to "import that into Android Studio"
  ([Export an Android project](https://docs.unity.com/en-us/engine/6000.0/manual/platform-specific/android/building-and-delivering/export-process)).
- Dependencies are declared in XML files and resolved by Gradle. Unity's External Dependency Manager (2026-09-29) "is built on
  a fork of EDM4U" and makes libraries "resolved by the relevant system (Gradle, CocoaPods, or Swift Package Manager)"
  ([Unity's announcement](https://unity.com/blog/external-dependency-manager)).

**Verified:** Unity runs Gradle for every Android build; it installs and pins the JDK, SDK, NDK and Gradle; it offers Export
Project; it resolves dependencies through Gradle. **What we take:** the editor-managed, pinned toolset and the Export option.
**What differs:** we keep S30's Gradle-free repack for the common case, because it is already built and much faster (D1).

## 5. Requirements

### Functional — tools

- **R1. Managed Android tools.** The editor installs each tool the first time a build needs it, under
  `<user-data>/jasperengine/toolchains/android/`. Each is a pinned version verified by its sha256, shown with its size, and
  installed after the user agrees in a dialog. Pins live in one description file, `tools/toolchains/android.json` (new),
  which CI and the Android image read too:
  - **SDK command-line tools,** Google's `commandlinetools-<os>` zip at its pinned revision. The user accepts the SDK licences
    in the editor's dialog, which runs `sdkmanager --licenses` with the user's answers and never answers for the user.
  - **Through `sdkmanager`:** `build-tools;35.0.0`, `platforms;android-<targetSdk>`, `ndk;28.2.13676358`, `cmake;3.22.1`.
  - **JDK:** Temurin 21, matching `docker/android.Dockerfile`, from Adoptium's release with its published sha256.
  - **Gradle:** 9.6.0, the wrapper's version. The wrapper gains `distributionSha256Sum`, and the editor runs it with
    `GRADLE_USER_HOME` in its cache. This one is needed only by the Gradle route (R7).

  A user's own SDK, JDK or Gradle is used only when chosen in Preferences > External Tools, as Unity's "Installed with
  Unity" choice. The build then says that it is unpinned.
- **R2. Route.** `chooseBuildMethod` (S30 R5) classifies the NativeNeeds reasons:
  - **Fast route:** C++ scripts, C++ native plugins, `ProjectBuild.cmake`, forced Compile.
  - **Gradle route:** Java/Kotlin plugins, plugin libraries, plugin resources and R8 rules, Gradle dependencies,
    repositories and properties, `tools:` manifest rules.

  A project with any Gradle-route reason takes the Gradle route. No Android reason sends a user to Android Studio any more.
  Build Settings shows the route and its reasons.

### Functional — the native library (both routes)

- **R3. Native build per ABI.** For each ABI in Project Settings, the editor configures `engine/CMakeLists.txt` with the NDK's
  `android.toolchain.cmake`, `ANDROID_ABI`, `ANDROID_PLATFORM=android-<minSdk>` and `ANDROID_STL=c++_shared`
  ([NDK CMake guide](https://developer.android.com/ndk/guides/cmake), "Command Line"). These are the arguments the Gradle
  template passes. Then:
  - with S102's archive for that ABI, it configures in S102 R7's prebuilt mode and compiles only the game's units;
  - otherwise, it uses a shared compile tree per ABI under `<cache>/jasperengine/compile-builds/`, whose S33 key gains the
    ABI, the NDK revision and `minSdk`.

  Each ABI yields `libjasperengine-android.so` with S30's release link: export map, ThinLTO, `--icf=safe`, 16 KB pages on
  the 64-bit ABIs.
- **R4. Prefab dependencies.** GameActivity's and Swappy's native static libraries and headers come from S102's Android
  archive. The archive build takes them from the AAR versions the template pins, and records their versions and sha256 in
  `enginelib-info.json`. Their notices are staged as today (S30 R27).
- **R5. Symbols.** Each library is stripped into the package. Its unstripped copy goes into the build's symbols (S30 R23),
  and a release AAB carries the native debug metadata Play accepts.

### Functional — the fast route

- **R6. Package.** The editor runs S30 R13's steps on the player template of the build's variant. The one difference: each
  `lib/<abi>/libjasperengine-android.so` is the one R3 built, beside the NDK's `libc++_shared.so`. Everything else is
  unchanged: package formats, signing, alignment, the payload validator and the atomic output (S30 R7).

### Functional — the Gradle route

- **R7. Headless Gradle.** The editor writes a Gradle project into the build's cache, made from the same template as Export
  as project, with two differences:
  - the `app` module takes R3's libraries as `jniLibs` instead of running `externalNativeBuild`, so no engine source is
    compiled by Gradle;
  - the project's plugins, libraries, dependencies, repositories, properties and manifest additions are written in as
    `NativeExportAndroid` writes them for the exported project today.

  It runs `gradlew bundleRelease` or `assembleRelease` (and the Debug equivalents) with R1's JDK and Gradle, without a
  daemon that outlives the build, with `GRADLE_USER_HOME` in the editor's cache, and with the build's own cancel. Gradle's
  output streams to the Console. Its errors go into the build result with file and line where Gradle gives them.
- **R8. Output.** The APK or AAB that Gradle writes goes through the same payload validator, signing check and atomic swap as
  the fast route. Build And Run is the same.
- **R9. Network.** The first Gradle-route build downloads the dependencies the project declares. Later builds use the cache,
  and an offline build that has everything cached succeeds. A dependency that cannot be fetched fails with its Maven
  coordinates and the repository tried.

### Functional — Export as project

- **R10. Export as project** (Build Settings, CLI `export`, MCP `build_project mode: source`) keeps writing today's Android
  Studio project, with `externalNativeBuild` compiling the engine. When S102's rules hold, it links the archive instead.

### Editor UX

- **R11.** Build Settings for Android shows a Build Method row: "Prebuilt player", "Compile in the editor" or "Compile in the
  editor with Gradle: <reason>". It sits next to S102's Engine Library row and an **Export as project** button. The tool
  checklist lists each R1 tool with Installed, or Install (size).

### Agent UX

- **R12.** `build --platform android` prints `method: compile`, `android_route: repack|gradle`, `engine_library: ...` and the
  ABIs built. MCP `build_project` returns the same keys in `structuredContent`. When a tool is missing, its `next` names the
  CLI command that installs it, `jasperengine-editor toolchains install android` (new, shared with S102's toolchains). Any
  new MCP tool or parameter follows `docs/mcp/conventions.md`, an eval case and `tools/mcp/budget.json`.

### Performance

- **R13. Fast route.** With S102's archive installed, an arm64-v8a release build of `tools/fixtures/prefab-runtime` takes at
  most 3 min on 8 cores, the first ThinLTO link included (estimated; measured in AC6). A rebuild after a script edit takes at
  most 60 s.
- **R14. Gradle route.** A rebuild with warm Gradle caches takes at most 2 min more than the fast route on the same project.
  The first build's dependency download is reported separately (AC6).

### Data & compatibility

- **R15.** New keys: none in `project.yaml`. `tools/toolchains/android.json` (new) and the wrapper's
  `distributionSha256Sum` are repository files. Old projects build as before, now in the editor.

## 6. Design constraints & decisions

- **D1. A Gradle-free fast route plus a managed Gradle** (option (a) of the round 2 question).
  - **Why keep the repack.** It exists (S30 R13), CI tests it (S30 AC7), and it needs no JVM build. S30 budgets a prebuilt
    Android build at ≤ 20 s, against minutes for a Gradle build that configures the project, starts a JVM and resolves
    plugins. Most C++ games change nothing on the Java side, so they keep that speed.
  - **Why Gradle for the rest.** Maven resolution, Kotlin compilation and the manifest merger are Gradle's and AGP's
    specialities. Reimplementing them is how a build drifts from what Android Studio would produce. Unity, which always
    runs Gradle, shows that a pinned, editor-managed Gradle works for users who never open Android Studio.
  - **Why not always Gradle** (option (b)). It would be one route, but every C++ build would pay Gradle's start-up and the
    JVM. Option (a)'s cost is two routes. That cost is bounded: both share R3's native step and the packaging checks, and
    AC3 compares their outputs.
- **D2. The same CMake call as the template.** The ABI list, the STL and `minSdk` come from one source that `build.gradle` and
  the editor both read (R3, §8). The exported project, the fast route and the Gradle route compile the same native code.
- **D3. Prefab without the prefab tool.** We consume two fixed AAR versions. Extracting their static libraries into S102's
  archive at CI time is simpler than running Google's prefab CLI on the user's machine.
- **D4. Everything pinned, nothing silently picked up.** This is S102 R5's rule for toolchain reasons: a missing or
  wrong-version tool is offered for install, and the build never quietly takes another tool from PATH. A user's own tool
  is used only when chosen in Preferences (R1).

## 7. Acceptance criteria

- **AC1. Fast route, no Gradle.** A CI job (`tools/ci/android_ac7.sh`'s approach) runs with a Gradle stand-in that fails if
  run, and with the tools the editor installed from `android.json` into an empty home. It builds
  `tools/fixtures/prefab-runtime` with `--platform android` in each package format, and the Gradle stand-in never runs.
  Then:
  - `apksigner verify`, `zipalign -c -P 16 4` and `bundletool validate` pass;
  - `unzip -l` shows the selected ABIs;
  - the game's library is 16 KB aligned on the 64-bit ABIs.
- **AC2. Prebuilt and local.** The AC1 build runs once with S102's Android archive (Ninja's log shows only the game's units)
  and once with `--engine-library local`. Both pass AC1.
- **AC3. Behaviour and parity.** For each AC2 build, and for a Gradle-route build of the same fixture, the x86_64 APK passes
  the emulator check with `--relaunch` (`tools/android-emulator-test.sh --forbid E/JasperEngine`). Its frames match the
  Export-as-project build of the same commit (built by CI with `gradlew`), at S30 AC5's bar.
- **AC4. Gradle route, nothing preinstalled.** The job runs in a container with no system JDK, Gradle, Android Studio or SDK
  (`! command -v java gradle sdkmanager`). It builds a fixture that has:
  - a Kotlin plugin class and a Java plugin class;
  - a local `.aar` with a resource and a `jni/arm64-v8a` library;
  - one Maven dependency;
  - a manifest with a `tools:replace` rule.

  The editor installs R1's tools, and Gradle builds an AAB and an APK. On the emulator, the Kotlin and Java plugins are
  called through the native bridge and log their results. A second build with the network off succeeds from the cache. An
  unresolvable dependency fails with its coordinates.
- **AC5. Routes and refusals.** `BuildMethod.*` editor tests and `test_build_method.py`:
  - every NativeNeeds Android reason maps to its route (R2);
  - no reason produces the Android Studio message;
  - a missing tool produces its install action;
  - a tool of another version is not used unless chosen in Preferences;
  - a tampered tool archive is refused, with no partial install.
- **AC6. Payoff.** `tools/perf/build-bench.sh` scenario `android-compile` on server F records:
  - R13's times;
  - R14's warm Gradle-route time;
  - the first Gradle-route build with its download;

  all against the Export-as-project `gradlew` build of the same fixture.

## 8. Dependencies & conflicts

- Depends on S102 (the Android archive with the prefab libraries, R4; S102 R5's toolchain rule) and S30 R13.
- Merge hotspots:
  - `editor/ExporterPrebuilt.cpp` (method and route);
  - `editor/Exporter.cpp` (the key, `NativeExportAndroid`);
  - `editor/util/NativeNeeds.cpp`;
  - `engine/workspaces/androidstudio/` (the wrapper checksum, the shared CMake arguments file);
  - `docker/android.Dockerfile` (reads `android.json`);
  - `tools/ci/android_ac7.sh` and the Android player jobs.

## 9. Risks & defaults

- **Two routes drift apart** (D1). Default: R3's native step and the packaging checks are shared, and AC3 compares the fast
  route, the Gradle route and the exported project on the same frames.
- **The template's CMake call and the editor's drift apart** (D2). Default: one new file,
  `engine/workspaces/androidstudio/cmake-args.txt`, that `build.gradle` and the editor both read.
- **Build time for four ABIs.** Each ABI links with ThinLTO. Default: Build Settings shows the ABIs and their cost, and a
  Development Build defaults to one ABI (the device's, or arm64-v8a).
- **Gradle-route network failures** (Maven outages, corporate proxies). Defaults:
  - the proxy settings of Preferences pass to Gradle;
  - the error names the coordinates and repository;
  - cached dependencies keep offline builds working.
- **Licence acceptance.** The Android SDK licences are accepted by the user in the editor's dialog, never by the editor on
  the user's behalf. CI accepts them in its own image, as it does today.
- **Tool download size** (estimated): command-line tools about 0.15 GB, the NDK about 0.7 GB, Temurin 21 about 0.2 GB,
  Gradle 9.6.0 about 0.2 GB plus its caches. Default: each on demand, with its size shown, and Gradle only for the Gradle
  route.

## Deviations

- **(a) S30 R13's "Requirements on the user's machine" become editor-installed tools** (R1). A JDK, build-tools and the platform
  are no longer something the user installs.
- **(b) The first draft's phase 2 (our own `javac` and `d8` route for Java plugins and local AARs) is dropped.** The Gradle
  route covers it, with Kotlin, Maven and manifest merging, as the user asked in round 2.
