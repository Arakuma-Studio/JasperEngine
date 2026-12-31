// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Window > General > Device Preview (docs/device-tiers.md): what the game does differently on another
// platform or Device Tier, before anybody plays it there. Its Platform and Tier menus are the Game
// view's own (one state), so what Play shows is what the list says; the rows are
// device/DeviceDifferences.h's, each with the setting that decides it. The Game view's toolbar opens it
// from the label that counts the differences.

#include "device/DeviceDifferences.h"

#include <cstdint>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class GameWindow;
    class Project;

    class DevicePreviewWindow {
    public:
        static constexpr const char* WINDOW_NAME = "Device Preview";

        DevicePreviewWindow(Project* project, GameWindow* gameWindow);

        void show();
        void open();
        bool isOpen() const { return windowOpen; }

        // the device the Game view simulates now
        static DeviceTarget targetOf(const GameWindow& gameWindow);
        // "Full quality" (nothing simulated), "As Android: 7 differences"
        static std::string summary(const DeviceTarget& target, size_t differences);

    private:
        Project* project;
        GameWindow* gameWindow;
        bool windowOpen = false;
        bool focusRequested = false;
        bool showAll = false;

        void drawToolbar(const DeviceTarget& target);
        void drawRows(const std::vector<DeviceDifference>& rows, const DeviceTarget& target);
    };

}
