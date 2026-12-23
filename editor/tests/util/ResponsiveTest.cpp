// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Responsive: what the shared layout helpers decide for a room of a given size, and that what they
// draw stays inside a narrow panel (the layout audit finds nothing), on a real ImGui context
// without a display or GPU.

#include <gtest/gtest.h>

#include "util/Responsive.h"
#include "util/UiLayoutAudit.h"
#include "window/EditorModal.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <functional>
#include <string>
#include <vector>

namespace ResponsiveTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    struct PanelContext {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();

        PanelContext() {
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(1200, 800);
            unsigned char* pixels;
            int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
            UiLayoutAudit::setRecording(true);
        }

        ~PanelContext() {
            UiLayoutAudit::setRecording(false);
            UiLayoutAudit::takeLabelFindings();
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        std::string findings(ImVec2 size, const std::function<void()>& draw) {
            for (int i = 0; i < 3; i++) {
                UiLayoutAudit::takeLabelFindings();
                ImGui::NewFrame();
                ImGui::SetNextWindowPos(ImVec2(10, 10));
                ImGui::SetNextWindowSize(size);
                ImGui::Begin("Panel", nullptr, ImGuiWindowFlags_NoSavedSettings);
                draw();
                ImGui::End();
                ImGui::Render();
            }
            std::vector<UiLayoutAudit::Finding> found = UiLayoutAudit::analyze(*ImGui::GetDrawData());
            for (const UiLayoutAudit::Finding& f : UiLayoutAudit::takeLabelFindings()) found.push_back(f);
            std::string out;
            for (const UiLayoutAudit::Finding& f : found) out += f.kind + " in " + f.window + " \"" + f.text + "\" at " + std::to_string(f.x0) + "; ";
            return out;
        }
    };

}

TEST(Responsive, AToolbarKeepsWhatIsNeededMost) {
    using responsive::fitItems;
    const std::vector<float> widths = {50, 50, 50};
    EXPECT_EQ(fitItems(widths, {0, 0, 0}, 5, 160, 20), (std::vector<bool>{true, true, true}));
    // 20 (more) + 5 + 50 + 5 + 50 = 130
    EXPECT_EQ(fitItems(widths, {0, 1, 2}, 5, 130, 20), (std::vector<bool>{false, true, true}));
    EXPECT_EQ(fitItems(widths, {0, 0, 0}, 5, 129, 20), (std::vector<bool>{true, false, false}));
    EXPECT_EQ(fitItems(widths, {0, 0, 0}, 5, 10, 20), (std::vector<bool>{false, false, false}));
    // a small tool does not take the place of a more needed one that did not fit
    EXPECT_EQ(fitItems({100, 10}, {1, 0}, 5, 60, 20), (std::vector<bool>{false, false}));
    EXPECT_TRUE(fitItems({}, {}, 5, 0, 20).empty());
}

TEST(Responsive, PanesStackThenBecomeTabs) {
    using responsive::Panes;
    const ImVec2 first(100, 80), second(200, 120);
    EXPECT_EQ(responsive::paneMode(ImVec2(306, 50), first, second, 6), Panes::SideBySide);
    EXPECT_EQ(responsive::paneMode(ImVec2(305, 206), first, second, 6), Panes::Stacked);
    EXPECT_EQ(responsive::paneMode(ImVec2(305, 205), first, second, 6), Panes::Tabs);
}

TEST(Responsive, ASplitKeepsBothMinimums) {
    EXPECT_FLOAT_EQ(responsive::splitSize(0.5f, 406, 100, 100, 6), 200);
    EXPECT_FLOAT_EQ(responsive::splitSize(0.0f, 406, 100, 100, 6), 100);
    EXPECT_FLOAT_EQ(responsive::splitSize(1.0f, 406, 100, 100, 6), 300);
    // neither fits: shared by their minimums, never negative
    EXPECT_FLOAT_EQ(responsive::splitSize(0.5f, 96, 100, 200, 6), 30);
    EXPECT_FLOAT_EQ(responsive::splitSize(0.5f, 0, 100, 200, 6), 0);
}

