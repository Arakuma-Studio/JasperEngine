// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "device/DeviceDifferences.h"

#include "Engine.h"
#include "Project.h"
#include "Scene.h"
#include "device/Device.h"
#include "device/DeviceSettings.h"
#include "device/EqualDefaults.h"
#include "device/QualityResolver.h"
#include "navigation/NavTypes.h"
#include "navigation/NavigationProjectSettings.h"
#include "particles/ParticleWorld.h"
#include "project/PlatformDefaultValues.h"
#include "project/ProjectSettings.h"
#include "project/ProjectSettingsTypes.h"
#include "render/AtmosphereQuality.h"
#include "render/LightingTiers.h"
#include "render/shadow/ShadowTiers.h"
#include "settings/SettingsRegistry.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/UIDocumentSystem.h"
#include "subsystem/VoxelSystem.h"
#include "subsystem/WaterInteractionSystem.h"
#include "terrain/FoliageTypes.h"
#include "terrain/TerrainQuality.h"
#include "texture/MaterialPbr.h"
#include "texture/TextureImportSettings.h"
#include "titleart/TitleArtSettings.h"
#include "titleart/runtime/TitleLiveCompose.h"
#if defined(JASPERENGINE_TITLE_ART_3D) && JASPERENGINE_TITLE_ART_3D
#include "titleart/three_d/TitleTierFeatures.h"
#endif
#include "util/PlatformRules.h"
#include "voxel/VoxelProjectSettings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <map>
#include <utility>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    using Target = jasperengine::Platform;
    using Kind = DeviceDifferenceKind;

    // The project's settings the rows read, and nothing else reaches them: comparing two of these says
    // whether the rows are still right (latestDeviceDifferences)
    struct DeviceRowSettings {
        std::array<ShadowTier, 6> shadowTier;                       // by Platform
        std::array<int, 6> shadowMemoryMiB;                         // by Platform, 0 the tier's
        std::array<terraincore::TerrainQuality, 6> terrainQuality;  // by Platform
        std::array<FoliageQuality, 3> foliageQuality;               // by DevicePlatformGroup
        std::array<float, 3> foliageDistanceScale;
        std::array<AtmosphereQuality, 3> atmosphereQuality;
        TextureProjectSettings textures;
        VoxelProjectSettings voxels;
        TitleArtPlatformTiers titles3D;
        TitleArtEffectsQuality titleEffects;
        TitleArtGroupValues titleMemory;
        TitleArtGroupValues titleBudget;
        LightMode lightMode;
        PbrTier mobilePbrTier;
        uint32_t particleBudget;
        int carveTilesPerTick;
        int htmlUiSamples;
        int targetFrameRate;
        bool vSync;
        PlatformDefaultsMode platformDefaults;                       // the engine's getters answer by it

        explicit DeviceRowSettings(const ProjectSettings& s):
            foliageQuality(s.getFoliageQuality()), foliageDistanceScale(s.getFoliageDistanceScale()), atmosphereQuality(s.getAtmosphereQuality()),
            textures(s.getTextureSettings()), voxels(s.getVoxelSettings()), titles3D(s.getTitleArtSettings().realtime3DQuality),
            titleEffects(s.getTitleArtSettings().effectsQuality),
            titleMemory(s.getTitleArtSettings().cacheBudgetMiB), titleBudget(s.getTitleArtSettings().frameBudgetMs), lightMode(s.getLightMode()),
            mobilePbrTier(s.getMobilePbrTier()), particleBudget(s.getParticleWorldBudget()),
            carveTilesPerTick(s.getNavigationSettings().settings.carveTilesPerTick), htmlUiSamples(s.getHtmlUiMsaaSamples()),
            targetFrameRate(s.getPresentationSettings().targetFrameRate), vSync(s.isVSyncEnabled()),
            platformDefaults(s.getPlatformDefaults()) {
            for (int platform = 0; platform < 6; platform++) {
                shadowTier[(size_t)platform] = s.getShadowTier(platform);
                shadowMemoryMiB[(size_t)platform] = s.getShadowMemoryMiB(platform);
                terrainQuality[(size_t)platform] = s.getTerrainQualityTier(platform);
            }
        }
        bool operator==(const DeviceRowSettings&) const = default;
    };

    // What a row's functions read: those settings, and the device whose values are in effect
    struct DeviceRowContext {
        const DeviceRowSettings& settings;
        Target platform;
        DevicePlatformGroup group;
        size_t groupIndex() const { return (size_t)group; }
        const char* platformName() const { return DeviceNames::platform(platform); }
        const char* groupName() const { return DeviceNames::group(group); }
        TextureFamily textures() const {
            return group == DevicePlatformGroup::Mobile ? TextureFamily::Mobile : group == DevicePlatformGroup::Web ? TextureFamily::Web : TextureFamily::Desktop;
        }
    };

    struct DeviceRow {
        const char* id;
        const char* label;
        const char* what;
        Kind kind;
        std::string (*value)(const DeviceRowContext&);
        // nullptr: no setting decides it
        std::string (*setting)(const DeviceRowContext&);
        // "" : the Game view's simulation shows it in Play
        const char* notInPlay;
    };

    constexpr const char* kPlatformTextures = "Choose it in the Game view's Platform Textures menu";

    // 65536 -> "65,536"
    std::string deviceNumber(long long value) {
        std::string digits = std::to_string(value);
        for (int at = (int)digits.size() - 3; at > 0; at -= 3) digits.insert((size_t)at, ",");
        return digits;
    }

    std::string deviceDecimal(double value) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f", value);
        std::string out = text;
        while (!out.empty() && out.back() == '0') out.pop_back();
        if (!out.empty() && out.back() == '.') out.pop_back();
        return out;
    }

    std::string deviceMiB(uint64_t bytes) {
        return std::to_string(bytes >> 20) + " MiB";
    }

    const char* devicePlainQuality(int lowToHigh) {
        static const char* const names[] = {"Low", "Medium", "High", "Ultra"};
        return names[std::clamp(lowToHigh, 0, 3)];
    }

    // graphics.shadow_tier.android
    std::string platformKey(const char* prefix, const DeviceRowContext& c) { return std::string(prefix) + c.platformName(); }
    // quality.foliage_quality_mobile
    std::string groupKey(const char* prefix, const DeviceRowContext& c) { return std::string(prefix) + c.groupName(); }

    std::string foliageText(const DeviceRowContext& c) {
        const FoliageQuality quality = c.settings.foliageQuality[c.groupIndex()];
        const terraincore::FoliageTierLimits limits = terraincore::foliageTierLimits((terraincore::FoliageTier)quality);
        return std::string(devicePlainQuality((int)quality)) + ", " + std::to_string((int)std::lround(limits.detailDensity * 100.0f)) +
               "% of the details, " + deviceNumber(limits.maxVisibleTrees) + " trees";
    }

    std::string frameRateText(const DeviceRowContext& c) {
        const int wanted = QualityResolver::targetFrameRate(c.settings.targetFrameRate);
        // a display too fast to be the limit
        const FramePacing pacing = PlatformRules::computeFramePacing(c.platform, wanted, c.settings.vSync ? 1 : 0, 100000.0, 1, true,
                                                                    QualityResolver::frameRateCap());
        if (c.group == DevicePlatformGroup::Mobile) return "At most " + std::to_string(pacing.mobileFps) + " fps";
        if (pacing.limiterFps > 0.0) return "At most " + std::to_string((int)std::lround(pacing.limiterFps)) + " fps";
        return pacing.swapInterval == 0 ? "No limit" : "The display's";
    }

    std::string tierKey(const DeviceRowContext& c, DeviceTier tier) { return groupKey("quality.device_tiers.", c) + "." + DeviceNames::tier(tier); }

    // the setting that decides an automatic choice: the device tier's cell where it has one
    std::string tierCellOr(DeviceOverride field, const DeviceRowContext& c, const char* otherwise) {
        const std::optional<DeviceTier> tier = QualityResolver::getTier();
        return tier && QualityResolver::automaticChoice(field) ? tierKey(c, *tier) : otherwise;
    }

    // Title Art Quality, as TitleArtRuntime takes it
    std::optional<DeviceTier> titleCellTier() {
        const std::optional<int> cell = QualityResolver::automaticChoice(DeviceOverride::TitleArtQuality);
        return cell ? std::optional<DeviceTier>((DeviceTier)*cell) : std::nullopt;
    }

    std::string titles3DText(const DeviceRowContext& c) {
#if defined(JASPERENGINE_TITLE_ART_3D) && JASPERENGINE_TITLE_ART_3D
        titleart::TitleTier tier = titleart::TitleTier::High;
        titleart::titleTierFromName(c.settings.titles3D.of(c.platformName()), tier);
        const std::optional<DeviceTier> device = titleCellTier();
        // Android's default graphics API and every browser are OpenGL ES (TitleArtRuntime::tierFor)
        const bool gles = c.platform == Target::Android || c.platform == Target::Web ||
                          (c.platform == Engine::getPlatform() && Engine::getGraphicBackend() == GraphicBackend::GLES3);
        switch (titleart::resolveTitleTier("auto", tier, device.has_value(), device.value_or(DeviceTier::High), gles)) {
            case titleart::TitleTier::Low: return "Low";
            case titleart::TitleTier::Medium: return "Medium";
            default: return "High";
        }
#else
        (void)c;
        return "Not in this editor";
#endif
    }

    std::string titleGroupText(const TitleArtGroupValues& values, DevicePlatformGroup group, const char* unit) {
        const double value = group == DevicePlatformGroup::Mobile ? values.mobile : group == DevicePlatformGroup::Web ? values.web : values.desktop;
        return deviceDecimal(value) + unit;
    }

    const std::vector<DeviceRow>& deviceRows() {
        static const std::vector<DeviceRow> rows = {
            // ---- what can be missing
            {"voxel_memory", "Voxel Volume Memory", "The game does not show a Voxel Volume whose file is larger, and its export warns", Kind::Missing,
             [](const DeviceRowContext& c) { return deviceMiB((uint64_t)lowerVoxelLimits(voxelPlatformLimits(c.platform), c.settings.voxels).cpuBudget); },
             [](const DeviceRowContext&) { return std::string("voxel.cpu_budget_mb"); }, ""},
            {"particle_budget", "Particle Budget", "Effects with more particles than this in a scene emit fewer", Kind::Missing,
             [](const DeviceRowContext& c) {
                 const uint32_t set = c.settings.particleBudget;
                 return deviceNumber(QualityResolver::particleBudget(set > 0 ? set : particles::defaultWorldBudget(c.platform)));
             },
             [](const DeviceRowContext&) { return std::string("particles.world_budget"); }, ""},
            {"foliage_quality", "Foliage Quality", "Fewer grass and trees, and simpler ones", Kind::Missing, foliageText,
             [](const DeviceRowContext& c) { return groupKey("quality.foliage_quality_", c); }, ""},
            // ---- what the player stands on, hits or walks through
            {"world_collision", "Terrain World Collision", "Past this distance from the focus there is no ground to stand on or hit", Kind::Gameplay,
             [](const DeviceRowContext& c) { return deviceDecimal(terrainWorldPlatformBudget(c.platform).collisionRadius) + " m"; }, nullptr, ""},
            {"voxel_quality", "Voxel Volume Quality", "Volumes on Automatic: simpler shapes far away, collision nearer to the player", Kind::Gameplay,
             [](const DeviceRowContext& c) {
                 const VoxelTier tier = voxelPlatformLimits(c.platform).autoTier;
                 const VoxelTierSettings t = voxelTierSettings(tier);
                 return std::string(tier == VoxelTier::High ? "High" : tier == VoxelTier::Medium ? "Medium" : "Low") + ", " +
                        std::to_string(t.lodLevels) + " levels, collision " + std::to_string(t.collisionRadius) + " chunks";
             }, nullptr, ""},
            {"carved_tiles", "Carved Tiles per Step", "Obstacles that move open and close paths more slowly", Kind::Gameplay,
             [](const DeviceRowContext& c) {
                 nav::NavigationSettings navigation;
                 navigation.carveTilesPerTick = c.settings.carveTilesPerTick;
                 return std::to_string(navigation.effectiveCarveTilesPerTick(c.platform));
             },
             [](const DeviceRowContext&) { return std::string("navigation.carve_tiles_per_tick"); }, ""},
            // ---- how it looks
            {"shadow_quality", "Shadow Quality", "Shadows end nearer to the camera and have softer, coarser edges", Kind::Look,
             [](const DeviceRowContext& c) {
                 const ShadowTier tier = QualityResolver::shadowTier(c.settings.shadowTier[(size_t)c.platform]);
                 const ShadowTierSettings& t = ShadowTiers::getSettings(tier);
                 return std::string(devicePlainQuality((int)tier)) + ", " + deviceDecimal(QualityResolver::shadowDistance(t.shadowDistance)) + " m, " +
                        std::to_string(t.maxCascades) + " cascades";
             },
             [](const DeviceRowContext& c) { return platformKey("graphics.shadow_tier.", c); }, ""},
            {"lights", "Lights per Object", "A mesh takes only its strongest lights and averages the rest: a large floor under many lights looks different", Kind::Look,
             [](const DeviceRowContext& c) { return std::string(LightingTiers::usesTiledLights(c.settings.lightMode, LightingTiers::getTier()) ? "All" : "The scene's Max Lights per Object"); },
             [](const DeviceRowContext& c) {
                 return c.settings.lightMode == LightMode::AUTOMATIC ? tierCellOr(DeviceOverride::LightingQuality, c, "graphics.light_mode") : std::string("graphics.light_mode");
             }, ""},
            {"contact_shadows", "Contact Shadows", "The small shadows where things touch", Kind::Look,
             [](const DeviceRowContext&) {
                 const int divisor = LightingTiers::contactShadowDivisor();
                 return std::string(divisor == 0 ? "Off" : divisor == 1 ? "Full resolution" : "Half resolution");
             },
             [](const DeviceRowContext& c) { return tierCellOr(DeviceOverride::ContactShadows, c, ""); }, ""},
            {"atmosphere_quality", "Volumetric Fog and Clouds", "Coarser fog, light shafts and clouds", Kind::Look,
             [](const DeviceRowContext& c) {
                 const AtmosphereQuality quality = QualityResolver::volumetrics(c.settings.atmosphereQuality[c.groupIndex()]);
                 switch (quality) {
                     case AtmosphereQuality::OFF: return std::string("Off");
                     case AtmosphereQuality::LOW: return std::string("Low");
                     case AtmosphereQuality::MEDIUM: return std::string("Medium");
                     default: return std::string("High");
                 }
             },
             [](const DeviceRowContext& c) { return groupKey("quality.atmosphere_quality_", c); }, ""},
            {"material_effects", "Material Effects", "Iridescence, brushed metal and clear coat are simplified", Kind::Look,
             [](const DeviceRowContext& c) {
                 const PbrTier tier = MaterialPbr::resolveTier(c.group != DevicePlatformGroup::Desktop, c.settings.mobilePbrTier);
                 return std::string(tier == PbrTier::FULL ? "Full" : "Reduced");
             },
             [](const DeviceRowContext&) { return std::string("graphics.mobile_pbr_tier"); }, ""},
            {"terrain_material", "Terrain Material", "Fewer painted layers at one point, and repeating textures show more", Kind::Look,
             [](const DeviceRowContext& c) {
                 switch (c.settings.terrainQuality[(size_t)c.platform]) {
                     case terraincore::TerrainQuality::LOW: return std::string("Low");
                     case terraincore::TerrainQuality::MEDIUM: return std::string("Medium");
                     default: return std::string("High");
                 }
             },
             [](const DeviceRowContext& c) { return platformKey("graphics.terrainQuality.", c); }, ""},
            {"foliage_distance", "Foliage Distance", "Grass and trees disappear nearer to the camera", Kind::Look,
             [](const DeviceRowContext& c) { return "x" + deviceDecimal(c.settings.foliageDistanceScale[c.groupIndex()]); },
             [](const DeviceRowContext& c) { return groupKey("quality.foliage_distance_", c); }, ""},
            {"world_detail", "Terrain World Detail", "The ground gets simpler nearer to the camera", Kind::Look,
             [](const DeviceRowContext& c) {
                 const terraincore::WorldPlatformBudget b = terrainWorldPlatformBudget(c.platform);
                 return "x" + deviceDecimal(b.lodDistance) + ", " + std::to_string(b.nearTiles) + " near tiles";
             }, nullptr, ""},
            {"title_3d", "3D Titles", "Simpler lighting, shadows and shapes of Realtime 3D titles on Auto", Kind::Look, titles3DText,
             [](const DeviceRowContext& c) { return tierCellOr(DeviceOverride::TitleArtQuality, c, "title_art.realtime_3d_quality"); }, ""},
            {"title_effects", "Title Effects", "Cheaper versions of the effects of live titles", Kind::Look,
             [](const DeviceRowContext& c) {
                 return std::string(titleart::titleFxTierFor(c.settings.titleEffects.of(c.groupName()), titleCellTier()) == titleart::FxTier::Mobile ? "Mobile" : "Full");
             },
             [](const DeviceRowContext& c) {
                 // the cell only takes effects away, and only at Low
                 const bool cell = c.settings.titleEffects.of(c.groupName()) && titleCellTier() == DeviceTier::Low;
                 return cell ? tierCellOr(DeviceOverride::TitleArtQuality, c, "") : std::string("title_art.effects_quality");
             }, ""},
            {"html_ui_edges", "HTML UI Edges", "Rounded and rotated edges of HTML screens are less smooth", Kind::Look,
             [](const DeviceRowContext& c) {
                 const int set = c.settings.htmlUiSamples;
                 const int samples = set > 0 ? set : UIDocumentSystem::autoSampleCount(c.platform);
                 return samples > 1 ? std::to_string(samples) + " samples" : std::string("1 sample");
             },
             [](const DeviceRowContext&) { return std::string("graphics.html_ui_msaa_samples"); }, ""},
            {"water_wakes", "Water Wakes", "Ripples and boat wakes are coarser", Kind::Look,
             [](const DeviceRowContext&) { return std::to_string(WaterInteractionSystem::getWakeMapSize((int)WaterWakeResolution::AUTO)) + " px"; }, nullptr, ""},
            {"texture_quality", "Texture Quality", "Textures lose their sharpest levels", Kind::Look,
             [](const DeviceRowContext& c) {
                 static const char* const names[] = {"Full", "Half", "Quarter", "Eighth"};
                 return std::string(names[std::clamp(QualityResolver::textureQuality(c.settings.textures.textureQuality[c.groupIndex()]), 0, 3)]);
             },
             [](const DeviceRowContext& c) { return groupKey("texture.texture_quality.", c); }, ""},
            {"texture_size", "Texture Max Size", "Textures with no Max Size of their own are made smaller", Kind::Look,
             [](const DeviceRowContext& c) { return deviceNumber(c.settings.textures.defaultMaxSize[(size_t)c.textures()]) + " px"; },
             [](const DeviceRowContext& c) { return std::string("texture.default_max_size.") + textureFamilyName(c.textures()); }, kPlatformTextures},
            {"texture_format", "Texture Compression", "Another compression has other small defects", Kind::Look,
             [](const DeviceRowContext& c) {
                 switch (c.settings.textures.defaultQuality[(size_t)c.textures()]) {
                     case TextureCookQuality::None: return std::string("None");
                     case TextureCookQuality::Low: return std::string(textureFamilyLabel(c.textures())) + ", Low";
                     case TextureCookQuality::High: return std::string(textureFamilyLabel(c.textures())) + ", High";
                     default: return std::string(textureFamilyLabel(c.textures())) + ", Normal";
                 }
             },
             [](const DeviceRowContext& c) { return std::string("texture.default_quality.") + textureFamilyName(c.textures()); }, kPlatformTextures},
            {"texture_fallback", "Low-Memory Fallback", "On a GPU that reads none of a texture's formats, gradients show bands", Kind::Look,
             [](const DeviceRowContext& c) { return std::string(c.settings.textures.lowMemoryFallback[c.groupIndex()] ? "On" : "Off"); },
             [](const DeviceRowContext& c) { return groupKey("texture.low_memory_fallback.", c); }, "Only such a GPU uses it"},
            // ---- memory
            {"shadow_memory", "Shadow Memory", "When a scene's lights need more, the least important ones cast blockier shadows, then none", Kind::Memory,
             [](const DeviceRowContext& c) {
                 const int mib = c.settings.shadowMemoryMiB[(size_t)c.platform];
                 const ShadowTier tier = QualityResolver::shadowTier(c.settings.shadowTier[(size_t)c.platform]);
                 return deviceMiB(mib > 0 ? (uint64_t)mib << 20 : ShadowTiers::getSettings(tier).memoryBytes);
             },
             [](const DeviceRowContext& c) { return platformKey("graphics.shadow_memory.", c); }, ""},
            {"texture_memory", "Texture Memory", "When a scene's textures need more, the largest lose sharpness", Kind::Memory,
             [](const DeviceRowContext& c) {
                 const int mb = c.settings.textures.memoryBudgetMB[c.groupIndex()];
                 return mb > 0 ? deviceNumber(mb) + " MB" : std::string("No limit");
             },
             [](const DeviceRowContext& c) { return groupKey("texture.memory_budget_mb.", c); }, ""},
            {"world_memory", "Terrain World Memory", "When it is full, tiles that are near keep the far version of the ground", Kind::Memory,
             [](const DeviceRowContext& c) {
                 const terraincore::WorldPlatformBudget b = terrainWorldPlatformBudget(c.platform);
                 return deviceMiB(b.gpuCapBytes) + ", " + std::to_string(b.poolSize) + " tiles";
             }, nullptr, ""},
            {"title_memory", "Title Memory", "Realtime titles that do not fit are drawn again when they come back", Kind::Memory,
             [](const DeviceRowContext& c) { return titleGroupText(c.settings.titleMemory, c.group, " MiB"); },
             [](const DeviceRowContext&) { return std::string("title_art.cache_budget_mib"); }, ""},
            // ---- speed
            {"frame_rate", "Frame Rate Limit", "Scripts that move things without Time.deltaTime run at another speed", Kind::Speed, frameRateText,
             [](const DeviceRowContext&) { return std::string("player.target_frame_rate"); }, "Play runs at this computer's rate"},
            {"upload_budget", "Loading per Frame", "New textures and meshes take more frames to appear", Kind::Speed,
             [](const DeviceRowContext&) { return deviceMiB(QualityResolver::uploadBudgetBytes()); },
             [](const DeviceRowContext& c) { return groupKey("graphics.upload_budget_mb.", c); }, ""},
            {"title_budget", "Title Drawing per Frame", "Animated titles update less often", Kind::Speed,
             [](const DeviceRowContext& c) { return titleGroupText(c.settings.titleBudget, c.group, " ms"); },
             [](const DeviceRowContext&) { return std::string("title_art.frame_budget_ms"); }, ""},
            {"thermal_response", "Thermal Response", "A hot device lowers its resolution, frame rate or effects", Kind::Speed,
             [](const DeviceRowContext& c) { return std::string(QualityResolver::getSettings().thermalResponse[c.groupIndex()] ? "On" : "Off"); },
             [](const DeviceRowContext& c) { return groupKey("quality.thermal_response.", c); }, "Choose a Thermal State in the Game view's Tier menu"},
        };
        return rows;
    }

    // the Device Tier cells a row above already resolves
    bool hasDeviceRow(DeviceOverride field) {
        switch (field) {
            case DeviceOverride::ShadowQuality:
            case DeviceOverride::ShadowDistance:
            case DeviceOverride::Volumetrics:
            case DeviceOverride::TextureQuality:
            case DeviceOverride::TargetFrameRate:
            case DeviceOverride::ParticleBudget:
            case DeviceOverride::LightingQuality:
            case DeviceOverride::ContactShadows:
            case DeviceOverride::TitleArtQuality:
                return true;
            default:
                return false;
        }
    }

    struct DeviceValues {
        std::vector<std::string> rows;
        std::vector<std::string> settings;
        std::vector<AppliedDeviceOverride> tier;
        std::string tierSetting;
        const AppliedDeviceOverride* findCell(DeviceOverride field) const {
            for (const AppliedDeviceOverride& cell : tier) {
                if (cell.field == field) return &cell;
            }
            return nullptr;
        }
    };

    DeviceValues readDevice(const DeviceRowSettings& settings, const DeviceTarget& target) {
        DeviceSimulation simulation;
        simulation.platform = target.platform ? *target.platform : Engine::getPlatform();
        simulation.tier = target.tier;
        const DeviceQualityScope scope(simulation);
        const DeviceRowContext context{settings, *simulation.platform, QualityResolver::getPlatformGroup()};
        DeviceValues values;
        // a script's Device.setTier counts too
        if (const std::optional<DeviceTier> tier = QualityResolver::getTier())
            values.tierSetting = tierKey(context, *tier);
        for (const DeviceRow& row : deviceRows()) {
            values.rows.push_back(row.value(context));
            values.settings.push_back(row.setting ? row.setting(context) : std::string());
        }
        for (const AppliedDeviceOverride& applied : QualityResolver::getAppliedOverrides()) {
            if (applied.source == "tier" && !hasDeviceRow(applied.field)) values.tier.push_back(applied);
        }
        return values;
    }

}

