// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "window/ViewOverlays.h"

#include "Theme.h"
#include "util/Responsive.h"

#include <algorithm>
#include <cmath>

using namespace jasperengine;
using namespace jasperengine::editor;

ViewOverlays::ViewOverlays(const ImVec2& viewMin, const ImVec2& viewMax, float margin, float gap)
    : viewMin(viewMin), viewMax(viewMax), margin(margin), gap(gap) {}

void ViewOverlays::reserve(const ImVec2& min, const ImVec2& max) {
    boxes.push_back({min, max});
}

float ViewOverlays::maxWidth() const {
    return std::max(0.0f, viewMax.x - viewMin.x - margin * 2.0f);
}

float ViewOverlays::maxHeight() const {
    return std::max(0.0f, viewMax.y - viewMin.y - margin * 2.0f);
}

std::optional<ImVec2> ViewOverlays::placeAt(OverlayAnchor anchor, const ImVec2& size) const {
    const bool top = anchor == OverlayAnchor::TopLeft || anchor == OverlayAnchor::TopCentre || anchor == OverlayAnchor::TopRight;
    const bool left = anchor == OverlayAnchor::TopLeft || anchor == OverlayAnchor::BottomLeft;
    const bool centre = anchor == OverlayAnchor::TopCentre || anchor == OverlayAnchor::BottomCentre;
    const float lowest = viewMax.y - margin - size.y;
    const float highest = viewMin.y + margin;
    ImVec2 at(left ? viewMin.x + margin : centre ? std::floor((viewMin.x + viewMax.x - size.x) * 0.5f) : viewMax.x - margin - size.x, top ? highest : lowest);
    // past each box in the way, away from the edge: every step clears one for good
    for (size_t step = 0; step <= boxes.size(); step++) {
        if (at.y < highest - 0.5f || at.y > lowest + 0.5f) return std::nullopt;
        const Box* hit = nullptr;
        for (const Box& box : boxes) {
            if (at.x < box.max.x + gap && at.x + size.x + gap > box.min.x && at.y < box.max.y + gap && at.y + size.y + gap > box.min.y) {
                if (!hit || (top ? box.max.y > hit->max.y : box.min.y < hit->min.y)) hit = &box;
            }
        }
        if (!hit) return at;
        at.y = top ? hit->max.y + gap : hit->min.y - gap - size.y;
    }
    return std::nullopt;
}

std::optional<ImVec2> ViewOverlays::place(OverlayAnchor anchor, const ImVec2& size) {
    if (size.x > maxWidth() + 0.5f || size.y > maxHeight() + 0.5f) return std::nullopt;
    const bool top = anchor == OverlayAnchor::TopLeft || anchor == OverlayAnchor::TopCentre || anchor == OverlayAnchor::TopRight;
    // its own edge first, then the other one
    const OverlayAnchor sameEdge[] = {top ? OverlayAnchor::TopLeft : OverlayAnchor::BottomLeft, top ? OverlayAnchor::TopRight : OverlayAnchor::BottomRight};
    const OverlayAnchor otherEdge[] = {top ? OverlayAnchor::BottomLeft : OverlayAnchor::TopLeft, top ? OverlayAnchor::BottomRight : OverlayAnchor::TopRight};
    for (const OverlayAnchor candidate : {anchor, sameEdge[0], sameEdge[1], otherEdge[0], otherEdge[1]}) {
        if (const std::optional<ImVec2> at = placeAt(candidate, size)) {
            boxes.push_back({*at, ImVec2(at->x + size.x, at->y + size.y)});
            return at;
        }
    }
    return std::nullopt;
}

ViewOverlays editor::viewOverlays(const ImVec2& viewMin, const ImVec2& viewMax) {
    return ViewOverlays(viewMin, viewMax, Theme::dpi(8.0f), Theme::dpi(4.0f));
}

std::optional<OverlayRect> editor::drawOverlayText(ImDrawList* drawList, ViewOverlays& overlays, OverlayAnchor anchor, const std::string& text, ImU32 color,
                                                   ImU32 background) {
    const ImVec2 pad = Theme::dpi(ImVec2(8.0f, 4.0f));
    const float wrap = overlays.maxWidth() - pad.x * 2.0f;
    if (wrap < ImGui::GetFontSize() * 4.0f) return std::nullopt;
    const ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
    const std::optional<ImVec2> at = overlays.place(anchor, ImVec2(size.x + pad.x * 2.0f, size.y + pad.y * 2.0f));
    if (!at) return std::nullopt;
    const OverlayRect rect{*at, ImVec2(at->x + size.x + pad.x * 2.0f, at->y + size.y + pad.y * 2.0f)};
    drawList->AddRectFilled(rect.min, rect.max, background, Theme::dpi(4.0f));
    drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(at->x + pad.x, at->y + pad.y), color, text.c_str(), nullptr, wrap);
    return rect;
}

void editor::drawPlayFrame(ImDrawList* drawList, const ImVec2& viewMin, const ImVec2& viewMax, bool paused) {
    // the lit Play button's blue, brighter: a line has less to show it with
    const ImVec4 lit = Theme::Colors::ButtonActivated;
    const ImVec4 color = paused ? Theme::Colors::WarningText : ImVec4(std::min(1.0f, lit.x * 1.5f), std::min(1.0f, lit.y * 1.5f), std::min(1.0f, lit.z * 1.5f), 1.0f);
    const float thickness = Theme::dpi(2.0f);
    const float inset = thickness * 0.5f;
    drawList->AddRect(ImVec2(viewMin.x + inset, viewMin.y + inset), ImVec2(viewMax.x - inset, viewMax.y - inset), ImGui::ColorConvertFloat4ToU32(color), 0.0f, 0, thickness);
}

void editor::popupUnder(const ImVec2& at, float width) {
    const ImGuiViewport* screen = ImGui::GetWindowViewport();
    const float margin = responsive::em(0.5f);
    const ImVec2 min(screen->WorkPos.x + margin, screen->WorkPos.y + margin);
    const ImVec2 max(screen->WorkPos.x + screen->WorkSize.x - margin, screen->WorkPos.y + screen->WorkSize.y - margin);
    width = std::min(width, max.x - min.x);
    float height = max.y - min.y;
    // (a button low on the screen: ImGui places the popup beside the pointer, above it)
    if (at.x + at.y > 0.0f && max.y - at.y > height * 0.4f) {
        ImGui::SetNextWindowPos(responsive::keepInside(at, ImVec2(width, 0.0f), min, max), ImGuiCond_Appearing);
        height = max.y - at.y;
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, height));
}
