// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "terrainworld/TerrainWorldFiles.h"

#include "Out.h"
#include "Project.h"
#include "asset/AssetFileWrite.h"
#include "command/CommandHandle.h"
#include "command/CommandHistory.h"
#include "command/type/TerrainMapDeltaCmd.h"
#include "io/AtomicFile.h"
#include "io/watch/FileWatchService.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrainworld/TerrainWorldTrees.h"
#include "util/AssetDatabase.h"
#include "util/ContentHash.h"
#include "util/FileUtils.h"

#include "yaml-cpp/yaml.h"
#include "zstd.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

namespace {

    bool writeAtomic(const fs::path& path, const std::string& bytes, io::Durability durability, std::string& error) {
        // S05 R10: the editor's own write, which the watcher does not report back as a change
        ScopedExpectedWrite expected(path);
        io::AtomicWriteOptions options;
        options.durability = durability;
        options.skipIfUnchanged = true;
        const io::WriteResult result = io::writeFileAtomic(path, bytes, options);
        if (!result.ok()) {
            error = result.message.empty() ? "could not write " + path.string() : result.message;
            return false;
        }
        expected.reported(path);
        return true;
    }

    bool readWorldFile(const fs::path& path, std::string& out) {
        std::ifstream file(path, std::ios::binary);
        if (!file) return false;
        std::ostringstream text;
        text << file.rdbuf();
        out = text.str();
        return true;
    }

    std::string worldHex64(uint64_t value) {
        char text[17];
        std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
        return text;
    }

    bool parseTileName(const std::string& name, terraincore::TileCoord& out) {
        int x = 0, z = 0;
        char tail[8] = {};
        if (std::sscanf(name.c_str(), "%d_%d.jtil%1s", &x, &z, tail) != 3 || std::string(tail) != "e") return false;
        const terraincore::TileCoord coord(x, z);
        if (!coord.addressable() || terrainWorldTileName(coord) != "tiles/" + name) return false;
        out = coord;
        return true;
    }

    // A map a tile holds is one of the world's, whatever manifest.yaml says: until #1647 one made in
    // the editor (a first hole) never got there
    void addTileMaps(std::span<const uint8_t> file, terraincore::WorldMaps& maps) {
        terraincore::TileHeader header;
        if (parseTileHeader(file, header) != terraincore::TileError::None) return;
        for (const terraincore::TileSectionEntry& section : header.sections) {
            const int count = static_cast<int>(std::min<uint32_t>(section.index, 63)) + 1;
            if (section.id == terraincore::TILE_SECTION_HOLE) maps.hasHoles = true;
            if (section.id == terraincore::TILE_SECTION_DENSITY) maps.densityMaps = std::max(maps.densityMaps, count);
            if (section.id != terraincore::TILE_SECTION_BLEND || count > 3) continue;
            // (what a made blend map is where a tile has none: no layer, opaque)
            for (; maps.blendMaps < count; maps.blendMaps++) maps.blendFill[maps.blendMaps][3] = 1.0f;
        }
    }

    // the editor's runtimes of worlds that are files here, out of Play (Play never writes, R31)
    template<typename F>
    void forEachEditableWorld(F&& fn) {
        TerrainWorldSystem::forEachRuntime([&](TerrainWorldRuntime& runtime) {
            if (runtime.playing() || !runtime.started() || !runtime.source().editable()) return;
            auto* source = dynamic_cast<EditorWorldSource*>(&runtime.source());
            if (source) fn(runtime, *source);
        });
    }

    constexpr const char* WORLD_MANIFEST_NAME = "manifest.yaml";

    bool sameTileMap(const terraincore::TileMap& a, const terraincore::TileMap& b) {
        return a.bytes == b.bytes && (a.empty() || (a.width == b.width && a.channels == b.channels && a.bitsPerChannel == b.bitsPerChannel));
    }

    bool sameTileMaps(const std::vector<terraincore::TileMap>& a, const std::vector<terraincore::TileMap>& b) {
        static const terraincore::TileMap none;
        for (size_t i = 0; i < std::max(a.size(), b.size()); i++) {
            if (!sameTileMap(i < a.size() ? a[i] : none, i < b.size() ? b[i] : none)) return false;
        }
        return true;
    }

    // What a tile is painted with; the rest of it is derived from that
    bool sameTile(const terraincore::WorldTile& a, const terraincore::WorldTile& b) {
        return sameTileMap(a.height, b.height) && sameTileMap(a.holes, b.holes) && sameTileMaps(a.blend, b.blend) && sameTileMaps(a.density, b.density);
    }

    // A world of the file and the file's name in its folder
    template<typename F>
    void forEachWorldOfFile(const fs::path& file, F&& fn) {
        const fs::path normal = file.lexically_normal();
        forEachEditableWorld([&](TerrainWorldRuntime& runtime, EditorWorldSource& source) {
            const fs::path name = normal.lexically_relative(source.folder().lexically_normal());
            if (!name.empty() && *name.begin() != "..") fn(runtime, source, FileUtils::pathToGenericUtf8(name));
        });
    }

    bool parseTilePath(const std::string& name, terraincore::TileCoord& out) {
        return name.rfind("tiles/", 0) == 0 && parseTileName(name.substr(6), out);
    }

