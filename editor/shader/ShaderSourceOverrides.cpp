// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shader/ShaderSourceOverrides.h"

#include "shader/ShaderManifest.h"

#include <mutex>
#include <utility>

namespace jasperengine::editor {

namespace {

    struct OverrideTable {
        std::mutex mutex;
        std::map<std::string, std::shared_ptr<const ShaderSourceOverride>> byBase;
    };

    OverrideTable& overrideTable() {
        // never destroyed: a build on a worker may outlive static destruction
        static OverrideTable* table = new OverrideTable();
        return *table;
    }

}

bool ShaderSourceOverride::read(const std::string& path, std::string& content) const {
    const auto file = files.find(path);
    if (file == files.end()) return false;
    content = file->second;
    return true;
}

void ShaderSourceOverrides::set(const std::string& base, std::shared_ptr<const ShaderSourceOverride> sources) {
    OverrideTable& table = overrideTable();
    std::lock_guard<std::mutex> lock(table.mutex);
    if (sources) table.byBase[base] = std::move(sources);
    else table.byBase.erase(base);
}

std::shared_ptr<const ShaderSourceOverride> ShaderSourceOverrides::find(const std::string& customShader) {
    OverrideTable& table = overrideTable();
    std::lock_guard<std::mutex> lock(table.mutex);
    if (table.byBase.empty()) return nullptr;
    const auto found = table.byBase.find(ShaderReference::getBase(customShader));
    return found == table.byBase.end() ? nullptr : found->second;
}

bool ShaderSourceOverrides::readFile(const std::string& path, std::string& content) {
    OverrideTable& table = overrideTable();
    std::lock_guard<std::mutex> lock(table.mutex);
    for (const auto& [base, sources] : table.byBase)
        if (sources->read(path, content)) return true;
    return false;
}

size_t ShaderSourceOverrides::count() {
    OverrideTable& table = overrideTable();
    std::lock_guard<std::mutex> lock(table.mutex);
    return table.byBase.size();
}

}