const char* editor::deviceDifferenceKindLabel(DeviceDifferenceKind kind) {
    switch (kind) {
        case DeviceDifferenceKind::Missing: return "Can Be Missing";
        case DeviceDifferenceKind::Gameplay: return "Changes the Game";
        case DeviceDifferenceKind::Look: return "Look";
        case DeviceDifferenceKind::Memory: return "Memory";
        case DeviceDifferenceKind::Speed: return "Speed";
    }
    return "";
}

std::vector<DeviceDifference> editor::compareDevice(const Project& project, const DeviceTarget& target) {
    const DeviceRowSettings settings(project.settings());
    const DeviceValues here = readDevice(settings, {});
    const DeviceValues there = readDevice(settings, target);
    std::vector<DeviceDifference> out;
    const std::vector<DeviceRow>& rows = deviceRows();
    for (size_t i = 0; i < rows.size(); i++) {
        const DeviceRow& row = rows[i];
        out.push_back({row.id, row.label, row.what, row.kind, here.rows[i], there.rows[i], there.settings[i], here.settings[i], row.notInPlay});
    }
    for (int f = 0; f < DEVICE_OVERRIDE_COUNT; f++) {
        const DeviceOverride field = (DeviceOverride)f;
        const AppliedDeviceOverride* mine = here.findCell(field);
        const AppliedDeviceOverride* theirs = there.findCell(field);
        if (!mine && !theirs) continue;
        const DeviceOverrideInfo& info = DeviceOverrides::info(field);
        auto text = [field](const AppliedDeviceOverride* cell) { return cell ? DeviceOverrides::format(field, cell->value) : std::string("The project's"); };
        // a fixed resolution draws at the same size at every scale
        const bool unused = field == DeviceOverride::RenderScale && QualityResolver::getSettings().fixedResolution.height > 0;
        out.push_back({std::string("tier_") + info.key, info.label, info.tooltip, Kind::Look, text(mine), text(theirs),
                       theirs ? there.tierSetting : here.tierSetting, here.tierSetting,
                       unused ? "The project's Fixed Resolution is used instead, unless the scene turns it off" : ""});
    }
    std::stable_sort(out.begin(), out.end(), [](const DeviceDifference& a, const DeviceDifference& b) { return a.kind < b.kind; });
    return out;
}