    // The world reads a file again that has no unsaved edits, or none any more
    void takeWorldTile(Project& project, TerrainWorldRuntime& runtime, EditorWorldSource& source, const fs::path& file, terraincore::TileCoord tile) {
        std::error_code ec;
        source.settled(terrainWorldTileName(tile));
        source.noteTile(tile);
        runtime.dropEdits(tile, fs::is_regular_file(file, ec));
        dropWorldFileSteps(project, runtime, file, &tile);
    }

    // The strokes of a step on this World, those in a group too
    void addWorldStrokes(const Command& command, Entity world, std::vector<const TerrainMapDeltaCmd*>& strokes) {
        const auto* stroke = dynamic_cast<const TerrainMapDeltaCmd*>(&command);
        if (stroke && stroke->isOf(world)) strokes.push_back(stroke);
        for (const Command* part : command.parts()) addWorldStrokes(*part, world, strokes);
    }

    // The tiles of the world in `folder` that a step writes whole (Import Heightmap, Add and Remove Tiles)
    void addWorldTiles(const std::vector<Command::Touched>& touched, const fs::path& folder, TerrainStepSamples& samples) {
        for (const Command::Touched& one : touched) {
            terraincore::TileCoord tile;
            if (parseTilePath(FileUtils::pathToGenericUtf8(one.path.lexically_normal().lexically_relative(folder)), tile)) samples.addTile(tile);
        }
    }

    std::map<const TerrainWorldRuntime*, double>& dirtySince() {
        static std::map<const TerrainWorldRuntime*, double> since;
        return since;
    }

}

void jasperengine::editor::dropWorldFileSteps(Project& project, TerrainWorldRuntime& runtime, const fs::path& file, const terraincore::TileCoord* tile) {
    const auto* source = dynamic_cast<const EditorWorldSource*>(&runtime.source());
    if (!source) return;
    const fs::path folder = source->folder().lexically_normal();
    for (SceneProject* sceneProject : project.getScenesAndPrefabStages()) {
        CommandHistory* history = sceneProject->scene == runtime.getScene() ? CommandHandle::find(sceneProject->id) : nullptr;
        if (!history) continue;
        // A step that goes leaves its samples on the other tiles as they are. A stroke under it (over it,
        // of the redo steps) that changes one of them no longer applies, and goes too
        const size_t dropped = history->dropChainedSteps([&]() -> std::function<bool(Command&)> {
            return [&, gone = std::make_shared<TerrainStepSamples>()](Command& command) {
                std::vector<const TerrainMapDeltaCmd*> strokes;
                addWorldStrokes(command, runtime.getEntity(), strokes);
                const std::vector<Command::Touched> touched = command.touchedPaths(false);
                const bool goes = std::any_of(strokes.begin(), strokes.end(), [&](const TerrainMapDeltaCmd* stroke) {
                                      return (tile && stroke->reachesTile(runtime.store(), *tile)) || stroke->sharesSamples(runtime.store(), *gone);
                                  }) || std::any_of(touched.begin(), touched.end(), [&file](const Command::Touched& one) { return one.path == file; });
                if (goes) {
                    for (const TerrainMapDeltaCmd* stroke : strokes) stroke->addSamples(runtime.store(), *gone);
                    addWorldTiles(touched, folder, *gone);
                }
                return goes;
            };
        });
        if (dropped > 0) {
            Out::info("Terrain World file \"%s\" changed on disk: %zu undo step%s of the old content dropped.",
                      FileUtils::pathToGenericUtf8(file.filename()).c_str(), dropped, dropped == 1 ? "" : "s");
        }
    }
}

terraincore::TileCodec jasperengine::editor::terrainWorldEditorCodec() {
    terraincore::TileCodec codec = terrainWorldDecodeCodec();
    codec.compress = [](std::span<const uint8_t> in, int level, std::vector<uint8_t>& out) {
        out.resize(ZSTD_compressBound(in.size()));
        const size_t written = ZSTD_compress(out.data(), out.size(), in.data(), in.size(), level);
        if (ZSTD_isError(written)) return false;
        out.resize(written);
        return true;
    };
    return codec;
}

