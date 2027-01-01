// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "util/EditorHeap.h"

#include "memory/HeapTrim.h"

#if defined(__linux__) && defined(__GLIBC__)
    #include <algorithm>
    #include <cstdio>
    #include <malloc.h>
    #include <unistd.h>
#endif

using namespace jasperengine;
using namespace jasperengine::editor;

#if defined(__linux__) && defined(__GLIBC__)
namespace {

    // Before main() and the other static objects: the one that holds the editor starts the workers, and
    // with more than 8 heaps made glibc takes no limit
    __attribute__((constructor(101))) void limitHeaps(){
        mallopt(M_ARENA_MAX, EditorHeap::MAX_HEAPS);
    }

    // resident memory of the process that is not a file's
    size_t privateBytes(){
        FILE* file = std::fopen("/proc/self/statm", "r");
        if (!file) return 0;
        unsigned long size = 0, resident = 0, shared = 0;
        const int read = std::fscanf(file, "%lu %lu %lu", &size, &resident, &shared);
        std::fclose(file);
        if (read != 3 || resident < shared) return 0;
        return size_t(resident - shared) * size_t(sysconf(_SC_PAGESIZE));
    }

    size_t beyondUse(){
        const struct mallinfo2 heap = mallinfo2();
        const size_t used = heap.uordblks + heap.hblkhd;
        const size_t held = privateBytes();
        return held > used ? held - used : 0;
    }

}
#endif

bool EditorHeap::trimIfWorth(){
#if defined(__linux__) && defined(__GLIBC__)
    const size_t beyond = beyondUse();
    if (beyond < leftByLastTrim + WORTH_BYTES){
        // other memory of the process went: it must not hide what the heap frees from now on
        leftByLastTrim = std::min(leftByLastTrim, beyond);
        return false;
    }
    memory::releaseFreeHeap();
    leftByLastTrim = beyondUse();
    return true;
#else
    return false;
#endif
}

bool IdleHeapTrim::update(bool idle, bool backgroundBusy, double now, uint64_t done){
    if (requested){
        // the loop that sees it done may still see its slot taken: the next one looks for work
        if (done != doneAtRequest) requested = false;
        if (!idle) worked = true;
        return false;
    }
    if (!idle || backgroundBusy){
        worked = true;
        quietSince = -1.0;
        return false;
    }
    if (!worked) return false;
    if (quietSince < 0.0) quietSince = now;
    if (now - quietSince < QUIET_SECONDS) return false;
    worked = false;
    quietSince = -1.0;
    requested = true;
    doneAtRequest = done;
    return true;
}
