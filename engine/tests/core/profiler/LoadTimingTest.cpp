// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// Load timing (docs/specs/profiler-attribution.md AC11, AC12): the asset reads of Data::open, late
// only in gameplay outside a load the game asked for, repeats counted, nothing while off; and the
// timing of a scene load and of the startup, phase by phase, to its first frame and until it
// settled, the last eight kept. The loads run on a fake clock.

#include "io/Data.h"
#include "jobs/JobSystem.h"
#include "profiler/LoadTiming.h"
#include "profiler/Profile.h"

#include "TempDir.h"

#include <gtest/gtest.h>

#include <fstream>
#include <string>

namespace LoadTimingTest_cpp {

using namespace jasperengine;

namespace {

    class LoadTiming : public ::testing::Test {
    protected:
        uint64_t clockNs = 1000000000ull;

        void SetUp() override{
            profiler::setEnabled(false);
            loadtiming::resetForTest();
            loadtiming::setGameplay(false);
        }
        void TearDown() override{
            loadtiming::setClockForTest(nullptr);
            loadtiming::resetForTest();
#if defined(JASPERENGINE_EDITOR)
            loadtiming::setGameplay(false);
#else
            loadtiming::setGameplay(true);
#endif
        }
        void useFakeClock(){
            loadtiming::setClockForTest([this](){ return clockNs; });
        }
        void advanceMs(double ms){
            clockNs += (uint64_t)(ms * 1.0e6);
        }
        static std::string writeFile(const jasperengine::test::TempDir& dir, const std::string& name, const std::string& content){
            const std::string path = (dir.path() / name).string();
            std::ofstream(path, std::ios::binary) << content;
            return path;
        }
        static std::vector<loadtiming::AssetRead> readsOf(const std::string& path){
            std::vector<loadtiming::AssetRead> out;
            for (const loadtiming::AssetRead& read : loadtiming::reads()){
                if (read.path == path)
                    out.push_back(read);
            }
            return out;
        }
    };

}

TEST_F(LoadTiming, DataOpenIsRecordedOnce){
    jasperengine::test::TempDir dir;
    const std::string path = writeFile(dir, "texture.bin", "0123456789");
    // off: nothing
    {
        Data data;
        ASSERT_EQ(data.open(path.c_str()), 0u);
    }
    EXPECT_TRUE(readsOf(path).empty());

    loadtiming::leaseRecording(30.0);
    {
        Data data;
        ASSERT_EQ(data.open(path.c_str()), 0u);
    }
    std::vector<loadtiming::AssetRead> reads = readsOf(path);
    ASSERT_EQ(reads.size(), 1u);
    EXPECT_FALSE(reads[0].async);
    EXPECT_EQ(reads[0].bytes, 10u);
    // on the main thread the whole read blocks it
    EXPECT_EQ(reads[0].blockedMainMs, jobs::isMainThread() ? reads[0].ms : 0.0);
    EXPECT_FALSE(reads[0].thread.empty());

    // inside the asset I/O service's read: not again
    {
        const loadtiming::SuppressScope inService;
        Data data;
        ASSERT_EQ(data.open(path.c_str()), 0u);
    }
    EXPECT_EQ(readsOf(path).size(), 1u);
    // again: its repeat counts
    {
        Data data;
        ASSERT_EQ(data.open(path.c_str()), 0u);
    }
    reads = readsOf(path);
    ASSERT_EQ(reads.size(), 2u);
    EXPECT_EQ(reads[1].repeat, 2u);
}

TEST_F(LoadTiming, LateOnlyInGameplayOutsideRequestedLoads){
    // the editor outside Play: never late
    EXPECT_FALSE(loadtiming::currentContext().late);
    loadtiming::setGameplay(true);
    EXPECT_TRUE(loadtiming::currentContext().late);
    // a scene load the game asked for
    loadtiming::setSceneLoadActive(true);
    EXPECT_FALSE(loadtiming::currentContext().late);
    loadtiming::setSceneLoadActive(false);
    // addChildScene, a preload, a hot reload
    {
        const loadtiming::ContextScope requested;
        EXPECT_FALSE(loadtiming::currentContext().late);
    }
    EXPECT_TRUE(loadtiming::currentContext().late);
    // a timed load before its first frame: its reads are its own
    const uint32_t id = loadtiming::beginLoad(loadtiming::Kind::Scene, "Level");
    EXPECT_FALSE(loadtiming::currentContext().late);
    EXPECT_EQ(loadtiming::currentContext().loadId, id);
    loadtiming::markLoaded();
    loadtiming::onFrameCommitted(false, loadtiming::PendingWork{1, 0, 0, 0});
    // after it, while its uploads settle, gameplay reads are late again
    EXPECT_TRUE(loadtiming::currentContext().late);
    EXPECT_EQ(loadtiming::currentContext().loadId, id);

    // the context goes with the read
    loadtiming::noteRead("late.png", 64, loadtiming::nowNs(), 3.0, 3.0, false, loadtiming::currentContext());
    const std::vector<loadtiming::AssetRead> reads = readsOf("late.png");
    ASSERT_EQ(reads.size(), 1u);
    EXPECT_TRUE(reads[0].late);
    EXPECT_EQ(reads[0].loadId, id);
}

TEST_F(LoadTiming, SceneLoadPhasesAndFirstFrame){
    useFakeClock();
    const uint32_t id = loadtiming::beginLoad(loadtiming::Kind::Scene, "Level");
    advanceMs(1); loadtiming::phase("Unload");
    advanceMs(2); loadtiming::phase("Build Scenes");
    advanceMs(3); loadtiming::phase("Load Assets", false);
    advanceMs(1);
    loadtiming::noteRead("level.glb", 4096, loadtiming::nowNs(), 2.0, 0.5, true, loadtiming::currentContext());
    advanceMs(3); loadtiming::markLoaded();
    EXPECT_TRUE(loadtiming::isLoadOpen());
    advanceMs(5); loadtiming::onFrameCommitted(false, loadtiming::PendingWork{2, 1, 0, 0});
    loadtiming::LoadRecord record;
    ASSERT_TRUE(loadtiming::findLoad(id, record));
    EXPECT_FALSE(record.finished);
    EXPECT_DOUBLE_EQ(record.totalMs, 10.0);
    EXPECT_DOUBLE_EQ(record.firstFrameMs, 15.0);
    EXPECT_EQ(record.pendingAtFirstFrame.uploads, 2u);
    EXPECT_EQ(record.pendingAtFirstFrame.shaders, 1u);
    // the last finished load is this one from its first frame on (Profiler.lastLoadTiming)
    ASSERT_TRUE(loadtiming::lastLoad(record));
    EXPECT_EQ(record.id, id);

    advanceMs(6); loadtiming::onFrameCommitted(true, loadtiming::PendingWork());
    ASSERT_TRUE(loadtiming::findLoad(id, record));
    EXPECT_TRUE(record.finished);
    EXPECT_DOUBLE_EQ(record.settledMs, 21.0);
    EXPECT_FALSE(loadtiming::isLoadOpen());
    ASSERT_EQ(record.phases.size(), 4u);
    const char* const names[] = {"Unload", "Build Scenes", "Load Assets", "First Frame"};
    const double starts[] = {1.0, 3.0, 6.0, 10.0};
    const double lengths[] = {2.0, 3.0, 4.0, 5.0};
    for (size_t i = 0; i < 4; i++){
        EXPECT_EQ(record.phases[i].name, names[i]);
        EXPECT_DOUBLE_EQ(record.phases[i].startMs, starts[i]);
        EXPECT_DOUBLE_EQ(record.phases[i].ms, lengths[i]);
    }
    EXPECT_FALSE(record.phases[2].mainThread);
    // the main thread: Unload and Build Scenes, and its blocked read during Load Assets
    EXPECT_DOUBLE_EQ(record.mainStallMs, 5.5);
    ASSERT_EQ(record.assets.size(), 1u);
    EXPECT_EQ(record.assets[0].path, "level.glb");
    EXPECT_DOUBLE_EQ(record.assets[0].mainMs, 0.5);
    EXPECT_DOUBLE_EQ(record.assets[0].backgroundMs, 1.5);
    EXPECT_EQ(record.assets[0].bytes, 4096u);
}

TEST_F(LoadTiming, StartupNestsTheFirstScene){
    useFakeClock();
    const uint32_t startup = loadtiming::beginLoad(loadtiming::Kind::Startup, std::string());
    loadtiming::phase("Engine Init");
    advanceMs(4); loadtiming::phase("Project Init");
    advanceMs(1);
    EXPECT_EQ(loadtiming::beginLoad(loadtiming::Kind::Scene, "Title"), startup);
    loadtiming::phase("Unload");
    advanceMs(1); loadtiming::phase("Build Scenes");
    {
        advanceMs(1);
        const loadtiming::PhaseScope setup("Renderer Setup");
        advanceMs(2);
    }
    advanceMs(1); loadtiming::markLoaded();
    advanceMs(1); loadtiming::onFrameCommitted(true, loadtiming::PendingWork());
    loadtiming::LoadRecord record;
    ASSERT_TRUE(loadtiming::lastLoad(record));
    EXPECT_EQ(record.id, startup);
    EXPECT_EQ(record.kind, loadtiming::Kind::Startup);
    EXPECT_EQ(record.scene, "Title");
    EXPECT_TRUE(record.finished);
    EXPECT_DOUBLE_EQ(record.firstFrameMs, 11.0);
    EXPECT_DOUBLE_EQ(record.settledMs, 11.0);
    std::vector<std::string> names;
    for (const loadtiming::Phase& phase : record.phases)
        names.push_back(phase.name);
    const std::vector<std::string> expected = {"Engine Init", "Project Init", "Unload", "Build Scenes", "Renderer Setup", "Build Scenes", "First Frame"};
    EXPECT_EQ(names, expected);
}

TEST_F(LoadTiming, KeepsTheLastEight){
    useFakeClock();
    uint32_t last = 0;
    for (int i = 0; i < 10; i++){
        last = loadtiming::beginLoad(loadtiming::Kind::Scene, "Level " + std::to_string(i));
        advanceMs(1); loadtiming::markLoaded();
        advanceMs(1); loadtiming::onFrameCommitted(true, loadtiming::PendingWork());
    }
    const std::vector<loadtiming::LoadRecord> loads = loadtiming::loads();
    ASSERT_EQ(loads.size(), 8u);
    EXPECT_EQ(loads.back().id, last);
    EXPECT_EQ(loads.front().scene, "Level 2");
}

TEST_F(LoadTiming, SettledAfterUploads){
    useFakeClock();
    const uint32_t id = loadtiming::beginLoad(loadtiming::Kind::Scene, "Heavy");
    advanceMs(5); loadtiming::markLoaded();
    advanceMs(5); loadtiming::onFrameCommitted(false, loadtiming::PendingWork{0, 0, 3, 7});
    loadtiming::LoadRecord record;
    advanceMs(20); loadtiming::onFrameCommitted(false, loadtiming::PendingWork());
    ASSERT_TRUE(loadtiming::findLoad(id, record));
    EXPECT_FALSE(record.finished);
    // uploads that never settle: the load ends unsettled after 10 s
    advanceMs(10001); loadtiming::onFrameCommitted(false, loadtiming::PendingWork());
    ASSERT_TRUE(loadtiming::findLoad(id, record));
    EXPECT_TRUE(record.finished);
    EXPECT_LT(record.settledMs, 0.0);
    EXPECT_EQ(record.pendingAtFirstFrame.textures, 7u);
}

}
