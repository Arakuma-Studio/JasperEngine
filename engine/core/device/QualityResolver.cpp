// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "QualityResolver.h"

#include "Engine.h"
#include "render/SystemRender.h"

#include <algorithm>
#include <cmath>

using namespace jasperengine;

std::atomic<uint32_t> QualityResolver::revision{1};

namespace {

    struct QualityResolverState {
        DeviceSettings settings;
        DevicePlatformGroup group = QualityResolver::platformGroupOf((int)Engine::getPlatform());
        std::optional<DeviceTier> tier;
        ThermalState reported = ThermalState::Nominal;
        ThermalState applied = ThermalState::Nominal;
        // seconds the reported state has stayed below the applied one
        double below = 0.0;
        int memoryDrop = 0;
        // seconds since the last memory warning, or since the last mip came back
        double sinceWarning = 0.0;
        // the game was given a mip back since the last warning; and the mips that stay away for the rest
        // of the run, because a warning came after one was given back
        bool mipReturned = false;
        int memoryFloor = 0;
        // a script's own resolution for the rest of the run, instead of the project's
        std::optional<FixedResolution> scriptResolution;

        // what the getters read, rebuilt on every change
        DeviceTierOverrides effective;
        // the cells a Critical step took from the tier below
        std::array<bool, DEVICE_OVERRIDE_COUNT> fromThermal = {};
        ThermalState response = ThermalState::Nominal;
        bool active = false;
    };

#if defined(JASPERENGINE_EDITOR) || defined(JASPERENGINE_QUALITY_TARGET)
    struct QualityTarget {
        Platform platform;
        QualityResolverState state;
        QualityTarget* outer;
    };
    // of this thread's QualityTargetScope
    thread_local QualityTarget* qualityTarget = nullptr;
#endif

    QualityResolverState& qualityState(){
#if defined(JASPERENGINE_EDITOR) || defined(JASPERENGINE_QUALITY_TARGET)
        if (qualityTarget)
            return qualityTarget->state;
#endif
        static QualityResolverState* s = new QualityResolverState();
        return *s;
    }

    // the stricter of two cells of a field
    std::optional<float> stricterDeviceCell(DeviceOverride field, const std::optional<float>& a, const std::optional<float>& b){
        if (!a) return b;
        if (!b) return a;
        switch (DeviceOverrides::info(field).kind){
            case DeviceOverrideInfo::Kind::AtLeast: return std::max(*a, *b);
            case DeviceOverrideInfo::Kind::Multiplier: return std::min(*a, *b);
            case DeviceOverrideInfo::Kind::Off: return 0.0f;
            case DeviceOverrideInfo::Kind::Cap:
            case DeviceOverrideInfo::Kind::Choice: return std::min(*a, *b);
        }
        return a;
    }

    std::vector<QualityResolverState>& stateStack(){
        static std::vector<QualityResolverState>* stack = new std::vector<QualityResolverState>();
        return *stack;
    }

    const std::optional<float>& resolvedCell(DeviceOverride field){
        return qualityState().effective.get(field);
    }

    // what the response does at its state; none below Serious
    const DeviceThermalStep& thermalStep(){
        static const DeviceThermalStep none;
        const QualityResolverState& s = qualityState();
        return s.response == ThermalState::Critical ? s.settings.thermalCritical :
               s.response == ThermalState::Serious ? s.settings.thermalSerious : none;
    }

}

void QualityResolver::changed(){
    rebuild();
    revision.fetch_add(1, std::memory_order_acq_rel);
}

void QualityResolver::thermalChanged(){
    // with the response off a hot device changes no value: nothing has to resolve again
    const QualityResolverState& s = qualityState();
    if (s.settings.thermalResponse[(size_t)s.group])
        changed();
}

