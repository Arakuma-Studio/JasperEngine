// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "DeviceSettings.h"

#include "json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <utility>

using namespace jasperengine;
using nlohmann::json;

namespace {

    const char* const kDeviceTierNames[] = {"low", "medium", "high", "ultra"};
    const char* const kDeviceTierLabels[] = {"Low", "Medium", "High", "Ultra"};
    const char* const kDeviceThermalNames[] = {"nominal", "fair", "serious", "critical"};
    const char* const kDeviceThermalLabels[] = {"Nominal", "Fair", "Serious", "Critical"};
    const char* const kDeviceGroupNames[] = {"desktop", "mobile", "web"};
    const char* const kDeviceGroupLabels[] = {"Desktop", "Mobile", "Web"};
    // Platform's order
    const char* const kDevicePlatformNames[] = {"macos", "ios", "web", "android", "linux", "windows"};
    const char* const kDevicePlatformLabels[] = {"macOS", "iOS", "Web", "Android", "Linux", "Windows"};

    const char* const kDeviceShadowNames[] = {"Low", "Medium", "High", "Ultra"};
    const char* const kDeviceLitNames[] = {"Standard", "High"};
    const char* const kDeviceSSAOQualityNames[] = {"Low", "Medium", "High"};
    const char* const kDeviceOffNames[] = {"Off"};
    const char* const kDeviceQualityNames[] = {"Low", "Medium", "High"};
    const char* const kDeviceContactNames[] = {"Off", "Half", "Full"};
    const char* const kDeviceVfxNames[] = {"Baked", "Live"};

    using OverrideKind = DeviceOverrideInfo::Kind;

