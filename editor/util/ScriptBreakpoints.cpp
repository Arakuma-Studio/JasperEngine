// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "util/ScriptBreakpoints.h"

#include "Project.h"
#include "script/LuaBreakpoints.h"
#include "util/FileUtils.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

namespace {

    bool readBreakpointFile(const fs::path& path, std::string& text) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        std::ostringstream out;
        out << in.rdbuf();
        text = out.str();
        return true;
    }

    // the lines with code of a project file; false with why when it cannot be read or compiled
    bool breakpointCodeLines(const ScriptBreakpoints::Roots& roots, const std::string& file, std::set<int>& lines, std::string& error) {
        std::string text;
        if (roots.project.empty() || !readBreakpointFile(roots.project / editor::FileUtils::pathFromUtf8(file), text)) {
            error = "cannot read " + file + ": give a .lua file of the project (project-relative, as get_script_status lists them)";
            return false;
        }
        if (!LuaBreakpoints::codeLines(text, "@" + file, lines, error)) {
            error = file + " does not compile (" + error + "): fix it before setting a breakpoint";
            return false;
        }
        return true;
    }

}

ScriptBreakpoints::Roots ScriptBreakpoints::rootsOf(const Project* project) {
    Roots roots;
    if (project) {
        roots.project = project->getProjectPath();
        roots.lua = project->getLuaPath();
    }
    return roots;
}

bool ScriptBreakpoint::operator==(const ScriptBreakpoint& other) const {
    return id == other.id && file == other.file && line == other.line && condition == other.condition &&
           logMessage == other.logMessage && hitCount == other.hitCount && enabled == other.enabled;
}

const ScriptBreakpoint* ScriptBreakpoints::find(const std::string& file, int line) const {
    for (const ScriptBreakpoint& breakpoint : breakpoints) {
        if (breakpoint.file == file && breakpoint.line == line) return &breakpoint;
    }
    return nullptr;
}

std::string ScriptBreakpoints::normalizeFile(const Roots& roots, const std::string& file) {
    if (roots.project.empty() || file.empty()) return "";
    fs::path path = editor::FileUtils::pathFromUtf8(file);
    if (path.is_absolute()) {
        std::error_code ec;
        const fs::path relative = fs::relative(path, roots.project, ec);
        if (ec || relative.empty() || *relative.begin() == "..") return "";
        path = relative;
    }
    std::string out = path.lexically_normal().generic_string();
    if (out.rfind("./", 0) == 0) out.erase(0, 2);
    if (out.rfind("../", 0) == 0) return "";
    return out;
}

std::vector<std::string> ScriptBreakpoints::chunkNames(const Roots& roots, const std::string& file) {
    std::vector<std::string> names{"@" + file};
    if (roots.project.empty() || roots.lua.empty()) return names;
    std::error_code ec;
    const fs::path absolute = roots.project / editor::FileUtils::pathFromUtf8(file);
    const fs::path underLua = fs::relative(absolute, roots.lua, ec);
    if (!ec && !underLua.empty() && *underLua.begin() != "..") {
        const std::string name = "@" + underLua.lexically_normal().generic_string();
        if (std::find(names.begin(), names.end(), name) == names.end()) names.insert(names.begin(), name);
    }
    return names;
}

bool ScriptBreakpoints::set(const Roots& roots, const ScriptBreakpoint& wanted, std::string& error, ScriptBreakpoint* stored) {
    ScriptBreakpoint breakpoint = wanted;
    breakpoint.file = normalizeFile(roots, wanted.file);
    if (breakpoint.file.empty()) {
        error = "file: '" + wanted.file + "' is not in the project; give a project-relative path such as scripts/Player.lua";
        return false;
    }
    if (fs::path(breakpoint.file).extension() != ".lua") {
        error = "file: " + breakpoint.file + " is not a Lua script (.lua); breakpoints are for Lua scripts";
        return false;
    }
    std::set<int> lines;
    if (!breakpointCodeLines(roots, breakpoint.file, lines, error)) return false;
    if (breakpoint.line < 1 || !lines.count(breakpoint.line)) {
        const int nearest = LuaBreakpoints::nearestCodeLine(lines, std::max(1, breakpoint.line));
        error = "line " + std::to_string(breakpoint.line) + " of " + breakpoint.file + " has no code" +
                (nearest > 0 ? "; the nearest line with code is " + std::to_string(nearest) : "; the file has no code");
        return false;
    }
    if (breakpoint.hitCount < 0) {
        error = "hit_count must be 0 (every hit) or more";
        return false;
    }
    if (!breakpoint.condition.empty()) {
        std::set<int> ignored;
        std::string syntax;
        if (!LuaBreakpoints::codeLines("return (" + breakpoint.condition + ")", "=condition", ignored, syntax)) {
            error = "condition: not a Lua expression (" + syntax + ")";
            return false;
        }
    }
    for (ScriptBreakpoint& existing : breakpoints) {
        if (existing.file == breakpoint.file && existing.line == breakpoint.line) {
            breakpoint.id = existing.id;
            existing = breakpoint;
            if (stored) *stored = existing;
            apply(roots);
            return true;
        }
    }
    breakpoint.id = nextId++;
    breakpoints.push_back(breakpoint);
    if (stored) *stored = breakpoint;
    apply(roots);
    return true;
}

