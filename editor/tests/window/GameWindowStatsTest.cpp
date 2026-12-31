// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Game view's Stats box (#105): paused, it shows the rate the game last ran at, not the
// editor's redraws of the frozen frame. And its lines: every optional one at once (they were written
// into an array of 18, one short of what a frame can have to say). GameWindowZoom: where the zoomed image goes.

#include "window/GameStats.h"
#include "window/GameWindow.h"

#include <gtest/gtest.h>

namespace GameWindowStatsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

TEST(GameWindowStats, PausedShowsTheLastPlayedFrameRate) {
    float played = 0.0f;
    EXPECT_FLOAT_EQ(GameWindow::statsFrameRate(false, false, 60.0f, played), 60.0f) << "nothing plays: the editor's";
    EXPECT_FLOAT_EQ(GameWindow::statsFrameRate(true, false, 3.4f, played), 3.4f) << "playing: the game's frames";
    EXPECT_FLOAT_EQ(GameWindow::statsFrameRate(true, true, 55.9f, played), 3.4f) << "paused: the last played rate";
    EXPECT_FLOAT_EQ(GameWindow::statsFrameRate(true, true, 58.0f, played), 3.4f);
    EXPECT_FLOAT_EQ(GameWindow::statsFrameRate(true, false, 4.0f, played), 4.0f) << "resumed";
    EXPECT_FLOAT_EQ(GameWindow::statsFrameRate(false, false, 61.0f, played), 61.0f) << "stopped";
}

TEST(GameWindowStats, EveryLineAtOnceKeepsThemAll) {
    GameStatsInput in;
    in.fps = 50.0f;
    in.cpuMs = 4.0f;
    in.gpuMs = 2.0f;
    in.mainThreadCpuMs = 3.0;
    in.meshLines = {"Verts: 12"};
    in.sampling = PerfSummary();
    in.device = "iPhone 15 Pro, portrait";
    in.deviceTier = "High (mobile)  Thermal: Nominal";
    in.batching = BatchStats();
    in.culling = CullingSystem::Stats();
    in.culling->groups = 1;
    in.culling->components = 1;
    in.htmlUi = HtmlUIRenderStats();
    in.physicsQueries = 7;
    in.physicsQueryHits = 2;
    in.hitStop = 0.25f;

    const std::vector<std::string> lines = gameStatsLines(in);
    ASSERT_EQ(lines.size(), 22u);
    EXPECT_EQ(lines[0], "Statistics");
    EXPECT_EQ(lines[1], "Graphics: 50.0 FPS (20.0 ms)");
    EXPECT_EQ(lines[2], "CPU 4.00 ms  GPU 2.00 ms");
    EXPECT_EQ(lines[4], "Verts: 12");
    EXPECT_EQ(lines[20], "Physics queries: 7 (2 hits)") << "was left out once 16 lines were up";
    EXPECT_EQ(lines[21], "HIT STOP 0.25 s");
}

TEST(GameWindowStats, SaysTheMsaaAskedForWhereTheDeviceHasLess) {
    GameStatsInput in;
    in.width = 1920;
    in.height = 1080;
    const auto screenLine = [&in]() {
        for (const std::string& line : gameStatsLines(in))
            if (line.rfind("Screen:", 0) == 0) return line;
        return std::string();
    };
    EXPECT_EQ(screenLine(), "Screen: 1920x1080") << "no MSAA";
    in.msaaRequested = in.msaaUsed = 4;
    EXPECT_EQ(screenLine(), "Screen: 1920x1080  MSAA: 4x");
    in.msaaUsed = 2;
    EXPECT_EQ(screenLine(), "Screen: 1920x1080  MSAA: 2x (4x asked for)");
    in.msaaUsed = 1;
    EXPECT_EQ(screenLine(), "Screen: 1920x1080  MSAA: none (4x asked for)");
}

TEST(GameWindowStats, APlainFrameSaysNoMoreThanItHas) {
    GameStatsInput in;
    for (const std::string& line : gameStatsLines(in)) {
        EXPECT_EQ(line.find("HTML UI"), std::string::npos);
        EXPECT_EQ(line.find("Device"), std::string::npos);
        EXPECT_EQ(line.find("queries"), std::string::npos);
        EXPECT_EQ(line.find("HIT STOP"), std::string::npos);
    }
}

TEST(GameWindowZoom, TheWheelKeepsThePointUnderThePointer) {
    const ImVec2 pointer(120.0f, -40.0f);
    const ImVec2 pan = GameWindow::zoomedPan(ImVec2(0.0f, 0.0f), pointer, 1.0f, 2.0f);
    // a point of the image p away from its centre at 1x is drawn at p * scale + pan
    EXPECT_FLOAT_EQ(pointer.x * 2.0f + pan.x, pointer.x);
    EXPECT_FLOAT_EQ(pointer.y * 2.0f + pan.y, pointer.y);
    const ImVec2 back = GameWindow::zoomedPan(pan, pointer, 2.0f, 1.0f);
    EXPECT_NEAR(back.x, 0.0f, 1e-4f);
    EXPECT_NEAR(back.y, 0.0f, 1e-4f);
}

TEST(GameWindowZoom, TheImageNeverLeavesItsEdges) {
    const ImVec2 area(400.0f, 300.0f);
    const ImVec2 corner = GameWindow::limitedPan(ImVec2(9999.0f, -9999.0f), area, 3.0f);
    EXPECT_FLOAT_EQ(corner.x, 400.0f) << "its left edge at the view's";
    EXPECT_FLOAT_EQ(corner.y, -300.0f) << "its bottom edge at the view's";
    const ImVec2 none = GameWindow::limitedPan(ImVec2(50.0f, 50.0f), area, 1.0f);
    EXPECT_FLOAT_EQ(none.x, 0.0f);
    EXPECT_FLOAT_EQ(none.y, 0.0f);
}

}  // namespace GameWindowStatsTest_cpp
