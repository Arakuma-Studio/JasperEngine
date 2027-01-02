// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef SHADOWTIERS_H
#define SHADOWTIERS_H

#include "Export.h"

#include <cstdint>

namespace jasperengine {

    enum class PlatformDefaultsMode : int;
    enum class ShadowQuality;

    // Shadow quality tier: what one platform can afford (docs/rendering/shadows.md). The scene's
    // Quality picks one (SceneSettings::shadowQuality), or AUTO takes the platform's from the
    // project (graphics.shadowTier.<platform>). Stored as ints: append only.
    enum class ShadowTier : int {
        LOW,     // default of Android and iOS
        MEDIUM,  // default of the web
        HIGH,    // default of Windows, Linux and macOS
        ULTRA    // opt-in: PCSS contact hardening
    };

    // the filter a Soft light gets on a tier
    enum class ShadowSoftFilter : int {
        GRID3,   // 3x3 bilinear grid (4 comparison fetches)
        GRID5,   // 5x5 bilinear grid (9 fetches)
        VOGEL,   // 16-tap Vogel disk rotated by world-locked noise
        PCSS     // blocker search + Vogel PCF of the physical penumbra
    };

    // how the receiver crosses from one directional cascade to the next
    enum class CascadeTransition : int {
        NONE,    // a hard switch at the split
        DITHER,  // one cascade per pixel, picked by world-locked noise against the blend weight
        BLEND    // both cascades sampled and mixed over the band
    };

    struct ShadowTierSettings {
        unsigned int maxCascades;           // directional cascades at most
        unsigned int slotResolution;        // the largest shadow map of a slot (texels per side)
        unsigned int spotResolution;        // a spot light's map at mapResolution 0 (Use Quality Settings)
        unsigned int pointResolution;       // a point light's cube face at mapResolution 0
        float shadowDistance;               // metres of directional shadows at shadowDistance 0
        ShadowSoftFilter softFilter;
        CascadeTransition transition;
        bool receiverPlane;                 // receiver-plane depth bias
        bool freezeFit;                     // cascades keep their fit while the camera stays inside it (caching)
        uint64_t memoryBytes;               // the atlases and static caches together
    };

    class JASPERENGINE_API ShadowTiers {
    public:
        static const ShadowTierSettings& getSettings(ShadowTier tier);

        // the reach of a tier's widest point-light kernel in texels around its centre (bilinear
        // footprint included): the guard band a cube face is rendered with
        static float pointKernelReach(ShadowTier tier);

        // the default tier of a platform (Engine::Platform as an int: MacOS, iOS, Web, Android,
        // Linux, Windows)
        // (the project's Platform Defaults decide it: device/PlatformDefaults.h)
        static ShadowTier defaultTier(int platform);
        static ShadowTier defaultTier(int platform, PlatformDefaultsMode mode);
        // the project's tier of a platform (graphics.shadowTier.<platform>): set by the editor and
        // by an exported game's startup code, the default until then
        static void setPlatformTier(int platform, ShadowTier tier);
        static ShadowTier getPlatformTier(int platform);
        static constexpr int PLATFORM_COUNT = 6;
        // the project's shadow memory of a platform in MiB (graphics.shadowMemoryMiB.<platform>), 0 for the
        // tier's own, set as the tier is; and what a platform's scenes may use at a tier, in bytes
        static constexpr int MAX_MEMORY_MIB = 2048;
        static void setPlatformMemoryMiB(int platform, int mib);
        static int getPlatformMemoryMiB(int platform);
        static uint64_t memoryBytes(ShadowTier tier, int platform);

        // the tier a scene's shadow quality gives on the running (or simulated) platform: its own or the
        // platform's (Auto, Hard Only), under the device tier's cap and a Critical thermal step's
        static ShadowTier resolve(ShadowQuality quality);
        // Whether a tier filters with the High filters (the Vogel disk, PCSS), which only the
        // mesh variants with ShaderPool::getShadowsHQProperty ('Shq') have
        static bool usesHighFilters(ShadowTier tier);
        // Whether a platform draws its Low tier with the mesh variants that hold the Low tier's shadow code
        // alone (ShaderPool::getShadowsLowProperty, 'Lim'): phones, tablets and the web, whose GPUs run
        // out of registers. A desktop draws it with the general variants, whose picture is the same
        static bool usesLowVariants(int platform);
        // Whether a game for a platform draws with a shader backend (ShaderBackend as an int)
        static bool shipsTo(int shaderBackend, int platform);
        // Whether an export cooks the High filters' variants for a shader backend (ShaderBackend as an
        // int: GLCore, GLES3, D3D11, MetalMacOS, MetalIOS, Vulkan): a platform the backend
        // ships to has a tier of High or above. GLES3 ships to Android and the web (a desktop
        // GLES3 build falls back to Medium), Vulkan to Android, Linux and Windows. Every
        // backend in a game whose build carries them everywhere (setHighFiltersCooked).
        static bool cooksHighFilters(int shaderBackend);
        // A game's build cooked the High filters for each of its backends, whatever its platforms'
        // tiers: one of its scenes or scripts asks for High or Ultra itself
        // (PlayerConfig::highShadowFilters). Set at start; false in the editor.
        static void setHighFiltersCooked(bool cooked);

        // lower-case names, as saved and as MCP and Lua take them: low, medium, high, ultra
        static const char* getName(ShadowTier tier);
        static bool fromName(const char* name, ShadowTier& tier);
    };

}

#endif // SHADOWTIERS_H
