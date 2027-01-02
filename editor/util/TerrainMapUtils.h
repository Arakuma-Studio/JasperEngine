// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Project.h"
#include "asset/EditedAssetFiles.h"
#include "terrain/TerrainMapStore.h"
#include "util/TerrainMapFileWriter.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace jasperengine{
    struct TerrainComponent;
}

namespace jasperengine::editor{

    enum class TerrainMapTarget{
        HeightMap,
        BlendMap,
        DensityMap,
        HoleMap
    };

    // Names one editable map. "layer" picks the blend map or the foliage layer.
    struct TerrainMapRef{
        TerrainMapTarget target = TerrainMapTarget::HeightMap;
        int layer = 0;

        TerrainMapRef() = default;
        TerrainMapRef(TerrainMapTarget target, int layer = 0): target(target), layer(layer){}

        bool operator==(const TerrainMapRef& other) const{
            return target == other.target && layer == other.layer;
        }
    };

    // Inclusive texel bounds of what a stroke wrote.
    struct TerrainMapRegion{
        int minX = 0;
        int minY = 0;
        int maxX = -1;
        int maxY = -1;

        bool empty() const{
            return maxX < minX || maxY < minY;
        }

        int width() const{
            return empty() ? 0 : maxX - minX + 1;
        }

        int height() const{
            return empty() ? 0 : maxY - minY + 1;
        }

        bool fitsIn(int mapWidth, int mapHeight) const{
            return !empty() && minX >= 0 && minY >= 0 && maxX < mapWidth && maxY < mapHeight;
        }

        void merge(int x0, int y0, int x1, int y1){
            if (empty()){
                minX = x0;
                minY = y0;
                maxX = x1;
                maxY = y1;
                return;
            }
            minX = std::min(minX, x0);
            minY = std::min(minY, y0);
            maxX = std::max(maxX, x1);
            maxY = std::max(maxY, y1);
        }
    };

    // A whole map as a structural undo step keeps it (TerrainTextureEditCmd, T1 R28)
    struct TerrainMapSnapshot{
        bool empty = true;
        std::string path;
        std::string id;
        TextureFilter minFilter = TextureFilter::LINEAR;
        TextureFilter magFilter = TextureFilter::LINEAR;
        TextureWrap wrapU = TextureWrap::REPEAT;
        TextureWrap wrapV = TextureWrap::REPEAT;
        ColorFormat colorFormat = ColorFormat::RGBA;
        int width = 0;
        int height = 0;
        int channels = 0;
        std::vector<unsigned char> pixels;
    };

    // Terrain map storage shared by the terrain editor and its undo commands: both bind, read,
    // persist and refresh the same height, blend and foliage density maps.
    class TerrainMapUtils{

    public:
        // Null when a density map is asked for a foliage layer the terrain no longer has.
        static Texture* findTexture(TerrainComponent& terrain, const TerrainMapRef& ref);
        static std::string getPropertyName(const TerrainMapRef& ref);
        // The list a map lives in, empty when it is not in one. An indexed name alone does
        // not carry a newly created slot to a prefab instance.
        static std::string getContainerPropertyName(const TerrainMapRef& ref);
        static bool hasLoadedData(Texture& texture);
        static bool writeFile(Project* project, const std::string& relativePath, int width, int height, int channels, int bytesPerChannel, const std::vector<unsigned char>& pixels,
                              TerrainMapFileWriter::Reshape reshape = TerrainMapFileWriter::Reshape::None);
        static void refresh(SceneProject* sceneProject, Entity entity, const TerrainMapRef& ref);
        // The map's file is an asset (Unity's TerrainData): every other loaded terrain bound
        // to the same file takes the new content, a prefab's other instances included
        static void refreshSharing(Project* project, uint32_t sceneId, Entity entity, const TerrainMapRef& ref);

        static terraincore::MapId mapOfRef(const TerrainMapRef& ref);
        static TerrainMapRef refOfMap(terraincore::MapId map);

        // ---- the files the engine writes are named terrain_edit_* under terrain_maps/ (T1 R32)

        static std::string makeEditableTextureId(uint32_t sceneId, Entity entity, const TerrainMapRef& ref);
        static std::string makeEditableTexturePath(Project* project, uint32_t sceneId, Entity entity, const TerrainMapRef& ref);
        static bool isEditableTexturePath(const std::string& path);
        static bool isOwnedEditableTexturePath(const std::string& path, uint32_t sceneId, Entity entity, const TerrainMapRef& ref);

        static bool isScalarTarget(TerrainMapTarget target);
        static int expectedChannels(TerrainMapTarget target);
        static ColorFormat expectedFormat(TerrainMapTarget target);
        static void encodeHeightTexel(unsigned char* pixels, size_t texelIndex, int bytesPerChannel, float value);

