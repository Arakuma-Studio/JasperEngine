// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCompareChoices.h"

#include "Project.h"
#include "pool/ShaderPool.h"
#include "shadercost/ShaderCostTargets.h"

#include <chrono>
#include <ctime>
#include <filesystem>

namespace jasperengine::editor::shadercost {

namespace {

    // the clock of files has no calendar of its own before C++20's, which not every library has
    std::string measuredLabel(std::filesystem::file_time_type used) {
        const auto age = std::chrono::duration_cast<std::chrono::system_clock::duration>(used - std::filesystem::file_time_type::clock::now());
        const std::time_t time = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now() + age);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &time);
#else
        localtime_r(&time, &local);
#endif
        char text[40];
        return std::strftime(text, sizeof(text), "Measured %Y-%m-%d %H:%M:%S", &local) ? text : "Measured";
    }

}

std::vector<CompareChoice> compareChoices(Project* project, const std::string& shader, ShaderType type) {
    std::vector<CompareChoice> choices;
    ShaderVersion now;
    std::string error;
    const std::string current = ShaderVersions::current(project, shader, type, now, error) ? ShaderVersions::idOf(now) : std::string();
    for (const ShaderSnapshotInfo& snapshot : ShaderVersions::list(ShaderVersions::folderOf(project)))
        if (snapshot.shader == shader && snapshot.id != current) choices.push_back({snapshot.id, measuredLabel(snapshot.used)});
    choices.push_back({"engine", "The Shader It Was Copied From"});
    choices.push_back({"committed", "The Last Commit"});
    return choices;
}

std::optional<ShaderVersion> versionToKeep(Project* project, ShaderKey key) {
    if (sourceOf(key) != ShaderSource::Project) return std::nullopt;
    ShaderVersion version;
    std::string error;
    if (!ShaderVersions::current(project, shaderBase(key), ShaderPool::getShaderTypeFromKey(key), version, error)) return std::nullopt;
    return version;
}

}