    // the order of DeviceOverride
    const DeviceOverrideInfo kDeviceOverrides[DEVICE_OVERRIDE_COUNT] = {
        {"render_scale", "Render Scale", "The most this tier renders at (the scene's Render Scale, and dynamic resolution's maximum); 0.1 to 1.",
            OverrideKind::Cap, false, MIN_RENDER_SCALE, 1.0f, false, nullptr, 0},
        {"msaa_samples", "MSAA", "Multisample anti-aliasing at most (1 off, 2, 4).", OverrideKind::Cap, true, 1.0f, 4.0f, false, nullptr, 0},
        {"shadow_quality", "Shadow Quality", "The shadow tier at most (Low, Medium, High, Ultra).", OverrideKind::Cap, true, 0.0f, 3.0f, true, kDeviceShadowNames, 4},
        {"shadow_distance", "Shadow Distance", "Metres of directional shadows at most.", OverrideKind::Cap, false, 1.0f, 100000.0f, true, nullptr, 0},
        {"lod_bias", "LOD Bias", "Multiplies the project's LOD Bias: below 1 switches to coarser LODs nearer.",
            OverrideKind::Multiplier, false, 0.05f, 8.0f, false, nullptr, 0},
        {"shadow_lod_bias", "Shadow LOD Bias", "Multiplies the project's Shadow LOD Bias (the LODs shadow casters draw).",
            OverrideKind::Multiplier, false, 0.05f, 8.0f, true, nullptr, 0},
        {"lit_quality", "Lit Quality", "The Lit shader's quality at most (Standard, High).", OverrideKind::Cap, true, 0.0f, 1.0f, false, kDeviceLitNames, 2},
        {"texture_quality", "Texture Quality", "Top mips of streamable textures dropped, at least (0 full .. 3 an eighth).",
            OverrideKind::AtLeast, true, 0.0f, 3.0f, false, nullptr, 0},
        {"bloom", "Bloom", "Off turns bloom off on this tier.", OverrideKind::Off, true, 0.0f, 0.0f, true, kDeviceOffNames, 1},
        {"ssao", "SSAO", "Off disables both Classic and CORTAO screen-space ambient occlusion on this tier.",
            OverrideKind::Off, true, 0.0f, 0.0f, true, kDeviceOffNames, 1},
        {"volumetrics", "Volumetrics", "Off turns volumetric fog and clouds off on this tier.", OverrideKind::Off, true, 0.0f, 0.0f, true, kDeviceOffNames, 1},
        {"target_frame_rate", "Target Frame Rate", "Frames per second at most (the platform's default rate counts as above it).",
            OverrideKind::Cap, true, 1.0f, 1000.0f, false, nullptr, 0},
        {"max_pixel_lights", "Max Pixel Lights", "Lights per object at most.", OverrideKind::Cap, true, 1.0f, 64.0f, false, nullptr, 0},
        {"particle_budget", "Particle Budget", "Live particles of a scene at most.", OverrideKind::Cap, true, 1.0f, 4194304.0f, false, nullptr, 0},
        {"cavity_samples", "Cavity Samples", "Cavity's World samples at most (4, 8, 16): a smoother or cheaper bevel of the same width. "
            "Screen lines are unchanged; a tier never turns Cavity off.", OverrideKind::Cap, true, 4.0f, 16.0f, true, nullptr, 0},
        {"simulation_distance", "Simulation Distance", "Multiplies every Simulation Culling distance: below 1 simulates a smaller radius.",
            OverrideKind::Multiplier, false, 0.25f, 1.0f, false, nullptr, 0},
        {"spring_bones", "Spring Bones", "Off turns Spring Bones off on this tier: hair, tails and cloth chains show the animation alone.",
            OverrideKind::Off, true, 0.0f, 0.0f, false, kDeviceOffNames, 1},
        {"max_decals", "Max Decals", "Runtime decals (Decals.spawn) alive in a scene at most: a full pool recycles its oldest one.",
            OverrideKind::Cap, true, 1.0f, 4096.0f, false, nullptr, 0},
        {"ssao_quality", "CORTAO Quality", "Caps CORTAO at Low (8 samples), Medium (12) or High (16). "
            "Classic is unchanged. SSAO Off disables both methods.",
            OverrideKind::Cap, true, 0.0f, 2.0f, true, kDeviceSSAOQualityNames, 3},
        {"lighting_quality", "Lighting Quality", "What Light Mode Automatic draws: Low lights per object, Medium and High in screen "
            "tiles (High in finer ones). Low also gives baked shadows on moving objects a hard, stepped edge. Empty: the platform's default.",
            OverrideKind::Choice, true, 0.0f, 2.0f, false, kDeviceQualityNames, 3},
        {"contact_shadows", "Contact Shadows", "The resolution of the lights' contact shadows: Off, Half or Full. Empty: the platform's default.",
            OverrideKind::Choice, true, 0.0f, 2.0f, false, kDeviceContactNames, 3},
        {"vfx_quality", "Visual Effects", "Visual Effects whose Render Mode is Auto: Baked plays the bake of one that has it, Live "
            "simulates. Empty: Live.", OverrideKind::Choice, true, 0.0f, 1.0f, false, kDeviceVfxNames, 2},
        {"title_art_quality", "Title Art Quality", "The quality of titles whose Quality is Auto. Empty: the project's Realtime 3D Quality.",
            OverrideKind::Choice, true, 0.0f, 2.0f, false, kDeviceQualityNames, 3},
    };

    template<size_t N>
    bool deviceNameIndex(const char* const (&names)[N], const char* name, int& index){
        if (!name)
            return false;
        for (size_t i = 0; i < N; i++){
            if (std::strcmp(names[i], name) == 0){
                index = (int)i;
                return true;
            }
        }
        return false;
    }

    std::string deviceLowerCase(std::string text){
        for (char& c : text)
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return text;
    }

}

// ---------------------------------------------------------------- names

const char* DeviceNames::tier(DeviceTier tier){
    return kDeviceTierNames[std::clamp((int)tier, 0, DEVICE_TIER_COUNT - 1)];
}

bool DeviceNames::tierFromName(const char* name, DeviceTier& tier){
    int index = 0;
    if (!name || !deviceNameIndex(kDeviceTierNames, deviceLowerCase(name).c_str(), index))
        return false;
    tier = (DeviceTier)index;
    return true;
}

const char* DeviceNames::tierLabel(DeviceTier tier){
    return kDeviceTierLabels[std::clamp((int)tier, 0, DEVICE_TIER_COUNT - 1)];
}

const char* DeviceNames::thermal(ThermalState state){
    return kDeviceThermalNames[std::clamp((int)state, 0, THERMAL_STATE_COUNT - 1)];
}

bool DeviceNames::thermalFromName(const char* name, ThermalState& state){
    int index = 0;
    if (!name || !deviceNameIndex(kDeviceThermalNames, deviceLowerCase(name).c_str(), index))
        return false;
    state = (ThermalState)index;
    return true;
}