TEST(Responsive, DialogsAndWindowsStayOnTheScreen) {
    const ImVec2 fitted = responsive::fitDialog(ImVec2(900, 2000), ImVec2(800, 600), 10);
    EXPECT_FLOAT_EQ(fitted.x, 780);
    EXPECT_FLOAT_EQ(fitted.y, 580);
    const ImVec2 min(0, 20), max(800, 600);
    const ImVec2 in = responsive::keepInside(ImVec2(2500, 1200), ImVec2(300, 200), min, max);
    EXPECT_FLOAT_EQ(in.x, 500);
    EXPECT_FLOAT_EQ(in.y, 400);
    // larger than the screen: its title bar is what stays in view
    const ImVec2 large = responsive::keepInside(ImVec2(-50, -50), ImVec2(3000, 3000), min, max);
    EXPECT_FLOAT_EQ(large.x, 0);
    EXPECT_FLOAT_EQ(large.y, 20);
}

TEST(Responsive, AFloatingWindowFromALargerScreenComesBack) {
    PanelContext ui;
    ImVec2 pos, size;
    for (int i = 0; i < 4; i++) {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(2400, 1500), ImGuiCond_Once);
        ImGui::SetNextWindowSize(ImVec2(1600, 500), ImGuiCond_Once);
        ImGui::Begin("Far", nullptr, ImGuiWindowFlags_NoSavedSettings);
        pos = ImGui::GetWindowPos();
        size = ImGui::GetWindowSize();
        ImGui::End();
        responsive::keepWindowsOnScreen();
        ImGui::Render();
    }
    EXPECT_FLOAT_EQ(size.x, 1200);
    EXPECT_GE(pos.x, 0.0f);
    EXPECT_LE(pos.y + size.y, 800.0f);
}

TEST(Responsive, AWindowWithoutASizeOfItsOwnIsNoSliver) {
    // References, Localization Tables: their first content is a hint that wraps to the window
    PanelContext ui;
    ImVec2 fresh, tiny;
    for (int i = 0; i < 5; i++) {
        ImGui::NewFrame();
        if (ImGui::Begin("Fresh", nullptr, ImGuiWindowFlags_NoSavedSettings)) responsive::emptyState(nullptr, "No asset chosen", "Right-click an asset in the Project window and choose Find References.");
        fresh = ImGui::GetWindowSize();
        ImGui::End();
        ImGui::SetNextWindowSize(ImVec2(40, 30), ImGuiCond_Once);   // as an old layout saved it
        ImGui::Begin("Tiny", nullptr, ImGuiWindowFlags_NoSavedSettings);
        tiny = ImGui::GetWindowSize();
        ImGui::End();
        responsive::keepWindowsOnScreen();
        ImGui::Render();
    }
    EXPECT_GE(fresh.x, responsive::em(40.0f));
    EXPECT_GE(fresh.y, responsive::em(28.0f));
    EXPECT_GE(tiny.x, responsive::em(12.0f));
    EXPECT_GE(tiny.y, responsive::em(6.0f));
}

