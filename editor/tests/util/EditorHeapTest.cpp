// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Linux editor's heap (editor/util/EditorHeap.h): freed asset buffers leave the process, and
// the idle trim comes once after background work

#include "util/EditorHeap.h"
#include "support/JobsTestUtil.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(__linux__) && defined(__GLIBC__)
    #include <malloc.h>
#endif

namespace EditorHeapTest_cpp {

using namespace jasperengine::editor;

#if defined(__linux__) && defined(__GLIBC__) && !JE_TEST_SANITIZED
TEST(EditorHeap, FreedAssetBuffersLeaveTheProcess){
    EditorHeap::init();
    constexpr size_t BUFFER = 16u << 20; // a decoded 2048x2048 texture
    // the first freed buffer is what raises glibc's own threshold
    void* first = std::malloc(BUFFER);
    ASSERT_NE(first, nullptr);
    std::free(first);

    const size_t heapBefore = mallinfo2().arena;
    std::vector<void*> buffers, above;
    for (int i = 0; i < 8; i++){
        buffers.push_back(std::malloc(BUFFER));
        ASSERT_NE(buffers.back(), nullptr);
        std::memset(buffers.back(), 1, 4096);
        // a small block that outlives the buffer, as a thumbnail's record does
        above.push_back(std::malloc(4000));
    }
    for (void* buffer : buffers) std::free(buffer);
    // what the heap still holds of 128 MB of buffers
    const size_t heapAfter = mallinfo2().arena;
    EXPECT_LT(heapAfter, heapBefore + (8u << 20));
    for (void* block : above) std::free(block);
}
#endif

TEST(EditorHeap, IdleTrimComesOnceAfterBackgroundWork){
    IdleHeapTrim trim;
    uint64_t trims = 7;
    auto loops = [&](int count, bool idle, bool busy){
        int due = 0;
        for (int i = 0; i < count; i++) due += trim.update(idle, busy, trims) ? 1 : 0;
        return due;
    };
    EXPECT_EQ(loops(100, true, false), 0) << "nothing ran";
    EXPECT_EQ(loops(3, false, true), 0);
    EXPECT_EQ(loops(100, true, true), 0) << "jobs still run in an idle editor";
    EXPECT_EQ(loops(100, false, false), 0) << "the user works";
    EXPECT_EQ(loops(IdleHeapTrim::QUIET_LOOPS - 1, true, false), 0);
    EXPECT_EQ(loops(1, true, true), 0) << "the next job of the same import";
    EXPECT_EQ(loops(IdleHeapTrim::QUIET_LOOPS - 1, true, false), 0);
    EXPECT_EQ(loops(1, true, false), 1);
    // the trim is a background job: it asks for no other one
    EXPECT_EQ(loops(3, true, true), 0);
    trims++;
    EXPECT_EQ(loops(1, true, true), 0);
    EXPECT_EQ(loops(200, true, false), 0) << "once, not on a timer";
    // new work, a new trim
    EXPECT_EQ(loops(1, false, true), 0);
    EXPECT_EQ(loops(200, true, false), 1);
}

}  // namespace EditorHeapTest_cpp
