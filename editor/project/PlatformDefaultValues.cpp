// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "PlatformDefaultValues.h"

#include "Project.h"
#include "project/ProjectSettings.h"

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    using terraincore::TerrainQuality;

    // what every new project was given before Platform Defaults (Engine::Platform: MacOS, iOS, Web, Android, Linux, Windows)
    constexpr std::array<TerrainQuality, terraincore::TerrainQualitySettings::PLATFORM_COUNT> kWrittenTerrainQuality = {
        TerrainQuality::HIGH, TerrainQuality::LOW, TerrainQuality::MEDIUM, TerrainQuality::LOW, TerrainQuality::HIGH, TerrainQuality::HIGH};
    constexpr std::array<FoliageQuality, 3> kWrittenFoliageQuality = {FoliageQuality::HIGH, FoliageQuality::LOW, FoliageQuality::LOW};

    constexpr const char* kDefaultsPlatforms[] = {"windows", "linux", "macos", "ios", "android", "web"};
    constexpr const char* kDefaultsGroups[] = {"desktop", "mobile", "web"};

}

PlatformDefaultValues PlatformDefaultValues::defaults(PlatformDefaultsMode mode) {
    PlatformDefaultValues values;
    values.mode = mode;
    const bool equal = mode == PlatformDefaultsMode::EQUAL;
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) values.shadowTiers[platform] = ShadowTiers::defaultTier(platform, mode);
    values.atmosphereQuality = ProjectSettings::defaultAtmosphereQuality;
    values.foliageQuality = ProjectSettings::defaultFoliageQuality;
    values.terrainQuality.fill(equal ? equaldefaults::TERRAIN_MATERIAL : TerrainQuality::HIGH);
    values.mobilePbrTier = equal ? equaldefaults::MATERIAL_EFFECTS : ProjectSettings::defaultMobilePbrTier;
    if (equal) {
        values.atmosphereQuality.fill(equaldefaults::FOG_AND_CLOUDS);
        values.foliageQuality.fill(equaldefaults::FOLIAGE);
        // (a project without the keys draws foliage uncapped and every terrain at High)
        values.foliageDeclared = values.terrainWritten = true;
        for (const char* platform : kDefaultsPlatforms) *values.realtime3DQuality.find(platform) = equaldefaults::TITLES_3D;
        for (const char* group : kDefaultsGroups) *values.titleEffects.find(group) = equaldefaults::TITLE_EFFECTS_FULL;
    }
    return values;
}

PlatformDefaultValues PlatformDefaultValues::of(const Project& project) {
    const ProjectSettings& settings = project.settings();
    PlatformDefaultValues values;
    values.mode = settings.getPlatformDefaults();
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) values.shadowTiers[platform] = settings.getShadowTier(platform);
    values.atmosphereQuality = settings.getAtmosphereQuality();
    values.foliageQuality = settings.getFoliageQuality();
    values.foliageDeclared = settings.isFoliageQualityDeclared();
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++)
        values.terrainQuality[platform] = settings.getTerrainQualityTier(platform);
    values.terrainWritten = settings.isTerrainQualityWritten();
    values.mobilePbrTier = settings.getMobilePbrTier();
    values.realtime3DQuality = settings.getTitleArtSettings().realtime3DQuality;
    values.titleEffects = settings.getTitleArtSettings().effectsQuality;
    return values;
}

PlatformDefaultValues PlatformDefaultValues::replaced(const PlatformDefaultValues& from, const PlatformDefaultValues& to) const {
    PlatformDefaultValues values = *this;
    if (mode == from.mode) values.mode = to.mode;
    for (size_t platform = 0; platform < shadowTiers.size(); platform++) {
        if (shadowTiers[platform] == from.shadowTiers[platform]) values.shadowTiers[platform] = to.shadowTiers[platform];
    }
    for (size_t group = 0; group < atmosphereQuality.size(); group++) {
        if (atmosphereQuality[group] == from.atmosphereQuality[group]) values.atmosphereQuality[group] = to.atmosphereQuality[group];
    }
    // foliage and terrain are written whole or not at all, so they move whole
    if (foliageDeclared == from.foliageDeclared && foliageQuality == from.foliageQuality) {
        values.foliageQuality = to.foliageQuality;
        values.foliageDeclared = to.foliageDeclared;
    }
    if (terrainWritten == from.terrainWritten && terrainQuality == from.terrainQuality) {
        values.terrainQuality = to.terrainQuality;
        values.terrainWritten = to.terrainWritten;
    }
    if (mobilePbrTier == from.mobilePbrTier) values.mobilePbrTier = to.mobilePbrTier;
    for (const char* platform : kDefaultsPlatforms) {
        if (realtime3DQuality.of(platform) == from.realtime3DQuality.of(platform)) *values.realtime3DQuality.find(platform) = to.realtime3DQuality.of(platform);
    }
    for (const char* group : kDefaultsGroups) {
        if (titleEffects.of(group) == from.titleEffects.of(group)) *values.titleEffects.find(group) = to.titleEffects.of(group);
    }
    return values;
}

PlatformDefaultValues PlatformDefaultValues::withMode(PlatformDefaultsMode wanted) const {
    if (wanted == mode) return *this;
    const PlatformDefaultValues from = defaults(mode);
    PlatformDefaultValues unset = *this;
    if (mode == PlatformDefaultsMode::PER_PLATFORM) {
        if (foliageQuality == kWrittenFoliageQuality) {
            unset.foliageQuality = from.foliageQuality;
            unset.foliageDeclared = from.foliageDeclared;
        }
        if (terrainQuality == kWrittenTerrainQuality) {
            unset.terrainQuality = from.terrainQuality;
            unset.terrainWritten = from.terrainWritten;
        }
    }
    return unset.replaced(from, defaults(wanted));
}

void PlatformDefaultValues::apply(Project& project) const {
    ProjectSettings& settings = project.settings();
    settings.setPlatformDefaults(mode);
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) settings.setShadowTier(platform, shadowTiers[platform]);
    settings.setAtmosphereQuality(atmosphereQuality);
    settings.setFoliageQuality(foliageQuality, foliageDeclared);
    for (int platform = 0; platform < terraincore::TerrainQualitySettings::PLATFORM_COUNT; platform++) settings.setTerrainQualityTier(platform, terrainQuality[platform]);
    settings.setTerrainQualityWritten(terrainWritten);
    settings.setMobilePbrTier(mobilePbrTier);
    TitleArtProjectSettings titles = settings.getTitleArtSettings();
    titles.realtime3DQuality = realtime3DQuality;
    titles.effectsQuality = titleEffects;
    settings.setTitleArtSettings(titles);
}
