// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Default layout by the window's shape, and the refit of a layout to a window of another size: the
// Scene view keeps its room, the panels get their sizes back. On a real ImGui dock tree without a display.

#include <gtest/gtest.h>

#include "layout/DockArrangement.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <numeric>
#include <string>
#include <vector>

namespace DockArrangementTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;
using namespace jasperengine::editor::dockarrange;

namespace {

    constexpr ImGuiID DOCKSPACE = 0x1234;

    struct DockContext {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();
        CappedSizes capped;

        DockContext() {
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
            io.DisplaySize = ImVec2(1280, 720);
            unsigned char* pixels;
            int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        }

        ~DockContext() {
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        // A frame of a window with `ems` of room, `body` before its dock space is laid out; the ImGui
        // default font is 13 px high, so sizes here are ems too
        template <typename Body>
        void frame(ImVec2 ems, Body body) {
            const float em = 13.0f;
            ImGui::GetIO().DisplaySize = ImVec2(ems.x * em, ems.y * em);
            ImGui::NewFrame();
            body(ImGui::GetMainViewport()->WorkSize);
            ImGui::DockSpaceOverViewport(DOCKSPACE);
            for (const char* name : {"Scene", "Hierarchy", "Inspector", "Project", "Lighting"}) {
                if (std::string(name) == "Lighting" && !toolOpen) continue;
                ImGui::Begin(name);
                ImGui::End();
            }
            ImGui::Render();
        }

        void build(ImVec2 ems, Arrangement arrangement) {
            for (int i = 0; i < 3; i++) {
                frame(ems, [&](ImVec2 work) {
                    if (i > 0) return;
                    nodes = dockarrange::build(DOCKSPACE, work, arrangement);
                    refit(ImGui::DockBuilderGetNode(DOCKSPACE), work, ImVec2(0, 0), capped);
                    made = work;
                    ImGui::DockBuilderDockWindow("Scene", nodes.scene);
                    ImGui::DockBuilderDockWindow("Hierarchy", nodes.hierarchy);
                    ImGui::DockBuilderDockWindow("Inspector", nodes.inspector);
                    ImGui::DockBuilderDockWindow("Project", nodes.project);
                    ImGui::DockBuilderDockWindow("Lighting", nodes.tools);
                    ImGui::DockBuilderFinish(DOCKSPACE);
                });
            }
        }

        void resize(ImVec2 ems) {
            for (int i = 0; i < 3; i++) {
                frame(ems, [&](ImVec2 work) { refit(ImGui::DockBuilderGetNode(DOCKSPACE), work, made, capped); });
            }
        }

        // a tool window opened or closed, and the refit for it
        void openTool(bool open) {
            toolOpen = open;
            const ImVec2 ems(made.x / 13.0f, made.y / 13.0f);
            // ImGui knows the panel shows, or no longer does, a frame or two later
            for (int i = 0; i < 4; i++) {
                frame(ems, [&](ImVec2 work) { refit(ImGui::DockBuilderGetNode(DOCKSPACE), work, made, capped, true); });
            }
        }

        // a panel's size in ems
        ImVec2 size(ImGuiID node) const {
            const ImVec2 pixels = ImGui::DockBuilderGetNode(node)->Size;
            return ImVec2(pixels.x / 13.0f, pixels.y / 13.0f);
        }

        Nodes nodes;
        ImVec2 made;
        bool toolOpen = false;
    };

}

TEST(DockArrangement, FollowsTheShapeOfTheScreen) {
    // the usual landscape screens at 100% keep Unity's layout (15 px text; the bars take about 6 ems)
    for (ImVec2 ems : {ImVec2(85, 42), ImVec2(68, 45), ImVec2(91, 45), ImVec2(128, 66), ImVec2(170, 90)}) {
        EXPECT_EQ(forScreen(ems), Arrangement::Landscape) << ems.x << "x" << ems.y;
    }
    EXPECT_EQ(forScreen(ImVec2(229, 90)), Arrangement::Ultrawide);   // 3440x1440
    EXPECT_EQ(forScreen(ImVec2(72, 122)), Arrangement::Portrait);    // 1080x1920
    EXPECT_EQ(forScreen(ImVec2(48, 79)), Arrangement::Portrait);     // the same at 150%
    EXPECT_EQ(forScreen(ImVec2(36, 58)), Arrangement::Narrow);       // at 200%
    EXPECT_EQ(forScreen(ImVec2(64, 66)), Arrangement::Landscape);    // half of 1920x1080
    EXPECT_EQ(forScreen(ImVec2(53, 34)), Arrangement::Compact);      // 800x600
    EXPECT_EQ(forScreen(ImVec2(42, 18)), Arrangement::Small);        // 1280x720 at 200%
}

TEST(DockArrangement, EveryBuiltInLayoutHasItsArrangement) {
    Arrangement out = Arrangement::Small;
    ASSERT_TRUE(fromName("Default", ImVec2(128, 66), out));
    EXPECT_EQ(out, Arrangement::Landscape);
    for (const std::string& name : builtinNames()) {
        EXPECT_TRUE(fromName(name, ImVec2(128, 66), out)) << name;
        EXPECT_NE(out, Arrangement::Landscape) << name;
    }
    EXPECT_FALSE(fromName("Mine", ImVec2(128, 66), out));
}

TEST(DockArrangement, SidesThatFitKeepTheirSizes) {
    EXPECT_EQ(fitSides({300, 200}, {100, 100}, 600), (std::vector<float>{300, 200}));
}

TEST(DockArrangement, SidesThatDoNotFitShareTheRoomAboveTheirLeasts) {
    // 200 and 100 above the leasts share the 150 left
    EXPECT_EQ(fitSides({300, 200}, {100, 100}, 350), (std::vector<float>{200, 150}));
    // not even the leasts fit
    EXPECT_EQ(fitSides({300, 200}, {100, 100}, 100), (std::vector<float>{50, 50}));
    // one the user made smaller than its least does not grow
    EXPECT_EQ(fitSides({300, 40}, {100, 100}, 240), (std::vector<float>{200, 40}));
}

TEST(DockArrangement, TheSceneKeepsItsShareOnASmallerScreen) {
    EXPECT_FLOAT_EQ(sceneRoom(1000, 300, 400, 0), 300);       // unknown: its least
    EXPECT_FLOAT_EQ(sceneRoom(500, 300, 100, 0), 200);        // at most 40%
    EXPECT_FLOAT_EQ(sceneRoom(1000, 300, 1000, 3000), 400);   // two thirds of the bigger screen: up to 40%
    EXPECT_FLOAT_EQ(sceneRoom(1000, 300, 2000, 3000), 1000.0f * (1.0f - 2000.0f / 3000.0f));
}

TEST(DockArrangement, TheSceneIsNeverCrushed) {
    for (Arrangement arrangement : {Arrangement::Landscape, Arrangement::Ultrawide, Arrangement::Compact, Arrangement::Portrait, Arrangement::Narrow,
                                    Arrangement::Small, Arrangement::Tall, Arrangement::Wide, Arrangement::TwoByThree}) {
        for (ImVec2 ems : {ImVec2(229, 90), ImVec2(128, 66), ImVec2(85, 42), ImVec2(72, 122), ImVec2(53, 34), ImVec2(36, 58), ImVec2(42, 18)}) {
            DockContext ui;
            ui.build(ems, arrangement);
            const ImVec2 scene = ui.size(ui.nodes.scene);
            SCOPED_TRACE("arrangement " + std::to_string((int)arrangement) + " in " + std::to_string((int)ems.x) + "x" + std::to_string((int)ems.y));
            EXPECT_GE(scene.x, std::min(20.0f, ems.x * 0.4f) - 1.5f);
            // (2 by 3 gives half the height to the Game view)
            EXPECT_GE(scene.y, std::min(12.0f, ems.y * 0.4f) - 1.5f);
            EXPECT_TRUE(ImGui::DockBuilderGetNode(ui.nodes.scene)->IsCentralNode());
        }
    }
}

TEST(DockArrangement, UltrawideSidePanelsAreCapped) {
    DockContext ui;
    ui.build(ImVec2(229, 90), Arrangement::Ultrawide);
    EXPECT_NEAR(ui.size(ui.nodes.inspector).x, 40.0f, 1.0f);
    EXPECT_NEAR(ui.size(ui.nodes.hierarchy).x, 28.0f, 1.0f);
    EXPECT_NE(ui.nodes.project, ui.nodes.console) << "Project and Console side by side";
}

TEST(DockArrangement, ALayoutFromABigScreenFitsASmallOneAndComesBack) {
    DockContext ui;
    ui.build(ImVec2(229, 90), Arrangement::Landscape);
    const float inspector = ui.size(ui.nodes.inspector).x;
    const float hierarchy = ui.size(ui.nodes.hierarchy).x;
    ASSERT_GT(inspector + hierarchy, 72.0f) << "wider than the portrait screen";

    ui.resize(ImVec2(72, 122));
    EXPECT_GE(ui.size(ui.nodes.scene).x, 72.0f * 0.4f - 1.0f);
    EXPECT_GE(ui.size(ui.nodes.inspector).x, 11.0f);
    EXPECT_GE(ui.size(ui.nodes.hierarchy).x, 11.0f);

    ui.resize(ImVec2(229, 90));
    EXPECT_NEAR(ui.size(ui.nodes.inspector).x, inspector, 0.2f);
    EXPECT_NEAR(ui.size(ui.nodes.hierarchy).x, hierarchy, 0.2f);
    EXPECT_TRUE(ui.capped.empty());
}

TEST(DockArrangement, TheUsersOwnSizesStayOnTheirScreen) {
    DockContext ui;
    ui.build(ImVec2(128, 66), Arrangement::Landscape);
    // the Inspector dragged over most of the window, on purpose
    ImGuiDockNode* inspector = ImGui::DockBuilderGetNode(ui.nodes.inspector);
    inspector->SizeRef.x = 90.0f * 13.0f;
    ui.resize(ImVec2(128, 66));
    EXPECT_NEAR(ui.size(ui.nodes.inspector).x, 90.0f, 0.2f);
}

TEST(DockArrangement, AToolColumnCoversNeitherTheInspectorNorTheScene) {
    for (Arrangement arrangement : {Arrangement::Landscape, Arrangement::Ultrawide, Arrangement::Compact, Arrangement::Portrait, Arrangement::Narrow,
                                    Arrangement::Tall, Arrangement::Wide, Arrangement::TwoByThree}) {
        SCOPED_TRACE("arrangement " + std::to_string((int)arrangement));
        const ImVec2 ems = arrangement == Arrangement::Narrow ? ImVec2(36, 58) : arrangement == Arrangement::Portrait ? ImVec2(72, 122) : ImVec2(85, 42);
        DockContext ui;
        ui.build(ems, arrangement);
        ui.resize(ems);     // the editor fits again once it knows which panels show
        for (ImGuiID other : {ui.nodes.scene, ui.nodes.game, ui.nodes.hierarchy, ui.nodes.inspector, ui.nodes.project}) EXPECT_NE(ui.nodes.tools, other);
        const float scene = ui.size(ui.nodes.scene).x, inspector = ui.size(ui.nodes.inspector).x, hierarchy = ui.size(ui.nodes.hierarchy).x;
        EXPECT_FALSE(ImGui::DockBuilderGetNode(ui.nodes.tools)->IsVisible) << "no room taken while no tool is open";

        ui.openTool(true);
        EXPECT_TRUE(ImGui::DockBuilderGetNode(ui.nodes.tools)->IsVisible);
        EXPECT_GE(ui.size(ui.nodes.tools).x, 11.0f);
        EXPECT_GE(ui.size(ui.nodes.inspector).x, 11.0f);
        EXPECT_GE(ui.size(ui.nodes.scene).x, std::min(20.0f, ems.x * 0.4f) - 1.5f);

        ui.openTool(false);
        EXPECT_NEAR(ui.size(ui.nodes.scene).x, scene, 0.3f) << "closed, the room goes back";
        EXPECT_NEAR(ui.size(ui.nodes.inspector).x, inspector, 0.3f);
        EXPECT_NEAR(ui.size(ui.nodes.hierarchy).x, hierarchy, 0.3f);
    }
}

TEST(DockArrangement, TheDefaultSceneViewKeepsTheSizeItAlwaysHad) {
    // the status bar the footer took in was a row under the dock space: its room is the bottom strip's, so an
    // image taken through the Scene view is as large as before
    DockContext ui;
    const ImVec2 ems(123, 64);
    ui.build(ems, Arrangement::Landscape);
    float bar = 0.0f;
    ui.frame(ems, [&bar](ImVec2) { bar = ImGui::GetFrameHeight() / 13.0f; });
    EXPECT_NEAR(ui.size(ui.nodes.scene).y, (ems.y - bar) * 0.7f, 0.2f);
}

TEST(DockArrangement, ASmallScreenHasNoToolColumnTooNarrowForItsRows) {
    // 800x600: beside the Hierarchy, the Scene view and the Inspector it was 11 ems, its values cut
    for (Arrangement arrangement : {Arrangement::Landscape, Arrangement::Compact, Arrangement::Tall, Arrangement::Wide}) {
        SCOPED_TRACE("arrangement " + std::to_string((int)arrangement));
        DockContext ui;
        ui.build(ImVec2(61, 42), arrangement);
        EXPECT_EQ(ui.nodes.tools, 0u);
    }
    DockContext ui;
    ui.build(ImVec2(78, 56), Arrangement::Landscape);   // 1024x768
    EXPECT_NE(ui.nodes.tools, 0u);
}

TEST(DockArrangement, AnOlderLayoutGetsTheToolColumn) {
    DockContext ui;
    ui.build(ImVec2(128, 66), Arrangement::Landscape);
    ImGuiID tools = 0;
    ui.frame(ImVec2(128, 66), [&](ImVec2) {
        tools = splitTools(ui.nodes.scene);
        ImGui::DockBuilderFinish(DOCKSPACE);
    });
    ASSERT_NE(tools, 0u);
    EXPECT_NEAR(ImGui::DockBuilderGetNode(tools)->SizeRef.x / 13.0f, 27.0f, 1.0f);
    // the Scene view's half is the central node now
    EXPECT_FALSE(ImGui::DockBuilderGetNode(ui.nodes.scene)->IsCentralNode());
    EXPECT_TRUE(ImGui::DockBuilderGetNode(ImGui::FindWindowByName("Scene")->DockId)->IsCentralNode());
}

}
