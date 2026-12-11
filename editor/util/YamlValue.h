// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef YAMLVALUE_H
#define YAMLVALUE_H

#include "yaml-cpp/yaml.h"

namespace jasperengine::editor {

    // A YAML::Node member with value semantics, for structs that are copied and assigned whole
    // (import settings, presets, documents). A YAML::Node copy shares its node, and assigning onto a
    // Node that has one writes the SHARED node (yaml-cpp's AssignNode: set_ref, memory merge): a copy
    // handed to a job and assigned there rewrote the original's keys and, from two threads, corrupted
    // the heap. Here a copy owns a clone, and every assignment rebinds this value to a node of its own.
    // Read and edit it as the YAML::Node it is.
    class YamlValue : public YAML::Node {
    public:
        YamlValue() = default;
        YamlValue(const YAML::Node& node): YAML::Node(YAML::Clone(node)) {}
        YamlValue(const YamlValue& other): YAML::Node(YAML::Clone(other)) {}
        // (the moved-from value lets go of the node, so nothing it does later reaches this one)
        YamlValue(YamlValue&& other) noexcept: YAML::Node(static_cast<const YAML::Node&>(other)) { other.reset(); }
        ~YamlValue() = default;

        YamlValue& operator=(const YAML::Node& node) {
            reset(YAML::Clone(node));
            return *this;
        }
        YamlValue& operator=(const YamlValue& other) {
            if (this != &other) reset(YAML::Clone(other));
            return *this;
        }
        YamlValue& operator=(YamlValue&& other) noexcept {
            if (this != &other) {
                reset(other);
                other.reset();
            }
            return *this;
        }
    };

}

// yaml-cpp's templated Node constructor and assignment take a YamlValue as a T to convert (before
// the base-class overloads): it converts to a clone, so a node built from one shares nothing with it
namespace YAML {
    template <>
    struct convert<jasperengine::editor::YamlValue> {
        static Node encode(const jasperengine::editor::YamlValue& value) { return Clone(value); }
        static bool decode(const Node& node, jasperengine::editor::YamlValue& value) {
            value = node;
            return true;
        }
    };
}

#endif // YAMLVALUE_H
