// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "shadercost/ShaderCostList.h"
#include "window/dialog/ShaderCompareDialog.h"
#include "window/dialog/ShaderCostSetupDialog.h"
#include "window/dialog/ShaderForkDialog.h"

#include <string>
#include <vector>

namespace jasperengine::editor {

    class Project;

    // Window > Analysis > Shader Cost (docs/specs/S108-shader-cost.md R40): what the shaders of the open scene, of the
    // project or one shader cost on a phone GPU and how much of the frame each one is, the most first, with the way to
    // copy, open, compare and hand over the ones that matter. The list is ShaderCostList's; closed, the window measures nothing.
    class ShaderCostWindow {
    public:
        static constexpr const char* WINDOW_NAME = "Shader Cost";

        explicit ShaderCostWindow(Project* project);
        void show();
        void setOpen(bool open);
        bool isOpen() const { return windowOpen; }
        // the graphics view goes away
        void releaseGpu();

    private:
        void drawBar();
        void drawSummary();
        void drawTable();
        void drawRowMenu(const shadercost::ShaderCostItem& item);
        void sortItems(std::vector<const shadercost::ShaderCostItem*>& items) const;
        void selectUser(const shadercost::ShaderCostItem& item);
        void openFiles(const shadercost::ShaderCostItem& item);
        void fork(const shadercost::ShaderCostItem& item);
        void compare(const shadercost::ShaderCostItem& item);
        uint32_t sceneOf(const shadercost::ShaderCostItem& item) const;

        Project* project;
        bool windowOpen = false;
        bool focusRequested = false;
        shadercost::ShaderCostList list;
        shadercost::ShaderCostQuery query;
        char shaderName[256] = {};
        int sortColumn;
        bool sortAscending = false;
        ShaderCostSetupDialog setup;
        ShaderForkDialog forkDialog;
        ShaderCompareDialog compareDialog;
    };

}