bool ScriptBreakpoints::remove(const std::string& file, int line) {
    const size_t before = breakpoints.size();
    breakpoints.erase(std::remove_if(breakpoints.begin(), breakpoints.end(),
                                     [&](const ScriptBreakpoint& b) { return b.file == file && b.line == line; }),
                      breakpoints.end());
    return breakpoints.size() != before;
}

size_t ScriptBreakpoints::removeFile(const std::string& file) {
    const size_t before = breakpoints.size();
    breakpoints.erase(std::remove_if(breakpoints.begin(), breakpoints.end(), [&](const ScriptBreakpoint& b) { return b.file == file; }),
                      breakpoints.end());
    return before - breakpoints.size();
}

void ScriptBreakpoints::clear() {
    breakpoints.clear();
}

bool ScriptBreakpoints::toggle(const Roots& roots, const std::string& file, int line, std::string& error) {
    const std::string normalized = normalizeFile(roots, file);
    if (remove(normalized, line)) {
        apply(roots);
        return true;
    }
    ScriptBreakpoint breakpoint;
    breakpoint.file = file;
    breakpoint.line = line;
    return set(roots, breakpoint, error);
}

bool ScriptBreakpoints::verified(const Roots& roots, const ScriptBreakpoint& breakpoint) const {
    std::set<int> lines;
    std::string error;
    return breakpointCodeLines(roots, breakpoint.file, lines, error) && lines.count(breakpoint.line) > 0;
}

void ScriptBreakpoints::apply(const Roots& roots) const {
    std::vector<LuaBreakpoint> engine;
    engine.reserve(breakpoints.size());
    for (const ScriptBreakpoint& breakpoint : breakpoints) {
        LuaBreakpoint item;
        item.id = breakpoint.id;
        item.file = breakpoint.file;
        item.sources = chunkNames(roots, breakpoint.file);
        item.line = breakpoint.line;
        item.condition = breakpoint.condition;
        item.logMessage = breakpoint.logMessage;
        item.hitCount = breakpoint.hitCount;
        item.enabled = breakpoint.enabled;
        engine.push_back(std::move(item));
    }
    LuaBreakpoints::set(engine);
}

void ScriptBreakpoints::load(const Roots& roots, const std::vector<ScriptBreakpoint>& list) {
    breakpoints.clear();
    nextId = 1;
    for (ScriptBreakpoint breakpoint : list) {
        if (breakpoint.file.empty() || breakpoint.line < 1) continue;
        breakpoint.id = nextId++;
        breakpoints.push_back(std::move(breakpoint));
    }
    apply(roots);
}

YAML::Node ScriptBreakpoints::encode(const std::vector<ScriptBreakpoint>& list) {
    YAML::Node node(YAML::NodeType::Sequence);
    for (const ScriptBreakpoint& breakpoint : list) {
        YAML::Node entry;
        entry["file"] = breakpoint.file;
        entry["line"] = breakpoint.line;
        if (!breakpoint.condition.empty()) entry["condition"] = breakpoint.condition;
        if (!breakpoint.logMessage.empty()) entry["logMessage"] = breakpoint.logMessage;
        if (breakpoint.hitCount > 0) entry["hitCount"] = breakpoint.hitCount;
        if (!breakpoint.enabled) entry["enabled"] = false;
        node.push_back(entry);
    }
    return node;
}

std::vector<ScriptBreakpoint> ScriptBreakpoints::decode(const YAML::Node& node) {
    std::vector<ScriptBreakpoint> list;
    if (!node.IsSequence()) return list;
    for (const YAML::Node& entry : node) {
        if (!entry.IsMap() || !entry["file"] || !entry["line"]) continue;
        ScriptBreakpoint breakpoint;
        breakpoint.file = entry["file"].as<std::string>();
        breakpoint.line = entry["line"].as<int>();
        if (entry["condition"]) breakpoint.condition = entry["condition"].as<std::string>();
        if (entry["logMessage"]) breakpoint.logMessage = entry["logMessage"].as<std::string>();
        if (entry["hitCount"]) breakpoint.hitCount = std::max(0, entry["hitCount"].as<int>());
        if (entry["enabled"]) breakpoint.enabled = entry["enabled"].as<bool>();
        list.push_back(std::move(breakpoint));
    }
    return list;
}
