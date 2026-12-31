// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "command/Command.h"

namespace jasperengine::editor{

    class Project;

    // Project Settings > Input > Mouse Delta. Undo also takes back that the project chose: a file
    // without the field is an older project's, which its notice tells about (ProjectNotices.cpp).
    // project.yaml is written either way.
    class MouseDeltaCmd: public Command{
    private:
        Project* project;
        bool oldRaw;
        bool oldDeclared;
        bool newRaw;

    public:
        MouseDeltaCmd(Project* project, bool raw);

        bool execute() override;
        void undo() override;
        bool affectsStructure() const override { return false; }

        std::string describe() const override { return "Change Mouse Delta"; }
        const char* typeName() const override { return "MouseDeltaCmd"; }
    };

}
