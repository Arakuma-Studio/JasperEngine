// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "command/Command.h"
#include "ecs/Entity.h"
#include "terrain/OverlayMapStore.h"
#include "terrain/world/TiledMapStore.h"
#include "texture/TextureData.h"

#include <bitset>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace jasperengine::editor{

    class Project;
    class TerrainOwnMaps;
    class CommandHistory;

    // The samples of a World's maps that steps change, exactly: two that share one apply only in their order
    class TerrainStepSamples{
    public:
        void add(terraincore::MapId map, int x, int y);
        bool holds(terraincore::MapId map, int x, int y) const;
        bool reaches(terraincore::MapKind kind, const terraincore::TexelRect& rect) const;
        // All of a tile: a step made it, or wrote it whole
        void addTile(terraincore::TileCoord tile) { whole.push_back(tile); }
        const std::vector<terraincore::TileCoord>& tiles() const { return whole; }
        bool empty() const { return blocks.empty() && whole.empty(); }

    private:
        // kind, index, x / 64, y / 64
        std::map<std::tuple<int, int, int, int>, std::bitset<64 * 64>> blocks;
        std::vector<terraincore::TileCoord> whole;
    };

    // One undo step of map edits (T1 R24-R26, DC7): per changed map, the 64x64 tiles that changed, each
    // the XOR of its before and after bytes, zstd compressed when that saves bytes, all-zero tiles left
    // out. Undo and redo are the same XOR, through the store, so an undo refits, publishes and persists
    // like any write. It applies only to the map it was cut from. A map that was no file of the terrain's
    // own goes to one in the same step (TerrainOwnMaps).
    class TerrainMapDeltaCmd: public Command{
    public:
        // Cut from the overlay's tiles. alreadyApplied: the first execute finds the map as it should
        // be (a stroke, which showed itself as it went); otherwise it applies the XOR. verb names the
        // step when it is not a sculpt or a paint ("Apply Spline to Terrain").
        // skipMaps: maps whose bytes another step of the same group carries (a map the edit made,
        // whose structural step holds its final pixels, so its redo needs no map to exist first)
        TerrainMapDeltaCmd(Project* project, uint32_t sceneId, Entity entity, Entity nameEntity, const terraincore::OverlayMapStore& overlay,
                           bool alreadyApplied, std::string verb = {}, const std::vector<terraincore::MapId>& skipMaps = {});

        ~TerrainMapDeltaCmd() override;

        // Adds the step to the history, not merged. False, with the reason and nothing changed, when it
        // could not be applied: a map's own file could not be made
        static bool record(CommandHistory& history, std::unique_ptr<TerrainMapDeltaCmd> step, std::string& error);

        // What the store created on write, or a registered op's non-map data, in the same step (R86, R89)
        void addUndoHook(std::shared_ptr<terraincore::TerrainStoreUndoHook> hook);
        // (no edit in the editor makes one; reachesTile and sharesSamples do not look at them)
        void addLargeEdit(std::shared_ptr<terraincore::TerrainLargeEdit> edit);

        // Nothing changed: not worth a step
        bool empty() const { return maps.empty() && undoHooks.empty() && largeEdits.empty() && !ownMaps; }

        bool execute() override;
        void undo() override;

        std::string undoRefusal() const override;
        std::string redoRefusal() const override;
        std::vector<Touched> touchedPaths(bool undo) const override;
        // A World's tiles that another program changed and the stroke would be taken out of
        std::vector<StepFile> stepFiles(bool undo) const override;

        bool affectsStructure() const override { return false; }
        bool isNoOp() const override { return empty(); }
        std::string describe() const override;
        const char* typeName() const override { return "TerrainMapDeltaCmd"; }
        size_t memoryBytes() const override;
        std::string failure() const override { return lastError; }
        // The destructor frees bytes and strings; what a hook holds is not known here (S24 R8)
        bool releaseOffThread() const override { return undoHooks.empty() && largeEdits.empty() && !ownMaps; }

        // Whether the step is of this World (T4) and changes this tile of it
        bool isOf(Entity world) const { return entity == world; }
        bool reachesTile(const terraincore::TiledMapStore& world, terraincore::TileCoord tile) const;
        // What the step changes of that World, and whether it and steps that changed `samples` apply only
        // in their order: they change the same sample, or one is on a tile the other made or wrote whole
        void addSamples(const terraincore::TiledMapStore& world, TerrainStepSamples& samples) const;
        bool sharesSamples(const terraincore::TiledMapStore& world, const TerrainStepSamples& samples) const;

        // Tests: how many tiles the step holds, and how many of them stayed raw
        size_t tileCount() const;
        size_t rawTileCount() const;

    private:
        // sizeof is what R26 calls 32 bytes per tile: its origin locates it, and its size says
        // whether it is compressed
        struct Tile{
            int x = 0;
            int y = 0;
            std::vector<uint8_t> bytes;
        };

        struct MapDelta{
            terraincore::MapId map;
            std::string path;
            std::string id;
            terraincore::TexelRect bounds;
            int channels = 0;
            ColorFormat colorFormat = ColorFormat::RGBA;
            uint32_t generation = 0;
            std::vector<Tile> tiles;
        };

        std::string refusal() const;
        // Each sample the step changes, until `visit` answers false
        void forEachSample(const terraincore::TiledMapStore& world, const std::function<bool(terraincore::MapId, int, int)>& visit) const;
        bool applyXor(bool makesTiles);
        // The maps are bound to other files than before: what the refusal compares them with
        void noteBindings();
        // The terrain's maps as they are now: a World's store is made again when Play starts and stops
        void onStore(const std::function<void(terraincore::TerrainMapStore&)>& run);

        Project* project;
        uint32_t sceneId;
        Entity entity;
        Entity nameEntity;
        std::string verb;
        std::vector<MapDelta> maps;
        std::vector<std::shared_ptr<terraincore::TerrainStoreUndoHook>> undoHooks;
        std::vector<std::shared_ptr<terraincore::TerrainLargeEdit>> largeEdits;
        std::shared_ptr<TerrainOwnMaps> ownMaps;
        std::string lastError;
        // record's caller, who outlives the first execute: a refused step is gone with its reason
        std::string* firstError = nullptr;
        bool applied;
        // executed once: later executes are redos
        bool replayed = false;
        bool wasModified = false;
    };

}
