// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "render/ShaderStageCompiler.h"

#include <algorithm>
#include <utility>

using namespace jasperengine;

namespace {

    struct WorkState {
        std::mutex mutex;
        std::vector<std::string> running;       // the programs, the first started first
        uint64_t finished = 0;
        uint64_t failed = 0;
    };

    // (kept past the exit: a worker may still compile)
    WorkState& workState(){
        static WorkState* state = new WorkState();
        return *state;
    }

}

ShaderStageCompiler::Work ShaderStageCompiler::getWork(){
    WorkState& state = workState();
    std::lock_guard<std::mutex> lock(state.mutex);
    return {state.running.size(), state.finished, state.failed, state.running.empty() ? std::string() : state.running.front()};
}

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
        const std::string program(stage.program);
        {
            WorkState& state = workState();
            std::lock_guard<std::mutex> lock(state.mutex);
            state.running.push_back(program);
        }
        std::vector<uint8_t> data = compile(stage);
        {
            WorkState& state = workState();
            std::lock_guard<std::mutex> lock(state.mutex);
            state.running.erase(std::find(state.running.begin(), state.running.end(), program));
            state.finished++;
            if (data.empty())
                state.failed++;
        }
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
