// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ANDROID_DISPLAY_RATE_H
#define ANDROID_DISPLAY_RATE_H

// The frame rate on the devices Swappy refuses: which of the screen's rates to ask for, and how to reach
// the game's rate on the one it runs at. Plain C++, so the core tests run it on any host.

#include <algorithm>
#include <cmath>
#include <vector>

namespace jasperengine::android {

struct FallbackPacing {
    int swapInterval = 1;
    // the frame limiter's rate, 0 for none
    double limiterFps = 0.0;
    bool operator==(const FallbackPacing&) const = default;
};

// Every how many vblanks to present for `fps` on a screen at `refresh` Hz. Never more than fps allows: an
// interval only lowers the rate, and the limiter brings the rest (60 fps on a 90 Hz screen).
inline FallbackPacing fallbackPacing(int fps, double refresh) {
    FallbackPacing pacing;
    // (59.94 Hz is 60)
    pacing.swapInterval = std::max(1, static_cast<int>(std::floor(refresh / fps + 0.05)));
    if (refresh / pacing.swapInterval - fps > 1.0)
        pacing.limiterFps = fps;
    return pacing;
}

// The rate to ask of a screen at `current` Hz that offers `rates`: the current one when it gives `fps`
// evenly, else the lowest that does, else one that is at least `fps`, else the highest. A current rate the
// game itself asked for has no such preference: 60 fps after 120 lets the screen go back to 60 Hz.
inline double displayRateFor(int fps, double current, std::vector<double> rates, bool askedByGame = false) {
    if (rates.empty())
        return current;
    std::sort(rates.begin(), rates.end());
    if (!askedByGame)
        rates.insert(rates.begin(), current);
    const auto even = std::find_if(rates.begin(), rates.end(), [fps](double rate) {
        return rate > fps - 1.0 && fallbackPacing(fps, rate).limiterFps == 0.0;
    });
    if (even != rates.end())
        return *even;
    const auto enough = std::find_if(rates.begin(), rates.end(), [fps](double rate) { return rate > fps; });
    return enough != rates.end() ? *enough : rates.back();
}

}

#endif /* ANDROID_DISPLAY_RATE_H */
