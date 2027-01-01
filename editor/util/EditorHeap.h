// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstddef>
#include <cstdint>

namespace jasperengine::editor {

    // glibc keeps freed blocks for the process, in one heap per worker thread: an import of 40 textures
    // left up to 600 MB of freed memory in the editor. A Linux editor with glibc has few heaps and gives
    // their free pages back when the user pauses after work; elsewhere nothing here does anything.
    class EditorHeap {
        public:
            // heaps for all threads together, the main one included (glibc: 8 per core). What one
            // thread freed, another one can use; an import is as fast as with 40 heaps
            static constexpr int MAX_HEAPS = 4;

            // before the editor starts its workers: with more than 8 heaps made, glibc takes no limit.
            // For this process only, not for the games and tools it starts
            static void init();

            // less than this to gain: no trim
            static constexpr size_t WORTH_BYTES = size_t(32) << 20;

            // Gives the free pages back to the system. Walks the heap, on any one thread at a time but the main one: a thread that allocates
            // waits while its part of the heap is walked. True: it trimmed.
            bool trimIfWorth();

        private:
            // the private memory that stayed beyond the blocks in use after the last trim: other
            // memory of the process, and pages a used block holds. A trim cannot get it
            size_t leftByLastTrim = 0;
    };

    // When to look: once in each pause after work. Not on a timer, and not while the user does
    // something or a game runs, as the main thread could wait for a part of the heap.
    class IdleHeapTrim {
        public:
            static constexpr double QUIET_SECONDS = 3.0;

            // Every editor loop. `idle`: no input, nothing drawn and no game running. `now`: monotonic seconds.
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
