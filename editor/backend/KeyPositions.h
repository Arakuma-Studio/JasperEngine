// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Input.h"

#include "imgui.h"

#include <array>

namespace jasperengine::editor {

    // ImGui names a letter, digit or punctuation key by what the keyboard layout prints, which is what
    // editor commands and text need; a game's keys are positions (Input.h). The Linux and Windows
    // backends note where each ImGui key was pressed, and Play and the binding editors' Listen read it.
    // ImGui's macOS backend names keys by position already and notes nothing.
    class KeyPositions {
        static std::array<int, ImGuiKey_NamedKey_COUNT>& noted() {
            static std::array<int, ImGuiKey_NamedKey_COUNT> keys = [] {
                std::array<int, ImGuiKey_NamedKey_COUNT> none{};
                none.fill(D_KEY_UNKNOWN);
                return none;
            }();
            return keys;
        }

    public:
        // engineKey: the D_KEY_* of the position, D_KEY_UNKNOWN for a key that has none
        static void note(ImGuiKey key, int engineKey) {
            if (key >= ImGuiKey_NamedKey_BEGIN && key < ImGuiKey_NamedKey_END)
                noted()[static_cast<size_t>(key - ImGuiKey_NamedKey_BEGIN)] = engineKey;
        }

        // Where key was last pressed, D_KEY_UNKNOWN when nothing noted it
        static int engineKeyAt(ImGuiKey key) {
            return key >= ImGuiKey_NamedKey_BEGIN && key < ImGuiKey_NamedKey_END
                ? noted()[static_cast<size_t>(key - ImGuiKey_NamedKey_BEGIN)] : D_KEY_UNKNOWN;
        }
    };

}
