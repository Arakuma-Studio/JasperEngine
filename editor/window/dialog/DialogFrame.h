// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// A dialog that sizes itself: its body as wide as asked and as tall as its content, scrolling where the
// screen is shorter, and its buttons always in view under it, at the right end with the affirmative one
// first (Unity's order). The buttons are EditorModal's, each with the choice respond_dialog takes.
//
//   if (!EditorModal::begin(title, &open, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) return;
//   dialogui::beginBody(26.0f);
//   ... the fields ...
//   dialogui::endBody();
//   switch (dialogui::footer({{"Create", "ok"}, {"Cancel", "cancel"}}, problem)) { ... }

#include "Theme.h"
#include "util/Responsive.h"
#include "util/TextFit.h"
#include "window/EditorModal.h"

#include "imgui.h"

#include <algorithm>
#include <initializer_list>
#include <string>

namespace jasperengine::editor::dialogui {

    // The body, `widthEms` wide (the screen's width when that is less); text wraps at its edge
    inline void beginBody(float widthEms) {
        // the body's height is known a few frames after the dialog appears: it stays centred while it grows
        int* settling = ImGui::GetStateStorage()->GetIntRef(ImGui::GetID("##dialogSettling"), 0);
        if (ImGui::IsWindowAppearing()) *settling = 6;
        else if (*settling > 0) {
            --*settling;
            const ImVec2 centre = ImGui::GetMainViewport()->GetWorkCenter();
            const ImVec2 size = ImGui::GetWindowSize();
            ImGui::SetWindowPos(ImVec2(centre.x - size.x * 0.5f, centre.y - size.y * 0.5f));
        }
        const ImVec2 screen = ImGui::GetMainViewport()->WorkSize;
        const ImGuiStyle& style = ImGui::GetStyle();
        const float em = ImGui::GetFontSize();
        const float width = std::min(widthEms * em, screen.x - em - style.WindowPadding.x * 2.0f);
        // what the title, the padding and the buttons leave of the screen
        const float most = screen.y - em * 1.5f - ImGui::GetFrameHeight() - style.WindowPadding.y * 2.0f - responsive::dialogFooterHeight();
        ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, std::max(em * 3.0f, most)));
        ImGui::BeginChild("##dialogBody", ImVec2(width, 0.0f), ImGuiChildFlags_AutoResizeY);
        ImGui::PushTextWrapPos(0.0f);
    }

    inline void endBody() {
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
    }

    struct Button {
        const char* label;
        const char* choice;   // respond_dialog's word
        bool danger = false;  // it loses something: drawn in the error colour
    };

    // The buttons under a rule; the index of the pressed one, or -1. Enter presses the first, which is
    // greyed out while `problem` says why (its tooltip); Escape presses the one whose choice is "cancel".
    // `enter`: a text field of the dialog was confirmed; `primary`: the button Enter presses instead of the
    // first (the safe one, where the first loses something)
    inline int footer(std::initializer_list<Button> buttons, const std::string& problem = {}, bool enter = false, int primary = 0) {
        ImGui::Separator();
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        float width = ImGui::GetFontSize() * 7.0f;
        for (const Button& button : buttons) width = std::max(width, textfit::buttonWidth(button.label));
        const float room = ImGui::GetContentRegionAvail().x;
        const float total = width * static_cast<float>(buttons.size()) + spacing * static_cast<float>(buttons.size() - 1);
        // narrower than three buttons: each takes its share, its label cut before it leaves the dialog
        const bool shared = total > room;
        if (shared) width = (room - spacing * static_cast<float>(buttons.size() - 1)) / static_cast<float>(buttons.size());
        else ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - total);

        // the keys are the dialog's while no list or dialog of its own is open and no field is typed in;
        // Enter also not while the keyboard has a control to press. Not in the frame the dialog appears: the
        // key that answered the one before it is still down. Nor in the frame after a list closed: ImGui
        // took that Escape for the list before the dialog was drawn
        const bool listOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        bool* listWasOpen = ImGui::GetStateStorage()->GetBoolRef(ImGui::GetID("##dialogListOpen"), false);
        const bool keys = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !listOpen && !*listWasOpen && !ImGui::IsWindowAppearing() &&
                          !ImGui::GetIO().WantTextInput;
        *listWasOpen = listOpen;
        const bool confirmed = enter || (keys && !ImGui::GetIO().NavVisible && ImGui::IsKeyPressed(ImGuiKey_Enter, false));
        int pressed = -1;
        int i = 0;
        for (const Button& button : buttons) {
            if (i) ImGui::SameLine();
            const bool refused = i == 0 && !problem.empty();
            ImGui::BeginDisabled(refused);
            const std::string shown = textfit::line(button.label, width - ImGui::GetStyle().FramePadding.x * 2.0f) + "###" + button.label;
            if (button.danger) ImGui::PushStyleColor(ImGuiCol_Button, Theme::Colors::ErrorText);
            if (EditorModal::button(shared ? shown.c_str() : button.label, button.choice, ImVec2(width, 0.0f))) pressed = i;
            if (button.danger) ImGui::PopStyleColor();
            ImGui::EndDisabled();
            if (refused && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", problem.c_str());
            if (i == primary && !refused && confirmed) pressed = i;
            if (keys && std::string(button.choice) == "cancel" && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) pressed = i;
            i++;
        }
        return pressed;
    }

}
