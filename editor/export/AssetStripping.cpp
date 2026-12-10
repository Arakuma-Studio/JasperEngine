// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "export/AssetStripping.h"

#include "asset/AssetFileWrite.h"
#include "asset/AssetIndex.h"
#include "Scene.h"
#include "asset/AssetRefSchema.h"
#include "asset/AssetTypes.h"
#include "asset/TextReferences.h"
#include "media/VideoFormats.h"
#include "pixelart/BitmapFont.h"
#include "util/EditorScripts.h"
#include "util/FileUtils.h"
#include "util/Util.h"

#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <functional>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {

    // "a/b" + "c/../d.png" -> "a/b/d.png"; "" root: the path itself
    std::string strippingJoin(const std::string& root, const std::string& path) {
        const fs::path joined = root.empty() ? FileUtils::pathFromUtf8(path) : FileUtils::pathFromUtf8(root) / FileUtils::pathFromUtf8(path);
        return FileUtils::pathToGenericUtf8(joined.lexically_normal());
    }

}

const char* editor::assetStrippingModeName(AssetStrippingMode mode) {
    return mode == AssetStrippingMode::ReferencedOnly ? "referenced_only" : "ship_all";
}

bool editor::assetStrippingModeFromName(const std::string& name, AssetStrippingMode& mode) {
    if (name == "ship_all") mode = AssetStrippingMode::ShipAll;
    else if (name == "referenced_only") mode = AssetStrippingMode::ReferencedOnly;
    else return false;
    return true;
}

AssetStrippingSettings editor::withBuildGlob(const AssetStrippingSettings& settings, bool exclude, const std::string& glob, bool on) {
    AssetStrippingSettings changed = settings;
    std::vector<std::string>& list = exclude ? changed.exclude : changed.alwaysInclude;
    const auto found = std::find(list.begin(), list.end(), glob);
    if (on && found == list.end()) list.push_back(glob);
    if (!on && found != list.end()) list.erase(found);
    return changed;
}

std::vector<std::string> editor::literalPathCandidates(std::string literal, const AssetIndex::Roots& roots) {
    std::vector<std::string> candidates;
    if (literal.empty() || literal.size() > 1024 || literal.find_first_of("\n\r\\") != std::string::npos) return candidates;
    literal = literal.substr(0, literal.find('?'));
    std::vector<std::string> bases = {roots.assetsDir, std::string(), roots.luaDir};
    if (literal.rfind("asset://", 0) == 0) {
        literal = literal.substr(8);
        bases = {roots.assetsDir};
    } else if (literal.rfind("lua://", 0) == 0) {
        literal = literal.substr(6);
        bases = {roots.luaDir};
    }
    if (literal.empty() || literal[0] == '/' || literal.find(':') != std::string::npos || FileUtils::pathFromUtf8(literal).extension().empty()) return candidates;
    for (const std::string& base : bases) {
        std::string candidate = strippingJoin(base, literal);
        if (candidate.rfind("..", 0) != 0) candidates.push_back(std::move(candidate));
    }
    return candidates;
}

std::vector<std::string> editor::bitmapFontFiles(const std::string& projectRelative, const std::string& assetsDir) {
    std::vector<std::string> files;
    if (!Util::isBitmapFontFile(projectRelative)) return files;
    const std::string assetsRelative = assetsDir.empty() ? projectRelative : FileUtils::pathToGenericUtf8(FileUtils::pathFromUtf8(projectRelative).lexically_relative(FileUtils::pathFromUtf8(assetsDir)));
    if (std::shared_ptr<::jasperengine::pixelart::BitmapFont> font = ::jasperengine::pixelart::BitmapFont::load(assetsRelative)) {
        for (const std::string& dependency : font->getDependencies()) files.push_back(strippingJoin(assetsDir, dependency));
    }
    return files;
}

bool editor::AssetStrippingPlan::isStrippable(const std::string& projectRelative, const std::string& assetsDir) {
    const AssetTypeInfo* info = AssetTypes::find(FileUtils::pathFromUtf8(projectRelative), FileUtils::pathFromUtf8(assetsDir));
    if (!info) return VideoFormats::isVideoPath(projectRelative);
    switch (info->type) {
        case AssetType::Prefab: case AssetType::Material: case AssetType::Texture: case AssetType::Model:
        case AssetType::Audio: case AssetType::Font: case AssetType::UIDocument: case AssetType::Stylesheet:
        case AssetType::ColorLut: case AssetType::ParticleEffect: case AssetType::AnimationClip: case AssetType::PoseAnimation:
        case AssetType::VertexAnimation: case AssetType::AnimatorController: case AssetType::AvatarMask:
        case AssetType::AnimationMontage: case AssetType::AsepriteSprite: case AssetType::Tileset: case AssetType::SoundEvent:
        case AssetType::TitleArt: case AssetType::VoxelVolume: case AssetType::Mesh: case AssetType::TileRules:
        case AssetType::VisualEffect:
            return true;
        default:
            return false;
    }
}

std::string editor::AssetStrippingPlan::leftOutReason(const std::string& projectRelative) const {
    if (const std::string* glob = buildglob::firstMatch(settings.exclude, projectRelative)) return "excluded: " + *glob;
    if (outsideRestriction(projectRelative)) return "not in " + restriction->bundles;
    if (!referencedOnly() || kept.count(projectRelative) || !isStrippable(projectRelative, assetsDir)) return "";
    if (buildglob::firstMatch(settings.alwaysInclude, projectRelative)) return "";
    return "unreferenced";
}

void editor::AssetStrippingPlan::keep(const std::string& projectRelative) {
    kept.insert(projectRelative);
}

