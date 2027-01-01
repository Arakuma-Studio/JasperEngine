// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Measuring what shaders cost on phone GPUs (docs/specs/S108-shader-cost.md Part B): the one entry point of the Shader
// Cost settings, the setup dialog, the command line, the Inspector and MCP.
//
//     ShaderCostRequest request;
//     request.shaders = {key};                        // or request.specs = {"mesh:Ult,Uv1,Vc4,Txr"}
//     auto job = ShaderCostService::get().analyze(project, request);        // main thread
//     ... job->done() ... job->report().shaders[0].cost("Mali-G57", CostStage::Fragment)
//
// It compiles each shader to the GLSL ES an Android build ships, and measures the vertex and the fragment stage on each
// GPU with the installed tool, or takes the project's cached result. A run is a Background job: nothing here waits on
// the main thread, and nothing starts by itself. While the tool is missing every request looks for it again, so a user
// who installs it restarts nothing; the report then has `setup`, the steps to install it.

#include "ShaderData.h"
#include "jobs/JobSystem.h"
#include "shader/ShaderBuildTypes.h"
#include "shadercost/MaliocSetup.h"
#include "shadercost/ShaderCostCache.h"
#include "shadercost/ShaderCostProvider.h"
#include "shadercost/ShaderCostSettings.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    // The sprite with a texture and a vertex colour: what the setup measures to prove the tool works
    inline constexpr const char* kCheckShader = "mesh:Ult,Uv1,Vc4,Txr";

    // What a build gives each stage's SPIR-V to: its loops say what a cost counts at a maximum (LoopLimits.h). A build that
    // shows none leaves them unknown.
    using SpirvLoopReader = std::function<void(ShaderStageType stage, const std::vector<uint32_t>& spirv)>;

    struct ShaderCostRequest {
        std::vector<ShaderKey> shaders;     // variants: built-in, library or the project's forks
        std::vector<std::string> specs;     // built-in ones by name, "mesh:Ult,Uv1" (ShaderPool::parseShaderSpec)
        std::vector<std::string> gpus;      // by any name of R17, the first is the main one; empty: the project's target GPUs
        std::optional<std::string> preferencePath;   // Preferences' path while it is edited; else the saved one
        // Compiles a shader to GLSL ES from other sources, and shows its SPIR-V to `reader` (ShaderBuilder); any thread
        std::function<ShaderData(ShaderKey key, const SpirvLoopReader& reader)> build;
    };

    // One shader of a report
    struct ShaderCostEntry {
        struct Failure {
            std::string gpu;
            CostStage stage = CostStage::Fragment;
            CostError error;
        };

        ShaderKey key;
        std::string shader;                  // "mesh:Ult,Uv1,Vc4,Txr", or a fork's name
        CostError error;                     // it did not compile to GLSL ES: nothing was measured
        std::vector<ShaderStageCost> costs;  // by GPU in the report's order, fragment before vertex
        std::vector<Failure> failures;       // the GPUs and stages with no result

        const ShaderStageCost* cost(const std::string& gpu, CostStage stage) const;
    };

    struct ShaderCostReport {
        CostError error;                       // nothing was measured: no tool, an unknown GPU, a bad spec, cancelled
        SetupInfo setup;                       // with ToolMissing and ToolDisabled: how to get the tool (toJson)
        std::optional<ToolInstall> tool;
        std::string mainGpu;                   // the one that sorts and decides
        std::vector<std::string> gpus;         // measured, in the order asked
        std::vector<std::string> skippedGpus;  // the project's, not supported by this version of the tool
        std::vector<ShaderCostEntry> shaders;  // in the order asked: shaders, then specs
        size_t toolRuns = 0;
        size_t cachedResults = 0;              // runs the project's cache saved

        bool ok() const { return !error; }
        bool complete() const;                 // every shader has its cost on every GPU
    };

    // What the check of kCheckShader says: "The sprite shader on Mali-G57: 1.50 cycles, limited by ...", or why it failed.
    std::string checkResultText(const ShaderCostReport& report);

    // Work under way. Any thread; dropping the handle does not stop it.
    class ShaderCostTask {
    public:
        virtual ~ShaderCostTask() = default;

        bool done() const { return finished.load(); }
        void cancel() { token.cancel(); }        // it ends soon after, with an error "cancelled"
        float progress() const { return fraction.load(); }   // 0 to 1
        std::string step() const;                // "Unpacking malioc", "" when there is one step
        // Sleeps until it is done, at most timeoutMs. For the command line and tests: the editor polls done().
        bool wait(int timeoutMs) const;

    protected:
        friend class ShaderCostService;
        void setStep(const std::string& text, float value);
        void finish();

        jobs::CancelToken token;
        jobs::Task<void> task;
        mutable std::mutex mutex;
        mutable std::condition_variable ended;
        std::atomic<bool> finished{false};
        std::atomic<float> fraction{0.0f};
        std::string stepText;
    };

    class ShaderCostJob : public ShaderCostTask {
    public:
        const ShaderCostReport& report() const { return result; }   // once done()

    private:
        friend class ShaderCostService;
        ShaderCostReport result;
    };

    // Use Downloaded File... (MaliocSetup.h, installMaliocPackage)
    class MaliocInstallJob : public ShaderCostTask {
    public:
        const std::string& error() const { return problem; }        // once done(); "" when it was installed

    private:
        friend class ShaderCostService;
        std::string problem;
    };

    struct ShaderCostStatus {
        enum class State { Unknown, Ready, Missing };   // Unknown: nobody looked yet
        State state = State::Unknown;
        ToolSearch search;                  // what it was looked for with
        ToolDetection detection;
        std::vector<std::string> gpus;      // the installed tool's, when Ready
        SetupInfo setup;                    // how to install it, when Missing
        std::filesystem::file_time_type written{};   // the program's: an update is noticed
    };

    class ShaderCostService {
    public:
        using SourceBuilder = std::function<ShaderData(ShaderKey key, Project* project, const SpirvLoopReader& reader)>;

        static ShaderCostService& get();
        // Tests give their own tool; `build` compiles a key to GLSL ES, the shader builder when empty
        explicit ShaderCostService(std::unique_ptr<ShaderCostProvider> provider, SourceBuilder build = {});
        ~ShaderCostService();
        ShaderCostService(const ShaderCostService&) = delete;
        ShaderCostService& operator=(const ShaderCostService&) = delete;

        // ---- the tool

        // What the last look found. Never starts anything; cheap enough for every frame.
        std::shared_ptr<const ShaderCostStatus> status() const;
        bool looking() const { return lookingNow.load(); }
        // Looks for the tool in the background unless it already did for the same search; `again` looks anyway (Detect,
        // the setup dialog while it is open). Main thread.
        void look(const ToolSearch& search, bool again = false);
        // The same, waiting: workers and the command line, never the main thread
        std::shared_ptr<const ShaderCostStatus> lookNow(const ToolSearch& search, bool again = false);
        // The saved Preferences path and the project's folder (null: no project). Main thread.
        static ToolSearch searchFor(Project* project);

        // Use Downloaded File...: unpacks Arm's package, then looks again with `search`. Main thread.
        std::shared_ptr<MaliocInstallJob> installPackage(const std::filesystem::path& package, const ToolSearch& search);

        // ---- measuring

        // `project` may be null: the default GPUs, built-in shaders, no cache. Main thread; it returns at once.
        std::shared_ptr<ShaderCostJob> analyze(Project* project, const ShaderCostRequest& request);

        // Cancels what runs and waits for it; nothing starts afterwards (the editor closes)
        void shutdown();

    private:
        struct Plan;
        struct Unit;

        void start(const std::shared_ptr<ShaderCostTask>& task, const char* name, std::function<void()> body);
        void run(const Plan& plan, ShaderCostJob& job);
        bool chooseGpus(const Plan& plan, const ShaderCostStatus& tool, ShaderCostReport& report) const;
        void measure(const ToolInstall& install, Unit& unit, const jobs::CancelToken& token);

        std::unique_ptr<ShaderCostProvider> provider;
        SourceBuilder build;
        ShaderCostCache cache;

        mutable std::mutex mutex;                       // the state, the tasks and the results under way
        std::shared_ptr<const ShaderCostStatus> state;
        std::vector<std::weak_ptr<ShaderCostTask>> tasks;
        std::set<std::string> underWay;                 // cache keys: two requests never run the tool for one result
        std::condition_variable underWayChanged;
        bool closed = false;

        std::mutex lookMutex;                           // one look at a time
        std::atomic<bool> lookingNow{false};
    };

}
