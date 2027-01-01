// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "render/ShaderStageCompiler.h"

#include <utility>

using namespace jasperengine;

void ShaderStageCompiler::start(Compile compileStage, ShaderBinaryCache* binaryCache, Save saveStage){
    std::lock_guard<std::mutex> lock(mutex);
    compile = std::move(compileStage);
    cache = binaryCache;
    save = std::move(saveStage);
    entries.clear();
}

ShaderStageCompiler::Result ShaderStageCompiler::get(const Stage& stage, bool again){
    const ShaderCacheKey key = ShaderBinaryCache::makeKey({stage.source, stage.entry, stage.target});
    std::shared_ptr<Entry> entry;
    {
        std::unique_lock<std::mutex> lock(mutex);
        std::shared_ptr<Entry>& slot = entries[key];
        // (again: once for all the programs that were refused the same bytes)
        const bool mine = !slot || (again && slot->done && slot->result.cached);
        if (mine)
            slot = std::make_shared<Entry>();
        entry = slot;
        if (!mine){
            ready.wait(lock, [&entry]{ return entry->done; });
            return entry->result;
        }
    }
    Result result;
    // (before the directory's scan is done the file may be there already)
    if (cache && !again && (!cache->isScanned() || cache->contains(key))){
        uint32_t format = 0;
        std::vector<uint8_t> data;
        if (cache->read(key, format, data)){
            result.code = std::make_shared<const std::vector<uint8_t>>(std::move(data));
            result.cached = true;
        }
    }
    if (!result.code){
        std::vector<uint8_t> data = compile(stage);
        if (!data.empty()){
            result.code = std::make_shared<const std::vector<uint8_t>>(std::move(data));
            if (cache && save)
                save(key, result.code);
        }
    }
    {
        std::lock_guard<std::mutex> lock(mutex);
        entry->result = result;
        entry->done = true;
    }
    ready.notify_all();
    return result;
}

void ShaderStageCompiler::forget(){
    std::lock_guard<std::mutex> lock(mutex);
    entries.clear();
}
