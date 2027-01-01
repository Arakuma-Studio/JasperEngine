// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "command/Command.h"
#include "ecs/Entity.h"
#include "terrain/TerrainMapStore.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace jasperengine::editor{

    class Project;
    class TerrainTextureEditCmd;

    // The maps an edit moved to files of its terrain's own before it wrote them (EditorTerrainStore). Part
    // of the edit's undo step: undone after the edit's texels, which are in the own file, and done again
    // before them. Undo binds the file the terrain had; that file is never written.
    class TerrainOwnMaps final : public terraincore::TerrainStoreUndoHook{
    public:
        struct Move{
            terraincore::MapId map;
            std::string from;
            std::string to;
        };

        TerrainOwnMaps(Project* project, uint32_t sceneId, Entity entity);
        ~TerrainOwnMaps() override;

        // Binds the map to a new file holding these texels, written before it returns. False, with the
        // reason and the terrain as it was, when that fails
        bool move(terraincore::MapId map, const terraincore::MapFormat& format, std::vector<unsigned char> pixels, std::string& error);
        // Later moves of the same edit
        void add(TerrainOwnMaps&& later);

        bool empty() const { return steps.empty(); }
        bool isUndone() const { return undone; }
        const std::vector<Move>& list() const { return moves; }
        bool moved(terraincore::MapId map) const;

        void undo(terraincore::TerrainMapStore& store) override;
        void redo(terraincore::TerrainMapStore& store) override { std::string error; redo(error); }
        // False, with the reason and the terrain as it was, when a file could not be written
        bool redo(std::string& error);

        std::vector<Command::Touched> touchedPaths(bool undo) const;
        size_t memoryBytes() const;

    private:
        bool run(size_t index, std::string& error);

        Project* project;
        uint32_t sceneId;
        Entity entity;
        std::vector<Move> moves;
        std::vector<std::unique_ptr<TerrainTextureEditCmd>> steps;
        bool undone = false;
    };

}
