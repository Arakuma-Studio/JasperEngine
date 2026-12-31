// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "command/Command.h"
#include "Project.h"

#include <optional>

namespace jasperengine::editor{

    // Project Settings > Input > Drag Threshold before and after the button of its notice
    // (ProjectNotices.cpp), in the project history; undoing it gives back "nobody chose", which the
    // setting's row cannot say. Executing or undoing it saves project.yaml
    class DragThresholdSettingsCmd: public Command{

    private:
        Project* project;
        std::optional<float> before;
        std::optional<float> after;

        bool apply(std::optional<float> millimetres);

    public:
        DragThresholdSettingsCmd(Project* project, std::optional<float> after);

        bool execute() override;
        void undo() override;

        std::vector<Touched> touchedPaths(bool undo) const override;
        bool affectsStructure() const override { return false; }

        std::string describe() const override { return "Change Drag Threshold"; }
        const char* typeName() const override { return "DragThresholdSettingsCmd"; }
    };

}
