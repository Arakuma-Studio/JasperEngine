// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// A light effect checked in numbers without Play (docs/specs/S104-baked-dynamic-lighting.md R75's
// sample_effect, R52's effect_flash_rate): effects are closed-form (LightEffects::evaluate), so the
// editor samples the multiplier Play would give over any span from time 0.

#include "component/LightComponent.h"
#include "ecs/Entity.h"

namespace jasperengine::editor {

    // R52: a Strobe or Flicker light dimming below half brightness more often than this a second
    // gets the effect_flash_rate finding (photosensitivity)
    inline constexpr float MAX_LIGHT_FLASHES_PER_SECOND = 3.0f;
    // the longest span sampleLightEffect takes, in seconds
    inline constexpr double MAX_LIGHT_EFFECT_SAMPLE_SECONDS = 60.0;

    struct LightEffectSample {
        float min = 1.0f;
        float max = 1.0f;
        float mean = 1.0f;
        // the times a second the multiplier turns from rising to falling or back (a held level is
        // one value, however long it holds)
        float changesPerSecond = 0.0f;
    };

    // The light's effect multiplier over [0, seconds] (clamped to 0..MAX_LIGHT_EFFECT_SAMPLE_SECONDS),
    // sampled finer than the fastest step any effect takes. Without an effect: 1 throughout.
    LightEffectSample sampleLightEffect(const LightComponent& light, Entity entity, double seconds);

    // The times a second a Strobe or Flicker light falls below half brightness over its first two
    // seconds; 0 for every other effect (R52 names those two)
    float lightFlashesPerSecond(const LightComponent& light, Entity entity);

}
