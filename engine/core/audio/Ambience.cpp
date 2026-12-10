// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "component/AudioSourceComponent.h"

#if JASPERENGINE_SOUND_LAYER

#include "Ambience.h"

#include "Engine.h"
#include "Log.h"
#include "Scene.h"
#include "audio/AudioMixer.h"
#include "audio/SoundEventLibrary.h"
#include "component/AmbienceZoneComponent.h"
#include "component/Transform.h"
#include "manager/SceneManager.h"
#include "object/sound/Audio.h"
#include "object/sound/SoundHandle.h"
#include "subsystem/AudioSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>

using namespace jasperengine;

namespace {

    // how often a zone that needs line of sight casts its ray while it holds the listener (R9)
    constexpr double AMBIENCE_SIGHT_PERIOD = 0.25;
    constexpr size_t AMBIENCE_STATUS_EVENTS = 16;
    constexpr size_t AMBIENCE_STATUS_CANDIDATES = 8;

    // one event the ambience plays
    struct AmbiencePlay {
        std::string key;
        std::string path;
        SoundHandle handle;
        bool scatter = false;
        bool fadingOut = false;
        // game time left of its fade in
        double fadeInLeft = 0.0;
    };

    // a zone's last line-of-sight answer, while it holds the listener
    struct AmbienceSight {
        Scene* scene = nullptr;
        Entity entity = NULL_ENTITY;
        bool clear = true;
        double wait = 0.0;
        bool held = false;
    };

    // a zone that holds the listener this frame
    struct AmbienceHolder {
        Scene* scene = nullptr;
        Entity entity = NULL_ENTITY;
        const AmbienceZoneComponent* zone = nullptr;
        float distance = 0.0f;
    };

    struct AmbienceState {
        // the main scene its plays belong to
        Scene* scene = nullptr;
        bool running = false;
        Scene* zoneScene = nullptr;
        Entity zone = NULL_ENTITY;
        // what is chosen now ("" nothing, "override", or the zone), the crossfade's time
        std::string chosen;
        float fade = 0.0f;
        std::vector<AmbiencePlay> playing;
        // the events started since the choice changed: one that ends is not started again
        std::set<std::string> started;
        std::vector<std::string> missing;
        std::vector<Ambience::Candidate> candidates;
        std::vector<AmbienceSight> sights;
        // the override (Audio.setAmbience)
        bool overrideOn = false;
        std::vector<std::string> overrideEvents;
        std::string overrideSnapshot;
        float overrideFade = 1.0f;
        // a fade asked for by clearOverride for the next change (< 0: none)
        float handBackFade = -1.0f;
        // the snapshot the ambience moved the mixer to, and the one before its first move
        std::string snapshotSet;
        std::string snapshotBefore;
        bool snapshotOwned = false;
        std::set<std::string> warned;
    };

    AmbienceState& ambienceState() {
        static auto* state = new AmbienceState();
        return *state;
    }

    size_t ambienceZoneCount(Scene* scene) {
        return scene && scene->isComponentRegistered<AmbienceZoneComponent>() ? scene->getComponentArray<AmbienceZoneComponent>()->size() : 0;
    }

    float ambienceFinite(float value, float fallback) {
        return std::isfinite(value) ? value : fallback;
    }

    // R8: the listener in the zone's shape; flat (a 2D scene) in its XY plane only
    bool ambienceHolds(const Transform& transform, const AmbienceZoneComponent& zone, const Vector3& listener, bool flat, float& distance) {
        Vector3 offset = listener - transform.worldPosition;
        if (flat) offset.z = 0.0f;
        distance = offset.length();
        const Vector3 scale(std::fabs(transform.worldScale.x), std::fabs(transform.worldScale.y), std::fabs(transform.worldScale.z));
        if (zone.shape == AmbienceZoneShape::SPHERE) {
            const float largest = flat ? std::max(scale.x, scale.y) : std::max(scale.x, std::max(scale.y, scale.z));
            return distance <= std::max(0.0f, ambienceFinite(zone.radius, 0.0f)) * largest;
        }
        const Vector3 local = transform.worldRotation.inverse() * offset;
        const Vector3 half(std::fabs(ambienceFinite(zone.size.x, 0.0f)) * scale.x * 0.5f, std::fabs(ambienceFinite(zone.size.y, 0.0f)) * scale.y * 0.5f,
                           std::fabs(ambienceFinite(zone.size.z, 0.0f)) * scale.z * 0.5f);
        return std::fabs(local.x) <= half.x && std::fabs(local.y) <= half.y && (flat || std::fabs(local.z) <= half.z);
    }

