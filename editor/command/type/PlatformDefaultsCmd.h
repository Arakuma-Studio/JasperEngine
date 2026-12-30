// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "command/Command.h"
#include "project/PlatformDefaultValues.h"

namespace jasperengine::editor{

    class Project;

    // Project Settings > Quality > Platform Defaults, and a notice's Equalize: the choice and every
    // value that follows it, one step. Undo brings back what each setting was, except one changed since
    // (those rows of the window have no undo of their own). project.yaml is written either way
    class PlatformDefaultsCmd: public Command{
    private:
        Project* project;
        PlatformDefaultValues oldValues;
        PlatformDefaultValues newValues;

        void replace(const PlatformDefaultValues& from, const PlatformDefaultValues& to);

    public:
        PlatformDefaultsCmd(Project* project, PlatformDefaultsMode mode);

        bool execute() override;
        void undo() override;
        bool affectsStructure() const override { return false; }

        std::string describe() const override { return "Change Platform Defaults"; }
        const char* typeName() const override { return "PlatformDefaultsCmd"; }
    };

}