void editor::AssetStrippingPlan::restrictTo(const std::string& bundles, std::set<std::string> files) {
    restriction = std::make_shared<const Restriction>(Restriction{bundles, std::move(files)});
}

bool editor::AssetStrippingPlan::outsideRestriction(const std::string& projectRelative) const {
    if (!restriction) return false;
    const std::set<std::string>& files = restriction->files;
    if (files.count(projectRelative)) return false;
    // a folder (a folder asset, a walk's directory) that holds one of the files
    const std::string folder = projectRelative + "/";
    const auto next = files.lower_bound(folder);
    return next == files.end() || next->compare(0, folder.size(), folder) != 0;
}

editor::AssetStrippingPlan editor::AssetStrippingPlan::make(Project& project) {
    AssetStrippingPlan plan;
    plan.settings = project.getAssetStripping();
    const AssetIndex::Roots roots = project.getAssetRoots();
    plan.assetsDir = roots.assetsDir;
    if (!plan.referencedOnly()) return plan;

    AssetIndex& index = project.getAssetIndex();
    index.waitUntilReady();
    const AssetDatabase& database = project.getAssetDatabase();
    const fs::path projectPath = project.getProjectPath();

    std::vector<std::string> queue;
    auto add = [&](std::string path) {
        const size_t hash = path.find('#');
        if (hash != std::string::npos) path.erase(hash);
        path = strippingJoin(std::string(), path);
        if (path.empty() || path == "." || path == ".." || path.rfind("../", 0) == 0) return;
        if (plan.kept.insert(path).second) queue.push_back(path);
    };
    auto exists = [&](const std::string& path) {
        std::error_code ec;
        return fs::exists(projectPath / FileUtils::pathFromUtf8(path), ec);
    };
    // D3: a literal that names a file keeps it
    auto addLiteral = [&](const std::string& literal) {
        for (const std::string& candidate : literalPathCandidates(literal, roots)) {
            if (exists(candidate)) {
                add(candidate);
                return;
            }
        }
    };
    auto follow = [&](const DepEdge& edge) {
        if (!edge.target.isNull()) {
            const AssetDatabase::Resolution found = database.resolve(edge.target, edge.targetPath, edge.expected, true);
            if (found.found()) {
                add(found.path);
                return;
            }
        }
        if (!edge.targetPath.empty() && exists(edge.targetPath)) add(edge.targetPath);
    };

    // the build's scenes and what project.yaml names (its scene list and standalone prefabs as
    // edges; the window icon, the audio mixer and every other path as literals)
    for (const SceneProject& scene : project.getScenes()) {
        // a scene opened without being listed is in no build (S98 REQ-28)
        if (!scene.filepath.empty() && scene.inBuild) add(FileUtils::pathToGenericUtf8(project.normalizeToProjectRelative(projectPath / scene.filepath)));
    }
    // a scene never saved ships as the editor holds it (S98 REQ-4), and the index has no file of it
    for (SceneProject& scene : project.getScenes()) {
        if (!scene.filepath.empty() || !scene.scene || !scene.inBuild) continue;
        AssetRefSchema::forEachAssetRef(*scene.scene, [&](AssetRef& ref, const AssetRefSite& site) {
            DepEdge edge;
            edge.target = ref.guid;
            edge.targetPath = AssetIndex::toProjectRelative(roots, site.base, ref.path);
            edge.expected = site.expected;
            follow(edge);
        });
    }
    for (const DepEdge& edge : index.dependenciesOf(AssetIndex::projectReferrer(), 1)) follow(edge);
    try {
        std::function<void(const YAML::Node&)> walk = [&](const YAML::Node& node) {
            if (node.IsScalar()) addLiteral(node.Scalar());
            else if (node.IsSequence()) for (const YAML::Node& item : node) walk(item);
            else if (node.IsMap()) for (const auto& item : node) walk(item.second);
        };
        walk(YAML::LoadFile(FileUtils::pathToUtf8(projectPath / "project.yaml")));
    } catch (const std::exception&) {
        // an unreadable project.yaml names nothing more
    }
    // Lua and C++ sources ship whole, so what they name counts (and data files, which ship)
    std::vector<std::string> seeds;
    database.forEachAsset([&](const AssetDatabase::AssetInfo& info) {
        const bool source = info.type == AssetType::Script ||
                            (info.type == AssetType::Data && FileUtils::pathFromUtf8(info.path).extension() == ".json");
        if (source || buildglob::firstMatch(plan.settings.alwaysInclude, info.path)) seeds.push_back(info.path);
    });
    for (const std::string& path : seeds) {
        const fs::path absolute = projectPath / FileUtils::pathFromUtf8(path);
        if (FileUtils::pathFromUtf8(path).extension() == ".lua" && EditorScripts::isEditorOnlyScript(absolute, projectPath)) continue;
        add(path);
    }

    for (size_t i = 0; i < queue.size(); i++) {
        const std::string path = queue[i];
        AssetDatabase::AssetInfo info;
        const bool known = database.getInfo(FileUtils::pathFromUtf8(path), info);
        if (known && AssetIndex::isReferrerType(info.type, path)) {
            for (const DepEdge& edge : index.dependenciesOf(info.guid, 1)) follow(edge);
        }
        std::string extension = FileUtils::pathToUtf8(FileUtils::pathFromUtf8(path).extension());
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if ((known && info.type == AssetType::Script) || extension == ".json") {
            std::string text;
            if (assetio::readFile(projectPath / FileUtils::pathFromUtf8(path), text)) {
                for (const std::string& literal : TextReferences::scanStringLiterals(text, extension == ".lua")) addLiteral(literal);
            }
        }
        for (const std::string& file : bitmapFontFiles(path, roots.assetsDir)) add(file);
    }
    return plan;
}