const char* DeviceNames::thermalLabel(ThermalState state){
    return kDeviceThermalLabels[std::clamp((int)state, 0, THERMAL_STATE_COUNT - 1)];
}

const char* DeviceNames::group(DevicePlatformGroup group){
    return kDeviceGroupNames[std::clamp((int)group, 0, DEVICE_PLATFORM_GROUP_COUNT - 1)];
}

bool DeviceNames::groupFromName(const char* name, DevicePlatformGroup& group){
    int index = 0;
    if (!name || !deviceNameIndex(kDeviceGroupNames, deviceLowerCase(name).c_str(), index))
        return false;
    group = (DevicePlatformGroup)index;
    return true;
}

const char* DeviceNames::groupLabel(DevicePlatformGroup group){
    return kDeviceGroupLabels[std::clamp((int)group, 0, DEVICE_PLATFORM_GROUP_COUNT - 1)];
}

const char* DeviceNames::platform(Platform platform){
    return kDevicePlatformNames[std::clamp((int)platform, 0, 5)];
}

bool DeviceNames::platformFromName(const char* name, Platform& platform){
    int index = 0;
    if (!name || !deviceNameIndex(kDevicePlatformNames, deviceLowerCase(name).c_str(), index))
        return false;
    platform = (Platform)index;
    return true;
}

const char* DeviceNames::platformLabel(Platform platform){
    return kDevicePlatformLabels[std::clamp((int)platform, 0, 5)];
}

// ---------------------------------------------------------------- the cells

const DeviceOverrideInfo& DeviceOverrides::info(DeviceOverride field){
    return kDeviceOverrides[std::clamp((int)field, 0, DEVICE_OVERRIDE_COUNT - 1)];
}

bool DeviceOverrides::fromKey(const std::string& key, DeviceOverride& field){
    for (int i = 0; i < DEVICE_OVERRIDE_COUNT; i++){
        if (key == kDeviceOverrides[i].key){
            field = (DeviceOverride)i;
            return true;
        }
    }
    return false;
}

std::string DeviceOverrides::format(DeviceOverride field, float value){
    const DeviceOverrideInfo& item = info(field);
    if (item.names){
        const int index = item.kind == OverrideKind::Off ? 0 : std::clamp((int)std::lround(value), 0, item.nameCount - 1);
        return item.names[index];
    }
    char text[32];
    if (item.integer)
        std::snprintf(text, sizeof(text), "%d", (int)std::lround(value));
    else
        std::snprintf(text, sizeof(text), "%g", value);
    return text;
}

bool DeviceOverrides::validate(DeviceOverride field, float value, std::string& error){
    const DeviceOverrideInfo& item = info(field);
    if (!std::isfinite(value)){
        error = std::string(item.key) + " must be a finite number";
        return false;
    }
    if (item.kind == OverrideKind::Off){
        if (value != 0.0f){
            error = std::string(item.key) + ": a tier only turns it off (false or \"off\"); null inherits";
            return false;
        }
        return true;
    }
    if (item.integer && value != std::floor(value)){
        error = std::string(item.key) + " must be a whole number";
        return false;
    }
    if (value < item.min || value > item.max){
        char range[96];
        std::snprintf(range, sizeof(range), " must be between %g and %g", item.min, item.max);
        error = std::string(item.key) + range;
        return false;
    }
    if (field == DeviceOverride::MsaaSamples && value != 1.0f && value != 2.0f && value != 4.0f){
        error = "msaa_samples must be 1, 2 or 4";
        return false;
    }
    if (field == DeviceOverride::Cavity && value != 4.0f && value != 8.0f && value != 16.0f){
        error = "cavity_samples must be 4, 8 or 16";
        return false;
    }
    return true;
}

