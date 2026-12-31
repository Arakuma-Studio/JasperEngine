// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderVersions.h"

#include "Project.h"
#include "io/AtomicFile.h"
#include "json.hpp"
#include "pool/ShaderPool.h"
#include "project/ProjectShaders.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderSourceOverrides.h"
#include "shader/ShaderVariantCompiler.h"
#include "util/FileUtils.h"
#include "util/ProjectFileWrites.h"
#include "util/ProjectUtils.h"
#include "util/SHA1.h"
#include "vcs/VcsService.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace fs = std::filesystem;
using nlohmann::json;

namespace jasperengine::editor::shadercost {

namespace {

    constexpr double kOriginShare = 0.5;

    bool isUiEffectShader(const std::string& shader) {
        return shader.find('|') == std::string::npos && shader.size() > 5 && shader.compare(shader.size() - 5, 5, ".frag") == 0;
    }

    fs::path shaderFilePath(const fs::path& projectRoot, const fs::path& assetsRoot, const std::string& shader, const std::string& path) {
        return isUiEffectShader(shader) ? ProjectShaders::findShaderFile(assetsRoot, projectRoot, path)
                                        : ProjectShaders::findShaderFile(projectRoot, assetsRoot, path);
    }

    bool readVersionFile(const fs::path& path, std::string& content) {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        std::ostringstream text;
        text << file.rdbuf();
        content = text.str();
        return true;
    }

    // The lines that say something: a comment or a brace is in every shader
    std::unordered_map<std::string, int> codeLines(const std::string& source, size_t& count) {
        std::unordered_map<std::string, int> lines;
        std::istringstream in(source);
        for (std::string line; std::getline(in, line);) {
            const size_t first = line.find_first_not_of(" \t\r");
            if (first == std::string::npos) continue;
            line = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
            if (line.size() < 4 || (line.rfind("//", 0) == 0 && line.rfind("// @", 0) != 0)) continue;
            lines[line]++;
            count++;
        }
        return lines;
    }

    double sharedLines(const std::string& a, const std::string& b) {
        size_t countA = 0, countB = 0, shared = 0;
        const std::unordered_map<std::string, int> linesA = codeLines(a, countA), linesB = codeLines(b, countB);
        for (const auto& [line, times] : linesA)
            if (const auto other = linesB.find(line); other != linesB.end()) shared += static_cast<size_t>(std::min(times, other->second));
        return countA + countB == 0 ? 1.0 : 2.0 * static_cast<double>(shared) / static_cast<double>(countA + countB);
    }

    std::string withoutExtension(const std::string& path) {
        const size_t dot = path.find_last_of('.');
        return dot == std::string::npos || path.find('/', dot) != std::string::npos ? path : path.substr(0, dot);
    }

