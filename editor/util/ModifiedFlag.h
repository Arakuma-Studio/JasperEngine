// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>

namespace jasperengine::editor {

    // An isModified flag (a scene's, a prefab's): a bool that also counts how often it was set to
    // true. A scene's save tells a change made while its file was written (the flag set again,
    // already true) from none (#1426); the cook pass tells a prefab edited between two steps of a
    // scene's decode from one left alone (#1397)
    class ModifiedFlag {
    public:
        ModifiedFlag() = default;
        explicit ModifiedFlag(bool modified): value(modified), sets(modified ? 1 : 0) {}
        ModifiedFlag& operator=(bool modified) {
            value = modified;
            if (modified) sets++;
            return *this;
        }
        operator bool() const { return value; }
        uint64_t setCount() const { return sets; }

    private:
        bool value = false;
        uint64_t sets = 0;
    };

}
