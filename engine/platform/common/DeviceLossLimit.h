// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <array>
#include <cstddef>

namespace jasperengine {

    // How often a game makes its lost graphics device again. A driver update or one hang loses it
    // once; a driver that hangs on what the game itself draws loses each new one, forever. Windows
    // allows 5 driver restarts within a minute before it stops the whole computer (TdrLimitCount 5,
    // TdrLimitTime 60 s): the game gives up at the 4th loss, short of them
    class DeviceLossLimit {
    public:
        static constexpr double WINDOW_SECONDS = 60.0;
        static constexpr size_t RECOVERIES = 3;

        // One loss, at a monotonic time in seconds. False: too many, do not make another device
        bool recover(double now) {
            const double oldest = times[next];
            const bool allowed = count < RECOVERIES || now - oldest > WINDOW_SECONDS;
            times[next] = now;
            next = (next + 1) % RECOVERIES;
            if (count < RECOVERIES) count++;
            return allowed;
        }

    private:
        std::array<double, RECOVERIES> times{};
        size_t next = 0;
        size_t count = 0;
    };

}