size_t editor::countDeviceDifferences(const std::vector<DeviceDifference>& rows) {
    return (size_t)std::count_if(rows.begin(), rows.end(), [](const DeviceDifference& row) { return row.isDifferent(); });
}

std::shared_ptr<const DeviceComparison> editor::latestDeviceDifferences(const Project& project, const DeviceTarget& target) {
    static std::optional<DeviceRowSettings> settings;
    static uint32_t revision = 0;
    // one per target asked for: the Game view's and a build's are open at once
    static std::map<std::pair<int, int>, std::shared_ptr<const DeviceComparison>> comparisons;
    DeviceRowSettings now(project.settings());
    if (!settings || revision != QualityResolver::getRevision() || !(*settings == now)) {
        comparisons.clear();
        settings.emplace(std::move(now));
        revision = QualityResolver::getRevision();
    }
    std::shared_ptr<const DeviceComparison>& comparison = comparisons[{target.platform ? (int)*target.platform : -1, target.tier ? (int)*target.tier : -1}];
    if (!comparison) {
        auto fresh = std::make_shared<DeviceComparison>();
        fresh->rows = compareDevice(project, target);
        fresh->different = countDeviceDifferences(fresh->rows);
        comparison = std::move(fresh);
    }
    return comparison;
}

std::vector<std::pair<std::string, mcp::Json>> editor::equalizeDeviceDifference(Project& project, const DeviceDifference& row, const DeviceTarget& target) {
    if (!target.platform || !row.isDifferent() || row.setting.empty()) return {};
    if (row.kind == DeviceDifferenceKind::Memory || row.kind == DeviceDifferenceKind::Speed) return {};
    const SettingRow* there = SettingsRegistry::get().find(row.setting);
    const SettingRow* here = SettingsRegistry::get().find(row.settingHere);
    if (!there || !here) return {};
    // a tier's cells are no value of the other platform's setting
    const auto isTier = [](const std::string& key) { return key.rfind("quality.device_tiers.", 0) == 0; };
    if (isTier(row.setting) != isTier(row.settingHere)) return {};
    SettingsContext context{&project};
    const mcp::Json before = there->get(context);
    mcp::Json value;
    if (row.setting != row.settingHere) {
        value = here->get(context);
    } else if (row.id == "material_effects") {
        value = "full";     // computers always draw them all
    } else if (row.id == "title_3d") {
        value = {{DeviceNames::platform(*target.platform), before.at(DeviceNames::platform(Engine::getPlatform()))}};
        if (value.begin().value() == before.at(value.begin().key())) return {};
    } else if (row.id == "title_effects") {
        const char* there = DeviceNames::group(QualityResolver::platformGroupOf((int)*target.platform));
        value = {{there, before.at(DeviceNames::group(QualityResolver::platformGroupOf((int)Engine::getPlatform())))}};
        if (value.at(there) == before.at(there)) return {};
    } else {
        return {};
    }
    if (value == before) return {};
    return {{row.setting, value}};
}

