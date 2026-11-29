# S103 — Android builds with native code, from the editor

**Status.** Proposal for review, the companion of S102 (draft PR #628). Nothing here is implemented.
**Decisions.**
- **Round 1.** The user decided on 2026-11-29 (S102 open question 4): "we need it right from the editor, we need the users to
  stop relying on android studio". S102 R9's follow-up became this spec.
- **Round 2.** The same day, the user asked that Maven dependencies, Kotlin and manifest merging be covered too, with
  "Export as project" kept. Users must never install Android Studio or Gradle themselves. D1 records the design chosen: a
  fast path without Gradle, plus a pinned Gradle run headless by the editor.
- **Round 3.** The user approved a refinement: Gradle runs only when the project's Android dependency set changes. It then
  produces a cached, project-specific player template, and every other build repacks that template without Gradle
  (R7-R11, D5). Ready-made bridges for popular SDKs are out of scope.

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
- **A project with Android SDKs** (Maven dependencies, Gradle plugins such as google-services, AARs, Java or Kotlin plugins,
  manifest rules) runs a pinned Gradle headless, once, whenever its Android dependency set changes. That run produces a
  project-specific player template: our player plus the SDKs, compiled and dexed, with the manifest and resources merged.
  Every other build of that project (scenes, assets, Lua, C++) repacks that template as the fast route does. A Firebase +
  AdMob + RevenueCat game therefore iterates at fast-route speed, and only an SDK change pays for Gradle.

**Export as project** keeps producing the Android Studio project for those who want it.

## 2. Scope

**In scope**
- **The fast route:** the native library per ABI (C++ scripts, C++ native plugins, `ProjectBuild.cmake`), on S102's archive or
  a local engine tree, then S30 R13's repack. Signing, Build And Run, CLI and MCP.
- **The template route:** Java and Kotlin plugin sources, local `.aar`/`.jar` libraries, Maven dependencies and repositories,
  Gradle plugins and their config files, Gradle properties, and manifest merge rules (`tools:`). An editor-managed Gradle
  and JDK build a project template once per dependency-set fingerprint. Each build then repacks the template with the
  native libraries from the fast route's step and the game's content.
- **Managed tools:** the editor installs the Android SDK command-line tools, build-tools, platform, NDK, CMake, a JDK and
  Gradle, each pinned and verified.
- **Export as project:** today's Android Studio project, unchanged.

**Out of scope**
- A Gradle or Maven resolver written by us (D1).
- Ready-made bridges for popular SDKs (Firebase, AdMob, RevenueCat and the like): Lua or C++ bindings that we would write
  and maintain per SDK. The general plugin mechanism (Java/Kotlin plugins, the native bridge, C++ native plugins) stays,
  and is what a project uses to call an SDK.
- R8/ProGuard on the fast route. The template's dex is already shrunk; a template build runs R8 as the template
  configures it.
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
    `GRADLE_USER_HOME` in its cache. This one is needed only to build a template (R8).

  A user's own SDK, JDK or Gradle is used only when chosen in Preferences > External Tools, as Unity's "Installed with
  Unity" choice. The build then says that it is unpinned.
- **R2. Route.** `chooseBuildMethod` (S30 R5) classifies the NativeNeeds reasons:
  - **Fast route:** C++ scripts, C++ native plugins, `ProjectBuild.cmake`, forced Compile.
  - **Template route:** Java/Kotlin plugins, plugin libraries, plugin resources and R8 rules, Gradle dependencies,
    repositories, plugins and properties, Gradle plugin config files, `tools:` manifest rules.

  A project with any template-route reason takes the template route. No Android reason sends a user to Android Studio any more.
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
- **R5. Symbols.** Each library is stripped into the package, with the NDK's `llvm-strip` and the flags of AGP's own strip
  task, so a repacked library equals the one a Gradle build packages (S103 AC7). Its unstripped copy goes into the build's symbols (S30 R23),
  and a release AAB carries the native debug metadata Play accepts.

### Functional — the fast route

- **R6. Package.** The editor runs S30 R13's steps on the player template of the build's variant. The one difference: each
  `lib/<abi>/libjasperengine-android.so` is the one R3 built, beside the NDK's `libc++_shared.so`. Everything else is
  unchanged: package formats, signing, alignment, the payload validator and the atomic output (S30 R7).

### Functional — the template route

- **R7. The dependency-set fingerprint.** It is the sha256 of a canonical JSON document, `android-deps.json`, which the editor
  writes and shows ("Android SDKs" in Build Settings). Each input carries its value or the sha256 of its file:
  - Maven coordinates and versions (`android.gradle_dependencies`) and repositories (`android.gradle_repositories`);
  - Gradle plugins, a new optional key `android.gradle_plugins` (for example `com.google.gms.google-services:4.4.x`), and
    Gradle properties (`android.gradle_properties`);
  - Gradle plugin config files in the Android plugin folder (`google-services.json`, `agconnect-services.json`, and any file
    a listed plugin declares);
  - AARs, JARs, Java and Kotlin sources, plugin resources, `proguard-rules.pro` and `AndroidManifest.xml` in the Android
    plugin folder;
  - the extra manifest entries and merge rules (`android.manifest_xml`, `android.manifest_application_xml`);
  - the per-build settings that act inside Gradle (R10): the application id, `minSdk`, `targetSdk`, permissions and
    features, and the build type (release or Development);
  - the pinned toolchain versions (R1: JDK, Gradle, AGP, build-tools, platform);
  - the engine player version: the editor version, whose player template supplies our own Java classes and resources.

  Nothing else is an input. Scenes, assets, Lua, C++ sources, the native libraries, icons, the label, the version code and
  name, orientation and the ABI selection change no template.
- **R8. Building a template.** When no cached template matches the fingerprint, the editor writes a Gradle project into a
  temporary folder. It is the Export-as-project template, with the project's SDK inputs written in as `NativeExportAndroid`
  writes them today, and with four differences:
  - the `app` module takes stub native libraries as `jniLibs` instead of `externalNativeBuild`. Per ABI, these are a minimal
    `libjasperengine-android.so` (a valid shared library shipped in S102's Android archive, so AGP's strip and packaging
    tasks accept it) and the NDK's `libc++_shared.so`. Gradle then resolves native library name clashes with the
    SDKs' own libraries (`packaging.jniLibs`), and records which entries are ours to replace;
  - the game content is empty, and the install-time asset pack holds one placeholder file;
  - the per-build manifest attributes carry sentinel values (R10);
  - a task, `jasperTemplate`, runs after the variant's resource merge, manifest merge, dex and bundle tasks. It copies their
    outputs into the template, and runs `aapt2` with `--emit-ids` so the template records every resource id. The task is
    written against the pinned AGP 9.4.1. An AGP bump is a toolchain change: it changes the fingerprint, and must pass AC7
    again.

  Gradle runs headless with R1's JDK and Gradle, `--no-daemon`, `GRADLE_USER_HOME` in the editor's cache, the build's own
  cancel, and its output in the Console. Its errors go into the build result with file and line where Gradle gives them. The
  first template build downloads the declared dependencies; later ones use Gradle's cache, and a template build offline
  with everything cached succeeds. A dependency that cannot be fetched fails with its coordinates and the repository
  tried.
- **R9. What a template holds** (`template.json` lists every file with its sha256):
  - **`manifest/AndroidManifest.xml`:** the merged manifest, with the R10 sentinels where the per-build values go.
  - **`res/`:** the merged resources compiled by `aapt2 compile` (`.flat`), `stable-ids.txt` from `--emit-ids`, and `R.txt`.
  - **`dex/classes.dex`, `classes2.dex`, …:** the app's dex files as Gradle wrote them: R8's output for release, D8's for
    Development, which include every R class and the SDKs. Plus R8's `mapping.txt`.
  - **`javares/`:** the Java resources Gradle merged from the SDK jars (`META-INF/*.version`, service files, properties).
  - **`lib/<abi>/`:** every native library the SDKs ship, after Gradle's clash resolution, and the list of our injection slots
    (`libjasperengine-android.so`, `libc++_shared.so`).
  - **`assets/`:** the assets the SDKs ship (models, configuration).
  - **`bundle/`:** `BundleConfig.pb`, and the metadata AGP adds to an AAB's `BUNDLE-METADATA/` (the dependency report Play's
    SDK index reads, the R8 mapping). Plus the asset pack module's manifest.
  - **`template.json`:** the fingerprint, `android-deps.json`, the toolchain and player versions, the build type, the
    sentinels and slots, and the sha256 values.
