// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#ifndef Ambience_h
#define Ambience_h

#include "Export.h"
#include "ecs/Entity.h"

#include <string>
#include <vector>

namespace jasperengine {

    class Scene;

    // The level's background (docs/specs/ambience-zones.md R8-R14): once a frame the main scene's
    // AudioSystem asks which Ambience Zone holds the listener (the highest priority, then the nearest,
    // optionally in sight), or takes a script's override, and crossfades the Sound Events it plays:
    // an event both the old and the new set hold keeps its voice. Main thread only.
    namespace Ambience {

        enum class EventState { In, Playing, Out, Missing };
        // why a zone that holds the listener is not the active one
        enum class Reason { LowerPriority, Farther, NoLineOfSight, Overridden };

        struct EventStatus {
            // its path (as the game names it)
            std::string event;
            EventState state = EventState::Playing;
            float volume = 0.0f;
            bool scatter = false;
            int voices = 0;
        };

        struct Candidate {
            Scene* scene = nullptr;
            Entity zone = NULL_ENTITY;
            Reason reason = Reason::LowerPriority;
        };

        struct Status {
            // the pass ran this frame: a zone exists, an override holds, or something still plays
            bool running = false;
            Scene* scene = nullptr;
            Entity zone = NULL_ENTITY;
            bool override = false;
            // the snapshot the ambience holds the mixer at ("" none)
            std::string snapshot;
            float fadeTime = 0.0f;
            bool fading = false;
            std::vector<EventStatus> events;
            std::vector<Candidate> candidates;
        };

        // the main scene's AudioSystem, each update; `dt` its game time (scaled)
        JASPERENGINE_API void update(Scene* mainScene, double dt);
        // A script's ambience in place of the zones' (Audio.setAmbience): the events (GUIDs or paths;
        // none: silence) and a snapshot ("" none), crossfaded over `fade` seconds
        JASPERENGINE_API void setOverride(const std::vector<std::string>& events, const std::string& snapshot, float fade);
        // the zones choose again, crossfaded over `fade` seconds (< 0: the active zone's Fade Time)
        JASPERENGINE_API void clearOverride(float fade);
        JASPERENGINE_API Status status();
        // Forgets the override, the plays and the warnings (their voices end with their scene). Play
        // start and stop.
        JASPERENGINE_API void reset();

        JASPERENGINE_API const char* stateName(EventState state);
        JASPERENGINE_API const char* reasonName(Reason reason);
    }

}

#endif /* Ambience_h */
