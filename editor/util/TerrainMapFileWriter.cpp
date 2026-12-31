// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "util/TerrainMapFileWriter.h"

#include "Out.h"
#include "util/FileUtils.h"
#include "util/ContentHash.h"
#include "util/PngWriter.h"
#include "asset/AssetFileWrite.h"
#include "texture/TextureData.h"
#include "stb_image.h"
#include "stb_image_write.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <set>
#include <utility>

using namespace jasperengine;
using namespace jasperengine::editor;

namespace fs = std::filesystem;

TerrainMapFileWriter& TerrainMapFileWriter::get(){
    static TerrainMapFileWriter instance;
    return instance;
}

void TerrainMapFileWriter::enqueue(const fs::path& path, int width, int height, int channels, int bytesPerChannel, std::vector<unsigned char> pixels,
                                   const fs::path& root, Reshape reshape){
    std::unique_lock<std::mutex> lock(mutex);
    // what older pixels still waiting were allowed goes on: the file is as it was before them
    for (auto* waiting : {&failedJobs, &refusedJobs}){
        const auto older = waiting->find(path.string());
        if (older == waiting->end()) continue;
        reshape = std::max(reshape, older->second.reshape);
        waiting->erase(older);  // superseded by newer pixels
    }
    if (keptOver.erase(path.string())) reshape = Reshape::Any;
    Job& job = jobs[path.string()];
    job.reshape = std::max(job.reshape, reshape);
    job.width = width;
    job.height = height;
    job.channels = channels;
    job.bytesPerChannel = bytesPerChannel;
    job.pixels = std::move(pixels);
    job.root = root;
    startWorkerLocked();
    condition.notify_all();
}

namespace {

    bool sameTerrainPixels(TextureData& data, const TerrainMapFileWriter::LoadedMap& map) {
        const unsigned char* pixels = static_cast<const unsigned char*>(data.getData());
        return pixels && data.getWidth() == map.width && data.getHeight() == map.height && data.getChannels() == map.channels &&
               data.getSize() == map.pixels.size() && std::equal(map.pixels.begin(), map.pixels.end(), pixels);
    }

    // The bytes still give the pixels the editor loaded. A map loads as its file holds it: pixels its
    // import settings made of the file are not the file's, and are not written over it
    bool decodesToLoadedMap(std::span<const uint8_t> bytes, const TerrainMapFileWriter::LoadedMap& map) {
        TextureData plain;
        std::vector<unsigned char> copy(bytes.begin(), bytes.end());
        // (one that does not decode any more is not the file the map was loaded from)
        if (!plain.loadTextureFromMemory(copy.data(), static_cast<unsigned int>(copy.size()))) return false;
        plain.setDataOwned(true);
        return sameTerrainPixels(plain, map);
    }

}

bool TerrainMapFileWriter::knowsFile(const std::string& path){
    std::unique_lock<std::mutex> lock(mutex);
    // (a write that waits without either is of a file the editor makes)
    return fileHashes.count(path) || loadedMaps.count(path) || jobs.count(path) || failedJobs.count(path) || writingHashes.count(path);
}

void TerrainMapFileWriter::noteLoaded(const std::string& path, LoadedMap map){
    auto loaded = std::make_shared<const LoadedMap>(std::move(map));
    std::unique_lock<std::mutex> lock(mutex);
    loadedMaps[path] = std::move(loaded);
}

void TerrainMapFileWriter::noteFile(const std::string& path, std::span<const uint8_t> bytes, bool keepMine){
    const uint64_t hash = hashContent64(bytes.data(), bytes.size());
    std::unique_lock<std::mutex> lock(mutex);
    fileHashes[path] = hash;
    loadedMaps.erase(path);
    if (keepMine){
        bool waiting = false;
        for (auto* writes : {&jobs, &failedJobs, &refusedJobs}){
            const auto write = writes->find(path);
            if (write == writes->end()) continue;
            write->second.reshape = Reshape::Any;
            waiting = true;
        }
        if (!waiting) keptOver.insert(path);
    }
    const auto refused = refusedJobs.find(path);
    if (refused == refusedJobs.end()) return;
    jobs.try_emplace(path, std::move(refused->second));
    refusedJobs.erase(refused);
    startWorkerLocked();
    condition.notify_all();
}

