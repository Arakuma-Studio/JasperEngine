// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef QUALITYRESOLVER_H
#define QUALITYRESOLVER_H

#include "Export.h"
#include "SceneSettings.h"
#include "device/DeviceSettings.h"
#include "render/AtmosphereQuality.h"
#include "render/shadow/ShadowTiers.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine {

    enum class Platform;

    // One override in effect, for get_device_info and the Stats overlay
    struct AppliedDeviceOverride {
        DeviceOverride field;
        float value;
        // "tier" (the tier's cell), "thermal" (a thermal step), "memory" (memory pressure)
        std::string source;
    };

    // The single source of the quality values a device tier, a thermal step or memory pressure
    // may change (docs/device-tiers.md). Every consumer reads its value through here, with the
    // project's or the scene's value in: render scale and MSAA (RenderSystem's post-processing
    // tiers), the shadow tier and distance, the LOD biases (LOD selection multiplies lodBias()
    // into each mesh's, contract C4), Lit Quality, Texture Quality, bloom, SSAO, volumetrics, the
    // target frame rate, pixel lights, the particle budget, Cavity's World samples and the automatic
    // choices of the lighting, Visual Effects and Title Art. No consumer reads the tier itself: a
    // table without cells looks the same on every tier (QualityResolverTest). With no
    // tier, no thermal step and no memory pressure every getter returns its input (one branch).
    //
    // Main thread. getRevision() goes up with every change, so a consumer that caches what it
    // resolved (RenderSystem's post-processing tiers, the instance views' LODs) checks it once a
    // frame.
    class JASPERENGINE_API QualityResolver {
    public:
        // ---- what applies

        static void setSettings(const DeviceSettings& settings);
        static const DeviceSettings& getSettings();
        // the platform group whose table applies (the running platform's until the editor
        // simulates another)
        static void setPlatformGroup(DevicePlatformGroup group);
        static DevicePlatformGroup getPlatformGroup();
        static DevicePlatformGroup platformGroupOf(int enginePlatform);
        // the tier whose column applies; none: the project's values (the editor without a
        // simulated tier)
        static void setTier(std::optional<DeviceTier> tier);
        static std::optional<DeviceTier> getTier();

        // ---- thermal and memory response (R6, R7)

        // the platform's state, as Device reads it each frame; the response steps up at once
        // and back down one state per DeviceSettings::recoverySeconds spent below it (hysteresis)
        static void setThermalState(ThermalState reported);
        static ThermalState getReportedThermalState();
        // the state the response acts on (Nominal when the group's Thermal Response is off)
        static ThermalState getThermalResponse();
        // the seconds until the response steps down, 0 when it does not wait
        static double getRecoverySeconds();
        // advances the recovery clocks (Device::update, once a frame)
        static void update(double seconds);

        // a memory warning: texture streaming keeps one more mip off, up to the project's
        // DeviceSettings::lowMemoryMips (0, the default: none). One comes back per recoverySeconds
        // without another warning; a warning after one came back keeps that mip away until resetResponse
        static void addMemoryPressure();
        static int getMemoryDrop();

        // the thermal and memory response back to rest (Play stop, a test)
        static void resetResponse();
        // Saves everything, and puts it back: the export's shader collection resolves the scene
        // under every tier and thermal step a device can reach, then restores the editor's state
        static void pushState();
        static void popState();
        // the response as if the platform reported `state` and it had applied at once
        static void forceThermalResponse(ThermalState state);
        // everything back to its defaults (tests)
        static void reset();

        static uint32_t getRevision(){ return revision.load(std::memory_order_acquire); }

        // ---- the resolved values

        static float renderScale(float sceneScale);
        // The size a scene without a Fixed Resolution of its own draws at in a view of this size; false:
        // the view's own. A tier or heat never changes it (they lower the render scale, which a fixed
        // resolution does not use)
        static bool fixedResolution(float viewWidth, float viewHeight, unsigned int& width, unsigned int& height, bool& nearest);
        // a graphics menu's choice for the rest of the run; none: the project's
        static void setScriptResolution(std::optional<FixedResolution> resolution);
        static int msaaSamples(int sceneSamples);
        static ShadowTier shadowTier(ShadowTier tier);
        static float shadowDistance(float metres);
        static float lodBias();
        static float shadowLodBias();
        static LitQuality litQuality(LitQuality quality);
        static int textureQuality(int projectQuality);
        static bool bloom(bool enabled);
        // Spring Bones run (the tier's Spring Bones cell is not Off)
        static bool springBones();
        static bool ssao(bool enabled);
        // CORTAO only (0 Low .. 2 High). The SSAO switch still controls both methods.
        static int ssaoQuality(int requested);
        // Cavity's World samples (S100) after the tier's cap: the tier never turns Cavity off
        static int cavityWorldSamples(int samples);
        static AtmosphereQuality volumetrics(AtmosphereQuality quality);
        // -1 (the platform's rate) or a frame rate, as Engine::setTargetFrameRate takes it
        static int targetFrameRate(int fps);
        // the tier's and the thermal response's cap alone; 0: none
        static int frameRateCap();
        static int maxPixelLights(int lights);
        static uint32_t particleBudget(uint32_t budget);
        // the project's Max Decals under the tier's max_decals (runtime decals' pool)
        static uint32_t maxDecals(uint32_t maxDecals);
        // the Device Tier's Simulation Distance multiplier (1 without one); not thermal-adjusted
        static float simulationDistanceScale();
        // What an automatic choice is on this tier (LightingQuality, ContactShadows, VfxQuality,
        // TitleArtQuality, as the cell holds it); none: the platform's default. Only an "automatic"
        // value asks: one the scene or the project chose stays
        static std::optional<int> automaticChoice(DeviceOverride field);
        static uint64_t uploadBudgetBytes();

        // the cells in effect now, with where each comes from
        static std::vector<AppliedDeviceOverride> getAppliedOverrides();

    private:
        friend class DeviceQualityScope;
        friend class QualityTargetScope;
        static std::atomic<uint32_t> revision;
        static void changed();
        static void rebuild();
        static void thermalChanged();
    };

    // The editor asks what a device of `platform` at `tier` would get: until the scope ends, this thread's reads of
    // QualityResolver and Device::getQualityPlatform answer for it, so every rule built on them (LightingTiers, the
    // shadow and lobe tiers...) does. The other threads, the revision and everything that draws keep the real state:
    // no frame may run, and nothing be changed, inside one. The editor and the unit tests alone define it.
    class JASPERENGINE_API QualityTargetScope {
    public:
        // Without `keepResponse` the thermal and memory response is at rest
        QualityTargetScope(Platform platform, DeviceTier tier, bool keepResponse = false);
        ~QualityTargetScope();
        QualityTargetScope(const QualityTargetScope&) = delete;
        QualityTargetScope& operator=(const QualityTargetScope&) = delete;

        // this thread's scope's platform; none outside one
        static std::optional<Platform> currentPlatform();

    private:
        std::shared_ptr<void> target;   // QualityResolver.cpp's
    };

}

#endif // QUALITYRESOLVER_H