const char* editor::deviceDifferenceKindName(DeviceDifferenceKind kind) {
    switch (kind) {
        case DeviceDifferenceKind::Missing: return "missing";
        case DeviceDifferenceKind::Gameplay: return "gameplay";
        case DeviceDifferenceKind::Look: return "look";
        case DeviceDifferenceKind::Memory: return "memory";
        case DeviceDifferenceKind::Speed: return "speed";
    }
    return "";
}

DeviceTarget editor::deviceTargetOf(BuildPlatform platform) {
    switch (platform) {
        case BuildPlatform::Windows: return {Target::Windows, {}};
        case BuildPlatform::Linux: return {Target::Linux, {}};
        case BuildPlatform::MacOS: return {Target::MacOS, {}};
        case BuildPlatform::Android: return {Target::Android, {}};
        case BuildPlatform::IOS: return {Target::iOS, {}};
        case BuildPlatform::Web: return {Target::Web, {}};
    }
    return {};
}

std::string editor::deviceTargetLabel(const DeviceTarget& target) {
    if (target.isThisComputer()) return "This Computer";
    std::string label = target.platform ? DeviceNames::platformLabel(*target.platform) : "";
    if (target.tier) label += (label.empty() ? "" : ", ") + std::string(DeviceNames::tierLabel(*target.tier));
    return label;
}

