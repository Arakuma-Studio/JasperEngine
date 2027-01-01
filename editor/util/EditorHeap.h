// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <cstdint>

namespace jasperengine::editor {

    // glibc keeps freed blocks for the process, most of them in the heaps of the worker threads: an
    // import of 40 textures left about 600 MB of freed memory in the editor. A Linux editor with glibc
    // gives it back when the user pauses after work; elsewhere nothing here does anything.

    // Gives the heap's free pages back to the system, if that is worth it.
    class EditorHeap {
        public:
            // less than this to gain: no trim
            static constexpr size_t WORTH_BYTES = size_t(32) << 20;

            // Walks the heap, on any one thread at a time but the main one: a thread that allocates
            // waits while its part of the heap is walked. True: it trimmed.
            bool trimIfWorth();

        private:
            // the private memory that stayed beyond the blocks in use after the last trim: other
            // memory of the process, and pages a used block holds. A trim cannot get it
            size_t leftByLastTrim = 0;
    };

    // When to look: once in each pause after work. Not on a timer, and not while the user does
    // something, as the main thread could wait for a part of the heap.
    class IdleHeapTrim {
        public:
            static constexpr double QUIET_SECONDS = 3.0;

            // Every editor loop. `idle`: no input and nothing to draw. `now`: monotonic seconds.
            // `done`: the looks that have ended. True: look now, on a worker.
            bool update(bool idle, bool backgroundBusy, double now, uint64_t done);

        private:
            bool worked = false;
            double quietSince = -1.0;
            // the look is a background job itself: it is not new work
            bool requested = false;
            uint64_t doneAtRequest = 0;
    };

}