std::vector<terraincore::TileCoord> jasperengine::editor::scanWorldTiles(const fs::path& folder) {
    std::vector<terraincore::TileCoord> tiles;
    std::error_code ec;
    for (fs::directory_iterator it(folder / "tiles", fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        terraincore::TileCoord coord;
        if (parseTileName(it->path().filename().string(), coord)) tiles.push_back(coord);
    }
    std::sort(tiles.begin(), tiles.end(), [](terraincore::TileCoord a, terraincore::TileCoord b) { return a.key() < b.key(); });
    return tiles;
}

static std::string worldManifestText(const terraincore::WorldManifest& manifest) {
    YAML::Emitter out;
    out << YAML::BeginMap;
    out << YAML::Key << "formatVersion" << YAML::Value << manifest.formatVersion;
    out << YAML::Key << "guid" << YAML::Value << manifest.guid;
    out << YAML::Key << "tileQuads" << YAML::Value << manifest.lattice.tileQuads;
    out << YAML::Key << "spacing" << YAML::Value << manifest.lattice.spacing;
    out << YAML::Key << "overviewStride" << YAML::Value << manifest.lattice.overviewStride;
    out << YAML::Key << "blendQuads" << YAML::Value << manifest.lattice.blendQuadCount();
    out << YAML::Key << "holeTexels" << YAML::Value << manifest.lattice.holeSide();
    out << YAML::Key << "densityTexels" << YAML::Value << manifest.lattice.densitySide();
    out << YAML::Key << "maxHeight" << YAML::Value << manifest.maps.maxHeight;
    out << YAML::Key << "baseHeight" << YAML::Value << static_cast<int>(manifest.maps.baseHeight);
    out << YAML::Key << "blendMaps" << YAML::Value << manifest.maps.blendMaps;
    if (manifest.maps.blendMaps > 0) {
        out << YAML::Key << "blendFill" << YAML::Value << YAML::BeginSeq;
        for (int i = 0; i < manifest.maps.blendMaps; i++) {
            out << YAML::Flow << YAML::BeginSeq;
            for (float channel : manifest.maps.blendFill[i]) out << channel;
            out << YAML::EndSeq;
        }
        out << YAML::EndSeq;
    }
    out << YAML::Key << "hasHoles" << YAML::Value << manifest.maps.hasHoles;
    out << YAML::Key << "densityMaps" << YAML::Value << manifest.maps.densityMaps;
    out << YAML::Key << "layerHash" << YAML::Value << worldHex64(manifest.layerHash);
    out << YAML::EndMap;
    std::string text = out.c_str();
    text += "\n";
    return text;
}

// What manifest.yaml says: all but the tiles
static bool parseWorldManifest(const std::string& text, terraincore::WorldManifest& manifest, std::string& error) {
    try {
        const YAML::Node root = YAML::Load(text);
        manifest.formatVersion = root["formatVersion"].as<uint32_t>(1);
        if (manifest.formatVersion > terraincore::WORLD_FORMAT_VERSION) {
            // S03 R23: a newer world is not opened, so nothing overwrites what this build cannot read
            error = "manifest.yaml was made by a newer version of the editor (format " + std::to_string(manifest.formatVersion) + ")";
            return false;
        }
        manifest.guid = root["guid"].as<std::string>("");
        terraincore::WorldLattice& lattice = manifest.lattice;
        lattice.tileQuads = root["tileQuads"].as<int>(512);
        lattice.spacing = root["spacing"].as<float>(1.0f);
        lattice.overviewStride = root["overviewStride"].as<int>(16);
        lattice.blendQuads = root["blendQuads"].as<int>(0);
        lattice.holeTexels = root["holeTexels"].as<int>(0);
        lattice.densityTexels = root["densityTexels"].as<int>(0);
        terraincore::WorldMaps& maps = manifest.maps;
        maps.maxHeight = root["maxHeight"].as<float>(100.0f);
        maps.baseHeight = static_cast<uint16_t>(std::clamp(root["baseHeight"].as<int>(0), 0, 65535));
        maps.blendMaps = std::clamp(root["blendMaps"].as<int>(0), 0, 3);
        if (const YAML::Node fills = root["blendFill"]; fills && fills.IsSequence()) {
            for (size_t i = 0; i < fills.size() && i < 8; i++) {
                for (size_t c = 0; c < 4 && c < fills[i].size(); c++) maps.blendFill[i][c] = fills[i][c].as<float>(0.0f);
            }
        }
        maps.hasHoles = root["hasHoles"].as<bool>(false);
        maps.densityMaps = std::clamp(root["densityMaps"].as<int>(0), 0, 64);
        manifest.layerHash = std::stoull(root["layerHash"].as<std::string>("0"), nullptr, 16);
    } catch (const std::exception& exception) {
        error = std::string("manifest.yaml could not be read: ") + exception.what();
        return false;
    }
    std::string why;
    if (!terraincore::validateLattice(manifest.lattice, &why)) {
        error = "manifest.yaml: " + why;
        return false;
    }
    return true;
}

fs::path jasperengine::editor::worldFilePath(const fs::path& folder, const std::string& name) {
    return (folder / name).make_preferred();
}

bool jasperengine::editor::readWorldManifest(const fs::path& folder, terraincore::WorldManifest& out, std::string& error, std::string* inFile) {
    std::string text;
    if (!readWorldFile(folder / "manifest.yaml", text)) {
        error = "the world has no manifest.yaml: " + folder.string();
        return false;
    }
    terraincore::WorldManifest manifest;
    if (!parseWorldManifest(text, manifest, error)) return false;
    if (inFile) *inFile = worldManifestText(manifest);
    // R48: the tiles are the files present; their min and max from each one's own pyramid
    const uint32_t only[] = {terraincore::TILE_SECTION_MINMAX, terraincore::TILE_SECTION_EDGE};
    const terraincore::TileCodec codec = terrainWorldDecodeCodec();
    for (const terraincore::TileCoord& tile : scanWorldTiles(folder)) {
        terraincore::WorldTileInfo info;
        info.coord = tile;
        std::string bytes;
        terraincore::WorldTile data;
        if (readWorldFile(worldFilePath(folder, terrainWorldTileName(tile)), bytes)) {
            const std::span<const uint8_t> file(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
            if (decodeTile(file, codec, data, only) == terraincore::TileError::None && !data.minMax.empty()) {
                const terraincore::TileMinMax whole = tileNodeMinMax(data, manifest.lattice, manifest.lattice.tileLevel(), 0, 0);
                info.minHeight = whole.min;
                info.maxHeight = whole.max;
                manifest.skirtDepth = std::max(manifest.skirtDepth, data.skirtDepth);
            }
            addTileMaps(file, manifest.maps);
        }
        std::error_code ec;
        info.trees = fs::is_regular_file(worldFilePath(folder, terrainWorldTreeName(tile)), ec);
        manifest.tiles.push_back(info);
    }
    out = std::move(manifest);
    return true;
}

bool jasperengine::editor::writeWorldManifest(const fs::path& folder, const terraincore::WorldManifest& manifest, std::string& error) {
    return writeAtomic(folder / "manifest.yaml", worldManifestText(manifest), io::Durability::Document, error);
}

static bool encodeTileFile(const terraincore::WorldTile& tile, std::vector<uint8_t>& bytes, std::string& error) {
    terraincore::TileEncodeOptions options;
    options.level = 9;
    return encodeTile(tile, terrainWorldEditorCodec(), options, bytes, &error);
}

bool jasperengine::editor::writeTileFile(const fs::path& folder, const terraincore::WorldTile& tile, std::string& error) {
    std::vector<uint8_t> bytes;
    if (!encodeTileFile(tile, bytes, error)) return false;
    return writeAtomic(folder / terrainWorldTileName(tile.coord), std::string(bytes.begin(), bytes.end()), io::Durability::Document, error);
}

std::function<fs::space_info(const fs::path&)>& jasperengine::editor::terrainWorldDiskSpace() {
    static std::function<fs::space_info(const fs::path&)> space = [](const fs::path& folder) {
        std::error_code ec;
        return fs::space(folder, ec);
    };
    return space;
}

std::string jasperengine::editor::terrainWorldRoomProblem(const fs::path& folder, uintmax_t needed) {
    // (an error gives the largest number for each; a disk of no size at all is a mount that does not say)
    const fs::space_info space = terrainWorldDiskSpace()(folder);
    const uintmax_t free = space.available;
    if (space.capacity == 0 || free >= needed) return std::string();
    const auto megabytes = [](uintmax_t bytes) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        return std::string(text);
    };
    return "the disk is too full: the new tiles, and the old ones kept for undo, need up to " + megabytes(needed) + " and " + megabytes(free) +
           " are free. Free some space, then import again";
}

bool jasperengine::editor::writeTileBytes(const fs::path& folder, terraincore::TileCoord tile, const std::string& bytes, std::string& error) {
    return writeAtomic(folder / terrainWorldTileName(tile), bytes, io::Durability::Document, error);
}

bool jasperengine::editor::placeTileFile(const fs::path& folder, terraincore::TileCoord tile, const fs::path& from, std::string& error) {
    const fs::path target = folder / terrainWorldTileName(tile);
    std::error_code ec;
    const uintmax_t size = fs::file_size(from, ec);
    if (ec) {
        error = "the kept tile " + FileUtils::pathToUtf8(from) + " is gone";
        return false;
    }
    // (moving one name of a file over its other name does nothing)
    if (fs::equivalent(from, target, ec)) return true;
    std::string bytes;
    if (!readWorldFile(from, bytes) || bytes.size() != size) {
        error = "the kept tile " + FileUtils::pathToUtf8(from) + " could not be read";
        return false;
    }
    if (writeTileBytes(folder, tile, bytes, error)) return true;
    // No room for a second copy, say: the kept file itself takes the name. Not the first choice: until the
    // tile is written again, what another program writes into it would be in the kept file too.
    const fs::path temp = io::makeTemporarySiblingPath(target);
    fs::create_hard_link(from, temp, ec);
    if (ec) return false;
    ScopedExpectedWrite expected(target);
    if (!io::publishFile(temp, target).ok()) return false;
    expected.reported(target);
    error.clear();
    return true;
}

bool jasperengine::editor::writeTreeBytes(const fs::path& folder, terraincore::TileCoord tile, const std::string& bytes, std::string& error) {
    return writeAtomic(folder / terrainWorldTreeName(tile), bytes, io::Durability::Document, error);
}

bool jasperengine::editor::removeTreeFile(const fs::path& folder, terraincore::TileCoord tile, std::string& error) {
    const fs::path path = folder / terrainWorldTreeName(tile);
    ScopedExpectedWrite expected(path);
    std::error_code ec;
    fs::remove(path, ec);
    if (ec) {
        error = "could not remove " + path.string() + ": " + ec.message();
        return false;
    }
    expected.reportedRemoved(path);
    return true;
}

bool jasperengine::editor::removeTileFile(const fs::path& folder, terraincore::TileCoord tile, std::string& error) {
    const fs::path path = folder / terrainWorldTileName(tile);
    ScopedExpectedWrite expected(path);
    std::error_code ec;
    fs::remove(path, ec);
    if (ec) {
        error = "could not remove " + path.string() + ": " + ec.message();
        return false;
    }
    expected.reportedRemoved(path);
    return true;
}

bool NewWorldFolder::begin(const fs::path& path, std::string& error) {
    *this = NewWorldFolder();
    std::error_code ec;
    if (fs::exists(path, ec)) {
        error = "a file or folder is already at " + path.string();
        return false;
    }
    folder = path;
    for (fs::path parent = path.parent_path(); parent.has_relative_path() && !fs::exists(parent, ec); parent = parent.parent_path()) parents.push_back(parent);
    return true;
}

std::string NewWorldFolder::takeBack(std::string error) {
    const NewWorldFolder made = std::move(*this);
    *this = NewWorldFolder();
    std::error_code ec;
    if (!made.folder.empty() && fs::exists(made.folder, ec)) {
        ScopedExpectedWrite expected(made.folder, true);
        std::string why;
        std::set<fs::path> folders;
        // in the names' order the manifest goes first: what stays when a tile cannot be removed is no world
        for (const std::string& name : made.files) {
            const fs::path path = worldFilePath(made.folder, name);
            if (path.parent_path() != made.folder) folders.insert(path.parent_path());
            if (!fs::exists(path, ec)) continue;
            if (FileUtils::removePath(path, ec)) expected.reportedRemoved(path);
            else if (why.empty()) why = ec.message();
        }
        // (a folder goes only when it is empty: another's file keeps it)
        for (const fs::path& path : folders) FileUtils::removePath(path, ec);
        FileUtils::removePath(made.folder, ec);
        if (fs::exists(made.folder, ec)) {
            while (!error.empty() && error.back() == '.') error.pop_back();
            const std::string path = made.folder.string();
            return error + (why.empty() ? "; " + path + " holds files this did not make, so it stays: move them out and delete it before you try again"
                                        : "; " + path + " could not be removed (" + why + "): delete it before you try again");
        }
        expected.reportedRemoved(made.folder);
    }
    for (const fs::path& parent : made.parents) {
        if (!fs::exists(parent, ec)) continue;
        if (!FileUtils::removePath(parent, ec)) break;
        FileUtils::reportRemoved(parent);
    }
    return error;
}

bool jasperengine::editor::createWorldFolder(const fs::path& folder, terraincore::WorldManifest& manifest, const std::vector<terraincore::TileCoord>& tiles, std::string& error,
                                             const std::vector<float>& layerColours, int layerCount, NewWorldFolder* made) {
    NewWorldFolder own;
    NewWorldFolder& writing = made ? *made : own;
    if (!writing.begin(folder, error)) return false;
    if (manifest.guid.empty()) manifest.guid = AssetDatabase::generateGuid();
    manifest.tiles.clear();
    // the tiles first and the manifest last: a folder without a manifest is not yet a world
    for (const terraincore::TileCoord& coord : tiles) {
        terraincore::WorldTile tile;
        initTile(tile, manifest.lattice, coord, manifest.maps.baseHeight);
        if (!layerColours.empty()) buildOverviewColour(tile, manifest.lattice, layerColours, layerCount);
        writing.writes(terrainWorldTileName(coord));
        if (!writeTileFile(folder, tile, error)) {
            error = writing.takeBack(error);
            return false;
        }
        manifest.tiles.push_back(terraincore::WorldTileInfo{coord, manifest.maps.baseHeight, manifest.maps.baseHeight});
    }
    writing.writes(WORLD_MANIFEST_NAME);
    if (writeWorldManifest(folder, manifest, error)) return true;
    error = writing.takeBack(error);
    return false;
}

bool jasperengine::editor::writeWorldFolder(const fs::path& folder, terraincore::WorldManifest& manifest, const std::vector<std::shared_ptr<terraincore::WorldTile>>& tiles,
                                            const std::map<uint32_t, std::vector<uint8_t>>& trees, std::string& error, NewWorldFolder* made) {
    NewWorldFolder own;
    NewWorldFolder& writing = made ? *made : own;
    if (!writing.begin(folder, error)) return false;
    if (manifest.guid.empty()) manifest.guid = AssetDatabase::generateGuid();
    manifest.tiles.clear();
    // the tiles first and the manifest last: a folder without a manifest is not yet a world
    for (const std::shared_ptr<terraincore::WorldTile>& tile : tiles) {
        writing.writes(terrainWorldTileName(tile->coord));
        if (!writeTileFile(folder, *tile, error)) {
            error = writing.takeBack(error);
            return false;
        }
        terraincore::WorldTileInfo info;
        info.coord = tile->coord;
        const terraincore::TileMinMax whole = tileNodeMinMax(*tile, manifest.lattice, manifest.lattice.tileLevel(), 0, 0);
        info.minHeight = whole.min;
        info.maxHeight = whole.max;
        const auto treeFile = trees.find(tile->coord.key());
        if (treeFile != trees.end()) {
            writing.writes(terrainWorldTreeName(tile->coord));
            if (!writeAtomic(folder / terrainWorldTreeName(tile->coord), std::string(treeFile->second.begin(), treeFile->second.end()), io::Durability::Document, error)) {
                error = writing.takeBack(error);
                return false;
            }
            info.trees = true;
        }
        manifest.skirtDepth = std::max(manifest.skirtDepth, tile->skirtDepth);
        manifest.tiles.push_back(info);
    }
    writing.writes(WORLD_MANIFEST_NAME);
    if (writeWorldManifest(folder, manifest, error)) return true;
    error = writing.takeBack(error);
    return false;
}

fs::path jasperengine::editor::worldOverviewCachePath(const fs::path& projectInternal, const std::string& guid) {
    return projectInternal / "cache" / "terrainworld" / guid / "overview.jtile";
}

std::string jasperengine::editor::worldTileFingerprint(const fs::path& folder) {
    std::string text;
    std::error_code ec;
    for (const terraincore::TileCoord& tile : scanWorldTiles(folder)) {
        const fs::path path = folder / terrainWorldTileName(tile);
        const auto size = fs::file_size(path, ec);
        const auto time = fs::last_write_time(path, ec).time_since_epoch().count();
        text += terrainWorldTileName(tile) + ":" + std::to_string(size) + ":" + std::to_string(static_cast<long long>(time)) + "\n";
    }
    return text;
}

EditorWorldSource::EditorWorldSource(fs::path folder, fs::path projectInternal): worldFolder(std::move(folder)), internal(std::move(projectInternal)) {}

bool EditorWorldSource::manifest(terraincore::WorldManifest& out, std::string& error) {
    if (!readWorldManifest(worldFolder, out, error, &manifestInFile)) return false;
    guid = out.guid;
    manifestText = worldManifestText(out);
    noted.clear();
    for (const terraincore::WorldTileInfo& tile : out.tiles) noteTile(tile.coord);
    return true;
}

void EditorWorldSource::noteManifest(std::string text) {
    manifestInFile = text;
    manifestText = std::move(text);
    settled(WORLD_MANIFEST_NAME);
}

void EditorWorldSource::keep(const std::string& name, std::span<const uint8_t> bytes) {
    kept[name] = hashContent64(bytes.data(), bytes.size());
}

void EditorWorldSource::noteTile(terraincore::TileCoord tile) {
    const fs::path file = worldFolder / terrainWorldTileName(tile);
    std::error_code ec;
    if (fs::is_regular_file(file, ec)) noted[tile.key()] = {fs::file_size(file, ec), fs::last_write_time(file, ec)};
    else noted.erase(tile.key());
}

bool EditorWorldSource::tileChanged(terraincore::TileCoord tile) const {
    const fs::path file = worldFolder / terrainWorldTileName(tile);
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return false;
    const auto known = noted.find(tile.key());
    return known == noted.end() || known->second != std::make_pair(fs::file_size(file, ec), fs::last_write_time(file, ec));
}

std::vector<std::string> EditorWorldSource::editedFiles(const TerrainWorldRuntime& runtime) const {
    std::vector<std::string> names;
    for (const terraincore::TileCoord& tile : runtime.editedFiles()) names.push_back(terrainWorldTileName(tile));
    if (worldManifestText(runtime.manifest()) != manifestText) names.push_back(WORLD_MANIFEST_NAME);
    return names;
}

EditedAssetFiles::AsRead EditorWorldSource::asRead(const TerrainWorldRuntime& runtime, const std::string& name) const {
    std::shared_ptr<const terraincore::WorldTile> base;
    terraincore::TileCoord tile;
    if (parseTilePath(name, tile)) base = runtime.fileBase(tile);
    const auto keptBytes = kept.find(name);
    const bool isKept = keptBytes != kept.end();
    return [base, name, isKept, hash = isKept ? keptBytes->second : 0, manifest = manifestInFile](std::span<const uint8_t> bytes) {
        if (isKept && hashContent64(bytes.data(), bytes.size()) == hash) return true;
        if (name == WORLD_MANIFEST_NAME) {
            terraincore::WorldManifest onDisk;
            std::string why;
            return parseWorldManifest(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()), onDisk, why) && worldManifestText(onDisk) == manifest;
        }
        terraincore::WorldTile onDisk;
        return base && decodeTile(bytes, terrainWorldDecodeCodec(), onDisk) == terraincore::TileError::None && sameTile(onDisk, *base);
    };
}