bool editor::sceneFixedResolution(const Project& project, const Scene& scene, int& width, int& height) {
    const FixedResolution& usual = project.settings().getDeviceSettings().fixedResolution;
    const bool own = scene.isFixedResolutionEnabled();
    width = own ? (int)scene.getFixedResolutionWidth() : usual.width;
    height = own ? (int)scene.getFixedResolutionHeight() : usual.height;
    if (height <= 0) return false;
    if (width <= 0) {
        const int canvasWidth = project.settings().getCanvasWidth(), canvasHeight = project.settings().getCanvasHeight();
        width = std::max(1, (int)std::lround((double)height * std::max(1, canvasWidth) / std::max(1, canvasHeight)));
    }
    return true;
}

const DeviceDetectionSettings& editor::projectDeviceDetection(const Project& project) {
    return project.settings().getDeviceSettings().detection;
}

std::string editor::simulationDistancePerTier(const DeviceSettings& settings, float distance) {
    std::string out;
    for (int g = 0; g < DEVICE_PLATFORM_GROUP_COUNT; g++) {
        const DevicePlatformGroup group = (DevicePlatformGroup)g;
        std::string line;
        for (int t = 0; t < DEVICE_TIER_COUNT; t++) {
            const std::optional<float> cell = settings.tier(group, (DeviceTier)t).get(DeviceOverride::SimulationDistance);
            if (!cell) continue;
            char text[64];
            std::snprintf(text, sizeof(text), "%s %.4g m", DeviceNames::tierLabel((DeviceTier)t), std::max(0.0f, distance) * *cell);
            line += (line.empty() ? "" : ", ") + std::string(text);
        }
        if (line.empty()) continue;
        out += (out.empty() ? "" : "\n") + std::string(DeviceNames::groupLabel(group)) + ": " + line;
    }
    return out;
}

