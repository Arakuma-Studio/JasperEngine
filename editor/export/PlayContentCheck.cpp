// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "export/PlayContentCheck.h"

#include "Out.h"
#include "Project.h"
#include "asset/AssetIndex.h"
#include "command/CommandHistory.h"
#include "command/type/AssetStrippingSettingsCmd.h"
#include "io/StrippedAssets.h"
#include "script/LuaBinding.h"
#include "util/FileUtils.h"

#include "lua.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <unordered_map>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // FNV-1a, 64 bits: the plan key's parts
    struct PlayContentHash {
        uint64_t value = 1469598103934665603ULL;
        void add(const std::string& text) {
            for (unsigned char c : text) {
                value ^= c;
                value *= 1099511628211ULL;
            }
            value ^= 0xff;
            value *= 1099511628211ULL;
        }
        void add(uint64_t number) { add(std::to_string(number)); }
    };

    // the files the plan reads from disk rather than from the index: their size and time
    void playContentFileStamp(PlayContentHash& hash, const fs::path& file) {
        std::error_code ec;
        const uintmax_t size = fs::file_size(file, ec);
        hash.add(ec ? uint64_t(0) : (uint64_t)size);
        const fs::file_time_type time = fs::last_write_time(file, ec);
        hash.add(ec ? uint64_t(0) : (uint64_t)time.time_since_epoch().count());
    }

    // the Lua stack of the load when the main thread runs Lua now, else ""
    std::string playContentTraceback() {
        if (!LuaBinding::isLuaThread()) return std::string();
        lua_State* L = LuaBinding::getLuaState();
        lua_Debug ar;
        if (!L || !lua_getstack(L, 0, &ar) || !lua_checkstack(L, 2)) return std::string();
        luaL_traceback(L, L, nullptr, 0);
        size_t length = 0;
        const char* trace = lua_tolstring(L, -1, &length);
        std::string text(trace ? trace : "", trace ? length : 0);
        lua_pop(L, 1);
        return text;
    }

}

// The engine's view of the plan: asset-relative paths in, the reason a build leaves one out
class PlayContentCheck::Checker : public StrippedAssets::Checker {
public:
    Checker(PlayContentCheck* owner, std::shared_ptr<const AssetStrippingPlan> plan, std::shared_ptr<BuildContentFilter> filter,
            std::string assetsDir, fs::path projectPath)
        : owner(owner), plan(std::move(plan)), filter(std::move(filter)), assetsDir(std::move(assetsDir)), projectPath(std::move(projectPath)) {}

    std::string reason(const std::string& assetPath) const override {
        const std::string projectRelative = assetsDir.empty() ? assetPath : assetsDir + "/" + assetPath;
        // only files of the project: a pool id or a generated path is no asset a build copies
        std::error_code ec;
        if (!fs::is_regular_file(projectPath / FileUtils::pathFromUtf8(projectRelative), ec)) return std::string();
        std::string why = plan ? plan->leftOutReason(projectRelative) : std::string();
        std::string profileWhy;
        if (why.empty() && filter && !filter->empty() && filter->excludes(projectRelative, &profileWhy))
            why = "profile: " + filter->profileName() + " (" + profileWhy + ")";
        return why;
    }

    void leftOut(const std::string& assetPath, const std::string& reason) override {
        const std::string projectRelative = assetsDir.empty() ? assetPath : assetsDir + "/" + assetPath;
        owner->record(projectRelative, reason, playContentTraceback());
    }

private:
    PlayContentCheck* owner;
    std::shared_ptr<const AssetStrippingPlan> plan;
    std::shared_ptr<BuildContentFilter> filter;
    std::string assetsDir;
    fs::path projectPath;
};

PlayContentCheck& PlayContentCheck::get() {
    static PlayContentCheck check;
    return check;
}

bool PlayContentCheck::strips(Project& project) {
    const AssetStrippingSettings& settings = project.getAssetStripping();
    if (settings.mode == AssetStrippingMode::ReferencedOnly || !settings.exclude.empty()) return true;
    const std::shared_ptr<const BuildProfile> profile = buildprofiles::active(project.getProjectPath());
    return profile && (!profile->excludePaths.empty() || !profile->excludeLabels.empty());
}

std::string PlayContentCheck::keyOf(Project& project) {
    PlayContentHash hash;
    hash.add(project.getAssetIndex().getVersion());
    hash.add(project.getAssetDatabase().getVersion());
    const AssetStrippingSettings& settings = project.getAssetStripping();
    hash.add(assetStrippingModeName(settings.mode));
    for (const std::string& glob : settings.alwaysInclude) hash.add("+" + glob);
    for (const std::string& glob : settings.exclude) hash.add("-" + glob);
    for (const SceneProject& scene : project.getScenes()) {
        if (!scene.inBuild) continue;
        // a scene never saved is planned from memory, and no edges of it are kept: never cached
        if (scene.filepath.empty() && scene.scene) return std::string();
        hash.add(FileUtils::pathToGenericUtf8(scene.filepath));
    }
    hash.add(buildprofiles::activeName(project.getProjectPath()));
    hash.add(buildprofiles::revision());
    // the documents' unsaved edits
    std::unordered_map<Guid, std::vector<DepEdge>> edges;
    project.collectMemoryEdges(edges);
    std::vector<std::string> lines;
    for (const auto& [referrer, list] : edges) {
        for (const DepEdge& edge : list) lines.push_back(referrer.str() + edge.target.str() + edge.targetPath + edge.field);
    }
    std::sort(lines.begin(), lines.end());
    for (const std::string& line : lines) hash.add(line);
    // the sources whose literals count, and project.yaml
    const fs::path projectPath = project.getProjectPath();
    playContentFileStamp(hash, projectPath / "project.yaml");
    project.getAssetDatabase().forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        const bool source = info.type == AssetType::Script ||
                            (info.type == AssetType::Data && FileUtils::pathFromUtf8(info.path).extension() == ".json");
        if (!source) return;
        hash.add(info.path);
        playContentFileStamp(hash, projectPath / FileUtils::pathFromUtf8(info.path));
    });
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(hash.value));
    return text;
}

