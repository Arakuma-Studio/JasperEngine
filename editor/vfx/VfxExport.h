// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// Contract (docs/specs/VFX-visual-effects.md R105, AC53)
// - Purpose: what an exported game ships of a `.vfx`: its canonical text without the `preview` and
//   `library` members, which only the editor's previews and library read, and the files of its bake
//   beside it (`<name>.vfxbake.png`, `<name>.vfxbake.json`, R44), which the runtime checks for
//   staleness itself (BakedSheet::recipe).
// - Thread-safety: any thread (pure text and file names).

#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace jasperengine::editor::vfxedit {

    // The text an export ships for `text`: the canonical document without `preview` and `library`.
    // False (and `out` untouched) when it does not read or comes from a newer version of the format:
    // the export then ships the file as it is.
    bool strippedForExport(std::string_view text, std::string& out);

    // the bake files of the effect at `vfxPath` (siblings named after its stem), as names relative to
    // its folder: "<stem>.vfxbake.png", "<stem>.vfxbake.json"
    std::vector<std::string> bakeFileNames(const std::filesystem::path& vfxPath);

}