std::string editor::simulationDistancePerTier(const Project& project, float distance) {
    return simulationDistancePerTier(project.settings().getDeviceSettings(), distance);
}

const char* editor::deviceNotShownText() {
    return "Not shown here: the device's speed, driver differences, and features its GPU lacks.";
}

// ---------------------------------------------------------------- project/PlatformDefaultValues.h

namespace {

    using terraincore::TerrainQuality;
    static_assert(terraincore::TerrainQualitySettings::PLATFORM_COUNT == ShadowTiers::PLATFORM_COUNT);
    static_assert(equaldefaults::TERRAIN_MATERIAL == static_cast<int>(TerrainQuality::MEDIUM));

    // what every new project was given before Platform Defaults (Engine::Platform: MacOS, iOS, Web, Android, Linux, Windows)
    constexpr std::array<TerrainQuality, terraincore::TerrainQualitySettings::PLATFORM_COUNT> kWrittenTerrainQuality = {
        TerrainQuality::HIGH, TerrainQuality::LOW, TerrainQuality::MEDIUM, TerrainQuality::LOW, TerrainQuality::HIGH, TerrainQuality::HIGH};
    constexpr std::array<FoliageQuality, 3> kWrittenFoliageQuality = {FoliageQuality::HIGH, FoliageQuality::LOW, FoliageQuality::LOW};