void QualityResolver::rebuild(){
    QualityResolverState& s = qualityState();
    s.response = s.settings.thermalResponse[(size_t)s.group] ? s.applied : ThermalState::Nominal;
    s.effective = s.tier ? s.settings.tier(s.group, *s.tier) : DeviceTierOverrides();
    s.fromThermal.fill(false);
    if (thermalStep().lowerTier){
        // the next tier down's shadows and post-processing (the project's values count as Ultra)
        const DeviceTier down = s.tier ? (DeviceTier)std::max((int)*s.tier - 1, 0) : DeviceTier::High;
        const DeviceTierOverrides& lower = s.settings.tier(s.group, down);
        for (int f = 0; f < DEVICE_OVERRIDE_COUNT; f++){
            const DeviceOverride field = (DeviceOverride)f;
            if (!DeviceOverrides::info(field).thermalCritical)
                continue;
            const std::optional<float> merged = stricterDeviceCell(field, s.effective.get(field), lower.get(field));
            s.fromThermal[f] = merged != s.effective.get(field);
            s.effective.set(field, merged);
        }
    }
    s.active = !s.effective.empty() || s.response >= ThermalState::Serious || s.memoryDrop > 0 ||
               s.settings.lodBias != 1.0f || s.settings.shadowLodBias != 1.0f;
}

void QualityResolver::setSettings(const DeviceSettings& settings){
    QualityResolverState& s = qualityState();
    if (settings == s.settings)
        return;
    s.settings = settings;
    s.memoryDrop = std::min(s.memoryDrop, settings.lowMemoryMips);
    s.memoryFloor = std::min(s.memoryFloor, settings.lowMemoryMips);
    changed();
}

const DeviceSettings& QualityResolver::getSettings(){
    return qualityState().settings;
}

void QualityResolver::setPlatformGroup(DevicePlatformGroup group){
    if (group == qualityState().group)
        return;
    qualityState().group = group;
    changed();
}

DevicePlatformGroup QualityResolver::getPlatformGroup(){
    return qualityState().group;
}

DevicePlatformGroup QualityResolver::platformGroupOf(int enginePlatform){
    switch ((Platform)enginePlatform){
        case Platform::iOS:
        case Platform::Android:
            return DevicePlatformGroup::Mobile;
        case Platform::Web:
            return DevicePlatformGroup::Web;
        default:
            return DevicePlatformGroup::Desktop;
    }
}

void QualityResolver::setTier(std::optional<DeviceTier> tier){
    if (tier == qualityState().tier)
        return;
    qualityState().tier = tier;
    changed();
}

std::optional<DeviceTier> QualityResolver::getTier(){
    return qualityState().tier;
}

void QualityResolver::setThermalState(ThermalState reported){
    QualityResolverState& s = qualityState();
    s.reported = reported;
    if (reported > s.applied){
        s.applied = reported;
        s.below = 0.0;
        thermalChanged();
    }else if (reported == s.applied){
        s.below = 0.0;
    }
}

ThermalState QualityResolver::getReportedThermalState(){
    return qualityState().reported;
}

ThermalState QualityResolver::getThermalResponse(){
    return qualityState().response;
}

double QualityResolver::getRecoverySeconds(){
    const QualityResolverState& s = qualityState();
    return s.reported < s.applied ? std::max((double)s.settings.recoverySeconds - s.below, 0.0) : 0.0;
}

void QualityResolver::update(double seconds){
    QualityResolverState& s = qualityState();
    if (!(seconds > 0.0))
        return;
    if (s.reported < s.applied){
        s.below += seconds;
        if (s.below >= s.settings.recoverySeconds){
            // one state down, and another wait for the next
            s.applied = (ThermalState)((int)s.applied - 1);
            s.below = 0.0;
            thermalChanged();
        }
    }
    if (s.memoryDrop > s.memoryFloor){
        s.sinceWarning += seconds;
        if (s.sinceWarning >= s.settings.recoverySeconds){
            // no warning since: a mip comes back, and another wait for the next
            s.memoryDrop--;
            s.mipReturned = true;
            s.sinceWarning = 0.0;
            changed();
        }
    }
}

void QualityResolver::addMemoryPressure(){
    QualityResolverState& s = qualityState();
    s.sinceWarning = 0.0;
    if (s.memoryDrop >= s.settings.lowMemoryMips)
        return;
    s.memoryDrop++;
    // the game needs what the mip took: giving it back again would only bring the next warning
    if (s.mipReturned)
        s.memoryFloor = s.memoryDrop;
    s.mipReturned = false;
    changed();
}

int QualityResolver::getMemoryDrop(){
    return qualityState().memoryDrop;
}

void QualityResolver::resetResponse(){
    QualityResolverState& s = qualityState();
    s.mipReturned = false;
    s.memoryFloor = 0;
    if (s.reported == ThermalState::Nominal && s.applied == ThermalState::Nominal && s.memoryDrop == 0)
        return;
    s.reported = ThermalState::Nominal;
    s.applied = ThermalState::Nominal;
    s.below = 0.0;
    s.memoryDrop = 0;
    changed();
}

