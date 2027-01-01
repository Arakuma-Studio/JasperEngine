// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "ecs/Entity.h"
#include "yaml-cpp/yaml.h"

#include <string>
#include <vector>

namespace jasperengine::editor {
    class MultiPropertyCmd;
    class Project;
    struct SceneProject;
    namespace reflect {
        struct ComponentDesc;
    }
}

namespace jasperengine::editor::mcp {

    // A component's encoding with the lists and custom values a set_properties call gave in it, before
    // it is decoded: the decode keeps its defaults for what it cannot read and says nothing to the caller
    struct GivenValues {
        Project* project = nullptr;
        SceneProject* scene = nullptr;
        Entity entity = NULL_ENTITY;
        const reflect::ComponentDesc* component = nullptr;
        YAML::Node before;                // the encoding as it was
        YAML::Node value;                 // with the given values in it
        std::vector<std::string> paths;   // where they are ("blendMaps", "blendMaps[2]" for an inserted one)
    };

    // The textures of the given values in the forms a single texture field takes (a path, {"path": ...}), in the
    // scene file's own; `multi` gets what such a texture needs besides (its camera renders to it). False for the
    // first given value the decode would lose: its path in `where`, and in `error` the form to give it in. A
    // value as the component has it, or as its decode gives it back, always passes: what get_entity returns can
    // be set again
    bool takeGivenValues(GivenValues& given, MultiPropertyCmd& multi, std::string& where, std::string& error);

}