std::string EditorWorldSource::tilePath(terraincore::TileCoord tile) const {
    return (worldFolder / terrainWorldTileName(tile)).string();
}

std::string EditorWorldSource::treePath(terraincore::TileCoord tile) const {
    return (worldFolder / terrainWorldTreeName(tile)).string();
}

fs::path EditorWorldSource::overviewCache() const {
    return worldOverviewCachePath(internal, guid.empty() ? std::string("unknown") : guid);
}

std::string EditorWorldSource::overviewPath() const {
    // R52: the cache stands while the tiles it was made from do; else the runtime assembles it
    std::string stamp;
    const fs::path cache = overviewCache();
    fs::path fingerprint = cache;
    fingerprint.replace_extension(".fingerprint");
    if (!readWorldFile(fingerprint, stamp) || stamp != worldTileFingerprint(worldFolder)) return std::string();
    return cache.string();
}

bool TerrainWorldFiles::flushWorld(TerrainWorldRuntime& runtime, std::string* error, std::map<uint32_t, std::string>* unsaved) {
    auto* source = dynamic_cast<EditorWorldSource*>(&runtime.source());
    if (!source || runtime.playing()) return true;
    runtime.settleEdits();
    bool ok = true;
    std::string why;
    // (a file another program changed is not written over: the bar asks, and the edit waits)
    EditedAssetFiles& files = EditedAssetFiles::get();
    for (const terraincore::TileCoord& tile : runtime.takeRemovedFiles()) {
        const std::string name = terrainWorldTileName(tile);
        if (files.askIfChanged(source->folder() / name, source->asRead(runtime, name))) {
            runtime.keepUnwritten(tile);
            why = name + ": another program changed the file";
            if (unsaved) (*unsaved)[tile.key()] = "another program changed the file";
            ok = false;
        } else if (removeTileFile(source->folder(), tile, why)) {
            source->settled(name);
            source->noteTile(tile);
            runtime.releaseFlushed(tile);
        } else {
            ok = false;
            if (unsaved) (*unsaved)[tile.key()] = why;
            Out::error("Terrain World: %s", why.c_str());
        }
    }
    bool wroteTiles = false;
    for (const terraincore::TileCoord& tile : runtime.takeDirtyFiles()) {
        std::shared_ptr<const terraincore::WorldTile> data = runtime.resident(tile);
        if (!data) continue;
        const std::string name = terrainWorldTileName(tile);
        std::vector<uint8_t> bytes;
        const EditedAssetFiles::Written written = encodeTileFile(*data, bytes, why)
            ? files.write(source->folder() / name, bytes, source->asRead(runtime, name), &why)
            : EditedAssetFiles::Written::Failed;
        if (written == EditedAssetFiles::Written::Yes) {
            source->settled(name);
            source->noteTile(tile);
            runtime.releaseFlushed(tile);
            wroteTiles = true;
            continue;
        }
        ok = false;
        if (unsaved) (*unsaved)[tile.key()] = why;
        if (written == EditedAssetFiles::Written::Changed) {
            runtime.keepUnwritten(tile);
        } else {
            // stays dirty and is tried again at the next flush (T1 R31)
            runtime.changed(tile);
            Out::error("Terrain World: tile (%i, %i) could not be saved: %s", tile.x, tile.z, why.c_str());
        }
    }
    std::string manifest = worldManifestText(runtime.manifest());
    if (manifest != source->manifestAsRead()) {
        const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(manifest.data()), manifest.size());
        switch (files.write(source->folder() / WORLD_MANIFEST_NAME, bytes, source->asRead(runtime, WORLD_MANIFEST_NAME), &why)) {
            case EditedAssetFiles::Written::Yes:
                source->noteManifest(std::move(manifest));
                source->manifestWaits = false;
                break;
            case EditedAssetFiles::Written::Changed:
                source->manifestWaits = true;
                ok = false;
                break;
            case EditedAssetFiles::Written::Failed:
                source->manifestWaits = true;
                ok = false;
                Out::error("Terrain World: %s", why.c_str());
                break;
        }
    }
    // (the overview of tiles that are not on the disk is nobody's cache)
    if (!runtime.hasDirtyFiles() && (runtime.overviewNeedsSave() || wroteTiles)) {
        std::vector<uint8_t> bytes;
        if (!runtime.getOverview().empty() &&
            encodeOverview(runtime.getOverview(), runtime.lattice(), terrainWorldEditorCodec(), 3, bytes, &why)) {
            const fs::path cache = source->overviewCache();
            fs::path fingerprint = cache;
            fingerprint.replace_extension(".fingerprint");
            if (writeAtomic(cache, std::string(bytes.begin(), bytes.end()), io::Durability::Cache, why) &&
                writeAtomic(fingerprint, worldTileFingerprint(source->folder()), io::Durability::Cache, why)) {
                runtime.overviewSaved();
            }
        }
    }
    if (!ok && error) *error = why;
    return ok;
}

