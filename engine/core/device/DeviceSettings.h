// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef DEVICESETTINGS_H
#define DEVICESETTINGS_H

#include "Export.h"
#include "device/DeviceRules.h"
#include "device/DeviceTypes.h"
#include "render/RenderScale.h"

#include <array>
#include <optional>
#include <string>

namespace jasperengine {

    // The curated settings a Device Tier overrides (Project Settings > Quality > Device Tiers,
    // docs/device-tiers.md). A tier never raises quality above the project's (or the scene's)
    // value: caps take the smaller, Texture Quality the larger drop, the effect toggles can only
    // turn an effect off; the LOD biases multiply. The automatic choices are the exception: such a cell
    // is what "Automatic" means on that tier, instead of the platform's default, and never touches a value
    // the scene or the project chose. Stored as ints: append only.
    enum class DeviceOverride : int {
        RenderScale,      // at most (0.1..1), the dynamic resolution's maximum
        MsaaSamples,      // at most (1, 2, 4)
        ShadowQuality,    // at most (ShadowTier: 0 Low .. 3 Ultra)
        ShadowDistance,   // metres at most
        LodBias,          // multiplies the project's LOD Bias (S54; each mesh's lodBias times it)
        ShadowLodBias,    // multiplies the project's Shadow LOD Bias
        LitQuality,       // at most (LitQuality: 0 Standard, 1 High)
        TextureQuality,   // top mips dropped at least (0..3)
        Bloom,            // 0: off
        SSAO,             // 0: off
        Volumetrics,      // 0: no volumetric fog or clouds (Atmosphere Quality Off)
        TargetFrameRate,  // frames per second at most
        MaxPixelLights,   // per-object lights at most
        ParticleBudget,   // live particles at most
        Cavity,           // Cavity's World samples at most (4, 8, 16; S100): never turns Cavity off
        SimulationDistance, // multiplies every Simulation Culling distance (0.25..1)
        SpringBones,      // 0: Spring Bones off (the bones show the animation)
        MaxDecals,        // runtime decals alive in a scene at most (RuntimeDecals' pool)
        SSAOQuality,      // CORTAO quality at most (0 Low .. 2 High), independent of SSAO Off
        LightingQuality,  // Light Mode Automatic, the light tiles and the baked shadows' filter (0 Low .. 2 High)
        ContactShadows,   // contact shadows' resolution (0 Off, 1 Half, 2 Full)
        VfxQuality,       // Visual Effects of Render Mode Auto (0 Baked, 1 Live)
        TitleArtQuality   // Title Art's automatic quality (0 Low .. 2 High)
    };
    constexpr int DEVICE_OVERRIDE_COUNT = 23;

    struct DeviceOverrideInfo {
        enum class Kind { Cap, Multiplier, AtLeast, Off, Choice };
        const char* key;      // snake_case, as saved and in MCP keys
        const char* label;    // the Project Settings row
        const char* tooltip;
        Kind kind;
        bool integer;
        float min;
        float max;
        // what a thermal step may change (dynamic settings, never content): render scale and the
        // frame cap at Serious, the shadow and post-processing cells at Critical
        bool thermalCritical;
        // the enum names of an enumerated cell (nullptr: a number)
        const char* const* names;
        int nameCount;
    };

    class JASPERENGINE_API DeviceOverrides {
    public:
        static const DeviceOverrideInfo& info(DeviceOverride field);
        static bool fromKey(const std::string& key, DeviceOverride& field);
        // a value as a person reads it ("0.5", "Low", "Off", "30")
        static std::string format(DeviceOverride field, float value);
        // the value of `text` (a number, or an enumerated cell's name) in range; false with an error
        static bool parse(DeviceOverride field, const std::string& text, float& value, std::string& error);
        // checks a number against the field's range and kind
        static bool validate(DeviceOverride field, float value, std::string& error);
    };

    // One tier's cells: empty (nullopt) inherits the project's value
    struct JASPERENGINE_API DeviceTierOverrides {
        std::array<std::optional<float>, DEVICE_OVERRIDE_COUNT> cells;

        const std::optional<float>& get(DeviceOverride field) const { return cells[(size_t)field]; }
        void set(DeviceOverride field, std::optional<float> value) { cells[(size_t)field] = value; }
        bool empty() const;
        bool operator==(const DeviceTierOverrides& other) const { return cells == other.cells; }
        bool operator!=(const DeviceTierOverrides& other) const { return !(*this == other); }
    };

    // What the thermal response does at one thermal state (Project Settings > Quality > Thermal Response)
    struct DeviceThermalStep {
        int renderScale = 0;      // per cent of the render scale; 0: unchanged
        int maxFrameRate = 0;     // frames per second at most; 0: no cap
        bool lowerTier = false;   // the shadow and post-processing cells of the tier below
        bool operator==(const DeviceThermalStep& other) const {
            return renderScale == other.renderScale && maxFrameRate == other.maxFrameRate && lowerTier == other.lowerTier;
        }
        bool operator!=(const DeviceThermalStep& other) const { return !(*this == other); }
    };

    // Project Settings > Quality > Fixed Resolution: every scene without one of its own draws its main
    // camera at this size on every device, and the picture is stretched to the view
    struct JASPERENGINE_API FixedResolution {
        int width = 0;            // 0: as wide as the view's aspect asks for
        int height = 0;           // 0: off, the view's own resolution
        bool nearest = false;     // crisp pixels instead of a smooth stretch
        // The pixels drawn in a view of this size; false: off. A size over MAX_FIXED_RESOLUTION or over
        // what the device's textures take (deviceLimit; 0: unknown) shrinks on both axes, in its own shape
        bool resolve(float viewWidth, float viewHeight, int deviceLimit, unsigned int& outWidth, unsigned int& outHeight) const;
        bool operator==(const FixedResolution& other) const {
            return width == other.width && height == other.height && nearest == other.nearest;
        }
        bool operator!=(const FixedResolution& other) const { return !(*this == other); }
    };

