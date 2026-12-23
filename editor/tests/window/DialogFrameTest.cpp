// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

// dialogui::footer's keys: one press answers one dialog, and an Escape that closed a list of the dialog
// or was typed in a field does not cancel it. A real ImGui context without a display or GPU.

#include <gtest/gtest.h>

#include "window/dialog/DialogFrame.h"

#include "imgui.h"

#include <functional>

namespace DialogFrameTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    struct DialogContext {
        ImGuiContext* previous = ImGui::GetCurrentContext();
        ImGuiContext* context = ImGui::CreateContext();

        DialogContext() {
            ImGui::SetCurrentContext(context);
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = ImVec2(1200, 800);
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;   // as the editor
            unsigned char* pixels;
            int width, height;
            io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        }

        ~DialogContext() {
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        void frames(int count, const std::function<void()>& draw) {
            for (int i = 0; i < count; i++) {
                ImGui::NewFrame();
                draw();
                EditorModal::endFrame();
                ImGui::Render();
            }
        }

        void press(ImGuiKey key, const std::function<void()>& draw) {
            ImGui::GetIO().AddKeyEvent(key, true);
            frames(1, draw);
            ImGui::GetIO().AddKeyEvent(key, false);
            frames(3, draw);
        }
    };

}

TEST(DialogFrame, OneEnterAnswersOneDialog) {
    DialogContext ui;
    bool openFirst = true, openSecond = false;
    int first = -1, second = -1;
    // Overwrite, then the certificate password it leads to: drawn later in the same frame
    auto draw = [&] {
        if (openFirst) ImGui::OpenPopup("Overwrite");
        openFirst = false;
        if (EditorModal::begin("Overwrite", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const int pressed = dialogui::footer({{"Overwrite", "yes"}, {"Cancel", "cancel"}});
            if (pressed >= 0) {
                first = pressed;
                openSecond = pressed == 0;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        if (openSecond) ImGui::OpenPopup("Password");
        openSecond = false;
        if (EditorModal::begin("Password", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const int pressed = dialogui::footer({{"Build", "build"}, {"Cancel", "cancel"}});
            if (pressed >= 0) second = pressed;
            ImGui::EndPopup();
        }
    };
    ui.frames(4, draw);
    ui.press(ImGuiKey_Enter, draw);
    EXPECT_EQ(first, 0);
    EXPECT_EQ(second, -1);
    ui.press(ImGuiKey_Enter, draw);
    EXPECT_EQ(second, 0);
}

TEST(DialogFrame, AnEscapeThatClosesAListKeepsTheDialog) {
    DialogContext ui;
    bool open = true, openList = false, listShown = false;
    int pressed = -1;
    auto draw = [&] {
        if (open) ImGui::OpenPopup("Create Terrain");
        open = false;
        if (EditorModal::begin("Create Terrain", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (openList) ImGui::OpenPopup("##presets");
            openList = false;
            listShown = ImGui::BeginPopup("##presets");
            if (listShown) {
                ImGui::Selectable("Hills");
                ImGui::EndPopup();
            }
            const int now = dialogui::footer({{"Create", "ok"}, {"Cancel", "cancel"}});
            if (now >= 0) pressed = now;
            ImGui::EndPopup();
        }
    };
    ui.frames(4, draw);
    openList = true;
    ui.frames(3, draw);
    ASSERT_TRUE(listShown);
    ui.press(ImGuiKey_Escape, draw);
    EXPECT_FALSE(listShown);
    EXPECT_EQ(pressed, -1);
    ui.press(ImGuiKey_Escape, draw);
    EXPECT_EQ(pressed, 1);
}

}