bool DeviceOverrides::parse(DeviceOverride field, const std::string& text, float& value, std::string& error){
    const DeviceOverrideInfo& item = info(field);
    const std::string lower = deviceLowerCase(text);
    if (item.names){
        for (int i = 0; i < item.nameCount; i++){
            if (lower == deviceLowerCase(item.names[i])){
                value = item.kind == OverrideKind::Off ? 0.0f : (float)i;
                return true;
            }
        }
        if (item.kind == OverrideKind::Off && (lower == "false" || lower == "0")){
            value = 0.0f;
            return true;
        }
    }
    char* end = nullptr;
    const double number = std::strtod(text.c_str(), &end);
    if (text.empty() || !end || *end != '\0'){
        std::string names;
        for (int i = 0; i < item.nameCount; i++)
            names += std::string(i ? ", " : "") + item.names[i];
        error = std::string(item.key) + ": \"" + text + "\" is not " + (item.names ? "one of " + names : std::string("a number"));
        return false;
    }
    value = (float)number;
    return validate(field, value, error);
}

bool DeviceTierOverrides::empty() const{
    for (const auto& cell : cells)
        if (cell.has_value()) return false;
    return true;
}

// ---------------------------------------------------------------- the settings

DeviceSettings DeviceSettings::recommended(){
    DeviceSettings settings;
    for (auto& group : settings.tiers){
        DeviceTierOverrides& low = group[(size_t)DeviceTier::Low];
        low.set(DeviceOverride::RenderScale, 0.5f);
        low.set(DeviceOverride::ShadowQuality, 0.0f);
        low.set(DeviceOverride::LodBias, 0.5f);
        low.set(DeviceOverride::Volumetrics, 0.0f);
        low.set(DeviceOverride::SSAO, 0.0f);
        low.set(DeviceOverride::SSAOQuality, 0.0f);
        low.set(DeviceOverride::Cavity, 4.0f);
        low.set(DeviceOverride::SimulationDistance, 0.6f);
        low.set(DeviceOverride::MaxDecals, 64.0f);
        DeviceTierOverrides& medium = group[(size_t)DeviceTier::Medium];
        medium.set(DeviceOverride::RenderScale, 0.85f);
        medium.set(DeviceOverride::SSAOQuality, 1.0f);
        medium.set(DeviceOverride::Cavity, 8.0f);
        medium.set(DeviceOverride::SimulationDistance, 0.8f);
        // what the automatic choices do on each tier, whatever the platform
        for (int t = 0; t < DEVICE_TIER_COUNT; t++){
            const float quality = (float)std::min(t, 2);
            group[(size_t)t].set(DeviceOverride::LightingQuality, quality);
            group[(size_t)t].set(DeviceOverride::ContactShadows, quality);
            group[(size_t)t].set(DeviceOverride::TitleArtQuality, quality);
        }
        low.set(DeviceOverride::VfxQuality, 0.0f);
    }
    // desktop and web have no thermal signal, macOS reports one it does not need to act on
    settings.thermalResponse[(size_t)DevicePlatformGroup::Mobile] = true;
    settings.lowMemoryMips = 1;
    return settings;
}

void DeviceSettings::fillQualityCuts(const DeviceSettings& other){
    for (size_t group = 0; group < tiers.size(); group++){
        for (size_t tier = 0; tier < tiers[group].size(); tier++){
            for (size_t f = 0; f < tiers[group][tier].cells.size(); f++){
                std::optional<float>& cell = tiers[group][tier].cells[f];
                if (!cell)
                    cell = other.tiers[group][tier].cells[f];
            }
        }
        thermalResponse[group] = thermalResponse[group] || other.thermalResponse[group];
    }
    if (lowMemoryMips == 0)
        lowMemoryMips = other.lowMemoryMips;
}

bool FixedResolution::resolve(float viewWidth, float viewHeight, int deviceLimit, unsigned int& outWidth, unsigned int& outHeight) const{
    if (height <= 0 || (width <= 0 && !(viewWidth > 0.0f && viewHeight > 0.0f)))
        return false;
    const double high = height;
    const double wide = width > 0 ? (double)width : high * viewWidth / viewHeight;
    const int limit = deviceLimit > 0 ? std::min(deviceLimit, DeviceSettings::MAX_FIXED_RESOLUTION) : DeviceSettings::MAX_FIXED_RESOLUTION;
    const double fit = std::min(1.0, limit / std::max(wide, high));
    outWidth = (unsigned int)std::max(1L, std::lround(wide * fit));
    outHeight = (unsigned int)std::max(1L, std::lround(high * fit));
    return true;
}

void DeviceSettings::clearQualityCuts(){
    for (auto& group : tiers)
        group.fill(DeviceTierOverrides());
    thermalResponse.fill(false);
    lowMemoryMips = 0;
}