    // Everything the project says about devices: the tier table per platform group, the LOD
    // biases (contract C4: quality.lod_bias, quality.shadow_lod_bias), the thermal response and
    // the upload budget. One codec for the generated main.cpp and game.json (toJson / fromJson):
    // only what differs from the defaults is written, and a missing key keeps its default, so old
    // projects and old players load unchanged.
    struct JASPERENGINE_API DeviceSettings {
        // [group][tier]
        std::array<std::array<DeviceTierOverrides, DEVICE_TIER_COUNT>, DEVICE_PLATFORM_GROUP_COUNT> tiers;
        float lodBias = 1.0f;
        float shadowLodBias = 1.0f;
        // Project Settings > Quality > Thermal Response: off, a hot device changes nothing
        std::array<bool, DEVICE_PLATFORM_GROUP_COUNT> thermalResponse = {false, false, false};
        // What it does where it is on, at Serious and at Critical, and the seconds a device has to stay
        // cooler before it goes one state back (and, after a memory warning, before a mip comes back)
        DeviceThermalStep thermalSerious = {80, 30, false};
        DeviceThermalStep thermalCritical = {80, 30, true};
        // per cent: heat lowers no render scale under it
        int thermalMinRenderScale = 50;
        float recoverySeconds = 30.0f;
        // The resolution every device draws at; off by default
        FixedResolution fixedResolution;
        // Project Settings > Quality > Lower Textures on Low Memory: the mips streamed textures give up
        // at most when the system warns that memory is low, one a warning. 0: a warning changes no texture
        int lowMemoryMips = 0;
        // Project Settings > Graphics > Upload Budget: MB of queued texture and buffer uploads a
        // frame runs (SokolCmdQueue)
        std::array<int, DEVICE_PLATFORM_GROUP_COUNT> uploadBudgetMB = {32, 8, 6};
        // Project Settings > Quality > Forced Tier: a player of this platform group uses this tier
        // whatever its GPU (detection still runs and is logged); Device.setTier and --device-tier
        // still choose another. Empty: the detected tier
        std::array<std::optional<DeviceTier>, DEVICE_PLATFORM_GROUP_COUNT> forcedTier{};

        // Project Settings > Quality > Device Detection: the project's own rules, and the thresholds of a
        // GPU nothing else knows
        DeviceDetectionSettings detection;

        // The defaults lower nothing: every cell is empty, the thermal response is off and a memory
        // warning drops no mip. What cuts quality on a weak, hot or full device is the project's own
        // choice.
        // The usual cuts, and nothing else set. Low: half the render scale, Low shadows, LOD Bias 0.5,
        // no volumetrics or SSAO (CORTAO at Low where SSAO is allowed), 4 Cavity World samples,
        // Simulation Distance 0.6, 64 decals. Medium: render scale 0.85, CORTAO at Medium, 8 Cavity
        // samples, Simulation Distance 0.8. The automatic choices of every tier: lighting, contact
        // shadows and Title Art as good as the tier, baked Visual Effects on Low. The thermal response
        // on Mobile, and one mip on low memory
        static DeviceSettings recommended();
        // The cuts of other where this one has none: a cell set here stays
        void fillQualityCuts(const DeviceSettings& other);
        // The Recommended preset: the usual cuts as the project's own
        void applyRecommended(){ fillQualityCuts(recommended()); }
        // every cell empty, the thermal response off and no mip on low memory; the rest stays
        void clearQualityCuts();
        // the tiers, the thermal response and the low memory mips are those of the other settings
        bool sameQualityCuts(const DeviceSettings& other) const {
            return tiers == other.tiers && thermalResponse == other.thermalResponse && lowMemoryMips == other.lowMemoryMips;
        }

        DeviceTierOverrides& tier(DevicePlatformGroup group, DeviceTier tier){ return tiers[(size_t)group][(size_t)tier]; }
        const DeviceTierOverrides& tier(DevicePlatformGroup group, DeviceTier tier) const{ return tiers[(size_t)group][(size_t)tier]; }

        bool operator==(const DeviceSettings& other) const;
        bool operator!=(const DeviceSettings& other) const { return !(*this == other); }

        // compact JSON of what differs from the defaults ("{}" for a default project); null reads
        // as an empty cell (projects saved while the defaults had cells hold it for a cleared one)
        std::string toJson() const;
        static bool fromJson(const std::string& text, DeviceSettings& out, std::string& error);
        // base: what a key the text leaves out means
        static bool fromJson(const std::string& text, DeviceSettings& out, std::string& error, const DeviceSettings& base);

        static constexpr int MIN_UPLOAD_BUDGET_MB = 1;
        static constexpr int MAX_UPLOAD_BUDGET_MB = 1024;
        static constexpr int MAX_LOW_MEMORY_MIPS = 2;
        static constexpr int MIN_THERMAL_RENDER_SCALE = (int)(MIN_RENDER_SCALE * 100.0f + 0.5f);
        static constexpr int MAX_FIXED_RESOLUTION = 8192;
        static constexpr int MAX_THERMAL_FRAME_RATE = 1000;
        static constexpr float MAX_RECOVERY_SECONDS = 600.0f;
    };

}

#endif // DEVICESETTINGS_H
