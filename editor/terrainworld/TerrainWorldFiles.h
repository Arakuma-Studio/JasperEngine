// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// T4 R31, R48, R49, R52, R57: a Terrain World's folder in the project. Name.terrainworld/ holds
// manifest.yaml (its GUID, lattice and maps) and tiles/x_z.jtile; the tile set is the set of files
// present. The editor's source reads it for the runtime, and the editor flushes edited tiles back
// through the atomic writer at T1 R30's points. The overview is a cache under .jasperengine/.

#include "asset/EditedAssetFiles.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "terrain/world/TerrainTileFormat.h"
#include "terrain/world/TerrainWorldData.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class Project;
    struct SceneProject;

    // zstd both ways, level 9 (D7)
    terraincore::TileCodec terrainWorldEditorCodec();

    // The file of `folder` a name with a '/' says ("tiles/0_0.jtile"), in the system's separators: Windows
    // opens no such name below a folder in the long form (\\?\C:\..., how an export walks the assets)
    std::filesystem::path worldFilePath(const std::filesystem::path& folder, const std::string& name);
    // `inFile`: takes manifest.yaml as this editor writes it, without what the tiles add to `out`
    bool readWorldManifest(const std::filesystem::path& folder, terraincore::WorldManifest& out, std::string& error, std::string* inFile = nullptr);
    bool writeWorldManifest(const std::filesystem::path& folder, const terraincore::WorldManifest& manifest, std::string& error);
    // the tiles/x_z.jtile files present, in key order
    std::vector<terraincore::TileCoord> scanWorldTiles(const std::filesystem::path& folder);
    bool writeTileFile(const std::filesystem::path& folder, const terraincore::WorldTile& tile, std::string& error);
    bool removeTileFile(const std::filesystem::path& folder, terraincore::TileCoord tile, std::string& error);
    // R32: a tile file's encoded bytes as they are (an import's swap, its undo), atomically
    bool writeTileBytes(const std::filesystem::path& folder, terraincore::TileCoord tile, const std::string& bytes, std::string& error);
    // The same of a tile file kept elsewhere (an import's). On a full disk it still works where the two
    // folders share one: the kept file takes the tile's name. The kept file stays either way.
    bool placeTileFile(const std::filesystem::path& folder, terraincore::TileCoord tile, const std::filesystem::path& from, std::string& error);
    // Why `needed` more bytes do not fit on the disk of `folder`, in numbers; empty when they do or nobody knows
    std::string terrainWorldRoomProblem(const std::filesystem::path& folder, uintmax_t needed);
    // What that asks the disk with; a test puts its own here
    std::function<std::filesystem::space_info(const std::filesystem::path&)>& terrainWorldDiskSpace();
    // R27: T5's tree file of a tile (tiles/x_z.jetrees), atomically, or removed
    bool writeTreeBytes(const std::filesystem::path& folder, terraincore::TileCoord tile, const std::string& bytes, std::string& error);
    bool removeTreeFile(const std::filesystem::path& folder, terraincore::TileCoord tile, std::string& error);

    // What a create writes: its files and the folders it makes for them. A create that fails later takes
    // them back (takeBack), and nothing else: not a folder that was there, not one that holds another's file
    class NewWorldFolder {
    public:
        // Refuses a folder that exists
        bool begin(const std::filesystem::path& folder, std::string& error);
        // Before each file is written: its name in the folder
        void writes(const std::string& name) { files.insert(name); }
        const std::filesystem::path& path() const { return folder; }
        // Once nothing uses the world. Returns `error`, and with it the folder to delete by hand when it stays
        std::string takeBack(std::string error);

    private:
        std::filesystem::path folder;                   // empty: nothing to take back
        std::vector<std::filesystem::path> parents;     // the folders above it that were missing, innermost first
        std::set<std::string> files;
    };

    // R40, R43: a new world folder: manifest and every listed tile at the base height, with the
    // macro colour of these layer colours (terrainWorldLayerColours) when given, as the runtime
    // would derive it, so an undo that puts a tile back writes the bytes it had. Refuses a folder
    // that exists. One that fails takes back what it wrote; `made` says what a create that worked wrote.
    bool createWorldFolder(const std::filesystem::path& folder, terraincore::WorldManifest& manifest, const std::vector<terraincore::TileCoord>& tiles,
                           std::string& error, const std::vector<float>& layerColours = {}, int layerCount = 0, NewWorldFolder* made = nullptr);
    // R33: a new world folder of tiles made elsewhere (a converted Terrain), each with T5's tree file
    // when it has trees (tiles/x_z.jetrees, R27); the manifest last. Refuses a folder that exists,
    // and takes back what it wrote as createWorldFolder does.
    bool writeWorldFolder(const std::filesystem::path& folder, terraincore::WorldManifest& manifest,
                          const std::vector<std::shared_ptr<terraincore::WorldTile>>& tiles,
                          const std::map<uint32_t, std::vector<uint8_t>>& trees, std::string& error, NewWorldFolder* made = nullptr);

    // R52: the overview cache of a world and the fingerprint (tile names, sizes, times) it was made from
    std::filesystem::path worldOverviewCachePath(const std::filesystem::path& projectInternal, const std::string& guid);
    std::string worldTileFingerprint(const std::filesystem::path& folder);

    // The project folder of a world, for the editor's runtime
    class EditorWorldSource final : public TerrainWorldSource {
    public:
        EditorWorldSource(std::filesystem::path folder, std::filesystem::path projectInternal);
        bool manifest(terraincore::WorldManifest& out, std::string& error) override;
        std::string tilePath(terraincore::TileCoord tile) const override;
        std::string overviewPath() const override;
        std::string treePath(terraincore::TileCoord tile) const override;
        bool editable() const override { return true; }

        const std::filesystem::path& folder() const { return worldFolder; }
        std::filesystem::path overviewCache() const;

        // Another program's change of the world's files (#1637): whether these bytes of one of them (its
        // name in the folder) are those the runtime's edits were made on
        EditedAssetFiles::AsRead asRead(const TerrainWorldRuntime& runtime, const std::string& name) const;
        // The files with edits that are not on the disk yet
        std::vector<std::string> editedFiles(const TerrainWorldRuntime& runtime) const;
        // Keep Mine: the edits count as made on these bytes
        void keep(const std::string& name, std::span<const uint8_t> bytes);
        // The file has the edits now, or they are gone
        void settled(const std::string& name) { kept.erase(name); }
        // A tile's file is the one the world knows from here on: read at the start, written, or taken
        void noteTile(terraincore::TileCoord tile);
        // Whether another program wrote the tile's file since, known before the watcher reports it
        bool tileChanged(terraincore::TileCoord tile) const;
        // The runtime's manifest as it was read or last written: another one is an edit
        const std::string& manifestAsRead() const { return manifestText; }
        void noteManifest(std::string text);
        // manifest.yaml changed under the runtime: it starts again once nothing of it is unsaved
        bool stale = false;
        // manifest.yaml has to be written and was not
        bool manifestWaits = false;

    private:
        std::filesystem::path worldFolder;
        std::filesystem::path internal;
        std::string guid;
        std::string manifestText;
        // what the file had then: a map only the tiles name (#1647) is in the runtime's, not here
        std::string manifestInFile;
        // hashContent64 of the bytes Keep Mine was chosen for, by name
        std::map<std::string, uint64_t> kept;
        // each tile file's size and time as last noted, by TileCoord::key
        std::map<uint32_t, std::pair<uintmax_t, std::filesystem::file_time_type>> noted;
    };

    // T1 R30's forced flush points and its debounce, for every edit-mode world of every open scene
    class TerrainWorldFiles {
    public:
        static constexpr double DEBOUNCE_SECONDS = 1.0;
        // Writes every dirty tile, removed tiles, manifests and overview caches; false when a write failed
        static bool flushAll();
        // Once a frame: what has been quiet for the debounce
        static void update(Project& project, double nowSeconds);
        // One world now (an MCP call that reads files back)
        // unsaved, when given, gets each tile whose edits are in memory only (TileCoord::key), and why
        static bool flushWorld(TerrainWorldRuntime& runtime, std::string* error = nullptr, std::map<uint32_t, std::string>* unsaved = nullptr);
        // The same before `tiles` are replaced whole, which takes what is not saved of them: "" when all of
        // it is, else which one is not, why, and what to do
        static std::string flushBeforeReplacing(TerrainWorldRuntime& runtime, std::span<const terraincore::TileCoord> tiles);
    };

    // ---- The worlds' files, for EditedAssetFiles (#1637)

    // The files (absolute) of the scene's worlds with edits that are not on the disk yet
    void eachEditedWorldFile(SceneProject& sceneProject, const std::function<void(const std::filesystem::path&, const EditedAssetFiles::AsRead&)>& visit);
    // The edits of the file count as made on these bytes of it (Keep Mine)
    void noteWorldFile(const std::filesystem::path& file, std::span<const uint8_t> bytes);
    // The worlds of the file read it again; its edits and their undo steps go
    void reloadWorldFile(Project& project, const std::filesystem::path& file);
    // Whether the path is a file a world's folder holds: manifest.yaml, a tile or a tile's trees
    bool isWorldFile(const std::filesystem::path& file);
    // The undo steps that would put the file's old content, or a stroke on it, over what it has now. `tile`: the
    // one of a tile's file, whose strokes are found by the samples they changed
    void dropWorldFileSteps(Project& project, TerrainWorldRuntime& runtime, const std::filesystem::path& file, const terraincore::TileCoord* tile);
    // Whether undoing a stroke on the tile would change another program's version of it: its file changed, and
    // the tile is not in memory or was read since. (An older one in memory asks when it is written.)
    bool worldTileHasOthersChange(const TerrainWorldRuntime& runtime, const EditorWorldSource& source, terraincore::TileCoord tile);
    // The watcher's report of another program's change of one (removed ones too): what has no unsaved
    // edits takes the file, and the bar asks about what has
    void worldFileChanged(Project& project, const std::filesystem::path& file);

}
