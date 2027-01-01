// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "ShadowTiers.h"

#include "SceneSettings.h"
#include "device/Device.h"
#include "device/EqualDefaults.h"
#include "device/PlatformDefaults.h"
#include "device/QualityResolver.h"

#include <algorithm>
#include <cstring>

using namespace jasperengine;

namespace {
    constexpr uint64_t MB = 1024ull * 1024ull;

    // the budget table of docs/rendering/shadow-budgets.md (spec S10 §5). High and Ultra since the
    // GPU campaign (AC14 on an RTX 3080 Ti, the bench's walking camera): the fit freeze on and the
    // memory row twice the D32 atlases, so the static layers fit and the walking camera redraws
    // only the dynamic casters over them (High 7.2 -> under 1.0 ms of shadow passes at 1440p)
    const ShadowTierSettings tierSettings[] = {
        // cascades, slot, spot, point face, distance, soft filter, transition, receiver plane, freeze, memory
        {2, 1024, 512, 256, 40.0f, ShadowSoftFilter::GRID3, CascadeTransition::DITHER, false, true, 16 * MB},
        {3, 2048, 1024, 512, 60.0f, ShadowSoftFilter::GRID5, CascadeTransition::BLEND, true, true, 48 * MB},
        {4, 2048, 1024, 512, 100.0f, ShadowSoftFilter::VOGEL, CascadeTransition::BLEND, true, true, 192 * MB},
        {4, 4096, 1024, 512, 150.0f, ShadowSoftFilter::PCSS, CascadeTransition::BLEND, true, true, 576 * MB},
    };

    const char* const shadowTierNames[] = {"low", "medium", "high", "ultra"};

    // the project's tiers by Engine::Platform, -1 for the default
    int platformTiers[ShadowTiers::PLATFORM_COUNT] = {-1, -1, -1, -1, -1, -1};

    // the project's shadow memory by Engine::Platform (MiB), 0 for the tier's
    int platformMemory[ShadowTiers::PLATFORM_COUNT] = {};

    bool highFiltersCooked = false;
}

const ShadowTierSettings& ShadowTiers::getSettings(ShadowTier tier){
    int index = static_cast<int>(tier);
    if (index < 0 || index > 3)
        index = 2;
    return tierSettings[index];
}

float ShadowTiers::pointKernelReach(ShadowTier tier){
    // a bilinear comparison tap reads one texel past its centre; the 3x3 grid's taps sit 1.5
    // texels out, the 5x5's 2.5, a Vogel disk's at most 8 (points never take PCSS)
    switch (getSettings(tier).softFilter){
        case ShadowSoftFilter::GRID3: return 2.5f;
        case ShadowSoftFilter::GRID5: return 3.5f;
        case ShadowSoftFilter::VOGEL:
        case ShadowSoftFilter::PCSS:  return 9.0f;
    }
    return 9.0f;
}

ShadowTier ShadowTiers::defaultTier(int platform){
    return defaultTier(platform, PlatformDefaults::getMode());
}

ShadowTier ShadowTiers::defaultTier(int platform, PlatformDefaultsMode mode){
    if (mode == PlatformDefaultsMode::EQUAL)
        return equaldefaults::SHADOWS;
    // Engine::Platform: MacOS, iOS, Web, Android, Linux, Windows
    switch (platform){
        case 1: // iOS
        case 3: // Android
            return ShadowTier::LOW;
        case 2: // Web
            return ShadowTier::MEDIUM;
        default:
            return ShadowTier::HIGH;
    }
}

void ShadowTiers::setPlatformTier(int platform, ShadowTier tier){
    if (platform >= 0 && platform < PLATFORM_COUNT)
        platformTiers[platform] = std::clamp(static_cast<int>(tier), 0, 3);
}

