// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The project settings whose default depends on Platform Defaults (engine/core/device/PlatformDefaults.h),
// as one value: what a project has, what it has once the choice changes, and what its undo brings back.
// Its functions are in device/DeviceDifferences.cpp, which reads the same settings.

#include "device/PlatformDefaults.h"
#include "render/AtmosphereQuality.h"
#include "render/FoliageQuality.h"
#include "render/shadow/ShadowTiers.h"
#include "texture/MaterialPbr.h"
#include "titleart/TitleArtSettings.h"

#include <array>
#include <cstddef>
#include <optional>

namespace jasperengine::terraincore { enum class TerrainQuality : int; }   // terrain/TerrainQuality.h

namespace jasperengine::editor {

    class Project;

    struct PlatformDefaultValues {
        PlatformDefaultsMode mode = PlatformDefaultsMode::PER_PLATFORM;
        std::array<ShadowTier, ShadowTiers::PLATFORM_COUNT> shadowTiers{};
        std::array<AtmosphereQuality, 3> atmosphereQuality{};
        std::array<FoliageQuality, 3> foliageQuality{};
        bool foliageDeclared = false;
        std::array<terraincore::TerrainQuality, ShadowTiers::PLATFORM_COUNT> terrainQuality{};
        bool terrainWritten = false;
        PbrTier mobilePbrTier = PbrTier::REDUCED;
        TitleArtPlatformTiers realtime3DQuality;
        TitleArtEffectsQuality titleEffects;
        // The Device Tiers cells Lighting Quality, Contact Shadows and Title Art Quality, a platform group's
        // tiers together. StreamMigrations wrote some into projects from before them, which no developer set
        static constexpr size_t TIER_CHOICES = 3 * 4 * 3;
        std::array<std::optional<float>, TIER_CHOICES> tierChoices{};
        bool operator==(const PlatformDefaultValues&) const = default;

        // what a project.yaml that says nothing but the mode has
        static PlatformDefaultValues defaults(PlatformDefaultsMode mode);
        static PlatformDefaultValues of(const Project& project);
        // The same project with the other choice: what nobody set takes the new default (the values an
        // earlier editor wrote into every new project too); what the project set stays
        PlatformDefaultValues withMode(PlatformDefaultsMode mode) const;
        // every value that is `from`'s becomes `to`'s, the others stay
        PlatformDefaultValues replaced(const PlatformDefaultValues& from, const PlatformDefaultValues& to) const;
        // Applied to the project and the editor's engine; no undo, project.yaml not written
        void apply(Project& project) const;
    };

}
