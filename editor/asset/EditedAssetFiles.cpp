// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "EditedAssetFiles.h"

#include "Out.h"
#include "Project.h"
#include "asset/AssetFileWrite.h"
#include "io/AtomicFile.h"
#include "navigation/NavigationEditor.h"
#include "util/ContentHash.h"
#include "util/FileUtils.h"
#include "vertexcolor/VertexColorProject.h"
#include "voxel/VoxelAssetFile.h"

#include <string_view>
#include <system_error>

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
    }

}

EditedAssetFiles& EditedAssetFiles::get() {
    // never destroyed: the paint's last writes run as the editor ends
    static EditedAssetFiles* files = new EditedAssetFiles();
    return *files;
}

bool EditedAssetFiles::changed(const std::string& key, std::span<const uint8_t> onDisk, const AsRead& asRead) const {
    if (asRead(onDisk)) return false;
    std::lock_guard<std::mutex> lock(mutex);
    const auto it = own.find(key);
    return it == own.end() || it->second != hashContent64(onDisk.data(), onDisk.size());
}

void EditedAssetFiles::ask(const std::string& key) {
    refused++;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!asked.insert(key).second) return;
    }
    Out::warning("\"%s\" not saved: another program changed it. Choose Reload or Keep Mine in the Scene view.", key.c_str());
}

EditedAssetFiles::Written EditedAssetFiles::write(const fs::path& file, std::span<const uint8_t> bytes, const AsRead& asRead, std::string* error) {
    const std::string key = editedFileKey(file);
    bool found = false;
    io::AtomicWriteOptions options;
    options.skipIfUnchanged = true;
    options.beforeReplace = [&]() {
        std::error_code ec;
        std::string onDisk;
        found = false;
        if (!fs::is_regular_file(file, ec)) return std::error_code();
        // (held by another program: waited for as when it keeps the file from being replaced)
        if (!assetio::readFile(file, onDisk)) return std::make_error_code(std::errc::permission_denied);
        found = changed(key, bytesOf(onDisk), asRead);
        return found ? std::make_error_code(std::errc::operation_canceled) : std::error_code();
    };
    const io::WriteResult written = io::writeFileAtomic(file, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()), options);
    if (written.ok()) {
        noteWritten(file, bytes);
        return Written::Yes;
    }
    if (found) ask(key);
    if (error) *error = found ? "another program changed the file" : io::describeWriteError(written);
    return found ? Written::Changed : Written::Failed;
}

bool EditedAssetFiles::askIfChanged(const fs::path& file, const AsRead& asRead) {
    std::error_code ec;
    std::string onDisk;
    // (one that cannot be read now: its write waits for it, and asks then)
    if (!fs::is_regular_file(file, ec) || !assetio::readFile(file, onDisk)) return false;
    const std::string key = editedFileKey(file);
    if (!changed(key, bytesOf(onDisk), asRead)) return false;
    ask(key);
    return true;
}

bool EditedAssetFiles::askForScene(Project& project, SceneProject& sceneProject) {
    bool any = false;
    eachEditedFile(project, sceneProject, [&](const fs::path& file, const AsRead& asRead) { any = askIfChanged(file, asRead) || any; });
    return any;
}

void EditedAssetFiles::noteWritten(const fs::path& file, std::span<const uint8_t> bytes) {
    const std::string key = editedFileKey(file);
    const uint64_t hash = hashContent64(bytes.data(), bytes.size());
    std::lock_guard<std::mutex> lock(mutex);
    own[key] = hash;
    asked.erase(key);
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

void EditedAssetFiles::keepMine(const fs::path& file) {
    std::string onDisk;
    if (assetio::readFile(file, onDisk)) {
        noteWritten(file, bytesOf(onDisk));
        return;
    }
    std::lock_guard<std::mutex> lock(mutex);
    asked.erase(editedFileKey(file));
}

void EditedAssetFiles::keepMine(Project& project, SceneProject& sceneProject) {
    eachEditedFile(project, sceneProject, [this](const fs::path& file, const AsRead&) { keepMine(file); });
}

void EditedAssetFiles::reload(Project& project, const fs::path& file) {
    const std::string key = editedFileKey(file);
    {
        std::lock_guard<std::mutex> lock(mutex);
        own.erase(key);
        asked.erase(key);
    }
    const std::string assetPath = project.normalizeToAssetsRelative(file).generic_string();
    NavigationEditor::get().reloadGridFile(project, assetPath);
    reloadVoxelVolumeFile(project, assetPath);
    reloadVertexColorFile(project, assetPath);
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
    own.clear();
}