void QualityResolver::pushState(){
    stateStack().push_back(qualityState());
}

void QualityResolver::popState(){
    if (stateStack().empty())
        return;
    qualityState() = stateStack().back();
    stateStack().pop_back();
    changed();
}

void QualityResolver::forceThermalResponse(ThermalState state){
    QualityResolverState& s = qualityState();
    s.reported = state;
    s.applied = state;
    s.below = 0.0;
    changed();
}

void QualityResolver::reset(){
    QualityResolverState& s = qualityState();
    s = QualityResolverState();
    changed();
}

#if defined(JASPERENGINE_EDITOR) || defined(JASPERENGINE_QUALITY_TARGET)
// ---------------------------------------------------------------- another device's

QualityTargetScope::QualityTargetScope(Platform platform, DeviceTier tier, bool keepResponse){
    const auto entered = std::make_shared<QualityTarget>(QualityTarget{platform, qualityState(), qualityTarget});
    entered->state.group = QualityResolver::platformGroupOf((int)platform);
    entered->state.tier = tier;
    if (!keepResponse){
        entered->state.applied = ThermalState::Nominal;
        entered->state.memoryDrop = 0;
    }
    target = entered;
    qualityTarget = entered.get();
    QualityResolver::rebuild();
}

QualityTargetScope::~QualityTargetScope(){
    qualityTarget = static_cast<QualityTarget*>(target.get())->outer;
}

std::optional<Platform> QualityTargetScope::currentPlatform(){
    return qualityTarget ? std::optional<Platform>(qualityTarget->platform) : std::nullopt;
}
#endif

// ---------------------------------------------------------------- the values

float QualityResolver::renderScale(float sceneScale){
    if (!qualityState().active)
        return sceneScale;
    float scale = sceneScale;
    if (const auto& c = resolvedCell(DeviceOverride::RenderScale))
        scale = std::min(scale, *c);
    if (thermalStep().renderScale > 0){
        // heat never takes a scale under the project's Lowest Render Scale, nor raises a lower one
        const float lowest = std::min(scale, (float)qualityState().settings.thermalMinRenderScale / 100.0f);
        scale = std::max(scale * (float)thermalStep().renderScale / 100.0f, lowest);
    }
    return std::max(scale, MIN_RENDER_SCALE);
}

bool QualityResolver::fixedResolution(float viewWidth, float viewHeight, unsigned int& width, unsigned int& height, bool& nearest){
    const QualityResolverState& s = qualityState();
    const FixedResolution& fixed = s.scriptResolution ? *s.scriptResolution : s.settings.fixedResolution;
    nearest = fixed.nearest;
    return fixed.resolve(viewWidth, viewHeight, SystemRender::getFeatures().maxTextureSize2D, width, height);
}

void QualityResolver::setScriptResolution(std::optional<FixedResolution> resolution){
    qualityState().scriptResolution = resolution;
}

int QualityResolver::msaaSamples(int sceneSamples){
    const auto& c = resolvedCell(DeviceOverride::MsaaSamples);
    return c ? std::min(sceneSamples, (int)*c) : sceneSamples;
}

ShadowTier QualityResolver::shadowTier(ShadowTier tier){
    const auto& c = resolvedCell(DeviceOverride::ShadowQuality);
    return c ? (ShadowTier)std::min((int)tier, (int)*c) : tier;
}

float QualityResolver::shadowDistance(float metres){
    const auto& c = resolvedCell(DeviceOverride::ShadowDistance);
    return (c && metres > *c) ? *c : metres;
}

float QualityResolver::lodBias(){
    const auto& c = resolvedCell(DeviceOverride::LodBias);
    return qualityState().settings.lodBias * (c ? *c : 1.0f);
}

float QualityResolver::shadowLodBias(){
    const auto& c = resolvedCell(DeviceOverride::ShadowLodBias);
    return qualityState().settings.shadowLodBias * (c ? *c : 1.0f);
}

LitQuality QualityResolver::litQuality(LitQuality quality){
    const auto& c = resolvedCell(DeviceOverride::LitQuality);
    return c ? (LitQuality)std::min((int)quality, (int)*c) : quality;
}