    // a GameObject and its parents, which a ray from or to it does not hit
    void ambienceIgnoreChain(Scene* scene, Entity entity, std::vector<Entity>& ignore) {
        for (Entity at = entity; at != NULL_ENTITY && ignore.size() < 128;) {
            ignore.push_back(at);
            const Transform* transform = scene->findComponent<Transform>(at);
            at = transform ? transform->parent : NULL_ENTITY;
        }
    }

    // R9: the zone's line of sight, cast when it first holds the listener and every
    // AMBIENCE_SIGHT_PERIOD after (staggered by entity)
    bool ambienceInSight(AmbienceState& state, const AmbienceHolder& holder, const AudioSystem::ListenerStatus& listener,
                         const Transform& transform, double dt) {
        auto found = std::find_if(state.sights.begin(), state.sights.end(),
                                  [&](const AmbienceSight& sight) { return sight.scene == holder.scene && sight.entity == holder.entity; });
        bool first = false;
        if (found == state.sights.end()) {
            state.sights.push_back(AmbienceSight{holder.scene, holder.entity, true, 0.0, true});
            found = state.sights.end() - 1;
            first = true;
        }
        AmbienceSight& sight = *found;
        sight.held = true;
        if (!first) sight.wait -= std::max(0.0, dt);
        if (first || sight.wait <= 0.0) {
            std::vector<Entity> ignore;
            ambienceIgnoreChain(holder.scene, holder.entity, ignore);
            if (listener.scene == holder.scene) ambienceIgnoreChain(holder.scene, listener.entity, ignore);
            sight.clear = AudioSystem::isLineOfSightClear(holder.scene, listener.position, transform.worldPosition, ignore);
            sight.wait = first ? AMBIENCE_SIGHT_PERIOD * (double)(holder.entity % 4) / 4.0 + AMBIENCE_SIGHT_PERIOD : AMBIENCE_SIGHT_PERIOD;
        }
        return sight.clear;
    }

    void ambienceWarnOnce(AmbienceState& state, const std::string& key, const std::string& message) {
        if (state.warned.insert(key).second) Log::warn("Ambience: %s", message.c_str());
    }

    // the snapshot of the choice (R11, R12): moved to over the crossfade; given back when the mixer still shows it
    void ambienceApplySnapshot(AmbienceState& state, const std::string& wanted, float fade) {
        if (wanted == state.snapshotSet) return;
        if (!wanted.empty()) {
            if (!state.snapshotOwned) {
                state.snapshotBefore = AudioMixer::getCurrentSnapshot();
                state.snapshotOwned = true;
            }
            if (!AudioMixer::transitionTo(wanted, fade)) {
                ambienceWarnOnce(state, "snapshot:" + wanted, "mixer snapshot '" + wanted + "' is not in the mixer");
            }
            state.snapshotSet = wanted;
            return;
        }
        if (state.snapshotOwned && !state.snapshotBefore.empty() && AudioMixer::getCurrentSnapshot() == state.snapshotSet) {
            AudioMixer::transitionTo(state.snapshotBefore, fade);
        }
        state.snapshotOwned = false;
        state.snapshotSet.clear();
        state.snapshotBefore.clear();
    }

}

