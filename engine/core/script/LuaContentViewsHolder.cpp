// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

// The installed LuaContentViews (LuaContentViews.h) until the Lua loader that reads through it
// defines these beside itself (engine/core/script/LuaBinding.cpp): that change and this file do
// not go together, and merging them drops this one.

#include "LuaContentViews.h"

namespace jasperengine {

    namespace {
        LuaContentViews* installedLuaContentViews = nullptr;
    }

    void setLuaContentViews(LuaContentViews* views) {
        installedLuaContentViews = views;
    }

    LuaContentViews* luaContentViews() {
        return installedLuaContentViews;
    }

}
