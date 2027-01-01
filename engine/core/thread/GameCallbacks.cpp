// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "GameCallbacks.h"

#include "MainThreadQueue.h"

#include <mutex>
#include <unordered_map>

using namespace jasperengine;

namespace {

    struct GameCallbackState {
        std::mutex mutex;
        std::unordered_map<uint64_t, std::shared_ptr<void>> kept;
        uint64_t last = 0;
    };

    // never destroyed: a worker may drop a handle while the process exits
    GameCallbackState& gameCallbackState(){
        static GameCallbackState* state = new GameCallbackState();
        return *state;
    }

}

GameCallbacks::Handle::~Handle(){
    if (MainThreadQueue::isMainThread()) take(id);
}

uint64_t GameCallbacks::add(std::shared_ptr<void> fn){
    GameCallbackState& state = gameCallbackState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.kept.emplace(++state.last, std::move(fn));
    return state.last;
}

std::shared_ptr<void> GameCallbacks::take(uint64_t id){
    GameCallbackState& state = gameCallbackState();
    std::shared_ptr<void> fn;
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto it = state.kept.find(id);
    if (it == state.kept.end()) return fn;
    fn = std::move(it->second);
    state.kept.erase(it);
    return fn;
}

void GameCallbacks::endAll(){
    GameCallbackState& state = gameCallbackState();
    std::unordered_map<uint64_t, std::shared_ptr<void>> ended;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        ended.swap(state.kept);
    }
    // destroyed here, outside the lock: what a function captured may keep or drop others
}

size_t GameCallbacks::count(){
    GameCallbackState& state = gameCallbackState();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.kept.size();
}
