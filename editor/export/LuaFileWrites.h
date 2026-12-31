// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Where a Lua script writes a file by a plain path with Lua's own io (W-LUA-FILE-LOST): the web
// keeps only data://, and phones refuse the rest. Only a path written in the call is seen; a
// computed one is left to the runtime's warning (IOClassesLua.cpp).

#include <string>
#include <vector>

namespace jasperengine::editor {

    struct LuaFileWrite {
        int line = 0;
        std::string path;   // as the script names it

        bool operator==(const LuaFileWrite&) const = default;
    };

    std::vector<LuaFileWrite> findLuaFileWrites(const std::string& source);

}