- **R10. Per-build values.**
  - **Applied without Gradle, by the repack:**
    - the version code and name, with `aapt2 link --version-code/--version-name`;
    - the label, the orientation and the keep-screen-on and fullscreen attributes, written into the merged manifest where
      the sentinels are;
    - the launcher and adaptive icons, compiled per build and linked beside the template's `.flat` files. Icons are
      referenced only by the manifest, never by dex, so their new ids are harmless;
    - the ABI selection, the package format and the signing;
    - the game content and the native libraries.
  - **Forcing a template rebuild, so part of R7's fingerprint:**
    - **the application id:** a merge resolves `${applicationId}` in the SDKs' manifests (provider authorities, for
      example), and google-services picks its client by package name and generates resources from it;
    - **`minSdk` and `targetSdk`:** the merger checks them against every SDK, they change merged attributes, and `minSdk`
      changes D8/R8's desugaring;
    - **permissions and features:** an SDK's `tools:node="remove"` rules act on them;
    - **the build type:** R8 against D8, `debuggable`.
  - **Sentinels.** The template build sets each repack-applied manifest value to a sentinel (`@@JE_LABEL@@`, …). After the
    merge, `jasperTemplate` checks that every sentinel is still where the editor writes it. A sentinel that a merge rule
    replaced or removed (an SDK's `tools:replace="android:label"`, for example) moves that setting into this project's
    fingerprint. Build Settings names the rule. So no SDK rule is ever silently overridden.
- **R11. The repack from a template.** Every build of a template-route project runs these steps, without Gradle:
  1. R3's native libraries go into the template's injection slots, per selected ABI.
  2. `aapt2 link` runs with the template's `.flat` files, the per-build icons, `--stable-ids stable-ids.txt`, the manifest
     with the R10 values written in, `--version-code` and `--version-name`, and `-A` the staged game assets on top of the
     SDK assets. With `--proto-format` it makes an AAB's base module. Stable ids give every template resource the id that
     Gradle's link gave it, so the R constants compiled into the template's dex stay right; AC7 checks this.
  3. The template's dex files are added unchanged and in order. Multidex is native from API 21, the floor of NDK r28, so no
     main-dex list applies. The repack never adds, removes or renumbers a dex file.
  4. The Java resources and the native libraries of the selected ABIs are added, packed as S30 R13 packs them.
  5. **APK:** zipalign `-P 16 -f 4`, then apksigner (v1+v2+v3 below `minSdk` 24), as S30 R13.
  6. **AAB:** the base module zip (`manifest/`, `res/`, `resources.pb`, `dex/`, `lib/`, `root/`, `assets/`) and the asset
     pack modules go to `bundletool build-bundle` with the template's `BundleConfig.pb` and `--metadata-file` for each
     `BUNDLE-METADATA/` entry, then `jarsigner`.
  7. The payload validator, the atomic swap (S30 R7) and Build And Run, as on the fast route.
- **R12. The cache.**
  - **Where:** templates live in `<project>/.jasperengine/android-templates/<fingerprint>/`, next to the project's other
    export caches, so a project's templates never serve another project. The 3 newest are kept; each is estimated at
    20-80 MB.
  - **Invalidation:** a fingerprint change selects or builds another template. Before each use, `template.json`'s sha256
    values are checked, and a mismatch rebuilds the template. An editor update changes the player version input, so it
    rebuilds once.
  - **By hand:** **Rebuild Android Template** in Build Settings, and `build --rebuild-android-template`.
  - **Writes:** a template is written to a temporary folder and renamed into place complete (S03 `renameWithRetry`). A
    failed or cancelled template build leaves the previous template in place, and the build fails with Gradle's error.

### Functional — Export as project

- **R13. Export as project** (Build Settings, CLI `export`, MCP `build_project mode: source`) keeps writing today's Android
  Studio project, with `externalNativeBuild` compiling the engine. When S102's rules hold, it links the archive instead.

### Editor UX

- **R14.** Build Settings for Android shows a Build Method row: "Prebuilt player", "Compile in the editor" or "Compile in the
  editor with Android SDKs: <reason>". It sits next to S102's Engine Library row and an **Export as project** button. An
  **Android SDKs** foldout lists R7's inputs, the cached template's state ("Up to date", or "Rebuilds on next build:
  <changed input>") and Rebuild Android Template. The tool checklist lists each R1 tool with Installed, or Install (size).

### Agent UX

- **R15.** `build --platform android` prints `method: compile`, `android_route: repack|template`, `android_template: cached|built <fingerprint>`, `engine_library: ...` and the
  ABIs built. MCP `build_project` returns the same keys in `structuredContent`. When a tool is missing, its `next` names the
  CLI command that installs it, `jasperengine-editor toolchains install android` (new, shared with S102's toolchains). Any
  new MCP tool or parameter follows `docs/mcp/conventions.md`, an eval case and `tools/mcp/budget.json`.

### Performance

- **R16. Fast route.** With S102's archive installed, an arm64-v8a release build of `tools/fixtures/prefab-runtime` takes at
  most 3 min on 8 cores, the first ThinLTO link included (estimated; measured in AC6). A rebuild after a script edit takes at
  most 60 s.
- **R17. Template route.** A build whose template is cached takes at most 10 s more than the fast route on the same
  project. A template build is reported separately, with its dependency download (AC6).

### Data & compatibility

- **R18.** New keys: `android.gradle_plugins` in `project.yaml` (optional, default empty; no version bump). `tools/toolchains/android.json` (new) and the wrapper's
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
  - **Round 3 narrows Gradle further** (D5): even a project with SDKs repacks on every build, and only an SDK change runs
    Gradle.
- **D2. The same CMake call as the template.** The ABI list, the STL and `minSdk` come from one source that `build.gradle` and
  the editor both read (R3, §8). The exported project, the fast route and the template route compile the same native code.
- **D3. Prefab without the prefab tool.** We consume two fixed AAR versions. Extracting their static libraries into S102's
  archive at CI time is simpler than running Google's prefab CLI on the user's machine.
- **D4. Everything pinned, nothing silently picked up.** This is S102 R5's rule for toolchain reasons: a missing or
  wrong-version tool is offered for install, and the build never quietly takes another tool from PATH. A user's own tool
  is used only when chosen in Preferences (R1).
- **D5. A cached template, not a Gradle build per build** (the user's round 3 refinement).
  - The SDK side of an Android app changes rarely; scenes, Lua and C++ change all day.
  - Splitting the build at the dependency set gives SDK projects the fast route's speed, and keeps Gradle as the one
    implementation of Maven, Kotlin and manifest merging (D1).
  - The split is safe because:
    - the per-build values are only those the repack can apply exactly (R10);
    - the sentinels catch any SDK rule that would interfere;
    - stable ids keep the dex's R constants right;
    - AC7 holds the repack to a full Gradle build, byte for byte where bytes can match.
  - The template is harvested from AGP's task outputs, an internal layout. Pinning AGP (R1) and testing every pin with AC7
    is the price.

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
- **AC4. Template route, nothing preinstalled.** The job runs in a container with no system JDK, Gradle, Android Studio or SDK
  (`! command -v java gradle sdkmanager`). It builds a fixture that has:
  - a Kotlin plugin class and a Java plugin class;
  - a local `.aar` with a resource and a `jni/arm64-v8a` library;
  - one Maven dependency;
  - a manifest with a `tools:replace` rule.

  It also has a `google-services.json` with the google-services plugin. The editor installs R1's tools, Gradle builds the
  template once, and the repack makes an AAB and an APK. Then:
  - on the emulator, the Kotlin and Java plugins are called through the native bridge and log their results;
  - a second build after a Lua and a C++ edit runs no Gradle (a stand-in on PATH would fail) and reuses the template;
  - changing the version code, the label or the icon runs no Gradle;
  - changing the application id, `minSdk` or a Maven version rebuilds the template;
  - with the network off, a rebuild of the same fingerprint succeeds from Gradle's cache;
  - an unresolvable dependency fails with its coordinates.
- **AC5. Routes and refusals.** `BuildMethod.*` editor tests and `test_build_method.py`:
  - every NativeNeeds Android reason maps to its route (R2);
  - no reason produces the Android Studio message;
  - a missing tool produces its install action;
  - a tool of another version is not used unless chosen in Preferences;
  - a tampered tool archive is refused, with no partial install.
- **AC6. Payoff.** `tools/perf/build-bench.sh` scenario `android-compile` on server F records:
  - R16's times;
  - R17's cached-template build time;
  - the template build, with its download;

  all against the Export-as-project `gradlew` build of the same fixture.
- **AC7. Template parity.** For AC4's fixture, in release and Development, the same native libraries and content are built
  two ways:
  - template plus repack (R11);
  - a full Gradle build of the same project: requirement R8's Gradle project with the real libraries as `jniLibs`, the real content,
    and the per-build values set in Gradle, signed with the same key.

  Then, for the APK:
  - the entry lists are equal, signature files aside;
  - `classes*.dex`, `lib/**`, `assets/**` and the Java resources are byte-identical;
  - `aapt2 dump resources` and `aapt2 dump xmltree AndroidManifest.xml` print the same text, so every resource id, value
    and manifest attribute is equal;
  - `apksigner verify` passes on both.

  For the AAB:
  - `bundletool dump manifest`, `dump resources` and `dump config` print the same text;
  - the module entry lists, the dex, `lib/`, `assets/`, `root/` and every `BUNDLE-METADATA/` file are byte-identical;
  - `bundletool build-apks --mode=universal` of each gives APKs that pass the APK comparison above.

  A sentinel test adds an SDK manifest with `tools:replace="android:label"`. The label then moves into the fingerprint, as
  R10 says, and parity still holds.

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

- **Two routes drift apart** (D1). Default: R3's native step and the packaging checks are shared. AC3 compares the fast
  route, the template route and the exported project on the same frames, and AC7 holds the template route to a full
  Gradle build.
- **The template's CMake call and the editor's drift apart** (D2). Default: one new file,
  `engine/workspaces/androidstudio/cmake-args.txt`, that `build.gradle` and the editor both read.
- **Build time for four ABIs.** Each ABI links with ThinLTO. Default: Build Settings shows the ABIs and their cost, and a
  Development Build defaults to one ABI (the device's, or arm64-v8a).
- **Template-build network failures** (Maven outages, corporate proxies). Defaults:
  - the proxy settings of Preferences pass to Gradle;
  - the error names the coordinates and repository;
  - cached dependencies keep offline builds working.
- **AGP's internal task outputs move** (R8, D5). Default: AGP is pinned; an AGP bump changes every fingerprint and must pass
  AC7 before it ships.
- **A template no longer matches what Gradle would build** (an input R7 misses). Defaults:
  - AC7 runs on every nightly;
  - an input found missing is added to R7, which changes every fingerprint and rebuilds every template once;
  - Rebuild Android Template is always available.
- **Licence acceptance.** The Android SDK licences are accepted by the user in the editor's dialog, never by the editor on
  the user's behalf. CI accepts them in its own image, as it does today.
- **Tool download size** (estimated): command-line tools about 0.15 GB, the NDK about 0.7 GB, Temurin 21 about 0.2 GB,
  Gradle 9.6.0 about 0.2 GB plus its caches. Default: each on demand, with its size shown, and Gradle only when a template
  is built.

## Deviations

- **(a) S30 R13's "Requirements on the user's machine" become editor-installed tools** (R1). A JDK, build-tools and the platform
  are no longer something the user installs.
- **(b) The first draft's phase 2 (our own `javac` and `d8` route for Java plugins and local AARs) is dropped.** The template
  route covers it, with Kotlin, Maven and manifest merging, as the user asked in round 2.
- **(c) Round 2's "Gradle builds every SDK project's APK" becomes a template built once per dependency set** (round 3, D5).
  Gradle produces a template, not the shipped package.
