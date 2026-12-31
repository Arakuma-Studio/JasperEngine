// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// "Set Up Mali Offline Compiler" (docs/specs/S108-shader-cost.md R56): downloading Arm's package, installing it, the
// editor finding it by itself while the dialog is open, and a real measurement that proves it works. The steps are
// maliocSetup's, the same ones the command line and an agent get.

#include "shadercost/ShaderCostService.h"
#include "util/Scheduler.h"

#include <functional>
#include <memory>
#include <string>

namespace jasperengine::editor {

    class Project;

    class ShaderCostSetupDialog {
    public:
        // `path` is the Preferences path to look with. `pathChosen` gets the one Browse picks (Preferences keeps it with
        // its other values until OK); without it the dialog saves it.
        void open(Project* project, const std::string& path, std::function<void(const std::string&)> pathChosen = {});
        void show();
        bool isOpen() const { return m_isOpen; }

    private:
        void close();
        void choosePath(const std::string& path);
        void look();
        shadercost::ToolSearch search() const;
        void update(const shadercost::ShaderCostStatus& status);
        void drawSteps(const shadercost::ShaderCostStatus& status);
        void drawInstall(const shadercost::SetupInfo& setup, const shadercost::SetupStep& step);
        void drawFind(const shadercost::ShaderCostStatus& status);
        void drawCheck(const shadercost::ShaderCostStatus& status);

        bool m_isOpen = false;
        Project* m_project = nullptr;
        std::string m_path;
        std::function<void(const std::string&)> m_pathChosen;
        TimerHandle m_nextLook;
        std::string m_checked;      // the install the check is of
        std::shared_ptr<shadercost::ShaderCostJob> m_check;
        std::shared_ptr<shadercost::MaliocInstallJob> m_install;
        std::string m_installError;
    };

}
