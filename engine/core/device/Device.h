// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef DEVICE_H
#define DEVICE_H

#include "Export.h"
#include "device/DeviceSettings.h"
#include "device/DeviceTypes.h"
#include "device/GpuTierDatabase.h"
#include "util/FunctionSubscribe.h"

#include <cstdint>
#include <optional>
#include <string>

namespace jasperengine {

    enum class Platform;

    // What detection reads (R2): the renderer and backend names, the platform (Engine::Platform
    // as an int), physical memory in MiB (0 unknown) and logical processors
    struct DeviceSpecs {
        std::string gpuName;
        std::string backend;
        int platform = 0;
        int memoryMB = 0;
        int cores = 0;
    };

    struct DeviceDetection {
        bool detected = false;
        DeviceTier tier = DeviceTier::High;
        // "project" (the project's own rule), "device", "name", "family", "vendor" (a database rule) or
        // "heuristic"
        std::string kind;
        // the rule that matched, or the heuristic's input
        std::string rule;
        std::string vendor;
        // one line, as logged: "Adreno (TM) 650, rule family (adreno 6[3-9]\d), tier Medium"
        std::string reason;
        DeviceSpecs profile;
    };

    // What the editor's Game view simulates in Play (set_device_simulation): each part, when set,
    // replaces what the device says
    struct DeviceSimulation {
        std::optional<DeviceTier> tier;
        // whose quality defaults and device tier table apply (Device::getQualityPlatform)
        std::optional<Platform> platform;
        std::optional<ThermalState> thermal;
        // frames per second at most (0: what the platform gives, Engine::applyFramePacing)
        int frameRate = 0;
        // without the GPU features a browser or an old phone may not have (SystemRender::simulateBasicFeatures)
        bool basicGraphics = false;
        bool operator==(const DeviceSimulation& other) const{
            return tier == other.tier && platform == other.platform && thermal == other.thermal && frameRate == other.frameRate &&
                   basicGraphics == other.basicGraphics;
        }
        bool operator!=(const DeviceSimulation& other) const{ return !(*this == other); }
    };

    // The device the game runs on (docs/device-tiers.md, Lua Device): the GPU and the tier it gets,
    // the thermal state and memory pressure, and the overrides of the tier through QualityResolver.
    //
    // A player detects at startup (Engine::systemViewLoaded) and applies the tier once configure()
    // ran (the generated main.cpp and the prebuilt player's game.json do); the editor detects too,
    // but applies a tier only when its Game view simulates one or a script calls setTier, so its
    // views and tests never depend on the machine's GPU.
    class JASPERENGINE_API Device {
    public:
        // ---- detection (R1, R2)

        // the tier of a device: the project's first rule that holds, else the database's, else the
        // platform's heuristic; never fails
        static DeviceDetection detectTier(const DeviceSpecs& profile, const GpuTierDatabase& database,
                                          const DeviceDetectionSettings& settings = DeviceDetectionSettings());
        // what a device a person describes would report, for a try of the rules
        static DeviceSpecs specsOf(const std::string& gpuName, DeviceRulePlatform platform, int memoryMB, int cores);
        // the GPU database's name of a Platform: "android", "apple", "pc" or "web"
        static const char* databasePlatform(int platform);
        // the running device (the render device must exist), logged with its reason
        static void detect();
        static void setDetection(const DeviceDetection& detection);
        static const DeviceDetection& getDetection();

        // the project's device settings; a player applies the detected tier from here on
        static void configure(const DeviceSettings& settings);
        // the same from the JSON of DeviceSettings::toJson (generated main.cpp); a bad text is
        // logged and the defaults apply
        static void configure(const char* settingsJson);
        static bool isConfigured();
        // the editor: the project's settings without applying the detected tier
        static void setProjectSettings(const DeviceSettings& settings);

        // ---- the tier

        // the tier in effect: the simulated one, else setTier's (or --device-tier), else the
        // detected one
        static DeviceTier getTier();
        // whether a tier's overrides apply now (false in the editor without a simulated or set tier)
        static bool isTierApplied();
        // a graphics menu's choice or --device-tier, for the rest of the run (Play in the editor)
        static void setTier(DeviceTier tier);
        static void resetTier();
        // a graphics menu's resolution for the rest of the run, for every scene without a Fixed Resolution
        // of its own: width 0 follows the view's aspect, height 0 is the view's own resolution
        static void setFixedResolution(int width, int height);
        // back to the project's (Project Settings > Quality > Fixed Resolution)
        static void resetFixedResolution();
        static bool isTierSet();
        // the project forces this platform group's tier (DeviceSettings::forcedTier) and a player applies it
        static bool isTierForced();
        // the tier in effect: the simulated one, else the set one; then, in a player (configured),
        // the project's forced tier of its platform group, else the detected one; else none
        static std::optional<DeviceTier> pickTier(std::optional<DeviceTier> simulated, std::optional<DeviceTier> set, bool configured,
                                                  std::optional<DeviceTier> forced, const DeviceDetection& detection);
        static std::string getGpuName();

        // ---- signals: the platform layers call these on any thread

        static void reportThermalState(ThermalState state);
        // a low-memory warning (Android onTrimMemory at RUNNING_LOW and above, iOS
        // didReceiveMemoryWarning, the web's heap heuristic)
        static void reportLowMemory();

        static ThermalState getThermalState();
        static int getLowMemoryCount();

        // once a frame on the main thread (Engine::systemDraw): applies the signals since the last
        // frame, then advances the thermal recovery clock
        static void update(double seconds);

        // ---- the editor

        static void setSimulation(const DeviceSimulation& simulation);
        static const DeviceSimulation& getSimulation();
        // the platform the per-platform quality defaults (shadows, lighting, foliage, fog, materials,
        // terrain, HTML UI samples) are read for: the simulated one, else the running one. Shader
        // languages, file paths and GPU detection are the machine's: Engine::getPlatform
        static Platform getQualityPlatform();
        // Play stop: no set tier, no simulation, the thermal and memory response at rest
        static void resetSession();

        // ---- events (Lua Device.onThermalStateChanged, Device.onLowMemory)

        // the thermal state changed: the new ThermalState
        static FunctionSubscribe<void(int)> onThermalStateChanged;
        // a low-memory warning was handled (after the caches were cleared)
        static FunctionSubscribe<void()> onLowMemory;

    private:
        friend class DeviceQualityScope;
        static void applyTier();
        // the running device's tier again, when the project's rules changed
        static void applyDetectionSettings(const DeviceDetectionSettings& settings);
    };

    // The quality values another device resolves to, read from the engine's own getters while it lives
    // (the editor's Device Preview): the simulation as given, then everything as it was, and no consumer
    // resolves again for it. Main thread, never around a frame or a script.
    class JASPERENGINE_API DeviceQualityScope {
    public:
        explicit DeviceQualityScope(const DeviceSimulation& simulation);
        ~DeviceQualityScope();
        DeviceQualityScope(const DeviceQualityScope&) = delete;
        DeviceQualityScope& operator=(const DeviceQualityScope&) = delete;

    private:
        DeviceSimulation previous;
        uint32_t revision;
    };

}

#endif // DEVICE_H
