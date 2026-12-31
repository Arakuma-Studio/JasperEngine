// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>

namespace jasperengine::editor {

    // glibc keeps freed blocks for the process. Its mmap threshold also grows to the size of the
    // largest freed block (up to 32 MB), so after the first decoded texture the next ones come from
    // the per-thread heaps, where one small block above them holds them: opening a project with 40
    // textures and 4 large models left about 1 GB of freed memory in the editor.
    namespace EditorHeap {
        // Blocks from here on are mapped alone and go back to the system when freed. The threshold
        // no longer grows. Linux with glibc only; nothing elsewhere.
        constexpr int OWN_MAPPING_BYTES = 1 << 20;
        void init();
    }

    // When an editor gives back what its background jobs freed: once, when it is idle and the jobs
    // have ended. Never again until other background work ran.
    class IdleHeapTrim {
        public:
            // the editor's idle loop runs about 10 times a second: pauses between two jobs of one
            // import do not count as its end
            static constexpr int QUIET_LOOPS = 5;

            // Every editor loop. `trims`: memory::heapTrimCount(). True: request a trim now.
            bool update(bool idle, bool backgroundBusy, uint64_t trims);

        private:
            bool worked = false;
            int quietLoops = 0;
            // the requested trim is a background job itself: it is not new work
            bool requested = false;
            uint64_t trimsAtRequest = 0;
    };

}
