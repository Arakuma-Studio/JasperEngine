// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The tool panels' label and value rows and the rows of a findings list, in panels too narrow for
// their text: nothing runs past the panel or its column (the layout audit finds nothing), on a real
// ImGui context without a display or GPU.

#include <gtest/gtest.h>

#include "util/UiLayoutAudit.h"
#include "widget/FindingRow.h"
#include "widget/PanelRows.h"

#include "imgui.h"

#include <functional>
#include <string>
#include <vector>

namespace PanelRowsTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    struct NarrowPanel {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();

        NarrowPanel() {
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(1200, 800);
            unsigned char* pixels;
            int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
            UiLayoutAudit::setRecording(true);
        }

        ~NarrowPanel() {
            UiLayoutAudit::setRecording(false);
            UiLayoutAudit::takeLabelFindings();
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        std::string findings(float width, const std::function<void()>& draw) {
            for (int i = 0; i < 3; i++) {
                UiLayoutAudit::takeLabelFindings();
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(10, 10));
                ImGui::SetNextWindowSize(ImVec2(width, 400));
                ImGui::Begin("Panel", nullptr, ImGuiWindowFlags_NoSavedSettings);
                draw();
                ImGui::End();
                ImGui::Render();
            }
            std::string out;
            for (const UiLayoutAudit::Finding& f : UiLayoutAudit::analyze(*ImGui::GetDrawData())) out += f.kind + " \"" + f.text + "\"; ";
            for (const UiLayoutAudit::Finding& f : UiLayoutAudit::takeLabelFindings()) out += f.kind + " \"" + f.text + "\"; ";
            return out;
        }
    };

}

TEST(PanelRows, ALongLabelIsCutAndLeavesRoomForItsValue) {
    NarrowPanel panel;
    float value = 1.0f, wideX = 0.0f, narrowX = 0.0f, wideRoom = 0.0f, narrowRoom = 0.0f, panelRoom = 0.0f;
    const auto rows = [&](float& valueX, float& room) {
        return [&]() {
            panelRoom = ImGui::GetContentRegionAvail().x;
            if (!ui::beginPanelRows("rows", "Density Falloff Start and more")) return;
            ui::panelRow("Density Falloff Start and more", "A tooltip");
            valueX = ImGui::GetCursorPosX();
            room = ImGui::GetContentRegionAvail().x;
            ImGui::DragFloat("##value", &value);
            ImGui::EndTable();
        };
    };
    EXPECT_EQ(panel.findings(600, rows(wideX, wideRoom)), "");
    EXPECT_EQ(panel.findings(200, rows(narrowX, narrowRoom)), "") << "cut with an ellipsis, not past its column";
    EXPECT_LT(narrowX, wideX);
    EXPECT_GE(narrowRoom, panelRoom * 0.4f) << "a long label leaves the value room to be read and changed";
    EXPECT_GT(wideRoom, narrowRoom);
}

TEST(PanelRows, AFindingIsReadWholeInANarrowPanel) {
    NarrowPanel panel;
    const std::string message = "NavMesh Surface 'Courtyard Floor' is out of date: 612 tile(s) changed since its bake. Press Bake.";
    ImVec2 wide, narrow;
    const auto row = [&](ImVec2& size) {
        return [&]() {
            ui::findingRow("!", ImVec4(1, 1, 0, 1), message, "##finding", 30.0f);
            size = ImGui::GetItemRectSize();
            ImGui::SameLine();
            ImGui::SmallButton("Fix");
        };
    };
    EXPECT_EQ(panel.findings(900, row(wide)), "");
    EXPECT_EQ(panel.findings(200, row(narrow)), "");
    EXPECT_GT(narrow.y, wide.y * 2.0f) << "its lines wrap, and the row grows with them";
}

}  // namespace PanelRowsTest_cpp