void TerrainMapFileWriter::noteRead(const std::string& path, std::span<const uint8_t> bytes){
    const uint64_t hash = hashContent64(bytes.data(), bytes.size());
    std::unique_lock<std::mutex> lock(mutex);
    fileHashes[path] = hash;
    loadedMaps.erase(path);
}

bool TerrainMapFileWriter::releaseLocked(const std::string& path){
    // (a write that failed is tried again, on the file as it was known)
    if (jobs.count(path) || failedJobs.count(path) || writingPath == path) return false;
    keptOver.erase(path);
    fileHashes.erase(path);
    loadedMaps.erase(path);
    return refusedJobs.erase(path) > 0;
}

bool TerrainMapFileWriter::release(const std::string& path){
    std::unique_lock<std::mutex> lock(mutex);
    return releaseLocked(path);
}

std::vector<std::string> TerrainMapFileWriter::releaseAll(){
    std::unique_lock<std::mutex> lock(mutex);
    std::set<std::string> paths;
    for (const auto& [path, hash] : fileHashes) paths.insert(path);
    for (const auto& [path, map] : loadedMaps) paths.insert(path);
    for (const auto& [path, job] : refusedJobs) paths.insert(path);
    std::vector<std::string> lost;
    for (const std::string& path : paths){
        if (releaseLocked(path)) lost.push_back(path);
    }
    return lost;
}

void TerrainMapFileWriter::forget(const std::string& path){
    std::unique_lock<std::mutex> lock(mutex);
    jobs.erase(path);
    // (a write under way ends first: the file is read after it)
    condition.wait(lock, [&]{ return writingPath != path; });
    failedJobs.erase(path);
    refusedJobs.erase(path);
    keptOver.erase(path);
    fileHashes.erase(path);
    loadedMaps.erase(path);
}

bool TerrainMapFileWriter::holds(const std::string& path){
    std::unique_lock<std::mutex> lock(mutex);
    return jobs.count(path) || failedJobs.count(path) || refusedJobs.count(path) || writingPath == path;
}

bool TerrainMapFileWriter::isKnownFile(const std::string& path, std::span<const uint8_t> bytes){
    const uint64_t hash = hashContent64(bytes.data(), bytes.size());
    std::unique_lock<std::mutex> lock(mutex);
    const auto known = fileHashes.find(path);
    return known != fileHashes.end() && known->second == hash;
}

EditedAssetFiles::AsRead TerrainMapFileWriter::asRead(const std::string& path){
    return [this, path](std::span<const uint8_t> bytes){
        const uint64_t hash = hashContent64(bytes.data(), bytes.size());
        std::shared_ptr<const LoadedMap> loaded;
        {
            std::unique_lock<std::mutex> lock(mutex);
            const auto own = writingHashes.find(path);
            if (own != writingHashes.end() && own->second == hash) return true;
            const auto known = fileHashes.find(path);
            if (known != fileHashes.end()) return known->second == hash;
            const auto map = loadedMaps.find(path);
            // (a file the editor makes is not there yet; one nobody read is not written over)
            if (map == loadedMaps.end()) return false;
            loaded = map->second;
        }
        return decodesToLoadedMap(bytes, *loaded);
    };
}

// A flush writes the queue itself rather than waiting for the drain job: that job runs on the
// io-write channel, one job at a time, so a flush inside another of its jobs (an async scene save)
// would wait on a job queued behind itself, and a flush once the job system has stopped (a Project
// released at exit) on one that never runs. It waits only for a drain that is writing already,
// then writes what that one left.
void TerrainMapFileWriter::flushPath(const std::string& path){
    std::unique_lock<std::mutex> lock(mutex);
    retryFailedLocked(path);
    while (!drainLocked(lock))
        condition.wait(lock, [&]{ return !draining; });
}