void Ambience::update(Scene* mainScene, double dt) {
    AmbienceState& state = ambienceState();
    // another main scene: the plays went with the old one
    if (state.scene != mainScene) {
        state.scene = mainScene;
        state.playing.clear();
        state.started.clear();
        state.sights.clear();
        state.chosen.clear();
        state.zone = NULL_ENTITY;
        state.zoneScene = nullptr;
    }
    Scene* persistent = SceneManager::getPersistentScene();
    const bool zones = ambienceZoneCount(mainScene) > 0 || (persistent != mainScene && ambienceZoneCount(persistent) > 0);
    // R13: nothing to choose and nothing playing
    if (!zones && !state.overrideOn && state.playing.empty() && !state.snapshotOwned) {
        state.running = false;
        state.zone = NULL_ENTITY;
        state.zoneScene = nullptr;
        state.candidates.clear();
        state.missing.clear();
        state.sights.clear();
        state.chosen.clear();
        return;
    }
    state.running = true;
    if (!mainScene) return;

    // the plays that ended (a once-only event, a steal) go
    state.playing.erase(std::remove_if(state.playing.begin(), state.playing.end(), [](const AmbiencePlay& play) { return !play.handle.isValid(); }),
                        state.playing.end());
    for (AmbiencePlay& play : state.playing) play.fadeInLeft = std::max(0.0, play.fadeInLeft - std::max(0.0, dt));

    // ---- R8, R9: the zones that hold the listener, best first
    std::vector<AmbienceHolder> holders;
    const AudioSystem::ListenerStatus listener = AudioSystem::getListenerStatus();
    if (zones && listener.valid) {
        Scene* scenes[2] = {mainScene, persistent != mainScene ? persistent : nullptr};
        for (Scene* scene : scenes) {
            if (!scene || ambienceZoneCount(scene) == 0) continue;
            auto array = scene->getComponentArray<AmbienceZoneComponent>();
            for (size_t i = 0; i < array->size(); i++) {
                const AmbienceZoneComponent& zone = array->getComponentFromIndex(i);
                const Entity entity = array->getEntity(i);
                if (!zone.enabled || !scene->isEntityActiveInHierarchy(entity)) continue;
                const Transform* transform = scene->findComponent<Transform>(entity);
                if (!transform) continue;
                float distance = 0.0f;
                if (ambienceHolds(*transform, zone, listener.position, !listener.perspective, distance)) {
                    holders.push_back(AmbienceHolder{scene, entity, &zone, distance});
                }
            }
        }
        std::stable_sort(holders.begin(), holders.end(), [](const AmbienceHolder& a, const AmbienceHolder& b) {
            if (a.zone->priority != b.zone->priority) return a.zone->priority > b.zone->priority;
            if (a.distance != b.distance) return a.distance < b.distance;
            return a.entity < b.entity;
        });
    }
    for (AmbienceSight& sight : state.sights) sight.held = false;
    const AmbienceHolder* best = nullptr;
    state.candidates.clear();
    for (const AmbienceHolder& holder : holders) {
        Ambience::Reason reason = Ambience::Reason::LowerPriority;
        if (holder.zone->requireLineOfSight &&
            !ambienceInSight(state, holder, listener, *holder.scene->findComponent<Transform>(holder.entity), dt)) {
            reason = Ambience::Reason::NoLineOfSight;
        } else if (!best) {
            best = &holder;
            if (!state.overrideOn) continue;
            reason = Ambience::Reason::Overridden;
        } else if (state.overrideOn) {
            reason = Ambience::Reason::Overridden;
        } else if (holder.zone->priority == best->zone->priority) {
            reason = Ambience::Reason::Farther;
        }
        if (state.candidates.size() < AMBIENCE_STATUS_CANDIDATES) state.candidates.push_back(Ambience::Candidate{holder.scene, holder.entity, reason});
    }
    // a zone that left the listener casts again when it holds it again
    state.sights.erase(std::remove_if(state.sights.begin(), state.sights.end(), [](const AmbienceSight& sight) { return !sight.held; }),
                       state.sights.end());

    // ---- what plays: the override's events, the zone's, or none
    std::string chosen;
    std::vector<std::string> wanted;
    std::string snapshot;
    float zoneFade = 0.0f;
    if (state.overrideOn) {
        chosen = "override";
        wanted = state.overrideEvents;
        snapshot = state.overrideSnapshot;
        zoneFade = state.overrideFade;
        state.zone = NULL_ENTITY;
        state.zoneScene = nullptr;
    } else if (best) {
        chosen = std::to_string(reinterpret_cast<uintptr_t>(best->scene)) + ":" + std::to_string(best->entity);
        for (const AssetRef& ref : best->zone->events) {
            const std::string name = ref.guid.isNull() ? ref.path : ref.guid.str();
            if (!name.empty()) wanted.push_back(name);
        }
        snapshot = best->zone->snapshot;
        zoneFade = std::max(0.0f, ambienceFinite(best->zone->fadeTime, 0.0f));
        state.zone = best->entity;
        state.zoneScene = best->scene;
    } else {
        state.zone = NULL_ENTITY;
        state.zoneScene = nullptr;
    }
    if (chosen != state.chosen) {
        // R11, R12: into a choice over its own fade; into none over the last one's (or the hand back's)
        if (state.handBackFade >= 0.0f) state.fade = state.handBackFade;
        else if (!chosen.empty()) state.fade = zoneFade;
        state.handBackFade = -1.0f;
        state.chosen = chosen;
        state.started.clear();
        for (const AmbiencePlay& play : state.playing) {
            if (!play.fadingOut) state.started.insert(play.key);
        }
    } else if (!chosen.empty() && chosen != "override") {
        // the zone's Fade Time edited while it plays
        state.fade = zoneFade;
    }
    const float fade = state.fade;

    // the events by their key: a GUID and a path of one event are one
    std::vector<const SoundEventAsset*> events;
    state.missing.clear();
    for (const std::string& name : wanted) {
        const SoundEventAsset* event = SoundEventLibrary::find(name);
        if (!event) {
            ambienceWarnOnce(state, "event:" + name, "Sound Event '" + name + "' does not resolve: it is skipped");
            if (std::find(state.missing.begin(), state.missing.end(), name) == state.missing.end()) state.missing.push_back(name);
            continue;
        }
        if (std::find(events.begin(), events.end(), event) == events.end()) events.push_back(event);
    }

    // ---- R11: those both hold keep their voice; the rest fade out; the new fade in
    for (AmbiencePlay& play : state.playing) {
        const bool kept = std::any_of(events.begin(), events.end(), [&](const SoundEventAsset* event) { return event->key == play.key; });
        if (kept && play.fadingOut) {
            play.fadingOut = false;
            play.fadeInLeft = fade;
            if (fade > 0.0f) play.handle.fadeTo(1.0f, fade);
            else play.handle.setVolume(1.0f);
        } else if (!kept && !play.fadingOut) {
            play.fadingOut = true;
            play.fadeInLeft = 0.0;
            if (fade > 0.0f) play.handle.fadeOut(fade);
            else play.handle.stop();
        }
    }
    for (const SoundEventAsset* event : events) {
        const bool playing = std::any_of(state.playing.begin(), state.playing.end(), [&](const AmbiencePlay& play) { return play.key == event->key; });
        if (playing || state.started.count(event->key)) continue;
        state.started.insert(event->key);
        PlayOptions options;
        options.scene = mainScene;
        options.volume = fade > 0.0f ? 0.0f : 1.0f;
        AmbiencePlay play;
        play.key = event->key;
        play.path = event->path;
        play.scatter = event->def->scatter.has_value();
        play.handle = AudioSystem::playAmbience(event->key, options);
        if (!play.handle.isValid()) continue;
        if (fade > 0.0f) {
            play.handle.fadeTo(1.0f, fade);
            play.fadeInLeft = fade;
        }
        state.playing.push_back(std::move(play));
    }

    ambienceApplySnapshot(state, snapshot, fade);
}

