// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT
//
// The Decal Projector in Lua (docs/specs/decal-projector.md): the DecalProjector handle.

#include "LuaBinding.h"

#include "lua.hpp"

#include "LuaBridge.h"
#include "LuaBridgeAddon.h"

#include "object/DecalProjector.h"

using namespace jasperengine;

void LuaBinding::registerDecalProjectorClasses(lua_State *L){
#ifndef DISABLE_LUA_BINDINGS
    luabridge::getGlobalNamespace(L)
        .deriveClass<DecalProjector, EntityHandle>("DecalProjector")
        .addConstructor <void (*) (Scene*, Entity)> ()
        .addProperty("enabled", &DecalProjector::isEnabled, &DecalProjector::setEnabled)
        .addProperty("size", &DecalProjector::getSize, &DecalProjector::setSize)
        .addProperty("maxAngle", &DecalProjector::getMaxAngle, &DecalProjector::setMaxAngle)
        .addProperty("surfaceOffset", &DecalProjector::getSurfaceOffset, &DecalProjector::setSurfaceOffset)
        .addProperty("depthBias", &DecalProjector::getDepthBias, &DecalProjector::setDepthBias)
        .addProperty("triangles", &DecalProjector::getTriangles)
        .addFunction("setTexture", &DecalProjector::setTexture)
        .addFunction("rebuild", &DecalProjector::rebuild)
        .endClass();
#endif //DISABLE_LUA_BINDINGS
}