bool PlayContentCheck::begin(Project& project, const std::string& sceneName) {
    StrippedAssets::setCheck(nullptr);
    {
        std::lock_guard<std::mutex> lock(mutex);
        rows.clear();
        total = 0;
        checked = false;
        sessionScene = sceneName;
    }
    if (!strips(project)) return false;
    const std::string key = keyOf(project);
    if (!plan || key.empty() || key != planKey) {
        plan = std::make_shared<const AssetStrippingPlan>(AssetStrippingPlan::make(project));
        planKey = key;
        planCount++;
    }
    std::shared_ptr<BuildContentFilter> filter;
    if (const std::shared_ptr<const BuildProfile> profile = buildprofiles::active(project.getProjectPath())) {
        filter = std::make_shared<BuildContentFilter>(profile.get(), labelledAssetPaths(project));
        // a profile's own stripping settings are its builds', not this check's (Risks)
        for (const char* key : {"player.asset_stripping", "player.always_include", "player.exclude_from_build"}) {
            if (profile->overrides.count(key)) {
                Out::info("Check Build Content in Play: the active Build Profile '%s' overrides %s; Play checks with the project's own setting", profile->name.c_str(), key);
                break;
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        checked = true;
    }
    StrippedAssets::setCheck(std::make_shared<Checker>(this, plan, filter, project.getAssetRoots().assetsDir, project.getProjectPath()));
    return true;
}

void PlayContentCheck::end() {
    StrippedAssets::setCheck(nullptr);
}

bool PlayContentCheck::ran() const {
    std::lock_guard<std::mutex> lock(mutex);
    return checked;
}

std::vector<PlayContentLoad> PlayContentCheck::loads() const {
    std::lock_guard<std::mutex> lock(mutex);
    return rows;
}

size_t PlayContentCheck::count() const {
    std::lock_guard<std::mutex> lock(mutex);
    return total;
}

uint64_t PlayContentCheck::plansMade() const {
    return planCount;
}

void PlayContentCheck::record(const std::string& path, const std::string& reason, const std::string& traceback) {
    std::string scene;
    {
        std::lock_guard<std::mutex> lock(mutex);
        total++;
        scene = sessionScene;
        if (rows.size() < kMaxLoads) rows.push_back({path, reason, scene, traceback});
    }
    std::string message = std::string(PREFIX) + path + " is not in builds (" + reason + "): change " + settingFor(reason) + ". Scene \"" +
                          scene + "\"; ";
    message += traceback.empty() ? std::string("loaded by the engine.") : "loaded by Lua:\n" + traceback;
    Out::warning(message);
}

std::string PlayContentCheck::settingFor(const std::string& reason) {
    if (reason.rfind("excluded: ", 0) == 0)
        return "Exclude From Build (player.exclude_from_build: take " + reason.substr(10) + " off it)";
    if (reason.rfind("profile: ", 0) == 0)
        return "the active Build Profile's exclusions (edit_build_profile)";
    return "Always Include (player.always_include: add it)";
}

std::string PlayContentCheck::pathOfMessage(const std::string& message) {
    if (message.rfind(PREFIX, 0) != 0) return std::string();
    const size_t start = std::char_traits<char>::length(PREFIX);
    const size_t end = message.find(" is not in builds (", start);
    return end == std::string::npos ? std::string() : message.substr(start, end - start);
}

mcp::Json PlayContentCheck::rowsJson(size_t limit) const {
    std::lock_guard<std::mutex> lock(mutex);
    mcp::Json out = mcp::Json::array();
    for (size_t i = 0; i < rows.size() && i < limit; i++)
        out.push_back({{"path", rows[i].path}, {"reason", rows[i].reason}, {"scene", rows[i].scene}, {"traceback", rows[i].traceback}});
    return out;
}

std::string PlayContentCheck::next(Project& project) const {
    std::vector<std::string> include = project.getAssetStripping().alwaysInclude;
    std::vector<std::string> others;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const PlayContentLoad& row : rows) {
            if (row.reason == "unreferenced") {
                if (std::find(include.begin(), include.end(), row.path) == include.end()) include.push_back(row.path);
            } else if (std::find(others.begin(), others.end(), row.reason) == others.end()) {
                others.push_back(row.reason);
            }
        }
    }
    std::string text;
    if (include.size() != project.getAssetStripping().alwaysInclude.size()) {
        text = "Ship them: set_project_settings {\"values\": {\"player.always_include\": " + mcp::Json(include).dump() +
               "}} (or a folder glob such as \"assets/levels/**\"), then play again: the list is per session.";
    }
    for (const std::string& reason : others) text += (text.empty() ? "" : " ") + std::string("Left out by ") + reason + ": change " + settingFor(reason) + ".";
    return text;
}

bool PlayContentCheck::addToAlwaysInclude(Project& project, const std::string& projectRelative) {
    const AssetStrippingSettings& settings = project.getAssetStripping();
    const AssetStrippingSettings changed = withBuildGlob(settings, false, projectRelative, true);
    if (changed == settings) return false;
    return project.getProjectCommandHistory()->addCommandNoMerge(new AssetStrippingSettingsCmd(&project, changed, "Always Include in Build"));
}
