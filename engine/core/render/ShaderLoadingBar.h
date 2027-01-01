// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ShaderLoadingBar_h
#define ShaderLoadingBar_h

#include "math/Rect.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace jasperengine {

    // When a player shows the bar of a scene load that compiles shaders from source, and how full
    // (SceneManager::getShaderLoadingBar; D3D11Context draws it: the engine's own shaders would wait
    // behind the ones it reports). Fed once a frame; time is given, so the rule is tested without a clock.
    class ShaderLoadingBar {
    public:
        static constexpr double DELAY_S = 2.0;
        // the bar closes about two thirds of the way to the running compiles' end in this time
        static constexpr double EASE_S = 15.0;
        static constexpr float HIDDEN = -1.0f;
        // it looks full only when the load is over, and then it is gone
        static constexpr float MAX_SHARE = 0.95f;

        // loading: a scene loads with nothing of the game's over it. compiling: the shaders that compile
        // now. created and total: those of this run of creations (ShaderPool)
        float update(double nowSeconds, bool loading, size_t compiling, uint64_t created, uint64_t total){
            if (!loading){
                started = false;
                share = 0.0f;
                return HIDDEN;
            }
            if (!started && compiling > 0){
                started = true;
                startSeconds = lastSeconds = nowSeconds;
            }
            if (!started)
                return HIDDEN;
            // total grows while the scene still asks for shaders: the bar waits then, it never goes back.
            // One large shader can take most of the time: the bar moves on towards its end meanwhile
            if (total > 0){
                share = std::max(share, std::min(MAX_SHARE, (float)created / (float)total));
                const float next = std::min(MAX_SHARE, (float)(created + compiling) / (float)total);
                if (next > share)
                    share += (next - share) * (float)(1.0 - std::exp(-(nowSeconds - lastSeconds) / EASE_S));
            }
            lastSeconds = nowSeconds;
            return nowSeconds - startSeconds >= DELAY_S ? share : HIDDEN;
        }

        struct Box {
            int left = 0;
            int top = 0;
            int width = 0;
            int height = 0;
        };
        // where it goes, edge included: near the bottom of the safe area (Screen::getSafeAreaPixels)
        static Box place(const Rect& safeArea){
            Box box;
            box.width = std::min({std::max((int)(safeArea.getWidth() * 0.3f), 120), 640, (int)safeArea.getWidth()});
            box.height = std::max((int)(safeArea.getHeight() / 120.0f), 4) + 2;
            box.left = (int)(safeArea.getX() + (safeArea.getWidth() - (float)box.width) * 0.5f);
            box.top = (int)(safeArea.getY() + safeArea.getHeight() * 0.9f);
            return box;
        }

    private:
        bool started = false;
        double startSeconds = 0.0;
        double lastSeconds = 0.0;
        float share = 0.0f;
    };

}

#endif /* ShaderLoadingBar_h */
