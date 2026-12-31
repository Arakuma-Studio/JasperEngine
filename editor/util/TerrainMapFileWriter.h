// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "asset/EditedAssetFiles.h"
#include "jobs/JobSystem.h"

namespace jasperengine::editor {

// Background writer for terrain map files. Brush strokes only touch the in-memory
// map (and the GPU copy); the PNG encode + disk write of the full map — slow enough
// on large 16-bit heightmaps to hitch the editor on every stroke end — happens
// here, off the UI thread. Jobs are latest-wins per path, so rapid strokes collapse
// into a single write. The in-memory TextureDataPool entry is seeded before any
// write is queued, so the running editor never depends on the file being current;
// readers that do go to disk must call flushPath() first.
//
// A failed write keeps its pixels in failedJobs and is retried on every flush
// (scene save, map GC, disk reads, window teardown), so transient errors heal and
// persistent ones keep being reported instead of silently losing the sculpt at
// the next restart. A flush that retries and fails again still returns — the job
// simply stays queued for the next flush.
//
// A file another program changed since the editor read or wrote it is not written over
// (EditedAssetFiles, #1637): its pixels wait in refusedJobs for the user's answer, which is no
// failed write and is not retried by a flush.
//
// Lives in the editor utility layer (not in any feature/UI module) so the terrain
// editor and the AI terrain capability can share one coordinated write queue.
class TerrainMapFileWriter {
public:
    static TerrainMapFileWriter& get();

    // What a write may change of the map that is in the file. A write that would change more is refused:
    // the file stays, the pixels are kept as those of a failed write, and the error names both. More
    // channels or bits than the file has lose nothing and are never refused
    enum class Reshape {
        None,    // an edit: the file's size, and all its bits and channels
        Format,  // a map converted to the format the tools paint: fewer channels too
        Any      // a command that sets the map (a resize, an import), its undo, and Keep Mine
    };

    // Queue a full-map write; latest pixels win per path. Takes ownership of pixels.
    // `root`: the write scope's root of the caller ("" none: a plain write); the worker writes
    // beneath it (util/SafeWrite.h: no link on the way followed)
    void enqueue(const std::filesystem::path& path, int width, int height, int channels, int bytesPerChannel, std::vector<unsigned char> pixels,
                 const std::filesystem::path& root = {}, Reshape reshape = Reshape::None);

    // A map as the editor loaded it, kept from its first edit to its first write: until then its
    // file has no known hash, and the file is as read when it still decodes to these pixels
    struct LoadedMap {
        int width = 0;
        int height = 0;
        int channels = 0;
        std::vector<unsigned char> pixels;
    };
    // Whether a change of the path's file can be told already
    bool knowsFile(const std::string& path);
    void noteLoaded(const std::string& path, LoadedMap map);
    // The map's edits count as made on these bytes of its file; a refused write is queued again.
    // `keepMine`: the user chose them over the file, whatever its size and format are now
    void noteFile(const std::string& path, std::span<const uint8_t> bytes, bool keepMine = false);
    // The bytes the map's pixels were read from just now, for a map edited right after (a conversion)
    void noteRead(const std::string& path, std::span<const uint8_t> bytes);
    // The map takes its file: what waits to be written goes, with what was known of the file
    void forget(const std::string& path);
    // No scene shows the map any more: what was known of its file goes, as the map is loaded again when
    // it is wanted. True when edits the user had not answered for went with it
    bool release(const std::string& path);
    // The project's session ends: release() of every map. The paths whose edits went
    std::vector<std::string> releaseAll();
    // Pixels of this path are queued, being written, refused or failed
    bool holds(const std::string& path);
    // The file's bytes are those the editor last read or wrote (false: not known either)
    bool isKnownFile(const std::string& path, std::span<const uint8_t> bytes);
    // Whether a file's bytes are the ones the edits of the path were made on (false when nothing is
    // known of a file that is there: it is not written over). Any thread
    EditedAssetFiles::AsRead asRead(const std::string& path);

    // Blocks until a pending write for this path (if any) has been attempted;
    // previously failed writes get one retry first.
    void flushPath(const std::string& path);

    // Blocks until every queued write has been attempted; previously failed writes
    // get one retry first. Returns false when writes still failed — those jobs stay
    // queued for the next flush, and the caller should tell the user the data is not
    // durable yet.
    bool flushAll();

    // Number of writes currently in the failed state (for user-facing messages).
    size_t failedCount();
    // Their files, for the map_write_failed issue (T1 R31)
    std::vector<std::string> failedPaths();

    ~TerrainMapFileWriter();

    TerrainMapFileWriter(const TerrainMapFileWriter&) = delete;
    TerrainMapFileWriter& operator=(const TerrainMapFileWriter&) = delete;

private:
    struct Job {
        int width = 0;
        int height = 0;
        int channels = 0;
        int bytesPerChannel = 1;
        std::vector<unsigned char> pixels;
        // the write scope's root of the thread that queued it ("" none): written beneath it
        std::filesystem::path root;
        Reshape reshape = Reshape::None;
    };

    TerrainMapFileWriter() = default;

    // Why the job may not take the place of the file as it is now ("" it may)
    std::string reshapeRefusal(const std::string& path, const Job& job);

    // `refusal`: why the write was refused for what it would make of the file
    EditedAssetFiles::Written writeJob(const std::string& path, const Job& job, std::string* refusal = nullptr);
    void startWorkerLocked();
    void retryFailedLocked(const std::string& path);
    // Writes the queued jobs until none is left, unless another thread is writing them (false)
    bool drainLocked(std::unique_lock<std::mutex>& lock);
    bool releaseLocked(const std::string& path);
    // the drain job's body
    void run();

    std::mutex mutex;
    std::condition_variable condition;
    std::map<std::string, Job> jobs;
    std::map<std::string, Job> failedJobs;
    // another program changed their files: they wait for noteFile or forget
    std::map<std::string, Job> refusedJobs;
    // hashContent64 of each file as last read or written, and of the write under way
    std::map<std::string, uint64_t> fileHashes;
    std::map<std::string, uint64_t> writingHashes;
    std::map<std::string, std::shared_ptr<const LoadedMap>> loadedMaps;
    // Keep Mine was chosen with no write waiting: the next one may change the file as it likes
    std::set<std::string> keptOver;
    std::string writingPath;
    // a thread is in drainLocked's loop
    bool draining = false;
    // the drain on the io-write channel, while workerRunning
    jobs::Task<void> drainTask;
    bool workerRunning = false;
    bool stopRequested = false;
};

}