void Ambience::setOverride(const std::vector<std::string>& events, const std::string& snapshot, float fade) {
    AmbienceState& state = ambienceState();
    const float seconds = std::isfinite(fade) ? std::max(0.0f, fade) : 1.0f;
    // a new override is a new choice: the crossfade runs again
    if (state.overrideOn) state.chosen.clear();
    state.overrideOn = true;
    state.overrideEvents = events;
    state.overrideSnapshot = snapshot;
    state.overrideFade = seconds;
    state.handBackFade = seconds;
}

void Ambience::clearOverride(float fade) {
    AmbienceState& state = ambienceState();
    if (!state.overrideOn) return;
    state.overrideOn = false;
    state.overrideEvents.clear();
    state.overrideSnapshot.clear();
    state.handBackFade = std::isfinite(fade) && fade >= 0.0f ? fade : -1.0f;
}

Ambience::Status Ambience::status() {
    const AmbienceState& state = ambienceState();
    Status status;
    status.running = state.running;
    // an override holds from the call, before the pass next runs
    status.override = state.overrideOn;
    if (!state.running) return status;
    status.scene = state.zoneScene;
    status.zone = state.zone;
    status.snapshot = state.snapshotSet;
    status.fadeTime = state.fade;
    status.candidates = state.candidates;
    for (const AmbiencePlay& play : state.playing) {
        if (status.events.size() >= AMBIENCE_STATUS_EVENTS) break;
        EventStatus event;
        event.event = play.path;
        event.state = play.fadingOut ? EventState::Out : play.fadeInLeft > 0.0 ? EventState::In : EventState::Playing;
        event.volume = play.handle.getVolume();
        event.scatter = play.scatter;
        event.voices = play.handle.getVoiceCount();
        status.fading = status.fading || event.state != EventState::Playing;
        status.events.push_back(std::move(event));
    }
    for (const std::string& name : state.missing) {
        if (status.events.size() >= AMBIENCE_STATUS_EVENTS) break;
        EventStatus event;
        event.event = name;
        event.state = EventState::Missing;
        status.events.push_back(std::move(event));
    }
    return status;
}

void Ambience::reset() {
    AmbienceState& state = ambienceState();
    state = AmbienceState();
}

const char* Ambience::stateName(EventState state) {
    switch (state) {
        case EventState::In: return "in";
        case EventState::Playing: return "playing";
        case EventState::Out: return "out";
        case EventState::Missing: return "missing";
    }
    return "playing";
}

const char* Ambience::reasonName(Reason reason) {
    switch (reason) {
        case Reason::LowerPriority: return "lower_priority";
        case Reason::Farther: return "farther";
        case Reason::NoLineOfSight: return "no_line_of_sight";
        case Reason::Overridden: return "overridden";
    }
    return "lower_priority";
}

#endif // JASPERENGINE_SOUND_LAYER
