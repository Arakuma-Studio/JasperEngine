// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Which of a tool window's two panes (responsive::Split) was shown when only one fits, kept per user
// and project in .jasperengine/user/panes.yaml, so a window opens as it was closed. (Where the
// splitter was left is the Split's own: it is saved with the window layout.)

#include "imgui.h"

#include <map>
#include <string>

namespace jasperengine::editor {

    class Project;

}

namespace jasperengine::editor::panelayout {

    struct Panes {
        float share = 0.35f;   // of the first pane, this session's
        int tab = 0;           // 0 the first, 1 the second
    };

    // The file's text and back, the tab by window; what is missing or damaged is left out (the
    // window's default)
    std::string write(const std::map<std::string, int>& tabs);
    std::map<std::string, int> read(const std::string& text);

    // The panes of `window` ("sprite_normals") in this project, `defaults` the first time. Main
    // thread; the reference holds until the next call
    Panes& of(Project* project, const std::string& window, const Panes& defaults);
    // Around the Split (and a footer `footer` high under both panes): a window too short under its toolbar
    // for one pane at its least height gives it that height and scrolls, rather than crushing it. The
    // panes' minimums as the Split takes them; hand endRoom what beginRoom returned
    bool beginRoom(const ImVec2& leastFirst, const ImVec2& leastSecond, float footer = 0.0f);
    void endRoom(bool begun);

    // After the Split drew: stores the tab when it changed
    void store();

}
