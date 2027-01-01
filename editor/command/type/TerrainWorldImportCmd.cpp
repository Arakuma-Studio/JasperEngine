// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "TerrainWorldImportCmd.h"

#include "Out.h"
#include "Project.h"
#include "Scene.h"
#include "subsystem/TerrainWorldRuntime.h"
#include "subsystem/TerrainWorldSystem.h"
#include "terrainworld/TerrainWorldFiles.h"
#include "util/FileUtils.h"

#include <algorithm>

using namespace jasperengine;

namespace fs = std::filesystem;

namespace {

    std::string importTileText(terraincore::TileCoord tile) {
        return "(" + std::to_string(tile.x) + ", " + std::to_string(tile.z) + ")";
    }

    constexpr const char* NOTHING_CHANGED = "Nothing was changed.";

    std::string sentence(const std::string& text) {
        return text.empty() || text.back() == '.' ? text : text + ".";
    }

}

editor::TerrainWorldImportCmd::Stamp editor::TerrainWorldImportCmd::stampOf(const fs::path& file) {
    Stamp stamp;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return stamp;
    stamp.exists = true;
    stamp.size = fs::file_size(file, ec);
    stamp.time = fs::last_write_time(file, ec);
    return stamp;
}

editor::TerrainWorldImportCmd::TerrainWorldImportCmd(Project* project, uint32_t sceneId, Entity entity, fs::path stash, std::vector<terraincore::TileCoord> tiles,
                                                     std::vector<Stamp> stamps, std::shared_ptr<std::string> reason)
    : project(project), sceneId(sceneId), entity(entity), stash(std::move(stash)), tiles(std::move(tiles)), stamps(std::move(stamps)),
      reason(std::move(reason)) {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    if (sceneProject && sceneProject->scene) name = sceneProject->scene->getEntityName(entity);
}

editor::TerrainWorldImportCmd::~TerrainWorldImportCmd() {
    // the stash is the step's own: it goes with it, but for old tiles that are nowhere else
    std::error_code ec;
    if (!stash.empty()) fs::remove_all(keepOld ? stash / "after" : stash, ec);
}

TerrainWorldRuntime* editor::TerrainWorldImportCmd::runtime(std::string& error) const {
    SceneProject* sceneProject = project ? project->getScene(sceneId) : nullptr;
    TerrainWorldSystem* system = sceneProject && sceneProject->scene ? sceneProject->scene->findSystem<TerrainWorldSystem>().get() : nullptr;
    if (!system) {
        error = "The scene of the Terrain World is not open.";
        return nullptr;
    }
    std::string why;
    TerrainWorldRuntime* world = system->ensureRuntime(entity, &why);
    if (!world || !world->started()) {
        error = "The Terrain World is not running: " + (why.empty() ? std::string("its data did not load") : why) + ".";
        return nullptr;
    }
    if (world->playing()) {
        error = "A Terrain World's tiles change only outside Play: stop Play first.";
        return nullptr;
    }
    return world;
}

bool editor::TerrainWorldImportCmd::put(TerrainWorldRuntime& world, bool after, std::string& error, std::vector<size_t>& left) {
    auto* source = dynamic_cast<EditorWorldSource*>(&world.source());
    // (each tile is replaced whole: what a stroke undone a moment ago left of it unsaved goes too, or it would
    // stay over the file and pass for another program's change of it. The first run saved every edit before)
    auto write = [&](size_t i, bool side, std::string& why) {
        const terraincore::TileCoord tile = tiles[i];
        const bool there = side || existed[i];
        const fs::path kept = stash / (side ? "after" : "before") / FileUtils::pathFromUtf8(terrainWorldTileName(tile));
        if (there ? !placeTileFile(folder, tile, kept, why) : !removeTileFile(folder, tile, why)) return false;
        if (source) source->noteTile(tile);
        world.dropEdits(tile, there);
        return true;
    };
    left.clear();
    for (size_t i = 0; i < tiles.size(); i++) {
        if (write(i, after, error)) continue;
        // what was written goes back, so a failed step leaves the world as it was
        for (size_t j = 0; j < i; j++) {
            std::string why;
            if (!write(j, !after, why)) left.push_back(j);
        }
        return false;
    }
    keepOld = false;
    std::string why;
    if (!TerrainWorldFiles::flushWorld(world, &why) && !why.empty()) Out::error("Terrain World: %s", why.c_str());
    return true;
}

std::string editor::TerrainWorldImportCmd::tileNames(const std::vector<size_t>& which) const {
    constexpr size_t MOST = 8;
    std::string names;
    for (size_t i = 0; i < std::min(which.size(), MOST); i++) {
        names += (i ? ", " : "") + FileUtils::pathToUtf8(FileUtils::pathFromUtf8(terrainWorldTileName(tiles[which[i]])).filename());
    }
    return which.size() > MOST ? names + " and " + std::to_string(which.size() - MOST) + " more" : names;
}

std::string editor::TerrainWorldImportCmd::leftText(const std::vector<size_t>& left) const {
    std::vector<size_t> old, made;
    for (const size_t i : left) (existed[i] ? old : made).push_back(i);
    const std::string where = FileUtils::pathToUtf8(folder / "tiles");
    std::string text;
    if (!old.empty()) {
        text += " These tiles are the import's and could not be put back: " + tileNames(old) + ". Their old files are kept in " +
                FileUtils::pathToUtf8(stash / "before" / "tiles") + ": copy them over those in " + where + ".";
    }
    if (!made.empty()) text += " These new tiles could not be removed: " + tileNames(made) + ". Delete them in " + where + ".";
    return text;
}