std::string TerrainWorldFiles::flushBeforeReplacing(TerrainWorldRuntime& runtime, std::span<const terraincore::TileCoord> tiles) {
    std::map<uint32_t, std::string> unsaved;
    flushWorld(runtime, nullptr, &unsaved);
    for (const terraincore::TileCoord& tile : tiles) {
        const auto it = unsaved.find(tile.key());
        if (it == unsaved.end()) continue;
        const auto* source = dynamic_cast<const EditorWorldSource*>(&runtime.source());
        const bool asks = source && EditedAssetFiles::get().waiting().count((source->folder() / terrainWorldTileName(tile)).lexically_normal()) > 0;
        return "tile (" + std::to_string(tile.x) + ", " + std::to_string(tile.z) + ") of the Terrain World has changes that are not saved (" + it->second +
               "): " + (asks ? "choose Reload or Keep Mine in the Scene view, then try again" : "try again when they can be");
    }
    return std::string();
}

bool TerrainWorldFiles::flushAll() {
    bool ok = true;
    forEachEditableWorld([&](TerrainWorldRuntime& runtime, EditorWorldSource&) {
        ok = flushWorld(runtime) && ok;
        dirtySince().erase(&runtime);
    });
    return ok;
}

// The world is made again from its files as they are; the steps of its strokes were cut from the old one
static void restartWorld(Project& project, Scene* scene, Entity entity) {
    TerrainWorldSystem* system = scene->findSystem<TerrainWorldSystem>().get();
    TerrainWorldRuntime* runtime = system ? system->getRuntime(entity) : nullptr;
    auto* source = runtime ? dynamic_cast<EditorWorldSource*>(&runtime->source()) : nullptr;
    if (!source) return;
    const fs::path folder = source->folder().lexically_normal();
    for (SceneProject* sceneProject : project.getScenesAndPrefabStages()) {
        CommandHistory* history = sceneProject->scene == scene ? CommandHandle::find(sceneProject->id) : nullptr;
        if (!history) continue;
        history->dropSteps([&](Command& command) {
            std::vector<const TerrainMapDeltaCmd*> strokes;
            addWorldStrokes(command, entity, strokes);
            if (!strokes.empty()) return true;
            const std::vector<Command::Touched> touched = command.touchedPaths(false);
            return std::any_of(touched.begin(), touched.end(), [&folder](const Command::Touched& one) {
                const fs::path name = one.path.lexically_normal().lexically_relative(folder);
                return !name.empty() && *name.begin() != ".." && *name.begin() != ".";
            });
        });
    }
    system->restart(entity);
}

