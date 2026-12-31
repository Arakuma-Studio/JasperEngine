// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "util/EditorHeap.h"

#if defined(__linux__) && defined(__GLIBC__)
    #include <malloc.h>
#endif

using namespace jasperengine::editor;

void EditorHeap::init(){
#if defined(__linux__) && defined(__GLIBC__)
    mallopt(M_MMAP_THRESHOLD, OWN_MAPPING_BYTES);
#endif
}

bool IdleHeapTrim::update(bool idle, bool backgroundBusy, uint64_t trims){
    if (requested){
        // the loop that sees it done may still see its slot taken: the next one looks for work
        if (trims != trimsAtRequest) requested = false;
        return false;
    }
    if (backgroundBusy) worked = true;
    if (!worked || !idle || backgroundBusy){
        quietLoops = 0;
        return false;
    }
    if (++quietLoops < QUIET_LOOPS) return false;
    worked = false;
    quietLoops = 0;
    requested = true;
    trimsAtRequest = trims;
    return true;
}