TEST(Responsive, ATallDialogDoesNotHangOffTheBottom) {
    PanelContext ui;
    ImVec2 pos, size;
    for (int i = 0; i < 6; i++) {
        ImGui::NewFrame();
        if (i == 0) ImGui::OpenPopup("Tall");
        ImGui::SetNextWindowPos(ImVec2(600, 700), ImGuiCond_Appearing);
        if (EditorModal::begin("Tall", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
            for (int row = 0; row < 20; row++) ImGui::Text("Row %d", row);
            pos = ImGui::GetWindowPos();
            size = ImGui::GetWindowSize();
            ImGui::EndPopup();
        }
        responsive::keepWindowsOnScreen();
        ImGui::Render();
    }
    ASSERT_GT(size.y, 100.0f);
    EXPECT_LE(pos.y + size.y, 800.0f);
}

TEST(Responsive, ADraggedSplitComesBackWithTheLayout) {
    PanelContext ui;
    responsive::registerSplitSettings();
    float share = 0.35f;
    int tab = 0;
    ImVec2 bar;
    auto draw = [&] {
        responsive::Split split("##panes", &share, &tab, "A", "B", ImVec2(50, 50), ImVec2(50, 50));
        if (split.beginFirst()) ImGui::TextUnformatted("a");
        split.endFirst();
        bar = ImGui::GetItemRectMin();
        if (split.beginSecond()) ImGui::TextUnformatted("b");
        split.endSecond();
    };
    ui.findings(ImVec2(600, 400), draw);
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(bar.x + 2.0f, bar.y + 40.0f);
    ui.findings(ImVec2(600, 400), draw);
    io.AddMouseButtonEvent(0, true);
    ui.findings(ImVec2(600, 400), draw);
    io.AddMousePosEvent(bar.x + 102.0f, bar.y + 40.0f);
    ui.findings(ImVec2(600, 400), draw);
    io.AddMouseButtonEvent(0, false);
    ui.findings(ImVec2(600, 400), draw);
    const float dragged = share;
    ASSERT_GT(dragged, 0.45f);

    const std::string ini = ImGui::SaveIniSettingsToMemory();
    EXPECT_NE(ini.find("[JasperSplit][Panel/##panes]"), std::string::npos) << ini;
    // a new session: the window's own default, then the layout
    share = 0.35f;
    ImGui::ClearIniSettings();
    ImGui::LoadIniSettingsFromMemory(ini.c_str(), ini.size());
    ui.findings(ImVec2(600, 400), draw);
    EXPECT_NEAR(share, dragged, 0.001f);
}

TEST(Responsive, ALongTooltipWrapsOnTheScreen) {
    PanelContext ui;
    float width = 0.0f, height = 0.0f;
    const std::string text(800, 'a');
    std::string words;
    for (size_t i = 0; i < text.size(); i++) words += i % 6 == 5 ? ' ' : text[i];
    for (int i = 0; i < 3; i++) {
        ImGui::NewFrame();
        ImGui::SetTooltip("%s", words.c_str());
        if (ImGui::BeginTooltip()) {
            width = ImGui::GetWindowSize().x;
            height = ImGui::GetWindowSize().y;
            ImGui::EndTooltip();
        }
        ImGui::Render();
    }
    EXPECT_GT(height, ImGui::GetFontSize() * 3.0f);
    EXPECT_LT(width, ImGui::GetFontSize() * 40.0f);
}

TEST(Responsive, NothingIsCutInANarrowPanel) {
    PanelContext ui;
    float share = 0.4f;
    int tab = 0;
    char text[64] = "value";
    auto draw = [&] {
        responsive::Flow row;
        for (const char* label : {"Record", "Clear", "Worst GC Alloc", "Open Folder..."}) {
            row.nextButton(label);
            ImGui::Button(label);
        }
        static bool on = true;
        row.nextCheckbox("Group By Signature");
        ImGui::Checkbox("Group By Signature", &on);

        responsive::OverflowBar bar("##bar");
        for (const char* label : {"Clear", "Collapse", "Clear on Play", "Error Pause"}) {
            bar.add(ImGui::CalcTextSize(label).x + 2.0f * ImGui::GetStyle().FramePadding.x, 0, [label] { ImGui::SmallButton(label); }, [label] { ImGui::MenuItem(label); });
        }
        bar.draw();

        responsive::Form form;
        ImGui::PushID("form");
        form.row("Physical Light Exposure", "How bright the scene is");
        ImGui::InputText("##exposure", text, sizeof(text));
        ImGui::PopID();
        responsive::pathText("/home/someone/projects/a-game/Recordings/Scene_001/frame.png");
        responsive::dialogButtons({"Save and Close", "Don't Save", "Cancel"});

        responsive::Split split("##panes", &share, &tab, "Source", "Preview", ImVec2(responsive::em(10), responsive::em(6)), ImVec2(responsive::em(12), responsive::em(6)));
        if (split.beginFirst()) ImGui::TextWrapped("Drop an image here, or pick one.");
        split.endFirst();
        if (split.beginSecond()) responsive::emptyState(nullptr, "No preview yet", "Generate a texture to see it here, tiled, before you save it.", {"Generate", "Try a Demo"});
        split.endSecond();
    };
    for (const ImVec2 size : {ImVec2(180, 700), ImVec2(260, 600), ImVec2(260, 340), ImVec2(520, 400), ImVec2(1000, 600)}) {
        EXPECT_EQ(ui.findings(size, draw), "") << size.x << "x" << size.y;
    }
}

TEST(Responsive, APathKeepsItsFileName) {
    PanelContext ui;
    ui.findings(ImVec2(400, 300), [] {
        const std::string path = "/home/someone/projects/a-game/Recordings/Scene_001/frame.png";
        const float width = ImGui::CalcTextSize(path.c_str()).x * 0.5f;
        bool cut = false;
        const std::string shown = responsive::middle(path, width, &cut);
        EXPECT_TRUE(cut);
        EXPECT_LE(ImGui::CalcTextSize(shown.c_str()).x, width);
        EXPECT_EQ(shown.rfind("/", 0), 0u);
        EXPECT_NE(shown.find("frame.png"), std::string::npos);
        EXPECT_EQ(responsive::middle("short", 400.0f, &cut), "short");
        EXPECT_FALSE(cut);
    });
}

}