int QualityResolver::textureQuality(int projectQuality){
    if (!qualityState().active)
        return projectQuality;
    int quality = projectQuality;
    if (const auto& c = resolvedCell(DeviceOverride::TextureQuality))
        quality = std::max(quality, (int)*c);
    return std::clamp(quality + qualityState().memoryDrop, 0, 3);
}

bool QualityResolver::springBones(){
    return !resolvedCell(DeviceOverride::SpringBones).has_value();
}

bool QualityResolver::bloom(bool enabled){
    return enabled && !resolvedCell(DeviceOverride::Bloom).has_value();
}

bool QualityResolver::ssao(bool enabled){
    return enabled && !resolvedCell(DeviceOverride::SSAO).has_value();
}

int QualityResolver::ssaoQuality(int requested){
    const int quality = std::clamp(requested, 0, 2);
    const auto& cap = resolvedCell(DeviceOverride::SSAOQuality);
    return cap && *cap < (float)quality ? (int)std::max(0.0f, *cap) : quality;
}

int QualityResolver::cavityWorldSamples(int samples){
    const auto& c = resolvedCell(DeviceOverride::Cavity);
    return c ? std::min(samples, (int)*c) : samples;
}

AtmosphereQuality QualityResolver::volumetrics(AtmosphereQuality quality){
    return resolvedCell(DeviceOverride::Volumetrics).has_value() ? AtmosphereQuality::OFF : quality;
}

int QualityResolver::targetFrameRate(int fps){
    const int cap = frameRateCap();
    if (cap <= 0)
        return fps;
    return fps <= 0 ? cap : std::min(fps, cap);
}

int QualityResolver::frameRateCap(){
    if (!qualityState().active)
        return 0;
    int cap = thermalStep().maxFrameRate;
    if (const auto& c = resolvedCell(DeviceOverride::TargetFrameRate))
        cap = cap > 0 ? std::min(cap, (int)*c) : (int)*c;
    return cap;
}

int QualityResolver::maxPixelLights(int lights){
    const auto& c = resolvedCell(DeviceOverride::MaxPixelLights);
    return c ? std::min(lights, (int)*c) : lights;
}

uint32_t QualityResolver::particleBudget(uint32_t budget){
    const auto& c = resolvedCell(DeviceOverride::ParticleBudget);
    return c ? std::min(budget, (uint32_t)*c) : budget;
}

uint32_t QualityResolver::maxDecals(uint32_t maxDecals){
    const auto& c = resolvedCell(DeviceOverride::MaxDecals);
    return c ? std::min(maxDecals, (uint32_t)*c) : maxDecals;
}

float QualityResolver::simulationDistanceScale(){
    const auto& c = resolvedCell(DeviceOverride::SimulationDistance);
    return c ? std::clamp(*c, 0.25f, 1.0f) : 1.0f;
}

std::optional<int> QualityResolver::automaticChoice(DeviceOverride field){
    const auto& c = resolvedCell(field);
    return c ? std::optional<int>((int)*c) : std::nullopt;
}

uint64_t QualityResolver::uploadBudgetBytes(){
    const QualityResolverState& s = qualityState();
    return (uint64_t)std::max(s.settings.uploadBudgetMB[(size_t)s.group], 1) * 1024ull * 1024ull;
}

std::vector<AppliedDeviceOverride> QualityResolver::getAppliedOverrides(){
    const QualityResolverState& s = qualityState();
    std::vector<AppliedDeviceOverride> applied;
    for (int f = 0; f < DEVICE_OVERRIDE_COUNT; f++){
        const auto& value = s.effective.cells[f];
        if (value)
            applied.push_back({(DeviceOverride)f, *value, s.fromThermal[f] ? "thermal" : "tier"});
    }
    if (const DeviceThermalStep& step = thermalStep(); step.renderScale > 0 || step.maxFrameRate > 0){
        if (step.renderScale > 0)
            applied.push_back({DeviceOverride::RenderScale, (float)step.renderScale / 100.0f, "thermal"});
        if (step.maxFrameRate > 0)
            applied.push_back({DeviceOverride::TargetFrameRate, (float)step.maxFrameRate, "thermal"});
    }
    if (s.memoryDrop > 0)
        applied.push_back({DeviceOverride::TextureQuality, (float)s.memoryDrop, "memory"});
    return applied;
}
