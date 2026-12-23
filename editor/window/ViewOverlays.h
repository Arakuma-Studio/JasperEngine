// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Where what is drawn over a Scene or Game view goes: Stats, legends, a tool's status, notices. Each
// asks for a place along an edge and gets one that covers no other, inside the view; a view too
// small for a box says so, and the caller draws less. One per view and frame, in order of need.

#include "imgui.h"

#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor {

    enum class OverlayAnchor { TopLeft, TopCentre, TopRight, BottomLeft, BottomCentre, BottomRight };

    class ViewOverlays {
    public:
        ViewOverlays(const ImVec2& viewMin, const ImVec2& viewMax, float margin, float gap);

        // what is drawn elsewhere (the view gizmo, the rulers): boxes keep off it
        void reserve(const ImVec2& min, const ImVec2& max);
        // the top left corner of a box of `size`: as near its anchor as the boxes there let it, else
        // near another one; nullopt when the view has no room for it
        std::optional<ImVec2> place(OverlayAnchor anchor, const ImVec2& size);
        // the widest box the view takes
        float maxWidth() const;
        float maxHeight() const;
        const ImVec2& min() const { return viewMin; }
        const ImVec2& max() const { return viewMax; }

    private:
        struct Box {
            ImVec2 min;
            ImVec2 max;
        };
        std::optional<ImVec2> placeAt(OverlayAnchor anchor, const ImVec2& size) const;

        ImVec2 viewMin;
        ImVec2 viewMax;
        float margin;
        float gap;
        std::vector<Box> boxes;
    };

    // The overlays of the view the ImGui window draws now, with the editor's margins
    ViewOverlays viewOverlays(const ImVec2& viewMin, const ImVec2& viewMax);

    struct OverlayRect {
        ImVec2 min;
        ImVec2 max;
        bool contains(const ImVec2& point) const { return point.x >= min.x && point.y >= min.y && point.x < max.x && point.y < max.y; }
    };
    // A line or paragraph in a dark rounded box, wrapped to the view; nullopt when the view has no
    // room for it (nothing is drawn)
    std::optional<OverlayRect> drawOverlayText(ImDrawList* drawList, ViewOverlays& overlays, OverlayAnchor anchor, const std::string& text, ImU32 color,
                                               ImU32 background = IM_COL32(20, 20, 20, 210));

    // The frame round a view whose scene plays, another colour while it is paused
    void drawPlayFrame(ImDrawList* drawList, const ImVec2& viewMin, const ImVec2& viewMax, bool paused);

    // Before BeginPopup of a menu a toolbar button opens: `width` wide under `at` (the button's lower
    // left corner; 0, 0: where the pointer is), inside the screen and scrolling when longer than it
    void popupUnder(const ImVec2& at, float width);

}
