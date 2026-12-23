// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// ViewOverlays: whatever a Scene or Game view shows over its image, at any size, no box covers
// another or leaves the view.

#include "window/ViewOverlays.h"

#include <gtest/gtest.h>

#include <vector>

namespace ViewOverlaysTest_cpp {

using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    bool overlap(const OverlayRect& a, const OverlayRect& b) {
        return a.min.x < b.max.x && b.min.x < a.max.x && a.min.y < b.max.y && b.min.y < a.max.y;
    }

    OverlayRect rectAt(const ImVec2& at, const ImVec2& size) {
        return {at, ImVec2(at.x + size.x, at.y + size.y)};
    }

}

TEST(ViewOverlays, ABoxGoesToItsCorner) {
    ViewOverlays overlays(ImVec2(100, 50), ImVec2(500, 350), 8, 4);
    const ImVec2 topRight = overlays.place(OverlayAnchor::TopRight, ImVec2(60, 20)).value();
    EXPECT_FLOAT_EQ(topRight.x, 432);
    EXPECT_FLOAT_EQ(topRight.y, 58);
    const ImVec2 bottomCentre = overlays.place(OverlayAnchor::BottomCentre, ImVec2(100, 20)).value();
    EXPECT_FLOAT_EQ(bottomCentre.x, 250);
    EXPECT_FLOAT_EQ(bottomCentre.y, 322);
}

TEST(ViewOverlays, BoxesOfOneCornerStackAwayFromTheEdge) {
    ViewOverlays overlays(ImVec2(0, 0), ImVec2(400, 300), 8, 4);
    overlays.reserve(ImVec2(300, 0), ImVec2(400, 100));   // the view gizmo
    EXPECT_FLOAT_EQ(overlays.place(OverlayAnchor::TopRight, ImVec2(150, 80))->y, 104) << "under the gizmo";
    EXPECT_FLOAT_EQ(overlays.place(OverlayAnchor::BottomLeft, ImVec2(100, 40))->y, 252);
    EXPECT_FLOAT_EQ(overlays.place(OverlayAnchor::BottomLeft, ImVec2(100, 40))->y, 208);
}

TEST(ViewOverlays, NothingCoversAnythingAtAnySize) {
    struct Want {
        OverlayAnchor anchor;
        ImVec2 size;
    };
    const std::vector<Want> wants = {{OverlayAnchor::TopLeft, ImVec2(250, 90)},     {OverlayAnchor::TopRight, ImVec2(230, 125)},
                                     {OverlayAnchor::BottomLeft, ImVec2(240, 45)},  {OverlayAnchor::BottomRight, ImVec2(200, 25)},
                                     {OverlayAnchor::TopCentre, ImVec2(180, 20)},   {OverlayAnchor::BottomCentre, ImVec2(160, 20)},
                                     {OverlayAnchor::BottomLeft, ImVec2(120, 20)}};
    for (float width = 100; width <= 1000; width += 45) {
        for (float height = 60; height <= 600; height += 45) {
            ViewOverlays overlays(ImVec2(10, 10), ImVec2(10 + width, 10 + height), 8, 4);
            std::vector<OverlayRect> drawn = {{ImVec2(width - 90, 10), ImVec2(width + 10, 110)}};
            overlays.reserve(drawn[0].min, drawn[0].max);
            for (const Want& want : wants) {
                const std::optional<ImVec2> at = overlays.place(want.anchor, want.size);
                if (!at) continue;
                const OverlayRect rect = rectAt(*at, want.size);
                EXPECT_GE(rect.min.x, 10) << width << "x" << height;
                EXPECT_GE(rect.min.y, 10) << width << "x" << height;
                EXPECT_LE(rect.max.x, 10 + width) << width << "x" << height;
                EXPECT_LE(rect.max.y, 10 + height) << width << "x" << height;
                for (const OverlayRect& other : drawn) EXPECT_FALSE(overlap(rect, other)) << width << "x" << height;
                drawn.push_back(rect);
            }
            if (width >= 900 && height >= 500) {
                EXPECT_EQ(drawn.size(), wants.size() + 1) << "a large view shows them all";
            }
        }
    }
}

TEST(ViewOverlays, ABoxLargerThanTheViewIsRefused) {
    ViewOverlays overlays(ImVec2(0, 0), ImVec2(120, 80), 8, 4);
    EXPECT_FALSE(overlays.place(OverlayAnchor::TopLeft, ImVec2(200, 20)));
    EXPECT_FALSE(overlays.place(OverlayAnchor::TopLeft, ImVec2(50, 100)));
    EXPECT_TRUE(overlays.place(OverlayAnchor::TopLeft, ImVec2(50, 20)));
}

}  // namespace ViewOverlaysTest_cpp
