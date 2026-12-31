// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef REALCLOCK_H
#define REALCLOCK_H

#include "Export.h"

#include <cstdint>

namespace jasperengine {

    // The clock of the times a game means as real ones (Time.realtimeSinceStartup, the timers on
    // the real clock): monotonic, a change of the system's date does not move it, and it goes on
    // while the device sleeps. sokol_time's, which measures the frames, stops there on Linux,
    // Android, macOS and iOS. In a browser it is performance.now(), and the browser decides.
    class JASPERENGINE_API RealClock {
    public:
        // nanoseconds from an arbitrary start
        static uint64_t now();
    };

}

#endif // REALCLOCK_H
