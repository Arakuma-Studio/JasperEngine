// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TextureExport.h"

#include "Project.h"
#include "asset/AssetFileWrite.h"
#include "asset/AssetIndex.h"
#include "export/AssetStripping.h"
#include "texture/CookedTextures.h"
#include "texture/TextureEncoders.h"
#include "Out.h"
#include "TiffReader.h"
#include "shader/ShaderManifest.h"
#include "texture/TextureData.h"
#include "util/BuildGlob.h"
#include "util/FileUtils.h"
#include "util/ProjectChecks.h"

#include "json.hpp"
#include "project/ProjectSettings.h"

#include <algorithm>
#include <optional>

using namespace jasperengine;
using namespace jasperengine::editor;
namespace fs = std::filesystem;

namespace {
    // a shader of the project has a slot that reads a float image's own values
    bool projectReadsFileValues(const Project& project){
        for (const fs::path& file : ProjectChecks::findProjectFiles(project.getProjectPath().lexically_normal(), {".frag"})){
            std::string source;
            ShaderManifest manifest;
            if (!ProjectChecks::readFile(file, source))
                continue;
            manifest.parse(source, FileUtils::pathToGenericUtf8(file));
            if (std::any_of(manifest.textures.begin(), manifest.textures.end(),
                            [](const ShaderManifestTexture& texture){ return texture.readsFileValues(); }))
                return true;
        }
        return false;
    }

    // the name of a row and an index entry: the image, or its version with the file's values
    std::string versionPath(const TextureBatchItem& item){
        return item.fileValues ? TextureData::buildFileValuesPath(item.assetPath) : item.assetPath;
    }

    // A game has no .exr reader, so one it shows has to be cooked. One nothing names is left out, as it always
    // was: a source an importer read must not cost a cook, nor stop the export when it is broken.
    // `named`: what the scripts' strings name, read for the first file that nothing else uses
    bool isExrUsed(Project& project, const std::vector<std::string>& alwaysInclude, const std::string& projectRelative,
                   std::optional<std::set<std::string>>& named){
        size_t runtimePaths = 0;
        if (!TextureTypeInference::referenceEdges(project, projectRelative).empty() ||
            buildglob::firstMatch(alwaysInclude, projectRelative) ||
            !project.getAssetIndex().runtimePathsTo(projectRelative, 1, runtimePaths).empty())
            return true;
        if (!named)
            named = filesNamedByLiterals(project);
        return named->count(projectRelative) > 0;
    }

}

bool TextureExport::gather(Project& project, std::map<std::string, TextureCookInputs>& inputs, std::string& error, const Project* settings){
    const std::vector<std::string>& alwaysInclude = (settings ? *settings : project).settings().getAssetStripping().alwaysInclude;
    inputs.clear();
    std::optional<bool> readsFileValues;
    std::optional<std::set<std::string>> named;
    for (const std::string& path : projectTextureSources(project, true, true)){
        if (isExrTexture(path) &&
            !isExrUsed(project, alwaysInclude, project.normalizeToProjectRelative((project.getAssetsPath() / path).lexically_normal()).generic_string(), named))
            continue;
        TextureCookInputs in;
        if (!gatherTextureInputs(project, path, in)){
            std::string reason;
            TextureImportSettings ignored;
            TextureImportSettings::load(in.absolute.string(), ignored, &reason);
            error = path + ": its texture import settings cannot be read: " + reason;
            return false;
        }
        // the export would ship the source to a reader (RmlUi, the terrain layers) that cannot decode it
        if (in.inference.readsSource && isEditorDecodedTexture(path)){
            std::string reader;
            for (const TextureReferenceUse& use : in.inference.uses){
                if (use.slot == TextureSlot::SourceFile){
                    reader = use.where;
                    break;
                }
            }
            error = path + ": " + reader + " reads the source file, and a game cannot decode TIFF or PSB (only their cooks); "
                    "convert it to PNG for that reference";
            return false;
        }
        // a TIFF outside the baseline set (a float VAT bake beside its importer's sources) that nothing
        // references was never a texture before TIFF support: it stays out of the export, not failing it
        if (in.inference.uses.empty() && isEditorDecodedTexture(path) && !path.ends_with(".psb") && !path.ends_with(".PSB")){
            std::string bytes, readError;
            TiffImage probe;
            if (!assetio::readFile(in.absolute, bytes) ||
                !readTiff(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), probe, readError)){
                Out::warning("%s is left out of the export: nothing references it, and it does not read as a baseline TIFF (%s)",
                             path.c_str(), readError.c_str());
                continue;
            }
        }
        // A float image no reference shows the use of (a script's, a bundle's, Always Include's) ships in both
        // versions, when some shader could read the second
        if (TextureData::isFloatImagePath(path) &&
            (in.inference.uses.empty() || buildglob::firstMatch(alwaysInclude, in.projectRelative))){
            if (!readsFileValues)
                readsFileValues = projectReadsFileValues(project);
            in.inference.needsEncoded = true;
            in.inference.needsFileValues = in.inference.needsFileValues || *readsFileValues;
        }
        inputs.emplace(path, std::move(in));
    }
    return true;
}

