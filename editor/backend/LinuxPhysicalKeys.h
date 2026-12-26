// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "imgui.h"

#include <array>
#include <optional>
#include <string_view>

namespace jasperengine::editor {

    // XKB names keys by position, independently of the symbols a layout assigns them.
    struct LinuxKeyPosition {
        const char* name;
        ImGuiKey key;
    };

    inline constexpr LinuxKeyPosition LINUX_IMGUI_KEY_POSITIONS[] = {
        {"TLDE", ImGuiKey_GraveAccent}, {"BKSL", ImGuiKey_Backslash},
        {"LSGT", ImGuiKey_Oem102},
        {"AE01", ImGuiKey_1}, {"AE02", ImGuiKey_2}, {"AE03", ImGuiKey_3},
        {"AE04", ImGuiKey_4}, {"AE05", ImGuiKey_5}, {"AE06", ImGuiKey_6},
        {"AE07", ImGuiKey_7}, {"AE08", ImGuiKey_8}, {"AE09", ImGuiKey_9},
        {"AE10", ImGuiKey_0}, {"AE11", ImGuiKey_Minus}, {"AE12", ImGuiKey_Equal},
        {"AD01", ImGuiKey_Q}, {"AD02", ImGuiKey_W}, {"AD03", ImGuiKey_E},
        {"AD04", ImGuiKey_R}, {"AD05", ImGuiKey_T}, {"AD06", ImGuiKey_Y},
        {"AD07", ImGuiKey_U}, {"AD08", ImGuiKey_I}, {"AD09", ImGuiKey_O},
        {"AD10", ImGuiKey_P}, {"AD11", ImGuiKey_LeftBracket},
        {"AD12", ImGuiKey_RightBracket},
        {"AC01", ImGuiKey_A}, {"AC02", ImGuiKey_S}, {"AC03", ImGuiKey_D},
        {"AC04", ImGuiKey_F}, {"AC05", ImGuiKey_G}, {"AC06", ImGuiKey_H},
        {"AC07", ImGuiKey_J}, {"AC08", ImGuiKey_K}, {"AC09", ImGuiKey_L},
        {"AC10", ImGuiKey_Semicolon}, {"AC11", ImGuiKey_Apostrophe},
        {"AB01", ImGuiKey_Z}, {"AB02", ImGuiKey_X}, {"AB03", ImGuiKey_C},
        {"AB04", ImGuiKey_V}, {"AB05", ImGuiKey_B}, {"AB06", ImGuiKey_N},
        {"AB07", ImGuiKey_M}, {"AB08", ImGuiKey_Comma}, {"AB09", ImGuiKey_Period},
        {"AB10", ImGuiKey_Slash},
    };

    class LinuxPhysicalKeys {
    public:
        void setPosition(unsigned int code, std::string_view name) {
            if (code >= positions.size()) return;
            for (const LinuxKeyPosition& position : LINUX_IMGUI_KEY_POSITIONS) {
                if (name == position.name) {
                    positions[code] = position.key;
                    break;
                }
            }
        }

        ImGuiKey keyAt(unsigned int code) const {
            return code < positions.size() ? positions[code] : ImGuiKey_None;
        }

        void setDown(unsigned int code, bool pressed) {
            if (code < held.size()) held[code] = pressed;
        }

        void clear() { held.fill(false); }

        // nullopt only when XKB did not provide the requested position; the caller can fall
        // back to the usual ImGui key in that case. Releases are tracked by native keycode.
        std::optional<bool> down(ImGuiKey key) const {
            for (std::size_t code = 0; code < positions.size(); ++code) {
                if (positions[code] == key && key != ImGuiKey_None) return held[code];
            }
            return std::nullopt;
        }

    private:
        std::array<ImGuiKey, 256> positions{};
        std::array<bool, 256> held{};
    };

}
