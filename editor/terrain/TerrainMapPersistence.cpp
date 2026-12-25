// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TerrainMapPersistence.h"
#include "component/TerrainComponent.h"

#include "Out.h"
#include "Project.h"
#include "pool/TextureDataPool.h"
#include "util/SafeWrite.h"
#include "util/TerrainMapFileWriter.h"
#include "util/TerrainMapUtils.h"
#if JASPERENGINE_TERRAIN_WORLD
#include "terrainworld/TerrainWorldFiles.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <utility>

using namespace jasperengine;

editor::TerrainMapPersistence& editor::TerrainMapPersistence::get(){
    static TerrainMapPersistence persistence;
    return persistence;
}

double editor::TerrainMapPersistence::clockSeconds(){
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void editor::TerrainMapPersistence::beforeEdit(Project* project, Texture& texture){
    const std::string relativePath = texture.getPath(0);
    if (!project || project->getProjectPath().empty() || relativePath.empty()){
        return;
    }
    const std::string path = project->resolveAssetPath(relativePath).string();
    TerrainMapFileWriter& writer = TerrainMapFileWriter::get();
    if (dirtyMaps.count(path) || writer.knowsFile(path)){
        return;
    }
    if (!TerrainMapUtils::hasLoadedData(texture)){
        return;
    }
    TerrainMapFileWriter::LoadedMap map;
    map.assetPath = relativePath;
    TextureData& data = texture.getData();
    const unsigned char* pixels = static_cast<const unsigned char*>(data.getData());
    map.width = data.getWidth();
    map.height = data.getHeight();
    map.channels = data.getChannels();
    map.pixels.assign(pixels, pixels + data.getSize());
    writer.noteLoaded(path, std::move(map));
}

void editor::TerrainMapPersistence::markDirty(Project* project, Texture& texture){
    markDirty(project, texture, clockSeconds());
}

void editor::TerrainMapPersistence::markDirty(Project* project, Texture& texture, double nowSeconds){
    const std::string relativePath = texture.getPath(0);
    if (!project || project->getProjectPath().empty() || relativePath.empty()){
        return;
    }
    const std::filesystem::path outputPath = project->resolveAssetPath(relativePath);
    Dirty& dirty = dirtyMaps[outputPath.string()];
    dirty.root = safewrite::scopeRootFor(outputPath);
    dirty.lastEdit = nowSeconds;
    dirty.entry = TextureDataPool::get(texture.getId());
}

void editor::TerrainMapPersistence::beginStroke(){
    strokes++;
}

void editor::TerrainMapPersistence::endStroke(){
    if (strokes > 0){
        strokes--;
    }
}

void editor::TerrainMapPersistence::update(){
    if (!dirtyMaps.empty()){
        update(clockSeconds());
    }
}

void editor::TerrainMapPersistence::update(double nowSeconds){
    if (strokes > 0){
        return;
    }
    for (auto it = dirtyMaps.begin(); it != dirtyMaps.end();){
        if (nowSeconds - it->second.lastEdit >= DEBOUNCE_SECONDS){
            handOver(it->first, it->second);
            it = dirtyMaps.erase(it);
        }else{
            ++it;
        }
    }
}

bool editor::TerrainMapPersistence::isDue() const{
    return !dirtyMaps.empty() && isDue(clockSeconds());
}

bool editor::TerrainMapPersistence::isDue(double nowSeconds) const{
    if (strokes > 0){
        return false;
    }
    for (const auto& [path, dirty] : dirtyMaps){
        if (nowSeconds - dirty.lastEdit >= DEBOUNCE_SECONDS){
            return true;
        }
    }
    return false;
}

void editor::TerrainMapPersistence::flushPath(const std::string& absolutePath){
    auto it = dirtyMaps.find(absolutePath);
    if (it != dirtyMaps.end()){
        handOver(it->first, it->second);
        dirtyMaps.erase(it);
    }
    TerrainMapFileWriter::get().flushPath(absolutePath);
}

bool editor::TerrainMapPersistence::hasEdits(const std::string& absolutePath) const{
    return dirtyMaps.count(absolutePath) || TerrainMapFileWriter::get().holds(absolutePath);
}

void editor::TerrainMapPersistence::forget(const std::string& absolutePath){
    dirtyMaps.erase(absolutePath);
    TerrainMapFileWriter::get().forget(absolutePath);
}

bool editor::TerrainMapPersistence::release(const std::string& absolutePath){
    if (dirtyMaps.count(absolutePath)){
        flushPath(absolutePath);
    }
    return TerrainMapFileWriter::get().release(absolutePath);
}

void editor::TerrainMapPersistence::endSession(){
    handOverAll();
    TerrainMapFileWriter& writer = TerrainMapFileWriter::get();
    writer.flushAll();
    for (const std::string& path : writer.releaseAll()){
        Out::warning("The unsaved strokes of terrain map \"%s\" went with the project: another program had changed the file, which was not written over.", path.c_str());
    }
}

void editor::TerrainMapPersistence::handOverAll(){
    for (const auto& [path, dirty] : dirtyMaps){
        handOver(path, dirty);
    }
    dirtyMaps.clear();
}

bool editor::TerrainMapPersistence::flushAll(){
#if JASPERENGINE_TERRAIN_WORLD
    // T4 R31: a Terrain World's edited tiles reach their files at the same points
    const bool worldsOk = TerrainWorldFiles::flushAll();
#else
    const bool worldsOk = true;
#endif
    handOverAll();
    return TerrainMapFileWriter::get().flushAll() && worldsOk;
}

void editor::TerrainMapPersistence::abandonAll(){
    // (Out may be torn down this late)
    for (const auto& [path, dirty] : dirtyMaps){
        std::fprintf(stderr, "[ERROR] Terrain map not written at exit: %s\n", path.c_str());
    }
    dirtyMaps.clear();
}

bool editor::TerrainMapPersistence::isUnwritten(const std::string& absolutePath) const{
    if (strokes > 0 || dirtyMaps.count(absolutePath) > 0){
        return true;
    }
    const std::vector<std::string> failed = failedPaths();
    return std::find(failed.begin(), failed.end(), absolutePath) != failed.end();
}

size_t editor::TerrainMapPersistence::pendingCount() const{
    return dirtyMaps.size();
}

std::vector<std::string> editor::TerrainMapPersistence::failedPaths() const{
    return TerrainMapFileWriter::get().failedPaths();
}

void editor::TerrainMapPersistence::handOver(const std::string& absolutePath, const Dirty& dirty){
    if (!dirty.entry){
        return;
    }
    TextureData& data = dirty.entry->at(0);
    const unsigned char* pixels = static_cast<const unsigned char*>(data.getData());
    if (!pixels || data.getWidth() <= 0 || data.getHeight() <= 0 || data.getChannels() <= 0){
        return;
    }
    const int bytesPerChannel = TextureData::getBytesPerChannel(data.getColorFormat());
    const size_t bytes = static_cast<size_t>(data.getWidth()) * data.getHeight() * data.getChannels() * bytesPerChannel;
    TerrainMapFileWriter::get().enqueue(absolutePath, data.getWidth(), data.getHeight(), data.getChannels(), bytesPerChannel,
                                        std::vector<unsigned char>(pixels, pixels + bytes), dirty.root);
}
