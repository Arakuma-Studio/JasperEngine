// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Where an asset's name breaks for the second line of its tile: at the joints file names have
// (_ - . space, a capital after a small letter), so `T_StoneWall_Albedo` reads as words.

#include <cctype>
#include <string_view>

namespace jasperengine::editor {

    // The length of the first line: the last joint among the first `fitting` bytes (what fits the
    // width), or `fitting` when the joints leave less than a third of the line
    inline size_t tileNameBreak(std::string_view name, size_t fitting) {
        if (fitting >= name.size()) return name.size();
        for (size_t i = fitting; i > 0 && i * 3 >= fitting; i--) {
            const unsigned char before = static_cast<unsigned char>(name[i - 1]);
            const unsigned char after = static_cast<unsigned char>(name[i]);
            if (before == '_' || before == '-' || before == '.' || before == ' ') return i;
            if (std::islower(before) && std::isupper(after)) return i;
        }
        // never inside a UTF-8 character
        while (fitting > 0 && (static_cast<unsigned char>(name[fitting]) & 0xC0) == 0x80) fitting--;
        return fitting;
    }

}
