// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ANIMATION_COMPONENT_H
#define ANIMATION_COMPONENT_H

#include "Engine.h"

namespace jasperengine{

    struct ActionFrame{
        float startTime = 0;
        float duration = 0; // <= 0 means auto: resolved from the action's own duration
        Entity action = NULL_ENTITY;
        uint32_t track = 0; // Used for editor timeline organization
        bool started = false; // runtime: the action already started in this run of the animation
        // runtime: the animation's pass the action last started in. An audio or snapshot action
        // (S40 R20), a one-shot sprite animation and a one-shot particle system start once per pass,
        // never again to hold a last value
        uint32_t startedPass = 0;
        // runtime: the animation ran backwards past its start: it starts again when the animation reaches
        // it forwards, unless it still runs by then
        bool rewound = false;
    };

    struct JASPERENGINE_API AnimationComponent{
        std::vector<ActionFrame> actions;
        bool ownedActions = false;
        bool loop = false;

        float duration = -1; // -1 is infinite

        // Default crossfade time (seconds) used by Model::playAnimation when no
        // explicit fade time is given. Authored/serialized.
        float defaultFadeTime = 0.15f;

        // --- Runtime blend/fade state (not serialized) ---
        // Current blend weight, driven toward fadeTarget at fadeSpeed per second.
        // Applied poses from all animations targeting the same bone are combined
        // by a normalizing weighted average, producing smooth transitions.
        float weight = 1.0f;
        float fadeTarget = 1.0f;
        float fadeSpeed = 0.0f;      // 0 = no fade in progress (instant)
        bool stopOnFadeOut = false;  // stop() the animation once a fade reaches 0
        // runtime (S40 R20): bumped at each start and loop wrap, a nested animation's also when its
        // parent's pass changes; some frames start once per pass (ActionFrame::startedPass)
        uint32_t pass = 0;
        // runtime: the time of the last update; a smaller one was set back by a script
        float lastTime = 0.0f;
        // runtime: it ran backwards since it last ran forwards
        bool rewound = false;
        // runtime: the time the animation it is nested in turned forwards at, in its own time; -1: none
        float turnedAt = -1.0f;
    };

    
}

#endif //ANIMATION_COMPONENT_H
