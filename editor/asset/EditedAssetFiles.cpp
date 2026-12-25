// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "EditedAssetFiles.h"

#include "Out.h"
#include "Project.h"
#include "asset/AssetFileWrite.h"
#include "foliage/TreeDataFile.h"
#include "io/AtomicFile.h"
#include "navigation/NavigationEditor.h"
#include "terrainworld/TerrainWorldFiles.h"
#include "util/FileUtils.h"
#include "util/SafeWrite.h"
#include "util/TerrainMapUtils.h"
#include "vertexcolor/VertexColorProject.h"
#include "voxel/VoxelAssetFile.h"

#include <string_view>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using namespace jasperengine;
using namespace jasperengine::editor;

namespace {

    std::string editedFileKey(const fs::path& file) {
        return FileUtils::pathToGenericUtf8(file.lexically_normal());
    }

    std::span<const uint8_t> bytesOf(const std::string& text) {
        return {reinterpret_cast<const uint8_t*>(text.data()), text.size()};
    }

    void eachEditedFile(Project& project, SceneProject& sceneProject,
                        const std::function<void(const fs::path&, const EditedAssetFiles::AsRead&)>& visit) {
        NavigationEditor::eachEditedGridFile(project, sceneProject, visit);
        eachEditedVoxelFile(project, sceneProject, visit);
        eachEditedVertexColorFile(project, sceneProject, visit);
        eachEditedTerrainMap(project, sceneProject, visit);
        eachEditedWorldFile(sceneProject, visit);
        TreeDataFile::eachEdited(project, sceneProject, visit);
    }

}

EditedAssetFiles& EditedAssetFiles::get() {
    // never destroyed: the paint's last writes run as the editor ends
    static EditedAssetFiles* files = new EditedAssetFiles();
    return *files;
}

void EditedAssetFiles::ask(const std::string& key) {
    refused++;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!asked.insert(key).second) return;
    }
    Out::warning("\"%s\" not saved: another program changed it. Choose Reload or Keep Mine in the Scene view.", key.c_str());
}

void EditedAssetFiles::answered(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex);
    asked.erase(key);
}

EditedAssetFiles::Written EditedAssetFiles::write(const fs::path& file, std::span<const uint8_t> bytes, const AsRead& asRead, std::string* error,
                                                  const fs::path& root) {
    const std::string key = editedFileKey(file);
    enum class OnDisk { AsRead, Changed, Unreadable };
    const auto look = [&]() {
        std::error_code ec;
        std::string onDisk;
        if (!fs::is_regular_file(file, ec)) return OnDisk::AsRead;
        if (!assetio::readFile(file, onDisk)) return OnDisk::Unreadable;
        return asRead(bytesOf(onDisk)) ? OnDisk::AsRead : OnDisk::Changed;
    };
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    bool found = false;
    bool ok = false;
    std::string why;
    if (!root.empty()) {
        ok = safewrite::writeFileResolvedBeneath(root, file, std::string(text), why, nullptr, [&]() {
            const OnDisk now = look();
            found = now == OnDisk::Changed;
            return std::string(now == OnDisk::Unreadable ? "it cannot be read now" : found ? "another program changed it" : "");
        });
    } else {
        io::AtomicWriteOptions options;
        options.skipIfUnchanged = true;
        options.beforeReplace = [&]() {
            const OnDisk now = look();
            found = now == OnDisk::Changed;
            // (one another program holds is waited for, as when it keeps the file from being replaced)
            return now == OnDisk::Unreadable ? std::make_error_code(std::errc::permission_denied) :
                   found ? std::make_error_code(std::errc::operation_canceled) : std::error_code();
        };
        const io::WriteResult written = io::writeFileAtomic(file, text, options);
        ok = written.ok();
        if (!ok) why = found ? "another program changed the file" : io::describeWriteError(written);
    }
    if (ok) {
        answered(key);
        return Written::Yes;
    }
    if (found) ask(key);
    if (error) *error = why;
    return found ? Written::Changed : Written::Failed;
}

