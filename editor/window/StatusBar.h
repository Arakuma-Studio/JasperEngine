// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "imgui.h"

#include <functional>
#include <string>
#include <vector>

namespace jasperengine::editor {

    // The one bar along the bottom of the editor window. On its left, a line of text: the newest
    // Console message, or a short message of the editor for a few seconds. On its right, what runs
    // now (jobs, "Cooking textures 12/40" with Cancel (S14 R23), "Preparing 3 assets" with a bar),
    // version control, the scene and its stats, and the file watcher (S05 R28): an icon while it
    // works as usual, "Polling 1 s" or "Auto Refresh off: N changes" when not, the details in its
    // tooltip; a click opens Edit > Preferences > Asset Pipeline. What has no room goes into a "»"
    // menu, the least needed first.
    class StatusBar {
    public:
        struct Item {
            int priority = 0;                   // higher stays longer
            // text, or a widget of its own (it may draw nothing, and may end with SameLine)
            std::string text;
            ImVec4 color = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
            std::function<void()> draw;
            float leastWidth = 0.0f;            // digits that change do not move the others
            std::string tooltip;
            std::function<void()> click;
        };
        struct Message {
            std::string icon;
            ImVec4 iconColor = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
            std::string text;
            std::function<void()> click;
            std::string tooltip;                // under the whole text
        };

        explicit StatusBar(std::function<void()> openAssetPipeline);
        // The bar: `items` in drawing order among its own (the background work before them, the file
        // watcher after them), and the message, which a transient one replaces for its time
        void show(std::vector<Item> items, Message message);

        // A short message on the bar's left for `seconds` ("Preparing picking for Rock..."),
        // replacing the one shown
        static void setTransientMessage(const std::string& text, double seconds);
        static std::string getTransientMessage();
        // S29: the version control segment (branch, ahead/behind, provider, last error)
        static void setVersionControlSegment(std::function<void()> draw);
        // The open project's background work ("Cooking scenes 3/41" with Cancel)
        static void setProjectWorkSegment(std::function<void()> draw);

    private:
        std::vector<Item> workItems() const;
        Item watcherItem() const;

        std::function<void()> openAssetPipeline;
        static std::string transientText;
        static double transientUntil;
        static std::function<void()> versionControlSegment;
        static std::function<void()> projectWorkSegment;
    };

}
