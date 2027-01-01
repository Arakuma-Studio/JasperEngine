// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostCache.h"

#include "io/AtomicFile.h"
#include "shadercost/ShaderCostProvider.h"
#include "util/Sha256.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using nlohmann::json;

namespace jasperengine::editor::shadercost {

namespace {

    struct CachedCost {
        fs::path path;
        uint64_t size = 0;
        fs::file_time_type used;
    };

    std::vector<CachedCost> cachedCosts(const fs::path& directory) {
        std::vector<CachedCost> out;
        std::error_code ec;
        fs::directory_iterator it(directory, ec);
        for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
            std::error_code entryError;
            if (it->path().extension() != ".json" || !it->is_regular_file(entryError)) continue;
            const uint64_t size = it->file_size(entryError);
            const fs::file_time_type used = it->last_write_time(entryError);
            if (!entryError) out.push_back({it->path(), size, used});
        }
        return out;
    }

}

std::string ShaderCostCache::key(CostStage stage, const std::string& source, const std::string& gpu, const ToolInstall& install) {
    Sha256 hash;
    // the format of the file first: a change of toJson reads no old one. A new member that toJson leaves out needs none
    // (ShaderStageCost::loops, read from the build that asks)
    for (const std::string& part : {std::string("shadercost-1"), std::string(stageName(stage)), gpu, install.version, install.build}) {
        hash.update(part);
        hash.update("\n");
    }
    hash.update(source);
    return hash.finishHex();
}

void ShaderCostCache::open(const fs::path& folder, uint64_t capBytes) {
    std::lock_guard<std::mutex> lock(mutex);
    cap = capBytes;
    if (folder == directory) return;
    directory = folder;
    bytes = 0;
    if (directory.empty()) return;
    for (const CachedCost& file : cachedCosts(directory)) bytes += file.size;
}

bool ShaderCostCache::load(const std::string& key, ShaderStageCost& cost) {
    std::lock_guard<std::mutex> lock(mutex);
    if (directory.empty()) return false;
    const fs::path path = directory / (key + ".json");
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream text;
    text << in.rdbuf();
    in.close();
    const json value = json::parse(text.str(), nullptr, false);
    if (value.is_discarded() || !fromJson(value, cost)) return false;
    std::error_code ec;
    fs::last_write_time(path, fs::file_time_type::clock::now(), ec);
    return true;
}

void ShaderCostCache::store(const std::string& key, const ShaderStageCost& cost) {
    const std::string text = toJson(cost).dump();
    std::lock_guard<std::mutex> lock(mutex);
    if (directory.empty()) return;
    io::AtomicWriteOptions options;
    options.durability = io::Durability::Cache;
    if (!io::writeFileAtomic(directory / (key + ".json"), text, options).ok()) return;
    bytes += text.size();
    if (bytes > cap) sweep();
}

void ShaderCostCache::sweep() {
    std::vector<CachedCost> files = cachedCosts(directory);
    std::sort(files.begin(), files.end(), [](const CachedCost& a, const CachedCost& b) { return a.used < b.used; });
    bytes = 0;
    for (const CachedCost& file : files) bytes += file.size;
    // below the cap by a tenth, so a full cache does not list its folder on every store
    for (const CachedCost& file : files) {
        if (bytes <= cap - cap / 10) break;
        std::error_code ec;
        if (fs::remove(file.path, ec)) bytes -= file.size;
    }
}

}