    bool validSnapshotId(const std::string& id) {
        return id.size() == 13 && id[0] == 's' && std::all_of(id.begin() + 1, id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
    }

}

bool ShaderVersions::read(const std::string& shader, ShaderType type, const Reader& read, ShaderVersion& out, std::string& error) {
    out = ShaderVersion();
    out.shader = ShaderReference::getBase(shader);
    out.type = type;
    const auto collect = [&](const std::string& path, std::string& content) {
        if (!read(path, content)) return false;
        out.files[path] = content;
        return true;
    };
    const CustomShaderSources sources = ShaderVariantCompiler::resolveCustomShaderSources(out.shader, collect, type);
    if (!sources.valid) {
        error = sources.error.empty() ? out.shader + " has no sources" : sources.error;
        return false;
    }
    out.fragFile = sources.fragFile;
    if (out.files.count(sources.vertFile)) out.vertFile = sources.vertFile;
    // its shadows follow it: a restored shader has the depth program it was measured with
    if (type == ShaderType::MESH) ShaderVariantCompiler::resolveCustomShaderSources(out.shader, collect, ShaderType::DEPTH);
    return true;
}

bool ShaderVersions::current(Project* project, const std::string& shader, ShaderType type, ShaderVersion& out, std::string& error) {
    const fs::path projectRoot = project->getProjectPath(), assetsRoot = project->getAssetsPath();
    return read(shader, type, [&](const std::string& path, std::string& content) {
        const fs::path file = shaderFilePath(projectRoot, assetsRoot, shader, path);
        return !file.empty() && readVersionFile(file, content);
    }, out, error);
}

bool ShaderVersions::engine(const ShaderVersion& version, ShaderVersion& out, std::string& origin, std::string& error) {
    struct Candidate {
        std::string name, vert, frag;
    };
    std::vector<Candidate> candidates;
    const std::string builtIn = ProjectUtils::builtInShaderFile(version.type);
    if (!builtIn.empty()) candidates.push_back({builtIn + ".frag", (version.type == ShaderType::POSTPROCESS ? std::string("fullscreen") : builtIn) + ".vert", builtIn + ".frag"});
    for (const std::string& name : ShaderManifests::getLibraryShaderNames()) {
        const std::string reference = "library:" + name;
        const std::shared_ptr<const ShaderManifest> manifest = ShaderManifests::get(reference);
        Candidate candidate{reference, "", ""};
        if (manifest && manifest->type == version.type && ShaderVariantCompiler::getLibraryShaderPaths(reference, version.type, candidate.vert, candidate.frag))
            candidates.push_back(std::move(candidate));
    }

    const auto& library = ShaderVariantCompiler::getLibrarySources();
    const auto text = [&library](const std::string& path) { const auto it = library.find(path); return it == library.end() ? std::string() : it->second; };
    const auto file = [&version](const std::string& path) { const auto it = version.files.find(path); return it == version.files.end() ? std::string() : it->second; };
    const std::string fragment = file(version.fragFile);
    const Candidate* best = nullptr;
    double share = 0.0;
    for (const Candidate& candidate : candidates) {
        const double found = sharedLines(fragment, text(candidate.frag));
        if (found > share) {
            share = found;
            best = &candidate;
        }
    }
    if (!best || share < kOriginShare) {
        error = "no engine shader is close enough to " + version.shader + " to be what it was copied from: compare to a snapshot, or to committed";
        return false;
    }
    origin = best->name;
    out = ShaderVersion();
    out.shader = version.shader;
    out.type = version.type;
    out.vertFile = version.vertFile;
    out.fragFile = version.fragFile;
    if (!out.vertFile.empty()) out.files[out.vertFile] = text(best->vert);
    out.files[out.fragFile] = text(best->frag);
    return true;
}

void ShaderVersions::committed(Project* project, const std::string& shader, ShaderType type, Done done) {
    vcs::VcsService& service = project->getVcs();
    if (!service.active()) {
        done(false, {}, "the project is not under version control" + (service.stateMessage().empty() ? std::string() : " (" + service.stateMessage() + ")") +
                            ": compare to a snapshot, or to engine");
        return;
    }
    const fs::path projectRoot = project->getProjectPath(), assetsRoot = project->getAssetsPath();
    const std::vector<fs::path> roots = isUiEffectShader(shader) ? std::vector<fs::path>{assetsRoot, projectRoot} : std::vector<fs::path>{projectRoot, assetsRoot};
    const vcs::RepoPath projectKey = service.projectKey();
    const vcs::SnapshotPtr changes = service.snapshot();
    const std::string revision = service.baselineRevision();
    auto version = std::make_shared<ShaderVersion>();
    service.run("Reading " + shader + "'s committed sources...", [=](vcs::IVcsProvider& provider, const jobs::CancelToken&) {
        std::string error;
        const bool ok = read(shader, type, [&](const std::string& path, std::string& content) {
            for (const fs::path& root : roots) {
                const fs::path absolute = (root / FileUtils::pathFromUtf8(path)).lexically_normal();
                std::error_code ec;
                const fs::path relative = fs::relative(absolute, projectRoot, ec);
                if (ec || relative.empty() || *relative.begin() == "..") continue;
                const vcs::RepoPath key = projectKey.empty() ? vcs::RepoPath(relative.generic_string()) : projectKey + "/" + relative.generic_string();
                // most include paths are the engine's: only a file the project has, or had, is worth asking for
                if (!fs::exists(absolute, ec) && !(changes && changes->find(key))) continue;
                if (provider.baseContent(key, revision, content).ok) return true;
            }
            return false;
        }, *version, error);
        return ok ? vcs::VcsResult::success() : vcs::VcsResult::failure(error);
    }, [version, done, shader](const vcs::VcsResult& result) {
        done(result.ok, *version, result.ok ? std::string() : shader + " has no committed version (" + result.message + "): compare to a snapshot, or to engine");
    });
}

fs::path ShaderVersions::fileOf(const Project* project, const std::string& shader, const std::string& path) {
    const fs::path file = shaderFilePath(project->getProjectPath(), project->getAssetsPath(), shader, path);
    return (file.empty() ? project->getProjectPath() / FileUtils::pathFromUtf8(path) : file).lexically_normal();
}

std::string ShaderVersions::aliasOf(const std::string& shader, const std::string& suffix) {
    if (isUiEffectShader(shader)) return shader.substr(0, shader.size() - 5) + "~" + suffix + ".frag";
    return withoutExtension(ShaderReference::getBase(shader)) + "~" + suffix;
}

std::shared_ptr<ShaderSourceOverride> ShaderVersions::as(const ShaderVersion& version, const std::string& alias) {
    auto sources = std::make_shared<ShaderSourceOverride>();
    sources->files = version.files;
    if (alias == version.shader) return sources;
    std::string vert, frag, depthVert, depthFrag, aliasDepthVert, aliasDepthFrag;
    if (isUiEffectShader(alias)) frag = alias;
    else ShaderVariantCompiler::getCustomShaderPaths(alias, vert, frag);
    const auto rename = [&](const std::string& from, const std::string& to) {
        const auto file = version.files.find(from);
        if (from.empty() || file == version.files.end()) return;
        sources->files.erase(from);
        sources->files[to] = file->second;
    };
    rename(version.vertFile, vert);
    rename(version.fragFile, frag);
    // a program of its own for the depth passes is found by the shader's name
    rename(withoutExtension(version.vertFile) + "_depth.vert", withoutExtension(vert) + "_depth.vert");
    rename(withoutExtension(version.fragFile) + "_depth.frag", withoutExtension(frag) + "_depth.frag");
    return sources;
}

fs::path ShaderVersions::folderOf(const Project* project) {
    return project->getProjectInternalPath() / "shadercost" / "snapshots";
}

std::string ShaderVersions::idOf(const ShaderVersion& version) {
    std::string text = version.shader + "\n" + ShaderPool::getShaderTypeName(version.type);
    for (const auto& [path, content] : version.files) text += "\n" + path + "\n" + std::to_string(content.size()) + "\n" + content;
    return "s" + SHA1::hash(text).substr(0, 12);
}

std::string ShaderVersions::save(const fs::path& folder, const ShaderVersion& version, std::string& error) {
    const std::string id = idOf(version);
    const fs::path path = folder / (id + ".json");
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) {
        fs::last_write_time(path, fs::file_time_type::clock::now(), ec);
        return id;
    }
    const json value = {{"format", "jasperengine.shader_snapshot"}, {"version", 1}, {"shader", version.shader}, {"type", ShaderPool::getShaderTypeName(version.type, true)},
                        {"vert", version.vertFile}, {"frag", version.fragFile}, {"files", version.files}};
    const io::WriteResult written = io::writeFileAtomic(path, value.dump(1, '\t', false, json::error_handler_t::replace), {});
    if (!written.ok()) {
        error = written.message;
        return "";
    }
    const std::vector<ShaderSnapshotInfo> all = list(folder, false);
    for (size_t i = kSnapshotLimit; i < all.size(); i++) fs::remove(folder / (all[i].id + ".json"), ec);
    return id;
}

bool ShaderVersions::load(const fs::path& folder, const std::string& id, ShaderVersion& out, std::string& error) {
    std::string text;
    if (!validSnapshotId(id) || !readVersionFile(folder / (id + ".json"), text)) {
        error = "there is no snapshot \"" + id + "\" (the last " + std::to_string(kSnapshotLimit) + " are kept): use one an analysis returned, engine or committed";
        return false;
    }
    const json value = json::parse(text, nullptr, false);
    out = ShaderVersion();
    bool ok = value.is_object() && value.value("format", std::string()) == "jasperengine.shader_snapshot" && value.contains("files") && value["files"].is_object();
    if (ok) {
        try {
            out.shader = value.at("shader").get<std::string>();
            ok = ShaderPool::parseShaderTypeToken(value.at("type").get<std::string>(), out.type);
            out.vertFile = value.at("vert").get<std::string>();
            out.fragFile = value.at("frag").get<std::string>();
            out.files = value.at("files").get<std::map<std::string, std::string>>();
        } catch (const json::exception&) {
            ok = false;
        }
    }
    if (!ok) error = "snapshot " + id + " is damaged";
    return ok;
}

std::vector<ShaderSnapshotInfo> ShaderVersions::list(const fs::path& folder, bool names) {
    std::vector<ShaderSnapshotInfo> found;
    std::error_code ec;
    fs::directory_iterator it(folder, ec);
    for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string id = it->path().stem().string();
        if (it->path().extension() != ".json" || !validSnapshotId(id)) continue;
        std::error_code entryError;
        const fs::file_time_type used = it->last_write_time(entryError);
        if (entryError) continue;
        ShaderVersion version;
        std::string error;
        if (names && !load(folder, id, version, error)) continue;
        found.push_back({id, version.shader, used});
    }
    std::sort(found.begin(), found.end(), [](const ShaderSnapshotInfo& a, const ShaderSnapshotInfo& b) { return a.used != b.used ? a.used > b.used : a.id < b.id; });
    return found;
}

bool ShaderVersions::restore(Project* project, const ShaderVersion& version, std::string& error, bool* changed) {
    if (changed) *changed = false;
    const fs::path projectRoot = project->getProjectPath();
    std::vector<WriteFilesCmd::Item> items;
    for (const auto& [path, content] : version.files) {
        if (!ShaderVariantCompiler::isSafeRelativePath(path)) {
            error = "the snapshot names a file outside the project: " + path;
            return false;
        }
        const fs::path file = fileOf(project, version.shader, path);
        std::string now;
        if (readVersionFile(file, now) && now == content) continue;
        items.push_back({file, content});
    }
    if (items.empty()) return true;
    if (!ProjectFileWrites::writeUndoable(project, std::move(items), error, nullptr, nullptr, projectRoot, false, "Restore Shader " + version.shader)) return false;
    if (changed) *changed = true;
    return true;
}

}
