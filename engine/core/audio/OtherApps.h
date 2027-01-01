// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The game's sound beside other apps' (the player's music, a navigation voice, a call): Project
// Settings > Audio > Audio With Other Apps. Android asks for the audio focus, iOS has its audio session.

#ifndef JASPERENGINE_OTHERAPPS_H
#define JASPERENGINE_OTHERAPPS_H

#include <string>

namespace jasperengine {

    // The iOS audio session. Default leaves miniaudio's own choice (it ignores the silent switch and
    // interrupts the player's music); ignored on the other platforms.
    enum class IosAudioSession { Default, Ambient, SoloAmbient, Playback };

    // PlatformDefault, a project from before the setting: Android plays along with other apps, iOS does
    // what IosAudioSession says
    enum class AudioOtherApps : int { PlatformDefault, Mix, TakeOver, LowerOthers };

    // What the OS left of a focus it gave: another app took it (a call, a video) or only needs the game
    // quieter for a moment (a navigation voice). Refused: it gave none (a call is on) and will not tell
    // when it would. Android; iOS stops the output itself
    enum class AudioFocus : int { Full, Lowered, Lost, Refused };

}

namespace jasperengine::audio {

    // "mix", "take_over", "lower_others" (project.yaml, game.json); anything else PlatformDefault
    inline AudioOtherApps otherAppsFromName(const std::string& name){
        if (name == "mix") return AudioOtherApps::Mix;
        if (name == "take_over") return AudioOtherApps::TakeOver;
        if (name == "lower_others") return AudioOtherApps::LowerOthers;
        return AudioOtherApps::PlatformDefault;
    }

    // The iOS audio session for both settings, `other` first: an Ambient session cannot stop or lower
    // other apps, so those answers change the category. Lowering needs one that ignores the silent switch
    struct IosSessionPlan {
        IosAudioSession category = IosAudioSession::Default;
        bool mixWithOthers = false;
        bool duckOthers = false;

        // AVAudioSessionCategoryOptionMixWithOthers and DuckOthers
        unsigned int options() const { return (mixWithOthers ? 1u : 0u) | (duckOthers ? 2u : 0u); }
        bool operator==(const IosSessionPlan&) const = default;
    };

    inline IosSessionPlan planIosSession(IosAudioSession session, AudioOtherApps other){
        const bool silentSwitch = session == IosAudioSession::Ambient || session == IosAudioSession::SoloAmbient;
        switch (other){
            case AudioOtherApps::Mix:
                return silentSwitch ? IosSessionPlan{IosAudioSession::Ambient, false, false} : IosSessionPlan{IosAudioSession::Playback, true, false};
            case AudioOtherApps::TakeOver:
                return {silentSwitch ? IosAudioSession::SoloAmbient : IosAudioSession::Playback, false, false};
            case AudioOtherApps::LowerOthers:
                return {IosAudioSession::Playback, true, true};
            case AudioOtherApps::PlatformDefault:
                break;
        }
        return {session, false, false};
    }

}

#endif //JASPERENGINE_OTHERAPPS_H
