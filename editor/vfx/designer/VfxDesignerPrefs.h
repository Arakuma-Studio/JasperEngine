// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Contract (docs/specs/VFX-visual-effects.md R78): the Visual Effect Designer's per-user view
// state (.jasperengine/user/visual-effect-designer.yaml), which the window loads and saves; its
// parts read and write string lists in it by key (the Library's favourites and recents). Never
// part of undo. Main thread.

#pragma once

#include <string>
#include <vector>

namespace jasperengine::editor::vfxedit {

    // the list stored under `key` (empty when none)
    std::vector<std::string> vfxDesignerPrefList(const std::string& key);
    // replaces the list under `key`; the window writes the file when it saves its view state
    void setVfxDesignerPrefList(const std::string& key, const std::vector<std::string>& values);

}
