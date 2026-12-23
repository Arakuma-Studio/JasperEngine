// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Where the docked windows go: the arrangement a screen of a given shape gets (Window > Layouts'
// built-in layouts), and how the panels around the Scene view follow a window that changed size (a
// layout from a bigger monitor, a half-screen editor). The decisions are pure functions; build() and
// refit() work on ImGui's dock nodes, tested on a context without a display (DockArrangementTest.cpp).

#include "imgui.h"

#include <map>
#include <string>
#include <vector>

struct ImGuiDockNode;

namespace jasperengine::editor::dockarrange {

    enum class Arrangement {
        Landscape,    // Unity's Default: Hierarchy, Scene, Inspector; Project and Console below
        Ultrawide,    // the same with capped side panels, Project and Console side by side
        Compact,      // two columns: Scene over Project, Hierarchy over Inspector
        Portrait,     // Scene across the top, Hierarchy beside Inspector, Project below
        Narrow,       // Scene over one strip of tabs
        Small,        // Scene beside one strip of tabs
        Tall,         // Unity's Tall: Scene, then Hierarchy over Project, then Inspector
        Wide,         // Unity's Wide: Scene over Hierarchy and Project, Inspector full height
        TwoByThree    // Unity's 2 by 3: Scene over Game, then Hierarchy, Project and Inspector
    };

    // The Default layout's arrangement for a work area of `ems` (its size over the font size)
    Arrangement forScreen(const ImVec2& ems);

    // The built-in layouts besides Default, as Window > Layouts names them
    const std::vector<std::string>& builtinNames();
    // The arrangement of a built-in layout ("Default" follows the screen); false for another name
    bool fromName(const std::string& name, const ImVec2& ems, Arrangement& out);

    struct Nodes {
        ImGuiID scene = 0;        // the central node
        ImGuiID game = 0;
        ImGuiID hierarchy = 0;
        ImGuiID inspector = 0;
        ImGuiID project = 0;
        ImGuiID console = 0;
        // the tool windows (Lighting, Terrain...): a column beside the Inspector, as tall as it, that
        // takes room only while one of them is open, so they cover neither. 0: no room for it, they float
        ImGuiID tools = 0;
    };
    // Rebuilds the dock space for `arrangement` in `work` pixels at the current font size. Panels that
    // share a node have the same id.
    Nodes build(ImGuiID dockspace, const ImVec2& work, Arrangement arrangement);

    // The smallest a docked panel gets, by the splitters and by refit
    ImVec2 leastPanel();

    // A size that was cut to fit, and the size the user gave it, which comes back with the room
    struct CappedSize {
        float capped;
        float uncapped;
    };
    using CappedSizes = std::map<ImGuiID, CappedSize>;

    // The sizes of the panels on one axis in `room`: as wanted when they fit; else each keeps its least
    // and they share the rest by what they wanted above it (below the leasts: by the leasts)
    std::vector<float> fitSides(const std::vector<float>& wanted, const std::vector<float>& least, float room);

    // What the Scene view keeps of `total` on an axis: `least`, held to 40% of it; and on a screen
    // smaller than the one the sizes were made for (`made`, 0: unknown) its share there, up to 40%
    float sceneRoom(float total, float least, float sidesWanted, float made);

    // Sizes of the panels around the central node, by node id: what refit() last set
    using SideSizes = std::map<ImGuiID, float>;
    SideSizes sideSizes(ImGuiDockNode* root);

    // Which of them show a window now (known once the dock space was laid out: empty before)
    std::vector<ImGuiID> visibleSides(ImGuiDockNode* root);

    // Fits the panels around the central node to `work` pixels (before the dock space is submitted).
    // `made`: the work area their sizes belong to; on it they are left as they are, unless `crowded` (a
    // panel that was closed opened)
    void refit(ImGuiDockNode* root, const ImVec2& work, const ImVec2& made, CappedSizes& capped, bool crowded = false);

    // Gives a layout made without it the tools' column: a node split off the Scene view's, or 0 when that
    // one is too small to share
    ImGuiID splitTools(ImGuiID scene);

}
