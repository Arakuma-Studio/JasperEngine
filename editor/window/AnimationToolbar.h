// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// The toolbar of the Animation window's two modes: groups of tools that wrap onto further rows while
// the panel is tall enough for them; in a short panel (a strip under the Scene view) it keeps one row,
// and the least needed groups go into the "»" menu.

#include "util/Responsive.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <functional>
#include <utility>
#include <vector>

namespace jasperengine::editor {

    class AnimationToolbar {
    public:
        // width: the group's, its inner spacing included. priority: the higher, the longer it stays.
        // menu: the same tools as menu items
        void add(float width, int priority, std::function<void()> draw, std::function<void()> menu) {
            groups.push_back({width, priority, std::move(draw), std::move(menu)});
        }

        // rowsBelow: the height what is under the toolbar needs to stay usable
        void draw(float rowsBelow) {
            const ImGuiStyle& style = ImGui::GetStyle();
            const ImVec2 room = ImGui::GetContentRegionAvail();
            const float separator = 1.0f + style.ItemSpacing.x;
            int rows = 1;
            float used = 0.0f;
            for (const Group& group : groups) {
                const float next = used > 0.0f ? used + style.ItemSpacing.x + separator + group.width : group.width;
                if (used > 0.0f && next > room.x) rows++;
                used = used > 0.0f && next > room.x ? group.width : next;
            }
            if (rows > 1 && (float)rows * ImGui::GetFrameHeightWithSpacing() + rowsBelow > room.y) {
                responsive::OverflowBar bar("##animation_tools");
                for (Group& group : groups) bar.add(group.width, group.priority, group.draw, group.menu);
                bar.draw();
                return;
            }
            const float right = ImGui::GetCursorScreenPos().x + room.x;
            bool first = true;
            for (Group& group : groups) {
                if (!first && ImGui::GetItemRectMax().x + 2.0f * style.ItemSpacing.x + 1.0f + group.width <= right) {
                    ImGui::SameLine();
                    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                    ImGui::SameLine();
                }
                first = false;
                group.draw();
            }
        }

    private:
        struct Group {
            float width;
            int priority;
            std::function<void()> draw;
            std::function<void()> menu;
        };
        std::vector<Group> groups;
    };

}