    constexpr const char* kDefaultsPlatforms[] = {"windows", "linux", "macos", "ios", "android", "web"};
    constexpr const char* kDefaultsGroups[] = {"desktop", "mobile", "web"};

    constexpr DeviceOverride kTierChoices[] = {DeviceOverride::LightingQuality, DeviceOverride::ContactShadows, DeviceOverride::TitleArtQuality};
    static_assert(PlatformDefaultValues::TIER_CHOICES == DEVICE_PLATFORM_GROUP_COUNT * DEVICE_TIER_COUNT * std::size(kTierChoices));

    template<class Visit>
    void forEachTierChoice(Visit visit) {
        size_t index = 0;
        for (int group = 0; group < DEVICE_PLATFORM_GROUP_COUNT; group++) {
            for (int tier = 0; tier < DEVICE_TIER_COUNT; tier++) {
                for (const DeviceOverride field : kTierChoices) visit(index++, (DevicePlatformGroup)group, (DeviceTier)tier, field);
            }
        }
    }

    // what StreamMigrations (project 4 -> 5) wrote there: the tier, where that was better than the platform's default
    std::optional<float> migratedTierChoice(const PlatformDefaultValues& values, DevicePlatformGroup group, DeviceTier tier, DeviceOverride field) {
        const int quality = std::min((int)tier, 2);
        int usual = group == DevicePlatformGroup::Desktop ? 2 : group == DevicePlatformGroup::Web ? 1 : 0;
        if (field == DeviceOverride::TitleArtQuality) {
            usual = 2;
            for (const char* platform : kDefaultsPlatforms) {
                const std::string name = platform;
                const DevicePlatformGroup own = name == "web" ? DevicePlatformGroup::Web : name == "ios" || name == "android" ? DevicePlatformGroup::Mobile : DevicePlatformGroup::Desktop;
                const std::string title = values.realtime3DQuality.of(platform);
                if (own == group) usual = std::min(usual, title == "low" ? 0 : title == "medium" ? 1 : 2);
            }
        }
        return quality > usual ? std::optional<float>((float)quality) : std::nullopt;
    }

}

