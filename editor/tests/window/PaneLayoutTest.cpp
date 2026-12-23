// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// PaneLayout: which pane a tool window showed survives the file, and a damaged or partial file only
// loses the entries it damaged.

#include <gtest/gtest.h>

#include "window/PaneLayout.h"

namespace PaneLayoutTest_cpp {

using namespace jasperengine::editor;

TEST(PaneLayout, WhatIsWrittenIsReadBack) {
    const std::map<std::string, int> tabs = {{"sprite_normals", 1}, {"tile_palette", 0}};
    EXPECT_EQ(panelayout::read(panelayout::write(tabs)), tabs);
    EXPECT_TRUE(panelayout::read(panelayout::write({})).empty());
}

TEST(PaneLayout, ADamagedEntryFallsBackToTheDefault) {
    const std::map<std::string, int> expected = {{"good", 1}};
    EXPECT_EQ(panelayout::read("good:\n  tab: 1\nfar:\n  tab: 9\nword:\n  tab: left\nlist: [1, 2]\nnone:\n  other: 1\n"), expected);
    EXPECT_TRUE(panelayout::read("").empty());
    EXPECT_TRUE(panelayout::read("a: [").empty());
    EXPECT_TRUE(panelayout::read("just text").empty());
}

}
