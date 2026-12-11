// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "bundle/BundlePanelData.h"

#include "Project.h"
#include "asset/Guid.h"
#include "bundle/BundleExport.h"
#include "bundle/BundleKeys.h"
#include "util/AssetDatabase.h"
#include "util/FileUtils.h"

#include <optional>
#include <system_error>

namespace jasperengine::editor {

namespace {

    namespace fs = std::filesystem;

    // the closure's checks of a bundle's scene list that the definition's findings already state,
    // each with its fix in the panel's words
    bool panelRepeatsFinding(const std::string& code) {
        return code == "E-BUNDLE-SCENE-UNKNOWN" || code == "E-BUNDLE-SCENE-NOT-IN-BUILD" || code == "E-BUNDLE-START-SCENE" ||
               code == "E-BUNDLE-SCENE-TWICE";
    }

    std::string panelAt(const BundleReason& reason) {
        if (reason.via.empty()) return std::string();
        return " in " + reason.via + (reason.line ? ":" + std::to_string(reason.line) : std::string());
    }

}

std::string bundlepanel::reasonText(const BundleReason& reason) {
    const std::string& kind = reason.kind;
    if (kind == BundleReasonKind::Root) return reason.field.empty() || reason.field == "scene" ? std::string("a scene of the bundle") : reason.field;
    if (kind == BundleReasonKind::ExtraPath) return "Extra Paths " + reason.field;
    if (kind == BundleReasonKind::AlwaysInclude) return "Always Include " + reason.field;
    if (kind == BundleReasonKind::ProjectSetting) return "project setting " + reason.field + " (every bundle carries it)";
    if (kind == BundleReasonKind::ShipAll) return "no bundle reaches it (Asset Stripping: Ship All)";
    if (kind == BundleReasonKind::NotStrippable) return "no bundle reaches it (a type the build never strips)";
    if (kind == BundleReasonKind::Literal) return "path \"" + reason.field + "\"" + panelAt(reason);
    if (kind == BundleReasonKind::Pattern) return "pattern " + reason.field + panelAt(reason);
    std::string text = kind;
    if (!reason.field.empty()) text += " " + reason.field;
    text += panelAt(reason);
    if (!reason.object.empty()) text += " (" + reason.object + ")";
    return text;
}

std::vector<BundlePanelInfo> bundlepanel::describe(Project& project, BuildPlatform platform) {
    // the sizes are the sources', the same for every platform: the export's report gives the cooked ones
    (void)platform;
    const BundleRegistry registry(project);
    const AssetDatabase& database = project.getAssetDatabase();
    const fs::path projectPath = project.getProjectPath();

    // the export's own input: the Lua analyser's paths, the scenes' String Tables (BundleExport.h)
    const BundleClosure closure = computeBundleClosure(project, bundles::closureInput(project, registry.entries(), nullptr, std::nullopt));

    std::vector<BundlePanelInfo> out;
    for (const std::string& name : registry.names()) {
        BundlePanelInfo info;
        info.name = name;
        const bool base = name == BundleDefinition::BASE;
        const BundleEntry* entry = base ? nullptr : bundles::find(registry.entries(), name);
        if (base) {
            info.includeInBuild = true;
            for (const std::string& guid : registry.baseScenes())
                info.scenes.push_back(FileUtils::pathToGenericUtf8(database.getPath(Guid::parse(guid))));
        } else if (entry && entry->readable) {
            for (const BundleScene& scene : entry->definition.scenes) info.scenes.push_back(registry.scenePath(scene));
            info.extraPaths = entry->definition.extraPaths.size();
            info.includeInBuild = entry->definition.includeInBuild;
            info.key = entry->definition.key;
        }
        if (!base) {
            const std::string file = "EditorSettings/Bundles/" + name + BundleFile::EXTENSION;
            for (const BundleFinding& finding : registry.validate(name)) info.errors.push_back({"E-BUNDLE-DEFINITION", finding.message, file, 0});
        }
        if (const BundleContents* contents = closure.find(name)) {
            for (const BundleContentFile& file : contents->files) {
                BundlePanelFile item;
                item.path = file.path;
                std::error_code ec;
                const uintmax_t size = fs::file_size(projectPath / FileUtils::pathFromUtf8(file.path), ec);
                item.bytes = ec ? 0 : static_cast<uint64_t>(size);
                item.reason = reasonText(file.reason);
                item.alsoIn = file.alsoIn;
                info.bytes += item.bytes;
                if (!item.alsoIn.empty()) info.alsoInBytes += item.bytes;
                info.files.push_back(std::move(item));
            }
            info.warnings = contents->warnings;
            for (const BundleDiagnostic& error : contents->errors)
                if (!panelRepeatsFinding(error.code)) info.errors.push_back(error);
        }
        out.push_back(std::move(info));
    }
    return out;
}

// ---------------------------------------------------------------- signing

BundleSigningInfo bundlepanel::signing(const Project& project) {
    BundleSigningInfo info;
    BundleSigningFile file;
    std::string error;
    if (bundlekeys::read(project.getProjectPath(), file, error)) {
        if (const BundlePublicKey* key = file.signingKey()) {
            info.hasKey = true;
            info.keyId = key->id;
            info.fingerprint = bundlekeys::fingerprint(key->key);
        }
        // R64: the current content key, by its id only
        info.contentKeyId = file.contentKey;
    }
    info.keys = bundlekeys::list(project.getProjectPath());
    info.contentKeys = bundlekeys::contentKeys(project.getProjectPath());
    const BundleSecretLocation location = bundlekeys::secretLocation(project.getProjectPath());
    info.secretKeyFile = location.path;
    info.secretKeyFrom = location.source == BundleSecretLocation::Source::None ? "none set (Create Key saves one and remembers where, per user)"
                                                                               : location.describe();
    return info;
}

bool bundlepanel::createKey(Project& project, const fs::path& secretKeyFile, std::string& error, bool activate, bool content) {
    fs::path writtenTo;
    if (content) {
        BundleContentKeyInfo created;
        return bundlekeys::createContentKey(project.getProjectPath(), secretKeyFile, created, writtenTo, error, activate);
    }
    BundleKeyInfo created;
    return bundlekeys::createKey(project.getProjectPath(), secretKeyFile, created, writtenTo, error, activate);
}

fs::path bundlepanel::defaultSecretKeyFile(const Project& project) {
    // the file this computer already uses for the project, else a new one in the user's folder
    const BundleSecretLocation location = bundlekeys::secretLocation(project.getProjectPath());
    return location.path.empty() ? bundlekeys::defaultSecretPath(project.getProjectPath()) : location.path;
}

fs::path bundlepanel::outputDirFor(const fs::path& playerOutputDir) {
    fs::path dir = playerOutputDir.lexically_normal();
    if (dir.filename().empty()) dir = dir.parent_path();
    return dir.parent_path() / (FileUtils::pathToUtf8(dir.filename()) + "-bundles");
}

}