PlatformDefaultValues PlatformDefaultValues::defaults(PlatformDefaultsMode mode) {
    PlatformDefaultValues values;
    values.mode = mode;
    const bool equal = mode == PlatformDefaultsMode::EQUAL;
    for (int platform = 0; platform < ShadowTiers::PLATFORM_COUNT; platform++) values.shadowTiers[platform] = ShadowTiers::defaultTier(platform, mode);
    values.atmosphereQuality = ProjectSettings::defaultAtmosphereQuality;
    values.foliageQuality = ProjectSettings::defaultFoliageQuality;
    values.terrainQuality.fill(equal ? static_cast<TerrainQuality>(equaldefaults::TERRAIN_MATERIAL) : TerrainQuality::HIGH);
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
    for (size_t i = 0; i < tierChoices.size(); i++) {
        if (tierChoices[i] == from.tierChoices[i]) values.tierChoices[i] = to.tierChoices[i];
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
        forEachTierChoice([&](size_t i, DevicePlatformGroup group, DeviceTier tier, DeviceOverride field) {
            if (tierChoices[i] == migratedTierChoice(*this, group, tier, field)) unset.tierChoices[i] = from.tierChoices[i];
        });
    }
    return unset.replaced(from, defaults(wanted));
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
    forEachTierChoice([&](size_t i, DevicePlatformGroup group, DeviceTier tier, DeviceOverride field) {
        values.tierChoices[i] = settings.getDeviceSettings().tier(group, tier).get(field);
    });
    return values;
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
    DeviceSettings device = settings.getDeviceSettings();
    forEachTierChoice([&](size_t i, DevicePlatformGroup group, DeviceTier tier, DeviceOverride field) { device.tier(group, tier).set(field, tierChoices[i]); });
    if (device != settings.getDeviceSettings()) settings.setDeviceSettings(device);
}
