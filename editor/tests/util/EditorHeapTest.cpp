// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Linux editor's heap (editor/util/EditorHeap.h): few heaps, freed memory leaves the process in a
// pause after work, and a look that has nothing to gain trims nothing

#include "util/EditorHeap.h"
#include "support/JobsTestUtil.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#if defined(__linux__)
    #include <malloc.h>
    #include <sys/mman.h>
#endif

namespace EditorHeapTest_cpp {

using namespace jasperengine::editor;

#if defined(__linux__) && defined(__GLIBC__) && !JE_TEST_SANITIZED
size_t residentMegabytes(){
    FILE* file = std::fopen("/proc/self/statm", "r");
    if (!file) return 0;
    unsigned long size = 0, resident = 0;
    const int read = std::fscanf(file, "%lu %lu", &size, &resident);
    std::fclose(file);
    return read == 2 ? resident / 256 : 0; // 4 KB pages
}

// 128 MB freed below small blocks that stay, as an import leaves them. Returns what the process held
size_t freeBuffersBetweenBlocks(std::vector<void*>& kept){
    std::vector<void*> buffers;
    for (int i = 0; i < 2048; i++){
        buffers.push_back(std::malloc(64 << 10));
        std::memset(buffers.back(), 1, 64 << 10);
        kept.push_back(std::malloc(100));
    }
    const size_t held = residentMegabytes();
    for (void* buffer : buffers) std::free(buffer);
    return held;
}

int heaps(){
    char* text = nullptr;
    size_t size = 0;
    FILE* out = open_memstream(&text, &size);
    malloc_info(0, out);
    std::fclose(out);
    int count = 0;
    for (const char* at = text; (at = std::strstr(at, "<heap nr=")) != nullptr; at++) count++;
    std::free(text);
    return count;
}

// In a process of its own: the setting holds for the whole process, and other tests' threads have heaps
TEST(EditorHeap, TheWorkersShareFewHeaps){
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    EXPECT_EXIT({
        EditorHeap::init();
        const int most = std::max(heaps(), EditorHeap::MAX_HEAPS);
        std::vector<std::thread> threads;
        std::atomic<int> allocated{0};
        for (int i = 0; i < 16; i++){
            threads.emplace_back([&](){
                void* block = std::malloc(5000);
                allocated++;
                while (allocated < 16) std::this_thread::yield();
                std::free(block);
            });
        }
        for (std::thread& thread : threads) thread.join();
        std::fprintf(stderr, "%d heaps\n", heaps());
        std::exit(heaps() <= most ? 0 : 1);
    }, ::testing::ExitedWithCode(0), "");
}

TEST(EditorHeap, FreedMemoryLeavesTheProcessAndATrimWithoutGainDoesNotRepeat){
    // private memory no trim can get, as a graphics driver has: it is not a gain
    constexpr size_t OTHER = 64u << 20;
    void* other = mmap(nullptr, OTHER, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    ASSERT_NE(other, MAP_FAILED);
    std::memset(other, 1, OTHER);
    EditorHeap heap;
    heap.trimIfWorth(); // what earlier tests left
    std::vector<void*> kept;
    for (int round = 0; round < 2; round++){
        const size_t held = freeBuffersBetweenBlocks(kept);
        EXPECT_GE(residentMegabytes() + 16, held) << "the heap gives nothing back by itself";
        EXPECT_TRUE(heap.trimIfWorth()) << "round " << round;
        EXPECT_LT(residentMegabytes() + 96, held) << "round " << round;
        for (int i = 0; i < 3; i++) EXPECT_FALSE(heap.trimIfWorth()) << "nothing to gain";
    }
    for (void* block : kept) std::free(block);
    munmap(other, OTHER);
}
#endif

TEST(EditorHeap, OneLookInEachPauseAfterWork){
    IdleHeapTrim trim;
    uint64_t done = 7;
    double now = 100.0;
    // a loop every 0.1 s, as in an idle editor
    auto loops = [&](double seconds, bool idle, bool busy){
        int due = 0;
        for (const double end = now + seconds; now < end; now += 0.1) due += trim.update(idle, busy, now, done) ? 1 : 0;
        return due;
    };
    const double almost = IdleHeapTrim::QUIET_SECONDS - 0.5;
    EXPECT_EQ(loops(60, true, false), 0) << "nothing ran";
    EXPECT_EQ(loops(60, true, true), 0) << "jobs still run in an idle editor";
    EXPECT_EQ(loops(60, false, false), 0) << "the user works";
    EXPECT_EQ(loops(almost, true, false), 0);
    EXPECT_EQ(loops(0.1, false, false), 0) << "input starts the pause again";
    EXPECT_EQ(loops(almost, true, false), 0);
    EXPECT_EQ(loops(0.1, true, true), 0) << "so does the next job of the same import";
    EXPECT_EQ(loops(almost, true, false), 0);
    EXPECT_EQ(loops(1, true, false), 1);
    // the look is a background job: it asks for no other one
    EXPECT_EQ(loops(60, true, true), 0);
    done++;
    EXPECT_EQ(loops(0.1, true, true), 0);
    EXPECT_EQ(loops(600, true, false), 0) << "once, not on a timer";
    // new work, a new look; work that came while it ran counts too
    EXPECT_EQ(loops(0.1, false, false), 0);
    EXPECT_EQ(loops(60, true, false), 1);
    EXPECT_EQ(loops(1, false, false), 0);
    done++;
    EXPECT_EQ(loops(60, true, false), 1);
}

}  // namespace EditorHeapTest_cpp
