// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// What Project Settings holds, one struct per page or platform (project.yaml). ProjectSettings.h only
// names them: a source that reads or writes a field includes this one.

#pragma once

#include "ShippingTypes.h"
#include "export/SizeBudgetRow.h"
#include "platform/WindowsCodeSigning.h"
#include "render/RenderUtil.h"
#include "shadercost/TargetGpu.h"
#include "util/ApplePrivacy.h"
#include "util/PlatformRules.h"
#include "vcs/VcsTypes.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor{

    // Input > Touch Screens on Linux
    enum class LinuxTouch { NotChosen, MouseClick, Touches };

    // project.yaml versionControl (docs/specs/S29-version-control.md R7, R21, D2); MCP
    // editor.vcs.provider, editor.vcs.lfs, editor.vcs.lock_scenes
    struct VcsProjectSettings {
        vcs::ProviderChoice provider = vcs::ProviderChoice::Auto;
        // the generated .gitattributes stores the binaries in Git LFS, lockable
        bool lfs = false;
        // ... and scenes and prefabs lockable too (a lock on a file that is not an LFS object
        // depends on the server)
        bool lockScenes = false;

        bool operator==(const VcsProjectSettings& other) const {
            return provider == other.provider && lfs == other.lfs && lockScenes == other.lockScenes;
        }
        bool operator!=(const VcsProjectSettings& other) const { return !(*this == other); }
    };

    // the 3D world capacity (project.yaml physics3DWorld; physics3D is the 3D physics switch); defaults = PhysicsSystem's
    struct Physics3DWorldSettings {
        unsigned int maxBodies = 8192;
        unsigned int maxBodyPairs = 8192;
        unsigned int maxContactConstraints = 8192;

        bool operator==(const Physics3DWorldSettings& other) const {
            return maxBodies == other.maxBodies && maxBodyPairs == other.maxBodyPairs && maxContactConstraints == other.maxContactConstraints;
        }
        bool operator!=(const Physics3DWorldSettings& other) const { return !(*this == other); }
    };

    // Project Settings > Physics / Physics 2D > Queries Hit Triggers (project.yaml physicsQueries,
    // written only when one is off): what QueryTriggerInteraction.USE_GLOBAL means in each world
    struct PhysicsQuerySettings {
        bool hitTriggers3D = true;
        bool hitTriggers2D = true;

        bool operator==(const PhysicsQuerySettings& other) const {
            return hitTriggers3D == other.hitTriggers3D && hitTriggers2D == other.hitTriggers2D;
        }
        bool operator!=(const PhysicsQuerySettings& other) const { return !(*this == other); }
    };

    // Project Settings > Physics 2D > New Scenes (project.yaml physics2DNewScenes, written only when one
    // is on): the 2D world settings a scene created in this project starts with. A project without the
    // key (every project before it) makes its new scenes as before: off, like its existing ones; a new
    // project writes both on (docs/specs/physics2d-new-scene-defaults.md)
    struct Physics2DNewSceneSettings {
        bool continuousChains = false;
        bool continuousPairs = false;

        bool operator==(const Physics2DNewSceneSettings& other) const {
            return continuousChains == other.continuousChains && continuousPairs == other.continuousPairs;
        }
        bool operator!=(const Physics2DNewSceneSettings& other) const { return !(*this == other); }
    };

    // project.yaml held an older editor's Project Settings > Input (Unity's Input Manager as a flat
    // list, `input: {version: 1, actions: [...]}`): its actions as the Input Manager map of an
    // .inputactions asset (InputManagerFormat), written into the assets directory when the
    // project loads; project.yaml points to the asset once it is saved
    struct InputActionsMigration {
        bool pending = false;               // the asset is still to be written
        std::filesystem::path asset;        // project-relative
        std::string text;                   // the asset's text
        size_t actions = 0;                 // how many actions it converted
        bool reused = false;                // an earlier load wrote it already (kept as it is now)
    };

    // T1 R67: a Paint by Rules row
    struct TerrainPaintRule {
        int layer = 0;                  // -1: the base
        bool useSlope = false;
        float slopeMin = 0.0f;          // degrees
        float slopeMax = 90.0f;
        bool useHeight = false;
        float heightMin = 0.0f;         // 0-1 of Terrain Height
        float heightMax = 1.0f;
        bool invert = false;
        float opacity = 1.0f;
        float noise = 0.0f;
    };

    struct TerrainEditorSettings {
        int brushMode = 0;           // TerrainBrushMode::Raise
        int brushShape = 0;          // TerrainBrushShape::Circle
        int brushFalloff = 0;        // TerrainBrushFalloff::Smooth
        float brushSize = 4.0f;
        float brushStrength = 0.3f;  // normalized flow per second at full falloff
        float brushRotation = 0.0f;  // degrees, turns the brush mask
        std::string brushMaskPath;   // grayscale falloff, and the Stamp brush's relief
        float flattenHeight = 0.5f;
        int terraceSteps = 8;
        float noiseSize = 4.0f;      // width of one noise feature in world units
        int heightMapResolution = 512;
        int blendMapResolution = 512;
        int densityMapResolution = 512;
        bool normalizeBlendPaint = true;
        bool heightMapStartAtMiddle = true;
        bool flattenPickOnStroke = true;
        std::string placeAssetPath;
        bool placeInstanced = true;      // one draw per asset instead of one entity per object
        bool placeAsTree = true;         // T5: Paint Trees' Place As; placeInstanced is what GameObject means
        float placeSpacing = 2.0f;
        float placeMinScale = 1.0f;      // 1.0 keeps the scale the model file authored
        float placeMaxScale = 1.0f;
        float placeRotationJitter = 1.0f;
        float placeAlignToNormal = 0.0f;

        bool paintUseMask = false;       // restrict texture paint to a slope and height range
        bool filterAllTools = false;     // T1 R66: the Slope Filter reaches every map tool
        std::vector<TerrainPaintRule> paintRules;   // T1 R67
        int paintRulesSeed = 0;
        bool slopeFilterInvert = false;  // T1 R66: the Slope Filter keeps slopes outside its range
        bool heightFilterInvert = false; // and heights outside the height range
        float paintMinSlope = 0.0f;      // degrees
        float paintMaxSlope = 90.0f;
        float paintMinHeight = 0.0f;     // normalized against the terrain maxHeight
        float paintMaxHeight = 1.0f;
        bool pressureStrength = true;    // T1 R37: a pen's pressure scales the brush's strength
        bool pressureSize = false;       // and its size

        std::string generateGraph;       // the Generate section's graph: "preset:<id>", an assets-relative path, or nothing yet (T2 R60)
        uint32_t generateSeed = 1;
    };

    // Manual picks on top of the shaders every export mode collects from the scenes
    struct ShaderOverrides {
        std::set<ShaderKey> additions;
        std::set<ShaderKey> exclusions;
    };

    struct SourceCodeExportSettings {
        std::set<ShaderBackend> graphicBackends;
        bool graphicBackendsConfigured = false;
    };

    struct DesktopExportSettings {
        ShaderBackend graphicBackend = ShaderBackend::GLCore;
        bool graphicBackendConfigured = false;
    };

    struct ApplicationSettings {
        std::string name;  // empty = project name
        std::string identifier = "com.yourcompany.project";
        // Whether a prebuilt iOS or macOS game without a Bundle Identifier of its own takes `identifier`, as a source
        // export does. A project without the key (project.yaml appleUsesPlayerIdentifier) is older: it stays the com.jasperengine.<name> it shipped as, since
        // another identifier is another app to a phone and a store. New projects write true
        bool identifierOnApple = false;
        std::string version = "1.0";
        unsigned int build = 1;  // Apple build number and Android version code
        // Plain http:// to hosts other than localhost (Http, every platform and the editor's
        // Play); exports set Android cleartext and iOS/macOS ATS to match
        bool allowInsecureHttp = false;
        // Unity's Microphone Usage Description: set, the game may use the microphone on every platform
        // (exports add RECORD_AUDIO, NSMicrophoneUsageDescription with this text, macOS's audio-input
        // entitlement); empty, every Microphone call answers not_declared, the editor's Play too
        std::string microphoneUsageDescription;
        // The browser's echo cancellation, noise suppression and automatic volume on the web's
        // microphone; every other platform records it unprocessed. Empty: never chosen, a project
        // that declared the microphone before this setting existed, whose web game always had them.
        // Declaring the microphone chooses off (player.microphone_usage_description)
        std::optional<bool> microphoneVoiceProcessing;
        bool isMicrophoneVoiceProcessing() const { return microphoneVoiceProcessing.value_or(!microphoneUsageDescription.empty()); }
    };

    // Player > Resolution and Presentation, shared by every platform: Unity's Default
    // Orientation and Allowed Orientations for Auto Rotation (Android's screenOrientation, the
    // iOS Info.plist), the initial Screen.sleepTimeout and Engine.targetFrameRate. The project's
    // VSync setting gives the initial Engine.vSyncCount.
    struct PresentationSettings {
        ScreenOrientation defaultOrientation = ScreenOrientation::AutoRotation;
        // PlatformRules::orientationBit of each; a fixed default is always in it
        uint8_t allowedOrientations = PlatformRules::DEFAULT_ALLOWED_ORIENTATIONS;
        bool keepScreenOn = true;
        // -1 = the platform's rate
        int targetFrameRate = -1;
        // Engine.onPauseRequested on a focus loss, an app pause or the gamepad's disconnect while no menu shows
        bool pauseOnFocusLoss = false;
        // desktops: a game out of focus or out of sight keeps running; off, it pauses as on phones and the web
        bool runInBackground = true;

        // the allowed set with a fixed default in it, never empty
        uint8_t effectiveAllowedOrientations() const;

        bool operator==(const PresentationSettings& other) const {
            return defaultOrientation == other.defaultOrientation && allowedOrientations == other.allowedOrientations
                && keepScreenOn == other.keepScreenOn && targetFrameRate == other.targetFrameRate
                && pauseOnFocusLoss == other.pauseOnFocusLoss && runInBackground == other.runInBackground;
        }
        bool operator!=(const PresentationSettings& other) const { return !(*this == other); }
    };

    // Project Settings > Localization (docs/specs/S87-title-localisation-interchange.md R64, D3;
    // game-ui-localization.md R6, R14, R30): the languages the game ships (empty: every language of
    // every String Table and title) and the default one ("": the first of `languages`, else "en");
    // whether the game remembers the player's choice, and fonts per language (HTML and Text fallbacks)
    struct LocalizationSettings {
        std::vector<std::string> languages;     // BCP 47, canonical case
        std::string defaultLanguage;
        bool rememberLanguage = true;
        // the namespace a key without one reads (game-ui-localization.md R1, D-15); "": the only String Table
        std::string defaultTable;
        std::map<std::string, std::vector<std::string>> fonts;     // language -> font asset paths

        // the default with its fallbacks applied ("" -> the first language, else "en")
        std::string effectiveDefault() const { return !defaultLanguage.empty() ? defaultLanguage : !languages.empty() ? languages.front() : "en"; }
        bool operator==(const LocalizationSettings& other) const {
            return languages == other.languages && defaultLanguage == other.defaultLanguage && rememberLanguage == other.rememberLanguage &&
                   defaultTable == other.defaultTable && fonts == other.fonts;
        }
        bool operator!=(const LocalizationSettings& other) const { return !(*this == other); }
    };

    // Project Settings > Dialogue (docs/specs/dialogue-graphs.md R23, R31): the handler prefixes, variables
    // and speakers dialogues use, for the editor's completion and lint; the variables' defaults also
    // reach Play and games (je-dialogue.json). All default empty: an older project writes nothing.
    struct DialogueSettings {
        struct Prefix {
            std::string name;           // "quest"
            std::string description;
            std::string hint;           // the arguments ("quest id")
            bool operator==(const Prefix& other) const { return name == other.name && description == other.description && hint == other.hint; }
        };
        struct Variable {
            std::string name;           // without '$'
            std::string type = "number";    // number | bool | string
            std::string defaultValue;   // as typed: "10", "true", "Ana"
            std::string description;
            bool operator==(const Variable& other) const {
                return name == other.name && type == other.type && defaultValue == other.defaultValue && description == other.description;
            }
        };
        struct Speaker {
            std::string id;             // as lines name it
            std::string displayKey;     // the String Table key of its shown name ("" = speakers.<id>)
            bool operator==(const Speaker& other) const { return id == other.id && displayKey == other.displayKey; }
        };
        std::vector<Prefix> actionPrefixes;
        std::vector<Prefix> conditionPrefixes;
        std::vector<Variable> variables;
        std::vector<Speaker> speakers;

        bool empty() const { return actionPrefixes.empty() && conditionPrefixes.empty() && variables.empty() && speakers.empty(); }
        bool operator==(const DialogueSettings& other) const {
            return actionPrefixes == other.actionPrefixes && conditionPrefixes == other.conditionPrefixes && variables == other.variables &&
                   speakers == other.speakers;
        }
        bool operator!=(const DialogueSettings& other) const { return !(*this == other); }
    };

    // Name, identifier, version and build below are overrides: empty (or 0)
    // means the ApplicationSettings value.

    // An Info.plist value of the native plugin settings (ios.plist_entries, macos.plist_entries):
    // a string, a boolean, a number or a list of strings
    struct NativePlistValue {
        enum class Kind { String, Bool, Integer, Real, StringArray };
        Kind kind = Kind::String;
        std::string text;                   // String
        bool flag = false;                  // Bool
        long long integer = 0;              // Integer
        double real = 0.0;                  // Real
        std::vector<std::string> items;     // StringArray
        bool operator==(const NativePlistValue& other) const {
            if (kind != other.kind) return false;
            switch (kind) {
                case Kind::String: return text == other.text;
                case Kind::Bool: return flag == other.flag;
                case Kind::Integer: return integer == other.integer;
                case Kind::Real: return real == other.real;
                case Kind::StringArray: return items == other.items;
            }
            return false;
        }
        bool operator!=(const NativePlistValue& other) const { return !(*this == other); }
    };

    // A CocoaPod of the iOS export's Podfile (ios.cocoapods)
    struct NativeCocoaPod {
        std::string name;       // "Google-Mobile-Ads-SDK"
        std::string version;    // "~> 11.0"; "" = any
        std::string source;     // a spec repository URL; "" = the CocoaPods trunk
        bool operator==(const NativeCocoaPod& other) const { return name == other.name && version == other.version && source == other.source; }
    };

    // A Swift package of the iOS export (ios.swift_packages): up to the next major version
    struct NativeSwiftPackage {
        std::string url;                    // "https://github.com/RevenueCat/purchases-ios"
        std::string version;                // minimum version, "4.0.0"
        std::vector<std::string> products;  // linked into the iOS target, e.g. {"RevenueCat"}
        bool operator==(const NativeSwiftPackage& other) const { return url == other.url && version == other.version && products == other.products; }
    };

    struct WebProjectSettings {
        std::string applicationName;
        std::filesystem::path favicon;
        std::filesystem::path customHtmlShell;
        std::string headInclude;
        bool resizeCanvasToWindow = true;
        bool hideEmscriptenUI = false;
        // native plugins (web.script_urls): <script src> in <head>, before plugins/native/web/*.js
        std::vector<std::string> scriptUrls;
        // the page's viewport covers the whole screen (viewport-fit=cover): the canvas reaches
        // under a phone's notch and env(safe-area-inset-*) reports it (Screen.safeArea)
        bool viewportFitCover = true;
        // the page shows through where the scene's background colour has an alpha below 1; off, the
        // game is as solid as on every other platform. Empty (off): a project made before the setting,
        // which was see-through and whose developer has not chosen yet
        std::optional<bool> transparentCanvas;
        // one notch of the mouse wheel is 1, as on desktop; off: 4. Empty (off): a project made before
        // the setting, whose web game was tuned to 4
        std::optional<bool> oneStepPerWheelNotch;
        // the game draws at the screen's own pixels, up to this many a side for one of the page's. Empty
        // (1): a project made before the setting, whose web game the browser enlarges on dense screens
        static constexpr float NEW_PROJECT_MAX_PIXEL_RATIO = 2.0f, PIXEL_RATIO_LIMIT = 4.0f;
        std::optional<float> maxPixelRatio;
        // the browser smooths the edges of a scene drawn straight to the canvas, which no other platform does.
        // Empty (on): a project made before the setting
        std::optional<bool> canvasAntialiasing;
        // MB of WebAssembly memory at 90 % of which the game gets its low-memory warning; 0: 768 on
        // phones and tablets, elsewhere all a page may have
        static constexpr unsigned int maxMemoryBudgetMB = 2048;
        unsigned int memoryBudgetMB = 0;
    };

    struct LinuxProjectSettings {
        std::string applicationName;
        std::string comment;
        std::string categories = "Game;";
    };

    struct WindowsProjectSettings {
        std::string productName;
        std::string companyName;
        std::string fileVersion;
        std::string productVersion;
        WindowsCodeSigning signing;
    };

    struct MacOSProjectSettings {
        std::string applicationName;
        std::string bundleIdentifier;
        std::string versionName;
        std::string buildNumber;
        std::filesystem::path icon;
        bool highDpi = true;
        // native plugins (macos.plist_entries, macos.frameworks): merged into Info.plist, linked
        std::map<std::string, NativePlistValue> plistEntries;
        std::vector<std::string> frameworks;   // "StoreKit"; "Name?" = weak
    };

    struct IOSProjectSettings {
        std::string applicationName;
        std::string bundleIdentifier;
        std::string versionName;
        std::string buildNumber;
        std::filesystem::path icon;
        bool hideStatusBar = true;
        bool hideHomeIndicator = true;
        bool supportsHighRefreshRate = true;
        // S30: the team that signs a device build, and the archive's export method
        std::string teamId;
        std::string exportMethod = "development";   // development, ad-hoc, app-store
        // native plugins (ios.*): what SDKs need from the Xcode project
        std::map<std::string, NativePlistValue> plistEntries;   // merged into Info.plist (replacing keys)
        std::string plistXml;              // raw <key>..</key><value> pairs appended to the top dict
        std::vector<std::string> frameworks;   // system frameworks linked: "StoreKit"; "Name?" = weak
        std::vector<NativeCocoaPod> cocoapods;  // workspaces/xcode/Podfile
        std::vector<NativeSwiftPackage> swiftPackages;
        std::string entitlementsXml;       // the <dict> body of ios/JasperEngine.entitlements
        std::string deploymentTarget = "15.0";   // IPHONEOS_DEPLOYMENT_TARGET, at least 15.0
    };

    // Android INTERNET permission: Auto adds it when the exported Lua or C++ uses HTTP or sockets (or the
    // permission is ticked), Require always adds it (Unity's Internet Access)
    enum class AndroidInternetAccess {
        Auto,
        Require
    };

    struct AndroidProjectSettings {
        std::string applicationName;
        std::string packageName;
        unsigned int versionCode = 0;
        std::string versionName;
        std::filesystem::path launcherIcon;
        std::filesystem::path adaptiveIconForeground;
        std::filesystem::path adaptiveIconBackground;
        // the lowest API level a build declares: the prebuilt engine libraries are built for it, and a 32-bit one links
        // only at its level or higher (engine/cmake/JasperEngineLibrary.cmake). A project of an older editor that stores
        // a lower minSdk loads unchanged and builds at this one (W-ANDROID-MIN-SDK)
        static constexpr unsigned int MIN_SDK_FLOOR = 24;
        unsigned int minSdk = MIN_SDK_FLOOR;
        unsigned int targetSdk = 36;
        // the orientation comes from PresentationSettings (Player > Resolution and Presentation)
        bool abiArmeabiV7a = true;
        bool abiArm64V8a = true;
        bool abiX86_64 = true;
        std::set<std::string> permissions;
        AndroidInternetAccess internetAccess = AndroidInternetAccess::Auto;
        bool allowBackup = true;
        bool fullscreen = true;
        // End Process On Quit: a game that quit (Engine.quit) ends its process once its engine run has
        // ended, so the next launch starts in a new one (MainActivity, jasperengine.endProcessOnQuit)
        bool endProcessOnQuit = true;
        // S30: a prebuilt player's package (androidFormatName: aab, the default; apk-per-abi; or
        // apk, the universal APK of every selected ABI), and the release keystore (its passwords
        // are never saved: the build asks, or JASPER_ANDROID_KS_PASS / JASPER_ANDROID_KEY_PASS);
        // no keystore: the debug one (~/.android/debug.keystore)
        std::string packageFormat = "aab";
        std::filesystem::path keystorePath;
        std::string keystoreAlias;
        // Debug Package Suffix (android.debugPackageSuffix): the debug package's applicationIdSuffix
        // (".debug"), so it installs beside the release one; a prebuilt build signed with the
        // debug key takes it too
        std::string debugPackageSuffix;
        // Debug Symbols (android.debugSymbols): the native debug metadata a release App Bundle carries for Google
        // Play: full (function names, files and lines), symbol_table (function names) or none
        // (export/AndroidNativeBuild.h). The build keeps the full symbols beside it whatever this says.
        std::string debugSymbols = "full";
        // native plugins (android.*): what SDKs need from the Gradle project
        std::vector<std::string> gradleDependencies;   // "group:name:version" -> implementation; other text verbatim
        std::vector<std::string> gradleRepositories;   // Maven repository URLs
        std::vector<std::string> gradleProperties;     // "key=value" lines of gradle.properties
        // Gradle plugins (android.gradle_plugins, S103 R7): "plugin.id:version", applied to the app module
        std::vector<std::string> gradlePlugins;
        std::vector<std::string> extraPermissions;     // full names: "com.google.android.gms.permission.AD_ID"
        std::string manifestXml;               // raw XML inside <manifest>, before <application>
        std::string manifestApplicationXml;    // raw XML inside <application>
        // Allowed Signing Certificates (content-bundles R61): the SHA-256 digests (64 hex characters)
        // of the certificates a protected build may be installed with
        std::vector<std::string> allowedSigningCertificates;

        bool operator==(const AndroidProjectSettings&) const = default;
    };

    // Project Settings > Player > Build > Asset Stripping (docs/specs/S98-editor-tooling-gaps.md
    // REQ-8, project.yaml export.assetStripping, export.alwaysInclude, export.exclude). Ship All
    // Assets is what a project without the keys did; new projects strip (D3). The lists hold
    // project-relative globs (editor/export/AssetStripping.h); Exclude wins over Always Include.
    enum class AssetStrippingMode { ShipAll, ReferencedOnly };

    struct AssetStrippingSettings {
        AssetStrippingMode mode = AssetStrippingMode::ShipAll;
        std::vector<std::string> alwaysInclude;
        std::vector<std::string> exclude;

        bool operator==(const AssetStrippingSettings& other) const {
            return mode == other.mode && alwaysInclude == other.alwaysInclude && exclude == other.exclude;
        }
        bool operator!=(const AssetStrippingSettings& other) const { return !(*this == other); }
    };

    // Project Settings > Player > Logging (project.yaml "playerLogging"). The defaults are what
    // games did before: everything from Info on to the platform log, no file, no backtraces.
    struct PlayerLoggingSettings {
        std::string level = "info";      // trace, debug, info, warn, error, off
        bool fileLog = false;            // desktop: <userdata>/logs/player.log, 1 MB x 2
        bool backtrace = false;          // errors record their call stack

        bool operator==(const PlayerLoggingSettings& other) const {
            return level == other.level && fileLog == other.fileLog && backtrace == other.backtrace;
        }
    };

    // Project Settings > Player > Crash Handling (project.yaml "playerCrash", docs/crash-diagnostics.md).
    // The defaults are what a game does without the key.
    struct PlayerCrashSettings {
        static constexpr int minHangSeconds = 1;
        static constexpr int maxHangSeconds = 60;

        bool enabled = true;             // the crash handler writes <user data>/crash/reports/...
        bool includeLogTail = true;      // log-tail.txt with the last log lines
        bool dumpWithHeap = false;       // Windows Dump Type: Small (false) or With Heap
        bool hangWatchdog = true;        // Development Builds: the main-thread hang watchdog
        int hangSeconds = 5;             // its threshold
        bool webCrashOverlay = true;     // Web: "The game stopped working. [Reload]"
        static constexpr int maxJournalKiB = 256;
        int journalKiB = 32;             // the Gameplay Journal's ring (0: off)
        bool journalEngineEvents = true; // the engine's own engine.* journal entries

        bool operator==(const PlayerCrashSettings& other) const {
            return enabled == other.enabled && includeLogTail == other.includeLogTail && dumpWithHeap == other.dumpWithHeap &&
                   hangWatchdog == other.hangWatchdog && hangSeconds == other.hangSeconds && webCrashOverlay == other.webCrashOverlay &&
                   journalKiB == other.journalKiB && journalEngineEvents == other.journalEngineEvents;
        }
    };

}