void TerrainWorldFiles::update(Project& project, double nowSeconds) {
    std::map<const TerrainWorldRuntime*, double> seen;
    std::vector<std::pair<Scene*, Entity>> stale;
    forEachEditableWorld([&](TerrainWorldRuntime& runtime, EditorWorldSource& source) {
        const bool unwritten = runtime.hasDirtyFiles() || source.manifestWaits;
        if (!unwritten && source.stale) {
            stale.emplace_back(runtime.getScene(), runtime.getEntity());
            return;
        }
        if (!unwritten && !runtime.overviewNeedsSave()) return;
        const auto it = dirtySince().find(&runtime);
        const double since = it == dirtySince().end() ? nowSeconds : it->second;
        if (nowSeconds - since >= DEBOUNCE_SECONDS) {
            // (files that all wait for the user's choice are not tried again until it is made)
            const std::set<fs::path> waiting = EditedAssetFiles::get().waiting();
            bool wait = unwritten && !waiting.empty();
            if (wait) {
                for (const std::string& name : source.editedFiles(runtime)) wait = wait && waiting.count((source.folder() / name).lexically_normal()) > 0;
            }
            if (!wait) flushWorld(runtime);
            return;
        }
        seen[&runtime] = since;
    });
    dirtySince() = std::move(seen);
    for (const auto& [scene, entity] : stale) restartWorld(project, scene, entity);
}

