// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#ifndef PLATFORMDEFAULTS_H
#define PLATFORMDEFAULTS_H

#include "Export.h"
#include "render/AtmosphereQuality.h"
#include "render/FoliageQuality.h"
#include "render/LightingTiers.h"
#include "render/shadow/ShadowTiers.h"
#include "terrain/TerrainQuality.h"
#include "texture/MaterialPbr.h"

#include <cstdint>

namespace jasperengine {

    // What a quality setting nobody set is worth (Project Settings > Quality > Platform Defaults,
    // project.yaml `platformDefaults`): a value per platform, as projects from before the setting have
    // it, or one value everywhere, as new projects do. A value the project sets wins in both.
    enum class PlatformDefaultsMode : int {
        PER_PLATFORM,
        EQUAL
    };

    class JASPERENGINE_API PlatformDefaults {
    public:
        // the project's: set by the editor and by an exported game's startup, PER_PLATFORM until then
        static void setMode(PlatformDefaultsMode mode);
        static PlatformDefaultsMode getMode();
        static bool isEqual() { return getMode() == PlatformDefaultsMode::EQUAL; }

        // "per_platform", "equal": as saved and as MCP takes them
        static const char* getName(PlatformDefaultsMode mode);
        static bool fromName(const char* name, PlatformDefaultsMode& mode);
    };

    // The whole table of an Equal project: each value is chosen with phones in mind (none was measured), so a game does not lose
    // anything on the way from the computer it is made on. What depends on the memory a platform gives
    // (textures, voxels, resident ground) is not here: it stays per platform, and the editor and the
    // export say when a scene needs more.
    namespace equaldefaults {
        inline constexpr ShadowTier SHADOWS = ShadowTier::MEDIUM;                   // 3 cascades, 60 m, 48 MiB
        inline constexpr AtmosphereQuality FOG_AND_CLOUDS = AtmosphereQuality::LOW;
        inline constexpr FoliageQuality FOLIAGE = FoliageQuality::MEDIUM;           // 75% of the details, 15,000 trees
        inline constexpr terraincore::TerrainQuality TERRAIN_MATERIAL = terraincore::TerrainQuality::MEDIUM;
        inline constexpr LightingTier LIGHTING = LightingTier::MEDIUM;              // every light, half resolution contact shadows
        inline constexpr PbrTier MATERIAL_EFFECTS = PbrTier::FULL;
        inline constexpr int HTML_UI_SAMPLES = 1;
        // a title is drawn again only when it changes (TitleArtLive), so its passes are not paid every frame
        inline constexpr const char* TITLES_3D = "medium";
        inline constexpr bool TITLE_EFFECTS_FULL = false;
        inline constexpr uint32_t PARTICLES = 65536;
        inline constexpr int WAKE_MAP = 128;                                        // texels a side
        inline constexpr int VOXEL_TIER = 2;                                        // VoxelTier::Medium
        inline constexpr float WORLD_LOD_DISTANCE = 0.5f;
        inline constexpr int WORLD_NEAR_TILES = 6;
        inline constexpr float WORLD_COLLISION_RADIUS = 128.0f;                     // metres
        inline constexpr int CARVED_TILES_PER_TICK = 2;
    }

}

#endif // PLATFORMDEFAULTS_H