bool TerrainMapFileWriter::flushAll(){
    std::unique_lock<std::mutex> lock(mutex);
    for (auto& [path, job] : failedJobs){
        if (jobs.find(path) == jobs.end()){
            jobs[path] = std::move(job);
        }
    }
    failedJobs.clear();
    while (!drainLocked(lock))
        condition.wait(lock, [&]{ return !draining; });
    return failedJobs.empty();
}

size_t TerrainMapFileWriter::failedCount(){
    std::unique_lock<std::mutex> lock(mutex);
    return failedJobs.size();
}

std::vector<std::string> TerrainMapFileWriter::failedPaths(){
    std::unique_lock<std::mutex> lock(mutex);
    std::vector<std::string> paths;
    paths.reserve(failedJobs.size());
    for (const auto& [path, job] : failedJobs){
        paths.push_back(path);
    }
    return paths;
}

TerrainMapFileWriter::~TerrainMapFileWriter(){
    {
        std::unique_lock<std::mutex> lock(mutex);
        stopRequested = true;
    }
    condition.notify_all();
    drainTask.wait();

    // Writes still queued (a drain the job system's shutdown cancelled) and those that kept
    // failing. Out may already be torn down this late in shutdown, so losses go to stderr.
    for (auto& [path, job] : jobs){
        if (failedJobs.find(path) == failedJobs.end())
            failedJobs[path] = std::move(job);
    }
    jobs.clear();
    // After the engine's shutdown (the editor's exit, where Project::endProjectSession wrote and
    // retried them already) nothing is written: the write path reads statics and thread_locals
    // destroyed by now. Before it, written synchronously: a since-resolved disk problem (freed
    // space, fixed permissions) still persists the sculpt.
    const bool engineRunning = jobs::hasSystem() && !jobs::system().isShuttingDown();
    if (!engineRunning){
        for (const auto& [path, job] : failedJobs){
            std::fprintf(stderr, "[ERROR] Terrain map not written at exit: %s\n", path.c_str());
        }
        return;
    }
    for (const auto& [path, job] : failedJobs){
        if (writeJob(path, job) != EditedAssetFiles::Written::Yes){
            std::fprintf(stderr, "[ERROR] Terrain map lost, could not be written: %s\n", path.c_str());
        }
    }
}

