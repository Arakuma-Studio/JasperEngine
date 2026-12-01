// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The Hierarchy's arrow keys over the rows it shows (window/HierarchyKeys.h)

#include "window/HierarchyKeys.h"

#include <gtest/gtest.h>

namespace HierarchyKeysTest_cpp {

using namespace jasperengine::editor;

namespace {

    // 0 Player (open)
    // 1   Body
    // 2   Weapon (closed, has children)
    // 3 Ground
    std::vector<HierarchyKeyRow> rows() {
        std::vector<HierarchyKeyRow> list(4);
        list[0].hasChildren = true;
        list[0].open = true;
        list[1].parent = 0;
        list[2].parent = 0;
        list[2].hasChildren = true;
        list[2].open = false;
        return list;
    }

}

TEST(HierarchyKeys, UpDownHomeAndEndMoveTheSelection) {
    const std::vector<HierarchyKeyRow> list = rows();
    EXPECT_EQ(hierarchyKeyStep(list, 1, HierarchyKey::Down).select, 2);
    EXPECT_EQ(hierarchyKeyStep(list, 1, HierarchyKey::Up).select, 0);
    EXPECT_EQ(hierarchyKeyStep(list, 0, HierarchyKey::Up).select, -1) << "the first row stays";
    EXPECT_EQ(hierarchyKeyStep(list, 3, HierarchyKey::Down).select, -1) << "the last row stays";
    EXPECT_EQ(hierarchyKeyStep(list, 2, HierarchyKey::Home).select, 0);
    EXPECT_EQ(hierarchyKeyStep(list, 1, HierarchyKey::End).select, 3);
    // nothing selected: Down and Home take the first row, Up and End the last
    EXPECT_EQ(hierarchyKeyStep(list, -1, HierarchyKey::Down).select, 0);
    EXPECT_EQ(hierarchyKeyStep(list, -1, HierarchyKey::Up).select, 3);
    EXPECT_EQ(hierarchyKeyStep({}, -1, HierarchyKey::Down).select, -1);
}

TEST(HierarchyKeys, LeftAndRightFoldAndWalkTheTree) {
    const std::vector<HierarchyKeyRow> list = rows();
    // an open row closes; a closed or leaf row selects its parent
    HierarchyKeyStep step = hierarchyKeyStep(list, 0, HierarchyKey::Left);
    EXPECT_EQ(step.toggle, 0);
    EXPECT_FALSE(step.open);
    EXPECT_EQ(step.select, -1);
    EXPECT_EQ(hierarchyKeyStep(list, 2, HierarchyKey::Left).select, 0);
    EXPECT_EQ(hierarchyKeyStep(list, 1, HierarchyKey::Left).select, 0);
    EXPECT_EQ(hierarchyKeyStep(list, 3, HierarchyKey::Left).select, -1) << "a root row has no parent";
    // a closed row opens; an open one selects its first child; a leaf does nothing
    step = hierarchyKeyStep(list, 2, HierarchyKey::Right);
    EXPECT_EQ(step.toggle, 2);
    EXPECT_TRUE(step.open);
    EXPECT_EQ(hierarchyKeyStep(list, 0, HierarchyKey::Right).select, 1);
    step = hierarchyKeyStep(list, 1, HierarchyKey::Right);
    EXPECT_EQ(step.select, -1);
    EXPECT_EQ(step.toggle, -1);
}

}  // namespace HierarchyKeysTest_cpp