        // A disk read of a map: a pending edit reaches the file first (T1 R30)
        static bool loadTextureDataFromPath(Project* project, const std::string& path, TextureData& data, bool toEdit = false);
        // The file's texels of an assigned image that is in memory in another way than in its file: smaller
        // (Max Size), or (not readable) in a format only the GPU reads. An edit of the map takes them. False when
        // the texture holds the file as it is, or no edit would read the file
        static bool readAssignedImage(Project* project, Texture& texture, bool readable, TextureData& data);
        // Whether the terrain has a map here: its texture, or the path of one whose file could not be read.
        // Texture::empty() takes the second for none (a failed load leaves no data and wants no other), and
        // what goes by that gives the map up or makes a blank one in its place
        static bool hasMap(const Texture& texture);
        // A map whose file could not be read: the terrain shows none, and its path is all there is of it
        static bool isUnread(const Texture& texture);
        // The map a file of the maps folder belongs to: a sidecar ("<map>.meta", which holds the map's GUID,
        // import settings and labels) goes with its map, the rest are maps themselves
        static std::string sidecarOwner(const std::string& filename);
        // Where the map files go that nothing names any more, for MAP_BACKUP_TIME
        static std::filesystem::path mapBackupDir(const Project& project);
        static constexpr std::chrono::hours MAP_BACKUP_TIME{24 * 30};
        static void moveToMapBackups(const Project& project, std::vector<std::filesystem::path> files);
        // " A copy is in <file>." when the backups hold a file of the map's name, else ""
        static std::string mapBackupNote(const Project& project, const std::string& mapPath);
        // The map's file is read once more, after a load that failed
        static void readAgain(SceneProject* sceneProject, Entity entity, const TerrainMapRef& ref);
        // The size of an assigned image's file, from its header; false for the terrain's own maps
        static bool assignedImageSize(Project* project, const Texture& texture, int& width, int& height);
        // hasLoadedData, after waiting for a load under way: an edit must not take a map still loading for none
        static bool loadNow(Texture& texture);
        // The texture bound to the file, with the pixels in the pool: the running editor never
        // depends on the file being current
        static bool setFileBackedTextureData(Project* project, Texture& texture, const std::string& relativePath, int width, int height, ColorFormat format, int channels, const std::vector<unsigned char>& pixels,
                                             TerrainMapFileWriter::Reshape reshape = TerrainMapFileWriter::Reshape::None);
        static void setOwnedTextureData(Texture& texture, const std::string& id, int width, int height, ColorFormat format, int channels, const std::vector<unsigned char>& pixels);
        static std::vector<unsigned char> copyTexturePixels(TextureData& data);
        static std::vector<unsigned char> convertTexturePixels(TextureData& data, TerrainMapTarget target);

        static TerrainMapSnapshot captureSnapshot(Project* project, Texture& texture, bool forcePixels);
        static bool snapshotsEqual(const TerrainMapSnapshot& a, const TerrainMapSnapshot& b);
        static void applySnapshotToTexture(Project* project, Texture& texture, const TerrainMapSnapshot& snapshot);

        // Heightmaps optionally start at the middle, so they can be raised or lowered
        static std::vector<unsigned char> makeInitialMapPixels(TerrainMapTarget target, int width, int height, bool heightMapStartAtMiddle);
        // Blend maps past the first only exist once a layer on them is painted
        static void ensureMapSlot(TerrainComponent& terrain, const TerrainMapRef& ref);
        // Whether ensureEditableMap would move this map to a file of the terrain's own, or convert it
        static bool needsEditableCopy(Texture& texture, uint32_t sceneId, Entity entity, const TerrainMapRef& ref);
        // The map in the format an edit writes, in a file this terrain owns. A generated or authored
        // file is copied on the first edit (R32), and a missing map is made. False, with the map as it
        // was, for one that could not be read: no undo step is made here to bring it back
        static bool ensureEditableMap(Project* project, SceneProject* sceneProject, Entity entity, const TerrainMapRef& ref, int resolution, bool heightMapStartAtMiddle);
    };

    // A map's file that an undo step names without holding its pixels (it could not be read, or is another
    // terrain's): while the step lives, no new map takes its name.
    // Any thread
    class TerrainMapFileHold{
    public:
        explicit TerrainMapFileHold(const std::string& path);
        ~TerrainMapFileHold();
        TerrainMapFileHold(const TerrainMapFileHold&) = delete;
        TerrainMapFileHold& operator=(const TerrainMapFileHold&) = delete;

        static bool holds(const std::string& filename);

    private:
        std::string filename;
    };

    // ---- The maps' files, for EditedAssetFiles (#1637)

    // The map files (absolute) with edits in the scene that are not on the disk yet
    void eachEditedTerrainMap(Project& project, SceneProject& sceneProject,
                              const std::function<void(const std::filesystem::path&, const EditedAssetFiles::AsRead&)>& visit);
    // The edits of the map of the file count as made on these bytes of it (Keep Mine)
    void noteTerrainMapFile(Project& project, const std::string& assetPath, std::span<const uint8_t> bytes);
    // The terrains showing the file read it again; its edits and their undo steps go. False, with the
    // edits kept, when it does not read
    bool reloadTerrainMapFile(Project& project, const std::string& assetPath);
    // A scene closes: the map files no other open scene shows, with their textures' ids, taken before
    // it goes and released after. Strokes that wait for the user's answer go with the scene
    std::map<std::filesystem::path, std::string> terrainMapsOnlyIn(Project& project, SceneProject& sceneProject);
    void releaseTerrainMaps(const std::map<std::filesystem::path, std::string>& maps);
    // The watcher's report of a map's file. The editor's own write is nothing new; a map without unsaved
    // edits takes the file, and the bar asks about one with them. False when the file does not read
    bool terrainMapFileChanged(Project& project, const std::filesystem::path& changed);

}