bool EditedAssetFiles::askIfChanged(const fs::path& file, const AsRead& asRead) {
    std::error_code ec;
    std::string onDisk;
    // (one that cannot be read now is not written over: its write looks again)
    if (!fs::is_regular_file(file, ec) || !assetio::readFile(file, onDisk) || asRead(bytesOf(onDisk))) return false;
    ask(editedFileKey(file));
    return true;
}

bool EditedAssetFiles::askForScene(Project& project, SceneProject& sceneProject) {
    bool any = false;
    eachEditedFile(project, sceneProject, [&](const fs::path& file, const AsRead& asRead) { any = askIfChanged(file, asRead) || any; });
    return any;
}

std::set<fs::path> EditedAssetFiles::waiting() const {
    std::set<fs::path> files;
    std::lock_guard<std::mutex> lock(mutex);
    for (const std::string& key : asked) files.insert(FileUtils::pathFromUtf8(key));
    return files;
}

std::set<fs::path> EditedAssetFiles::waiting(Project& project, SceneProject& sceneProject) const {
    std::set<fs::path> files = waiting();
    if (files.empty()) return files;
    std::set<fs::path> edited;
    eachEditedFile(project, sceneProject, [&edited](const fs::path& file, const AsRead&) {
        edited.insert(FileUtils::pathFromUtf8(editedFileKey(file)));
    });
    std::erase_if(files, [&edited](const fs::path& file) { return edited.count(file) == 0; });
    return files;
}

void EditedAssetFiles::keepMine(Project& project, const fs::path& file) {
    std::string onDisk;
    if (assetio::readFile(file, onDisk)) {
        const std::string assetPath = project.normalizeToAssetsRelative(file).generic_string();
        NavigationEditor::noteGridFile(project, assetPath, bytesOf(onDisk));
        noteVoxelVolumeFile(project, assetPath, bytesOf(onDisk));
        noteVertexColorFile(project, assetPath, bytesOf(onDisk));
        noteTerrainMapFile(project, assetPath, bytesOf(onDisk));
        noteWorldFile(file, bytesOf(onDisk));
        TreeDataFile::note(project, file, bytesOf(onDisk));
    }
    answered(editedFileKey(file));
}

void EditedAssetFiles::keepMine(Project& project, SceneProject& sceneProject) {
    std::vector<fs::path> files;
    eachEditedFile(project, sceneProject, [&files](const fs::path& file, const AsRead&) { files.push_back(file); });
    for (const fs::path& file : files) keepMine(project, file);
}

void EditedAssetFiles::reload(Project& project, const fs::path& file) {
    const std::string key = editedFileKey(file);
    const std::string assetPath = project.normalizeToAssetsRelative(file).generic_string();
    // (one that does not read now keeps its edits, and the question)
    if (!reloadTerrainMapFile(project, assetPath)) return;
    answered(key);
    NavigationEditor::get().reloadGridFile(project, assetPath);
    reloadVoxelVolumeFile(project, assetPath);
    reloadVertexColorFile(project, assetPath);
    reloadWorldFile(project, file);
    TreeDataFile::reload(project, file);
    Out::info("\"%s\" reloaded from disk", key.c_str());
}

void EditedAssetFiles::update(Project& project) {
    const std::set<fs::path> files = waiting();
    if (files.empty()) return;
    std::set<fs::path> edited;
    for (SceneProject* sceneProject : project.getScenesAndPrefabStages()) edited.merge(waiting(project, *sceneProject));
    std::lock_guard<std::mutex> lock(mutex);
    for (const fs::path& file : files) {
        if (!edited.count(file)) asked.erase(editedFileKey(file));
    }
}

void EditedAssetFiles::clear() {
    std::lock_guard<std::mutex> lock(mutex);
    asked.clear();
}