bool DeviceSettings::operator==(const DeviceSettings& other) const{
    return tiers == other.tiers && lodBias == other.lodBias && shadowLodBias == other.shadowLodBias &&
           thermalResponse == other.thermalResponse && thermalSerious == other.thermalSerious &&
           thermalCritical == other.thermalCritical && thermalMinRenderScale == other.thermalMinRenderScale &&
           fixedResolution == other.fixedResolution && recoverySeconds == other.recoverySeconds &&
           lowMemoryMips == other.lowMemoryMips && uploadBudgetMB == other.uploadBudgetMB &&
           forcedTier == other.forcedTier && detection == other.detection;
}

namespace {

    struct DeviceRuleNumber {
        const char* key;
        int DeviceTierRule::* field;
    };
    const DeviceRuleNumber kDeviceRuleNumbers[] = {{"memory_from_mb", &DeviceTierRule::memoryFromMB},
                                                   {"memory_to_mb", &DeviceTierRule::memoryToMB},
                                                   {"cores_from", &DeviceTierRule::coresFrom},
                                                   {"cores_to", &DeviceTierRule::coresTo}};

    json deviceRuleToJson(const DeviceTierRule& rule){
        if (!rule.unreadable.empty())
            return json::parse(rule.unreadable, nullptr, false);
        json out = json::object();
        if (rule.platform != DeviceRulePlatform::Any)
            out["platform"] = DeviceRules::platform(rule.platform);
        if (!rule.gpu.empty())
            out["gpu"] = rule.gpu;
        if (!rule.vendor.empty())
            out["vendor"] = rule.vendor;
        for (const DeviceRuleNumber& number : kDeviceRuleNumbers)
            if (rule.*number.field > 0)
                out[number.key] = rule.*number.field;
        out["tier"] = kDeviceTierNames[(size_t)rule.tier];
        return out;
    }

    // never fails: a rule with a key or a value it does not know is kept as it was and holds for no
    // device (a condition left out would make it hold for more devices than it says)
    DeviceTierRule deviceRuleFromJson(const json& value){
        DeviceTierRule rule;
        bool ok = value.is_object() && value.contains("tier");
        if (ok){
            for (auto& [key, item] : value.items()){
                const auto number = std::find_if(std::begin(kDeviceRuleNumbers), std::end(kDeviceRuleNumbers),
                                                 [&key = key](const DeviceRuleNumber& known){ return key == known.key; });
                if (number != std::end(kDeviceRuleNumbers)){
                    ok = ok && item.is_number_integer() && item.get<double>() >= 0 && item.get<double>() <= DeviceRules::MAX_MEMORY_MB;
                    if (ok)
                        rule.*number->field = item.get<int>();
                }else if (key == "gpu" && (item.is_string() || item.is_number())){
                    // YAML reads an unquoted 650 as a number
                    rule.gpu = item.is_string() ? item.get<std::string>() : item.dump();
                }else if (key == "vendor" && item.is_string()){
                    rule.vendor = item.get<std::string>();
                }else if (key == "platform" && item.is_string()){
                    ok = ok && DeviceRules::platformFromName(item.get<std::string>(), rule.platform);
                }else if (key == "tier" && item.is_string()){
                    ok = ok && DeviceNames::tierFromName(item.get<std::string>().c_str(), rule.tier);
                }else{
                    ok = false;
                }
            }
        }
        if (!ok){
            rule = DeviceTierRule();
            rule.unreadable = value.dump();
        }
        return rule;
    }

}