bool jasperengine::editor::isWorldFile(const fs::path& file) {
    const fs::path extension = file.extension(), parent = file.parent_path();
    if (extension == ".jtile" || extension == ".jetrees") return parent.filename() == "tiles";
    return file.filename() == WORLD_MANIFEST_NAME && parent.extension() == ".terrainworld";
}

void jasperengine::editor::eachEditedWorldFile(SceneProject& sceneProject, const std::function<void(const fs::path&, const EditedAssetFiles::AsRead&)>& visit) {
    forEachEditableWorld([&](TerrainWorldRuntime& runtime, EditorWorldSource& source) {
        if (runtime.getScene() != sceneProject.scene) return;
        for (const std::string& name : source.editedFiles(runtime)) visit(source.folder() / name, source.asRead(runtime, name));
    });
}

void jasperengine::editor::noteWorldFile(const fs::path& file, std::span<const uint8_t> bytes) {
    forEachWorldOfFile(file, [&](TerrainWorldRuntime&, EditorWorldSource& source, const std::string& name) {
        source.keep(name, bytes);
        terraincore::TileCoord tile;
        if (parseTilePath(name, tile)) source.noteTile(tile);
    });
}

void jasperengine::editor::reloadWorldFile(Project& project, const fs::path& file) {
    forEachWorldOfFile(file, [&](TerrainWorldRuntime& runtime, EditorWorldSource& source, const std::string& name) {
        terraincore::TileCoord tile;
        if (parseTilePath(name, tile)) {
            takeWorldTile(project, runtime, source, file, tile);
        } else if (name == WORLD_MANIFEST_NAME) {
            source.noteManifest(worldManifestText(runtime.manifest()));
            source.manifestWaits = false;
            source.stale = true;
        }
    });
}