bool TextureExport::writeFamily(TextureCookCache& cache, TextureFamily family, const std::vector<TextureBatchItem>& items,
                                const fs::path& assetsOut, std::string& error){
    const fs::path dir = assetsOut / CookedTextures::kCookedDir / textureFamilyName(family);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    if (ec){
        error = "cannot create " + dir.generic_string() + ": " + ec.message();
        return false;
    }
    nlohmann::json textures = nlohmann::json::object();
    std::set<std::string> written;
    for (const TextureBatchItem& item : items){
        if (item.family != family || item.sourceOnly || !item.result.ok)
            continue;
        const TextureCookRecord& record = item.result.record;
        const std::string file = record.key + ".ktx2";
        const std::string cpuFile = record.cpuBytes > 0 ? record.key + ".cpu.ktx2" : std::string();
        // identical cooks (duplicated sources) share one file
        if (written.insert(record.key).second){
            for (const std::string& name : {file, cpuFile}){
                if (name.empty())
                    continue;
                std::vector<uint8_t> bytes;
                const char* suffix = name == file ? ".ktx2" : ".cpu.ktx2";
                if (!cache.readArtifact(record.key, bytes, suffix)){
                    error = item.assetPath + ": the cooked " + textureFamilyName(family) + " file is missing from the texture cache";
                    return false;
                }
                std::string writeError;
                if (!assetio::writeFile(dir / name, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                                        assetio::Durability::Cache, &writeError)){
                    error = "cannot write " + (dir / name).generic_string() + ": " + writeError;
                    return false;
                }
            }
        }
        nlohmann::json flags = nlohmann::json::array();
        const std::string text = TextureCooker::flagsText(record.flags);
        size_t start = 0;
        while (start < text.size()){
            const size_t comma = text.find(',', start);
            flags.push_back(text.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
            if (comma == std::string::npos)
                break;
            start = comma + 1;
        }
        nlohmann::json entry = {{"file", file}, {"width", record.logicalWidth}, {"height", record.logicalHeight},
                                {"format", record.format}, {"flags", flags}, {"levels", record.levels}, {"faces", record.faces},
                                {"bytes", record.diskBytes}, {"tail", record.tailBytes}};
        if (!cpuFile.empty())
            entry["cpu"] = cpuFile;
        textures[versionPath(item)] = entry;
    }
    const std::string index = nlohmann::json({{"version", 1}, {"textures", textures}}).dump(1) + "\n";
    std::string writeError;
    if (!assetio::writeFile(dir / "index.json", index, assetio::Durability::Cache, &writeError)){
        error = "cannot write " + (dir / "index.json").generic_string() + ": " + writeError;
        return false;
    }
    return true;
}

TextureExportResult TextureExport::cookForExport(Project& project, const std::map<std::string, TextureCookInputs>& inputs,
                                                 const std::vector<TextureFamily>& families, const fs::path& assetsOut,
                                                 int threads, const std::function<void(int, int, const std::string&)>& progress,
                                                 const std::function<bool()>& cancelled, const Project* build){
    TextureExportResult out;
    // the readers of .exr, .tif and .psb: a command that exports with no cook queue open has not made them known
    registerEditorTextureCodecs();
    // the editor's cache when the queue has this project open (one source table), else its own
    TextureCookCache local;
    TextureCookQueue& queue = TextureCookQueue::get();
    const bool shared = queue.getProject() == &project;
    TextureCookCache& cache = shared ? queue.getCache() : local;
    const TextureProjectSettings settings = textureProjectSettingsOf(build ? *build : project);
    if (!shared)
        local.open(project.getProjectInternalPath() / "cache" / "textures" / "v1", settings.globalCacheDir,
                   (uint64_t)std::max(settings.cacheSizeMB, 64) << 20);

    std::vector<TextureBatchItem> items;
    for (const auto& [path, in] : inputs){
        for (TextureFamily family : families){
            for (const bool fileValues : {false, true}){
                if (!(fileValues ? in.inference.needsFileValues : in.inference.needsEncoded))
                    continue;
                TextureBatchItem item;
                item.assetPath = path;
                item.family = family;
                item.fileValues = fileValues;
                items.push_back(std::move(item));
            }
        }
    }
    TextureBatchCook::run(cache, settings, inputs, items, threads, shared ? queue.getMemoryBudget() : (2ull << 30), progress, cancelled);
    if (cancelled && cancelled()){
        out.error = "cancelled";
        return out;
    }

    std::map<std::string, TextureReportRow> rows;
    std::map<std::string, bool> allCooked;
    for (const TextureBatchItem& item : items){
        const TextureCookInputs& in = inputs.at(item.assetPath);
        TextureReportRow& row = rows[versionPath(item)];
        // project-relative, as MCP's report names them
        row.path = in.projectRelative.empty() ? item.assetPath : in.projectRelative;
        row.asset = item.assetPath;
        if (item.fileValues)
            row.path += " (file values)";
        row.type = in.settings.resolvedType();
        row.inferredFrom = in.settings.inferredFrom;
        row.families[item.family] = TextureCookReport::stateOf(item, &in);
        if (!item.result.ok && out.error.empty())
            out.error = item.assetPath + " (" + textureFamilyName(item.family) + "): " + item.result.error;
        auto [it, inserted] = allCooked.emplace(item.assetPath, true);
        it->second = it->second && item.result.ok && !item.sourceOnly;
        if (item.result.ok && !item.sourceOnly){
            if (item.result.cacheHit)
                out.cacheHits++;
            else
                out.cooked++;
        }
    }
    for (auto& [path, row] : rows)
        out.rows.push_back(std::move(row));
    if (!out.error.empty())
        return out;

    if (!assetsOut.empty()){
        for (TextureFamily family : families){
            if (!writeFamily(cache, family, items, assetsOut, out.error))
                return out;
        }
        for (const auto& [path, cooked] : allCooked){
            const TextureCookInputs& in = inputs.at(path);
            if (cooked && !in.settings.shipSource.value_or(false) && !in.inference.readsSource)
                out.cookedSources.insert(path);
        }
    }
    if (!shared){
        local.sweep();
        local.close();
    }
    out.ok = true;
    return out;
}
