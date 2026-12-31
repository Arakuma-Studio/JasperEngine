// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#ifndef ShaderStageCompiler_h
#define ShaderStageCompiler_h

#include "Export.h"
#include "render/ShaderBinaryCache.h"

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace jasperengine {

    // Shader stages compiled to bytecode on several threads (D3D11, whose compiler takes seconds for a
    // large one): each stage once, however many programs share it and whichever threads ask, and not
    // at all when the compiled-shader cache has it from an earlier run (spec S32 deviation 10).
    class JASPERENGINE_API ShaderStageCompiler {
    public:
        // what decides the bytecode, with the cache's device key (the compiler and its flags). The
        // compile gets copies of its own thread
        struct Stage {
            std::string_view source;
            std::string_view entry;
            std::string_view target;    // (each ends with a zero in the string it is a view of)
            // the program's, for getWork(); no part of what decides the bytecode
            std::string_view program = {};
        };
        using Bytecode = std::shared_ptr<const std::vector<uint8_t>>;
        struct Result {
            Bytecode code;          // null: the stage does not compile
            bool cached = false;    // from the cache's file, not compiled in this run
        };
        // runs on the threads that call get(), several at once; empty: failed (it logs why). It calls
        // returned() as soon as the compiler comes back
        using Compile = std::function<std::vector<uint8_t>(const Stage&)>;
        // a stage compiled with the cache on: its file is the caller's to write (ShaderBinaryCache::write)
        using Save = std::function<void(const ShaderCacheKey&, const Bytecode&)>;

        // cache: null when off. Before the threads that call get()
        void start(Compile compile, ShaderBinaryCache* cache, Save save);

        // Compiles, reads the cache's entry, or waits for the thread that already does. again: what
        // get() gave was refused by the device, so it is compiled whatever the cache holds
        Result get(const Stage& stage, bool again = false);

        // The compiler came back to this thread. A compile that abandon() left behind stops here for good
        void returned();

        // The process ends, and a running compile cannot be interrupted: the threads in the compiler,
        // which are not to be joined. They stay in returned() until the process is gone: they touch this
        // object (never destroyed) and their own copies of the source. No other compile starts, who
        // waits for one gets nothing, and getWork() counts them no more
        std::vector<std::thread::id> abandon();

        // drops the bytecode kept for the programs that share it (nothing is being created)
        void forget();

        // What this process's compilers do now (not what the cache gives): a scene's load waits for it
        // and a player shows it (SceneManager, ShaderLoadingBar.h). Any thread
        struct Work {
            size_t running = 0;
            uint64_t finished = 0;      // since the start, the failed ones included
            uint64_t failed = 0;
            std::string longest;        // the program of the one that runs for the longest time
        };
        static Work getWork();

    private:
        struct Entry {
            Result result;
            bool done = false;
        };

        Compile compile;
        ShaderBinaryCache* cache = nullptr;
        Save save;
        std::mutex mutex;
        std::condition_variable ready;
        std::map<ShaderCacheKey, std::shared_ptr<Entry>> entries;
        std::set<std::thread::id> compiling;
        bool abandoned = false;
    };

}

#endif /* ShaderStageCompiler_h */