ShadowTier ShadowTiers::getPlatformTier(int platform){
    if (platform >= 0 && platform < PLATFORM_COUNT && platformTiers[platform] >= 0)
        return static_cast<ShadowTier>(platformTiers[platform]);
    return defaultTier(platform);
}

void ShadowTiers::setPlatformMemoryMiB(int platform, int mib){
    if (platform >= 0 && platform < PLATFORM_COUNT)
        platformMemory[platform] = std::clamp(mib, 0, MAX_MEMORY_MIB);
}

int ShadowTiers::getPlatformMemoryMiB(int platform){
    return (platform >= 0 && platform < PLATFORM_COUNT) ? platformMemory[platform] : 0;
}

uint64_t ShadowTiers::memoryBytes(ShadowTier tier, int platform){
    const int mib = getPlatformMemoryMiB(platform);
    return mib > 0 ? (uint64_t)mib * MB : getSettings(tier).memoryBytes;
}

ShadowTier ShadowTiers::resolve(ShadowQuality quality){
    ShadowTier tier = ShadowTier::HIGH;
    switch (quality){
        case ShadowQuality::LOW: tier = ShadowTier::LOW; break;
        case ShadowQuality::MEDIUM: tier = ShadowTier::MEDIUM; break;
        case ShadowQuality::HIGH: tier = ShadowTier::HIGH; break;
        case ShadowQuality::ULTRA: tier = ShadowTier::ULTRA; break;
        case ShadowQuality::NONE:
        case ShadowQuality::AUTO:
            tier = getPlatformTier(static_cast<int>(Device::getQualityPlatform()));
            break;
    }
    return QualityResolver::shadowTier(tier);
}

bool ShadowTiers::usesHighFilters(ShadowTier tier){
    return tier == ShadowTier::HIGH || tier == ShadowTier::ULTRA;
}

void ShadowTiers::setHighFiltersCooked(bool cooked){
    highFiltersCooked = cooked;
}

bool ShadowTiers::usesLowVariants(int platform){
    // Engine::Platform: iOS, Web, Android
    return platform >= 1 && platform <= 3;
}

bool ShadowTiers::shipsTo(int shaderBackend, int platform){
    // the platforms (Engine::Platform: MacOS, iOS, Web, Android, Linux, Windows) of each
    // ShaderBackend (GLCore, GLES3, D3D11, MetalMacOS, MetalIOS, Vulkan)
    static const int platforms[][3] = {
        {0, 4, 5},    // GLCore
        {2, 3, -1},   // GLES3
        {5, -1, -1},  // D3D11
        {0, -1, -1},  // MetalMacOS
        {1, -1, -1},  // MetalIOS
        {3, 4, 5},    // Vulkan
    };
    if (platform < 0 || platform >= PLATFORM_COUNT)
        return false;
    if (shaderBackend < 0 || shaderBackend >= (int)(sizeof(platforms) / sizeof(platforms[0])))
        return true;
    const int (&ships)[3] = platforms[shaderBackend];
    return std::find(std::begin(ships), std::end(ships), platform) != std::end(ships);
}

bool ShadowTiers::cooksHighFilters(int shaderBackend){
    if (highFiltersCooked)
        return true;
    if (shaderBackend < 0 || shaderBackend > 5)
        return true;
    for (int platform = 0; platform < PLATFORM_COUNT; platform++){
        if (shipsTo(shaderBackend, platform) && usesHighFilters(getPlatformTier(platform)))
            return true;
    }
    return false;
}

const char* ShadowTiers::getName(ShadowTier tier){
    int index = static_cast<int>(tier);
    if (index < 0 || index > 3)
        return "high";
    return shadowTierNames[index];
}

bool ShadowTiers::fromName(const char* name, ShadowTier& tier){
    if (!name)
        return false;
    for (int i = 0; i < 4; i++){
        if (std::strcmp(name, shadowTierNames[i]) == 0){
            tier = static_cast<ShadowTier>(i);
            return true;
        }
    }
    return false;
}