std::string TerrainMapFileWriter::reshapeRefusal(const std::string& path, const Job& job){
    std::error_code ec;
    std::string bytes;
    if (job.reshape == Reshape::Any || !fs::is_regular_file(fs::path(path), ec) || !assetio::readFile(fs::path(path), bytes)) return std::string();
    const std::span<const uint8_t> content(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    // (one another program changed is asked about by the write itself)
    int width = 0, height = 0, channels = 0;
    const int length = static_cast<int>(content.size());
    if (!asRead(path)(content) || !stbi_info_from_memory(content.data(), length, &width, &height, &channels)) return std::string();
    const int bytesPerChannel = stbi_is_16_bit_from_memory(content.data(), length) ? 2 : 1;
    const bool channelsGo = job.channels < channels && job.reshape != Reshape::Format;
    if (job.width == width && job.height == height && job.bytesPerChannel >= bytesPerChannel && !channelsGo) return std::string();
    const auto describe = [](int w, int h, int bytes, int c){
        return std::to_string(w) + " x " + std::to_string(h) + ", " + std::to_string(bytes * 8) + " bits, " + std::to_string(c) + (c == 1 ? " channel" : " channels");
    };
    return "the edited map is " + describe(job.width, job.height, job.bytesPerChannel, job.channels) + " and its file is " +
           describe(width, height, bytesPerChannel, channels) + ". An edit does not change that: the file was left as it is";
}

EditedAssetFiles::Written TerrainMapFileWriter::writeJob(const std::string& path, const Job& job, std::string* refusal){
    if (const std::string why = reshapeRefusal(path, job); !why.empty()){
        std::fprintf(stderr, "[ERROR] Terrain map %s not written: %s\n", path.c_str(), why.c_str());
        if (refusal) *refusal = why;
        return EditedAssetFiles::Written::Failed;
    }
    // encoded in memory, then written: beneath the job's root when it has one (the queuing
    // thread's write scope), else as a plain replace-by-rename
    std::string bytes;
    if (job.bytesPerChannel >= 2){
        std::vector<unsigned char> png;
        if (!encodePng16(job.width, job.height, 1, job.pixels.data(), job.pixels.size(), png)) return EditedAssetFiles::Written::Failed;
        bytes.assign(png.begin(), png.end());
    } else {
        auto append = [](void* context, void* data, int size) {
            static_cast<std::string*>(context)->append(static_cast<const char*>(data), static_cast<size_t>(size));
        };
        if (!stbi_write_png_to_func(append, &bytes, job.width, job.height, job.channels, job.pixels.data(), job.width * job.channels)) return EditedAssetFiles::Written::Failed;
    }
    const std::span<const uint8_t> content(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    const uint64_t hash = hashContent64(content.data(), content.size());
    {
        std::unique_lock<std::mutex> lock(mutex);
        writingHashes[path] = hash;
    }
    std::string error;
    const EditedAssetFiles::Written written = EditedAssetFiles::get().write(fs::path(path), content, asRead(path), &error, job.root);
    if (written == EditedAssetFiles::Written::Failed) std::fprintf(stderr, "[ERROR] %s\n", error.c_str());
    std::unique_lock<std::mutex> lock(mutex);
    writingHashes.erase(path);
    if (written == EditedAssetFiles::Written::Yes){
        fileHashes[path] = hash;
        loadedMaps.erase(path);
    }
    return written;
}

void TerrainMapFileWriter::startWorkerLocked(){
    if (!workerRunning){
        workerRunning = true;
        stopRequested = false;
        // a long disk write: the io-write channel; the drain writes until nothing is queued
        jobs::SubmitOptions options;
        options.name = "terrain-map-write";
        drainTask = jobs::system().ioWriteChannel().submit([this]{ run(); }, options);
    }
}

void TerrainMapFileWriter::retryFailedLocked(const std::string& path){
    auto failed = failedJobs.find(path);
    if (failed == failedJobs.end()){
        return;
    }
    if (jobs.find(path) == jobs.end()){
        jobs[path] = std::move(failed->second);
    }
    failedJobs.erase(failed);
}

bool TerrainMapFileWriter::drainLocked(std::unique_lock<std::mutex>& lock){
    if (draining)
        return false;
    draining = true;
    while (!jobs.empty()){
        auto it = jobs.begin();
        const std::string path = it->first;
        Job job = std::move(it->second);
        jobs.erase(it);
        writingPath = path;
        lock.unlock();

        std::string refusal;
        const EditedAssetFiles::Written written = writeJob(path, job, &refusal);
        if (!refusal.empty()){
            Out::error("Terrain map \"%s\" not saved: %s.", path.c_str(), refusal.c_str());
        }else if (written == EditedAssetFiles::Written::Failed){
            // Out marshals to the main thread when called from a worker.
            Out::error("Failed to write terrain map %s — the edit is kept in memory and the write will be retried on the next save", path.c_str());
        }

        lock.lock();
        if (written != EditedAssetFiles::Written::Yes){
            const auto newer = jobs.find(path);
            if (newer == jobs.end()) (written == EditedAssetFiles::Written::Changed ? refusedJobs : failedJobs)[path] = std::move(job);
            else newer->second.reshape = std::max(newer->second.reshape, job.reshape);
        }
        writingPath.clear();
        condition.notify_all();
    }
    draining = false;
    condition.notify_all();
    return true;
}

void TerrainMapFileWriter::run(){
    std::unique_lock<std::mutex> lock(mutex);
    // (nothing to do when a flush is writing the queue: it writes until none is left)
    drainLocked(lock);
    workerRunning = false;
    condition.notify_all();
}