std::string DeviceSettings::toJson() const{
    const DeviceSettings defaults;
    json out = json::object();
    json tierTable = json::object();
    for (int g = 0; g < DEVICE_PLATFORM_GROUP_COUNT; g++){
        json groupJson = json::object();
        for (int t = 0; t < DEVICE_TIER_COUNT; t++){
            json tierJson = json::object();
            for (int f = 0; f < DEVICE_OVERRIDE_COUNT; f++){
                const std::optional<float>& cell = tiers[g][t].cells[f];
                if (cell == defaults.tiers[g][t].cells[f])
                    continue;
                tierJson[kDeviceOverrides[f].key] = cell.has_value() ? json(*cell) : json(nullptr);
            }
            if (!tierJson.empty())
                groupJson[kDeviceTierNames[t]] = tierJson;
        }
        if (!groupJson.empty())
            tierTable[kDeviceGroupNames[g]] = groupJson;
    }
    if (!tierTable.empty())
        out["tiers"] = tierTable;
    if (lodBias != defaults.lodBias)
        out["lod_bias"] = lodBias;
    if (shadowLodBias != defaults.shadowLodBias)
        out["shadow_lod_bias"] = shadowLodBias;
    if (lowMemoryMips != defaults.lowMemoryMips)
        out["low_memory_mips"] = lowMemoryMips;
    if (recoverySeconds != defaults.recoverySeconds)
        out["recovery_seconds"] = recoverySeconds;
    if (fixedResolution != defaults.fixedResolution){
        out["fixed_resolution"] = {{"height", fixedResolution.height}};
        if (fixedResolution.width > 0)
            out["fixed_resolution"]["width"] = fixedResolution.width;
        if (fixedResolution.nearest)
            out["fixed_resolution"]["filter"] = "nearest";
    }
    if (detection.thresholds != defaults.detection.thresholds){
        const DeviceTierThresholds& at = detection.thresholds;
        out["detection"]["thresholds"] = {{"mobile_low_mb", at.mobileLowMB}, {"mobile_medium_mb", at.mobileMediumMB},
                                          {"mobile_unknown", kDeviceTierNames[(size_t)at.mobileUnknown]},
                                          {"web_low_mb", at.webLowMB}, {"desktop_medium_cores", at.desktopMediumCores}};
    }
    for (const DeviceTierRule& rule : detection.rules)
        out["detection"]["rules"].push_back(deviceRuleToJson(rule));
    if (thermalMinRenderScale != defaults.thermalMinRenderScale)
        out["thermal_min_render_scale"] = thermalMinRenderScale;
    const auto writeStep = [&out](const char* key, const DeviceThermalStep& step, const DeviceThermalStep& usual){
        if (step.renderScale != usual.renderScale)
            out[key]["render_scale"] = step.renderScale;
        if (step.maxFrameRate != usual.maxFrameRate)
            out[key]["max_frame_rate"] = step.maxFrameRate;
        if (step.lowerTier != usual.lowerTier)
            out[key]["lower_tier"] = step.lowerTier;
    };
    writeStep("thermal_serious", thermalSerious, defaults.thermalSerious);
    writeStep("thermal_critical", thermalCritical, defaults.thermalCritical);
    for (int g = 0; g < DEVICE_PLATFORM_GROUP_COUNT; g++){
        if (thermalResponse[g] != defaults.thermalResponse[g])
            out["thermal_response"][kDeviceGroupNames[g]] = thermalResponse[g];
        if (uploadBudgetMB[g] != defaults.uploadBudgetMB[g])
            out["upload_budget_mb"][kDeviceGroupNames[g]] = uploadBudgetMB[g];
        if (forcedTier[g])
            out["forced_tier"][kDeviceGroupNames[g]] = kDeviceTierNames[(size_t)*forcedTier[g]];
    }
    return out.dump();
}

bool DeviceSettings::fromJson(const std::string& text, DeviceSettings& out, std::string& error){
    return fromJson(text, out, error, DeviceSettings());
}

