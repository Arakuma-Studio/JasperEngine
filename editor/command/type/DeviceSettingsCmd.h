// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "command/Command.h"
#include "device/DeviceSettings.h"
#include "device/PlatformDefaults.h"

#include <memory>

namespace jasperengine::editor{

    class Project;
    struct PlatformDefaultValues;

    // Project Settings > Quality > Device Tiers (and the LOD biases, Thermal Response and the
    // upload budget, spec S56): the editor's QualityResolver takes the settings at once, undo
    // restores them; project.yaml is written either way
    class DeviceSettingsCmd: public Command{
    private:
        Project* project;
        DeviceSettings oldSettings;
        DeviceSettings newSettings;

    public:
        DeviceSettingsCmd(Project* project, const DeviceSettings& newSettings);

        bool execute() override;
        void undo() override;
        bool affectsStructure() const override { return false; }

        std::string describe() const override { return "Change Device Tier Settings"; }
        const char* typeName() const override { return "DeviceSettingsCmd"; }
    };

    // Project Settings > Quality > Platform Defaults, and a notice's Equalize: the choice and every
    // value that follows it, one step. Undo brings back what each setting was, except one changed since
    // (those rows of the window have no undo of their own). project.yaml is written either way
    class PlatformDefaultsCmd: public Command{
    private:
        Project* project;
        std::unique_ptr<PlatformDefaultValues> oldValues;
        std::unique_ptr<PlatformDefaultValues> newValues;

        void replace(const PlatformDefaultValues& from, const PlatformDefaultValues& to);

    public:
        PlatformDefaultsCmd(Project* project, PlatformDefaultsMode mode);
        ~PlatformDefaultsCmd() override;

        bool execute() override;
        void undo() override;
        bool affectsStructure() const override { return false; }

        std::string describe() const override { return "Change Platform Defaults"; }
        const char* typeName() const override { return "PlatformDefaultsCmd"; }
    };

}