bool editor::TerrainWorldImportCmd::execute() {
    const bool ok = apply();
    if (!ok && reason) *reason = lastError;
    return ok;
}

bool editor::TerrainWorldImportCmd::apply() {
    lastError.clear();
    const auto unchanged = [this](const std::string& why) {
        lastError = sentence(why) + " " + NOTHING_CHANGED;
        return false;
    };
    TerrainWorldRuntime* world = runtime(lastError);
    if (!world) return unchanged(lastError);
    auto* source = dynamic_cast<EditorWorldSource*>(&world->source());
    if (!source) return unchanged("The Terrain World's folder is not in the project.");
    folder = source->folder();
    const auto putNew = [&]() {
        std::vector<size_t> left;
        if (put(*world, true, lastError, left)) return true;
        if (left.empty()) return unchanged(lastError);
        for (const size_t i : left) keepOld = keepOld || existed[i];
        lastError = sentence(lastError) + leftText(left);
        Out::error("Import Heightmap: %s", lastError.c_str());
        return false;
    };
    if (done) return putNew();
    // the job read the files as they were flushed when it started: an edit since then would be lost
    lastError = TerrainWorldFiles::flushBeforeReplacing(*world, tiles);
    if (!lastError.empty()) return unchanged(lastError);
    existed.assign(tiles.size(), 0);
    uintmax_t needed = 0;
    for (size_t i = 0; i < tiles.size(); i++) {
        const fs::path file = folder / FileUtils::pathFromUtf8(terrainWorldTileName(tiles[i]));
        if (i >= stamps.size() || !(stampOf(file) == stamps[i])) {
            return unchanged("Tile " + importTileText(tiles[i]) + " of the Terrain World changed while the heightmap was read: import it again.");
        }
        std::error_code ec;
        const uintmax_t size = fs::file_size(stash / "after" / FileUtils::pathFromUtf8(terrainWorldTileName(tiles[i])), ec);
        if (!ec) needed += size;
        existed[i] = stamps[i].exists ? 1 : 0;
        if (!existed[i]) continue;
        // the replaced file is kept as it is: a new name for it when the disk allows, else a copy
        const fs::path kept = stash / "before" / FileUtils::pathFromUtf8(terrainWorldTileName(tiles[i]));
        fs::create_directories(kept.parent_path(), ec);
        fs::create_hard_link(file, kept, ec);
        if (ec) {
            ec.clear();
            fs::copy_file(file, kept, fs::copy_options::none, ec);
            // (a copy that is not whole would be found out only by the undo that needs it)
            if (!ec && fs::file_size(kept, ec) != stamps[i].size && !ec) ec = std::make_error_code(std::errc::io_error);
        }
        if (ec) return unchanged("Tile " + importTileText(tiles[i]) + " could not be kept for undo (" + ec.message() + ").");
    }
    if (const std::string full = terrainWorldRoomProblem(folder, needed); !full.empty()) return unchanged(full);
    if (!putNew()) return false;
    done = true;
    return true;
}

std::string editor::TerrainWorldImportCmd::undoRefusal() const {
    std::string why = Command::undoRefusal();
    if (why.empty()) runtime(why);
    return why;
}

void editor::TerrainWorldImportCmd::undo() {
    std::string error;
    std::vector<size_t> left;
    TerrainWorldRuntime* world = runtime(error);
    if (world && put(*world, false, error, left)) return;
    undoProblem = "The heightmap import could not be undone: " + sentence(error);
    if (!left.empty()) undoProblem += " Only these tiles were: " + tileNames(left) + ".";
    undoProblem += " Redo, then Undo, tries again.";
    // the history counts the step undone: the next step made drops it, and with it its files but these
    keepOld = std::find(existed.begin(), existed.end(), 1) != existed.end();
    if (keepOld) undoProblem += " The tiles from before the import are kept in " + FileUtils::pathToUtf8(stash / "before" / "tiles") + ".";
}

std::vector<editor::Command::Touched> editor::TerrainWorldImportCmd::touchedPaths(bool) const {
    std::vector<Touched> touched;
    if (folder.empty()) return touched;
    for (const terraincore::TileCoord& tile : tiles) touched.push_back(Touched{folder / FileUtils::pathFromUtf8(terrainWorldTileName(tile)), true});
    return touched;
}

std::vector<editor::StepFile> editor::TerrainWorldImportCmd::stepFiles(bool) const {
    // (a stroke since, undone, may have packed the same tile in other bytes: the world knows its files)
    std::vector<StepFile> files;
    std::string ignored;
    TerrainWorldRuntime* world = runtime(ignored);
    const auto* source = world ? dynamic_cast<const EditorWorldSource*>(&world->source()) : nullptr;
    for (size_t i = 0; source && i < tiles.size(); i++) {
        if (!source->tileChanged(tiles[i])) continue;
        StepFile file;
        file.path = folder / FileUtils::pathFromUtf8(terrainWorldTileName(tiles[i]));
        file.changed = true;
        files.push_back(std::move(file));
    }
    return files;
}

std::string editor::TerrainWorldImportCmd::describe() const {
    return "Import Heightmap (" + (name.empty() ? std::string("Terrain World") : name) + ")";
}