bool DeviceSettings::fromJson(const std::string& text, DeviceSettings& out, std::string& error, const DeviceSettings& base){
    out = base;
    const json parsed = json::parse(text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()){
        error = "the device settings are not a JSON object";
        return false;
    }
    auto number = [&](const json& value, const char* what, float& target) -> bool {
        if (!value.is_number()){
            error = std::string(what) + " must be a number";
            return false;
        }
        target = value.get<float>();
        return true;
    };
    if (auto it = parsed.find("tiers"); it != parsed.end() && it->is_object()){
        for (auto& [groupName, groupJson] : it->items()){
            DevicePlatformGroup group;
            if (!DeviceNames::groupFromName(groupName.c_str(), group) || !groupJson.is_object()){
                error = "tiers." + groupName + ": not a platform group (desktop, mobile, web)";
                return false;
            }
            for (auto& [tierName, tierJson] : groupJson.items()){
                DeviceTier tier;
                if (!DeviceNames::tierFromName(tierName.c_str(), tier) || !tierJson.is_object()){
                    error = "tiers." + groupName + "." + tierName + ": not a tier (low, medium, high, ultra)";
                    return false;
                }
                for (auto& [key, value] : tierJson.items()){
                    DeviceOverride field;
                    if (!DeviceOverrides::fromKey(key, field)){
                        // a newer player's cell: ignored, as any unknown key
                        continue;
                    }
                    if (value.is_null()){
                        out.tier(group, tier).set(field, std::nullopt);
                        continue;
                    }
                    float cell = 0.0f;
                    if (value.is_boolean() && DeviceOverrides::info(field).kind == DeviceOverrideInfo::Kind::Off){
                        if (value.get<bool>()){
                            error = "tiers." + groupName + "." + tierName + "." + key + ": a tier only turns it off";
                            return false;
                        }
                    }else if (!number(value, key.c_str(), cell) || !DeviceOverrides::validate(field, cell, error)){
                        return false;
                    }
                    out.tier(group, tier).set(field, cell);
                }
            }
        }
    }
    using Bias = std::pair<const char*, float*>;
    for (const Bias& bias : {Bias{"lod_bias", &out.lodBias}, Bias{"shadow_lod_bias", &out.shadowLodBias}}){
        const char* key = bias.first;
        float* target = bias.second;
        auto it = parsed.find(key);
        if (it == parsed.end())
            continue;
        if (!number(*it, key, *target))
            return false;
        if (!(*target >= 0.05f && *target <= 8.0f)){
            error = std::string(key) + " must be between 0.05 and 8";
            return false;
        }
    }
    if (auto it = parsed.find("low_memory_mips"); it != parsed.end()){
        if (!it->is_number_integer() || it->get<int>() < 0 || it->get<int>() > MAX_LOW_MEMORY_MIPS){
            error = "low_memory_mips must be 0, 1 or 2";
            return false;
        }
        out.lowMemoryMips = it->get<int>();
    }
    if (auto it = parsed.find("recovery_seconds"); it != parsed.end()){
        if (!number(*it, "recovery_seconds", out.recoverySeconds))
            return false;
        if (!(out.recoverySeconds >= 0.0f && out.recoverySeconds <= MAX_RECOVERY_SECONDS)){
            error = "recovery_seconds must be between 0 and 600";
            return false;
        }
    }
    if (auto it = parsed.find("fixed_resolution"); it != parsed.end()){
        if (!it->is_object()){
            error = "fixed_resolution must be an object";
            return false;
        }
        const std::pair<const char*, int*> sizes[] = {{"width", &out.fixedResolution.width}, {"height", &out.fixedResolution.height}};
        for (const auto& size : sizes){
            auto value = it->find(size.first);
            if (value == it->end())
                continue;
            if (!value->is_number_integer() || value->get<int>() < 0 || value->get<int>() > MAX_FIXED_RESOLUTION){
                error = std::string("fixed_resolution.") + size.first + " must be a whole number from 0 to 8192";
                return false;
            }
            *size.second = value->get<int>();
        }
        if (auto value = it->find("filter"); value != it->end()){
            if (*value != "nearest" && *value != "linear"){
                error = "fixed_resolution.filter must be nearest or linear";
                return false;
            }
            out.fixedResolution.nearest = *value == "nearest";
        }
    }
    if (auto it = parsed.find("detection"); it != parsed.end()){
        if (!it->is_object()){
            error = "detection must be an object";
            return false;
        }
        if (auto rules = it->find("rules"); rules != it->end()){
            if (!rules->is_array() || rules->size() > DeviceRules::MAX_RULES){
                error = "detection.rules must be a list of at most 256 rules";
                return false;
            }
            out.detection.rules.clear();
            for (const json& rule : *rules)
                out.detection.rules.push_back(deviceRuleFromJson(rule));
        }
        if (auto at = it->find("thresholds"); at != it->end()){
            DeviceTierThresholds& to = out.detection.thresholds;
            const std::pair<const char*, int*> numbers[] = {{"mobile_low_mb", &to.mobileLowMB}, {"mobile_medium_mb", &to.mobileMediumMB},
                                                            {"web_low_mb", &to.webLowMB}, {"desktop_medium_cores", &to.desktopMediumCores}};
            for (const auto& number : numbers){
                if (!at->is_object() || !at->contains(number.first))
                    continue;
                const json& value = (*at)[number.first];
                if (!value.is_number_integer() || value.get<double>() < 0 || value.get<double>() > DeviceRules::MAX_MEMORY_MB){
                    error = std::string("detection.thresholds.") + number.first + " must be a whole number from 0 to 1048576";
                    return false;
                }
                *number.second = value.get<int>();
            }
            if (at->is_object() && at->contains("mobile_unknown")){
                const json& value = (*at)["mobile_unknown"];
                if (!value.is_string() || !DeviceNames::tierFromName(value.get<std::string>().c_str(), to.mobileUnknown)){
                    error = "detection.thresholds.mobile_unknown must be low, medium, high or ultra";
                    return false;
                }
            }
        }
    }
    if (auto it = parsed.find("thermal_min_render_scale"); it != parsed.end()){
        if (!it->is_number_integer() || it->get<int>() < MIN_THERMAL_RENDER_SCALE || it->get<int>() > 100){
            error = "thermal_min_render_scale must be a whole per cent from 10 to 100";
            return false;
        }
        out.thermalMinRenderScale = it->get<int>();
    }
    const auto readStep = [&](const char* key, DeviceThermalStep& step) -> bool {
        auto it = parsed.find(key);
        if (it == parsed.end())
            return true;
        if (!it->is_object()){
            error = std::string(key) + " must be an object";
            return false;
        }
        if (auto value = it->find("render_scale"); value != it->end()){
            const int percent = value->is_number_integer() ? value->get<int>() : -1;
            if (percent != 0 && (percent < MIN_THERMAL_RENDER_SCALE || percent > 100)){
                error = std::string(key) + ".render_scale must be 0 (unchanged) or a whole per cent from 10 to 100";
                return false;
            }
            step.renderScale = percent;
        }
        if (auto value = it->find("max_frame_rate"); value != it->end()){
            if (!value->is_number_integer() || value->get<int>() < 0 || value->get<int>() > MAX_THERMAL_FRAME_RATE){
                error = std::string(key) + ".max_frame_rate must be 0 (no cap) or a whole number up to 1000";
                return false;
            }
            step.maxFrameRate = value->get<int>();
        }
        if (auto value = it->find("lower_tier"); value != it->end()){
            if (!value->is_boolean()){
                error = std::string(key) + ".lower_tier must be true or false";
                return false;
            }
            step.lowerTier = value->get<bool>();
        }
        return true;
    };
    if (!readStep("thermal_serious", out.thermalSerious) || !readStep("thermal_critical", out.thermalCritical))
        return false;
    for (int g = 0; g < DEVICE_PLATFORM_GROUP_COUNT; g++){
        if (auto it = parsed.find("thermal_response"); it != parsed.end() && it->is_object() && it->contains(kDeviceGroupNames[g])){
            const json& value = (*it)[kDeviceGroupNames[g]];
            if (!value.is_boolean()){
                error = std::string("thermal_response.") + kDeviceGroupNames[g] + " must be true or false";
                return false;
            }
            out.thermalResponse[g] = value.get<bool>();
        }
        if (auto it = parsed.find("upload_budget_mb"); it != parsed.end() && it->is_object() && it->contains(kDeviceGroupNames[g])){
            const json& value = (*it)[kDeviceGroupNames[g]];
            if (!value.is_number_integer() || value.get<int>() < MIN_UPLOAD_BUDGET_MB || value.get<int>() > MAX_UPLOAD_BUDGET_MB){
                error = std::string("upload_budget_mb.") + kDeviceGroupNames[g] + " must be a whole number of MB from 1 to 1024";
                return false;
            }
            out.uploadBudgetMB[g] = value.get<int>();
        }
        if (auto it = parsed.find("forced_tier"); it != parsed.end() && it->is_object() && it->contains(kDeviceGroupNames[g])){
            const json& value = (*it)[kDeviceGroupNames[g]];
            DeviceTier tier = DeviceTier::Low;
            if (value.is_null())
                continue;
            if (!value.is_string() || !DeviceNames::tierFromName(value.get<std::string>().c_str(), tier)){
                error = std::string("forced_tier.") + kDeviceGroupNames[g] + " must be low, medium, high or ultra";
                return false;
            }
            out.forcedTier[g] = tier;
        }
    }
    return true;
}
