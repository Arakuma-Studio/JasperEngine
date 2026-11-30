// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Contract
// - Purpose: the Hierarchy's keyboard navigation (Unity's): Up and Down select the row above or
//   below, Home and End the first and last, Left collapses an open row or selects its parent, Right
//   opens a closed row or selects its first child. The rows are the GameObject rows the panel shows,
//   in order (inside collapsed rows none), as the last frame drew them.
// - Pure: HierarchyWindow records the rows and applies the step (selection, open state).

#pragma once

#include <vector>

namespace jasperengine::editor {

    struct HierarchyKeyRow {
        int parent = -1;          // the row of its parent GameObject, -1 at a scene's root
        bool hasChildren = false;
        bool open = false;
    };

    enum class HierarchyKey { Up, Down, Home, End, Left, Right };

    struct HierarchyKeyStep {
        int select = -1;          // the row to select alone, -1: the selection stays
        int toggle = -1;          // the row to open or close, -1: none
        bool open = false;        // what the toggled row becomes
    };

    // `current`: the selected row (-1: none of the rows is selected)
    HierarchyKeyStep hierarchyKeyStep(const std::vector<HierarchyKeyRow>& rows, int current, HierarchyKey key);

}