bool jasperengine::editor::worldTileHasOthersChange(const TerrainWorldRuntime& runtime, const EditorWorldSource& source, terraincore::TileCoord tile) {
    if (!source.tileChanged(tile)) return false;
    const std::shared_ptr<const terraincore::WorldTile> held = runtime.resident(tile);
    if (!held) return true;
    std::string text;
    terraincore::WorldTile onDisk;
    return readWorldFile(source.folder() / terrainWorldTileName(tile), text) &&
           decodeTile(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()), terrainWorldDecodeCodec(), onDisk) == terraincore::TileError::None &&
           sameTile(onDisk, *held);
}

void jasperengine::editor::worldFileChanged(Project& project, const fs::path& file) {
    std::string text;
    const bool there = readWorldFile(file, text);
    const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    forEachWorldOfFile(file, [&](TerrainWorldRuntime& runtime, EditorWorldSource& source, const std::string& name) {
        const std::vector<std::string> edited = source.editedFiles(runtime);
        if (std::find(edited.begin(), edited.end(), name) != edited.end()) {
            EditedAssetFiles::get().askIfChanged(file, source.asRead(runtime, name));
            return;
        }
        terraincore::TileCoord tile;
        if (name == WORLD_MANIFEST_NAME) {
            if (there && !source.asRead(runtime, name)(bytes)) source.stale = true;
        } else if (parseTilePath(name, tile)) {
            // (a checkout that wrote the same tile again)
            const std::shared_ptr<const terraincore::WorldTile> held = runtime.resident(tile);
            terraincore::WorldTile onDisk;
            if (there && held && decodeTile(bytes, terrainWorldDecodeCodec(), onDisk) == terraincore::TileError::None && sameTile(onDisk, *held)) {
                source.noteTile(tile);
                return;
            }
            takeWorldTile(project, runtime, source, file, tile);
        } else if (fs::path(name).extension() == ".jetrees" && parseTilePath(fs::path(name).replace_extension(".jtile").generic_string(), tile)) {
            if (worldTreesChanged(runtime, tile, there ? std::optional<std::string>(text) : std::nullopt)) dropWorldFileSteps(project, runtime, file, nullptr);
        }
    });
}
