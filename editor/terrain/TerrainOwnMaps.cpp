// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TerrainOwnMaps.h"
#include "component/TerrainComponent.h"

#include "Project.h"
#include "command/type/TerrainTextureEditCmd.h"
#include "object/TerrainEdit.h"
#include "terrain/TerrainMapPersistence.h"
#include "util/TerrainMapFileWriter.h"
#include "util/TerrainMapUtils.h"

#include <algorithm>
#include <filesystem>

using namespace jasperengine;

editor::TerrainOwnMaps::TerrainOwnMaps(Project* project, uint32_t sceneId, Entity entity): project(project), sceneId(sceneId), entity(entity){}

editor::TerrainOwnMaps::~TerrainOwnMaps() = default;

bool editor::TerrainOwnMaps::move(terraincore::MapId map, const terraincore::MapFormat& format, std::vector<unsigned char> pixels, std::string& error){
    SceneProject* sceneProject = project->getScene(sceneId);
    TerrainComponent* terrain = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<TerrainComponent>(entity) : nullptr;
    Texture* texture = terrain ? terrainMapTexture(*terrain, map) : nullptr;
    if (!texture){
        error = "The terrain is gone: nothing was changed.";
        return false;
    }
    const TerrainMapRef ref = TerrainMapUtils::refOfMap(map);
    TerrainMapSnapshot before = TerrainMapUtils::captureSnapshot(project, *texture, false);
    TerrainMapSnapshot after = before;
    after.path = TerrainMapUtils::makeEditableTexturePath(project, sceneId, entity, ref);
    after.id = after.path;
    after.width = format.bounds.w;
    after.height = format.bounds.h;
    after.channels = format.channels;
    // (the edit's texels are of this format: what the tools paint is a conversion, a step of its own)
    after.colorFormat = format.channels == 1 ? (format.bitsPerChannel >= 16 ? ColorFormat::RED16 : ColorFormat::RED) : ColorFormat::RGBA;
    after.pixels = std::move(pixels);
    moves.push_back({map, before.path, after.path});
    steps.push_back(std::make_unique<TerrainTextureEditCmd>(project, sceneId, entity, ref, std::move(before), std::move(after)));
    if (run(steps.size() - 1, error)){
        return true;
    }
    moves.pop_back();
    steps.pop_back();
    return false;
}

bool editor::TerrainOwnMaps::run(size_t index, std::string& error){
    const Move& move = moves[index];
    const std::string file = project->resolveAssetPath(move.to).string();
    steps[index]->execute();
    SceneProject* sceneProject = project->getScene(sceneId);
    TerrainComponent* terrain = sceneProject && sceneProject->scene ? sceneProject->scene->findComponent<TerrainComponent>(entity) : nullptr;
    Texture* texture = terrain ? terrainMapTexture(*terrain, move.map) : nullptr;
    bool written = texture && texture->getPath(0) == move.to;
    if (written){
        // the edit may go on only when the file it moves to is there
        TerrainMapPersistence::get().flushPath(file);
        std::error_code ec;
        written = !TerrainMapFileWriter::get().holds(file) && std::filesystem::is_regular_file(file, ec);
    }
    if (written){
        return true;
    }
    steps[index]->undo();
    TerrainMapPersistence::get().forget(file);
    error = "The terrain's map " + move.from + " is not a file of its own, and its own copy " + move.to +
            " could not be written: check free disk space and permissions of its folder. Nothing was changed.";
    return false;
}

void editor::TerrainOwnMaps::add(TerrainOwnMaps&& later){
    for (size_t i = 0; i < later.steps.size(); i++){
        moves.push_back(std::move(later.moves[i]));
        steps.push_back(std::move(later.steps[i]));
    }
    later.moves.clear();
    later.steps.clear();
}

bool editor::TerrainOwnMaps::moved(terraincore::MapId map) const{
    return std::any_of(moves.begin(), moves.end(), [&](const Move& move){ return move.map == map; });
}

void editor::TerrainOwnMaps::undo(terraincore::TerrainMapStore&){
    for (auto step = steps.rbegin(); step != steps.rend(); ++step){
        (*step)->undo();
    }
    undone = true;
}

bool editor::TerrainOwnMaps::redo(std::string& error){
    for (size_t i = 0; i < steps.size(); i++){
        if (run(i, error)) continue;
        while (i-- > 0) steps[i]->undo();
        return false;
    }
    undone = false;
    return true;
}

std::vector<editor::Command::Touched> editor::TerrainOwnMaps::touchedPaths(bool undo) const{
    std::vector<Command::Touched> touched;
    for (const auto& step : steps){
        for (Command::Touched& path : step->touchedPaths(undo)) touched.push_back(std::move(path));
    }
    return touched;
}

size_t editor::TerrainOwnMaps::memoryBytes() const{
    size_t bytes = sizeof(*this);
    for (const auto& step : steps) bytes += step->memoryBytes();
    for (const Move& move : moves) bytes += sizeof(Move) + move.from.capacity() + move.to.capacity();
    return bytes;
}
