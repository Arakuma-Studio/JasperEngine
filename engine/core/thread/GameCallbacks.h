// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef GAMECALLBACKS_H
#define GAMECALLBACKS_H

#include "Export.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

namespace jasperengine {

    // The callbacks a game gave to engine work that ends later (a save's onComplete, a report's done).
    // The work goes on when the game ends; its callback must not: the code behind it is a C++ script
    // library that the editor unloads at Play stop, or a Lua state that closes. So the work holds only
    // a handle, and the function itself is here, where endAll() destroys it, on the main thread and while
    // that code is still loaded, wherever the work is: queued, in a worker's hands or waiting for the
    // main thread.
    class JASPERENGINE_API GameCallbacks {
    public:
        // The handle that calls `fn`, once at most; nothing after endAll(). Called on the main thread;
        // the handle may be moved, copied and dropped on any.
        template<class... Args>
        static std::function<void(Args...)> keep(std::function<void(Args...)> fn){
            if (!fn) return nullptr;
            auto handle = std::make_shared<Handle>(add(std::make_shared<std::function<void(Args...)>>(std::move(fn))));
            return [handle](Args... args){
                if (const std::shared_ptr<void> kept = take(handle->id))
                    (*static_cast<std::function<void(Args...)>*>(kept.get()))(std::forward<Args>(args)...);
            };
        }

        // Play stop (before the script library goes) and engine shutdown (before the Lua state closes)
        static void endAll();

        // Callbacks kept now (tests)
        static size_t count();

    private:
        // dropped without a call (the work was refused): the function goes with it, on the main thread;
        // from another thread it stays until endAll()
        struct JASPERENGINE_API Handle {
            explicit Handle(uint64_t id): id(id) {}
            ~Handle();
            Handle(const Handle&) = delete;
            Handle& operator=(const Handle&) = delete;
            const uint64_t id;
        };

        static uint64_t add(std::shared_ptr<void> fn);
        static std::shared_ptr<void> take(uint64_t id);
    };

}

#endif // GAMECALLBACKS_H
