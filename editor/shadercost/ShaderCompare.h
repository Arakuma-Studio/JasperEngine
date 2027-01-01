// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Two versions of a project shader compared (docs/specs/S108-shader-cost.md Part E): what each costs on the project's
// GPUs, whether they look the same, and a verdict. The one entry point of MCP and the Shader Cost window.
//
//     ShaderCompareRequest request;
//     request.shaders = {key};                 // the shader's variants (ShaderCostTargets)
//     request.compareTo = "s0123456789ab";     // a snapshot, "engine" or "committed"
//     auto comparison = ShaderComparison::start(project, request);           // main thread
//     ... comparison->done() ... comparison->report().verdict
//
// It works in the editor's frames: nothing waits on the main thread. The files are the "after"; no file changes. The
// report keeps the images of the worst view, and both versions as snapshots: ShaderVersions::load and restore put one
// back as one undo step.

#include "ShaderData.h"
#include "shader/ShaderBuildTypes.h"
#include "shadercost/DeviceCompare.h"
#include "shadercost/ImageCompare.h"
#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostTier.h"
#include "shadercost/ShaderVersions.h"

#include "json.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    enum class CompareView { Preview, Scene, None };
    const char* compareViewName(CompareView view);   // "preview" "scene" "none"

    // Whether the new version is right on a GPU that runs its reduced-precision maths at 16 bits (R33)
    enum class ShaderPrecision {
        Unchanged,    // no reduced-precision maths, or the same files
        Emulated,     // rounded to 16 bits on this computer: the image check includes it
        Unverified,   // reduced-precision maths nobody checked
        Device        // checked on a phone (R48)
    };
    const char* precisionName(ShaderPrecision precision);   // "unchanged" "emulated" "unverified" "device"

    enum class CompareVerdict { Keep, Review, Revert };
    const char* verdictName(CompareVerdict verdict);   // "keep" "review" "revert"

    struct ShaderCompareRequest {
        std::vector<ShaderKey> shaders;       // variants of one shader of the project, kCompareVariants at most
        std::vector<std::string> gpus;        // empty: the project's
        std::optional<CostTier> tier;         // whose variants `shaders` are; not set: nobody asked
        bool directionalLights = false;       // every light of what draws them is (DrawnShader::directionalLights)
        std::string compareTo;                // a snapshot id, "engine" or "committed"
        std::optional<CompareView> view;      // not set: Preview for a mesh shader, Scene for another (it has no preview)
        uint32_t sceneId = 0;                 // of View Scene; 0: the open one
        ImageTolerance tolerance = ImageTolerance::Identical;
        uint32_t seed = 0;                    // of the random values; 0: another each time
        bool precisionGuard = true;           // off: 16-bit maths is not checked and gives Unverified
    };
    inline constexpr size_t kCompareVariants = 8;

    // The variant that is measured and drawn for a mesh shader of the project: one asked for by name has no material, and
    // blends as its manifest says. What a scene draws comes back as it is, with the engine's own defines.
    ShaderKey comparedVariant(ShaderKey key);

    // One stage of one variant on one GPU, before and after, read from the same basis (CostBasis)
    struct CompareCost {
        std::string gpu;
        CostStage stage = CostStage::Fragment;
        size_t variant = 0;                         // of ShaderCompareReport::variants
        CostBasis basis = CostBasis::Longest;
        std::optional<double> before, after;        // cycles
        std::string unitBefore, unitAfter;          // the limiting units' labels
        std::optional<double> spillBefore, spillAfter;             // bytes
        std::optional<double> occupancyBefore, occupancyAfter;     // percent
        // Loops counted at another maximum (LoopLimits.h): then the cycles are of two different counts, and what is left to
        // compare is the registers and the cheapest path
        LoopTurns turns = LoopTurns::Same;
        std::vector<ShaderLoop> loopsBefore, loopsAfter;           // boundedLoops
        std::optional<double> cheapestBefore, cheapestAfter;       // cycles of the shortest path
        bool costWorse = false;        // over 1% more cycles; with other turns only when there are fewer of them
        bool cheapestWorse = false;    // where the verdict rests on that path: with other turns, and for a gain in it alone
        bool spillWorse = false;       // spills more to memory
        bool occupancyWorse = false;   // fewer threads at once

        bool worse() const { return costWorse || cheapestWorse || spillWorse || occupancyWorse; }
    };
    // over 1% fewer cycles on the shortest path, which every pixel takes at least
    bool cheapestBetter(const CompareCost& cost);
    // `before` or `after` null: not measured
    CompareCost compareCost(const std::string& gpu, CostStage stage, size_t variant, const ShaderStageCost* before, const ShaderStageCost* after);

    // What the table says of it: "-50%", "same", "not comparable, spills more"
    std::string changeText(const CompareCost& cost);

    struct CompareImage {
        std::string view;            // "sphere, lights 1, 1.7 s, random values", "Game camera of Level"
        size_t variant = 0;
        bool sixteenBits = false;    // both versions with their reduced-precision maths at 16 bits
        ImageDifference difference;
        ImageDifference noise;       // the before version drawn twice
        bool passed = false;
    };

    struct CompareReason {
        std::string code;      // "cheaper" "not_cheaper" "does_not_compile" "looks_different" "breaks_at_16_bits" ...
        std::string message;
    };

    struct ShaderCompareReport {
        std::string error;                    // nothing was decided, and why
        CostError costError;                  // with `error`, when it is the tool's (ToolMissing...)
        SetupInfo setup;                      // with ToolMissing and ToolDisabled

        std::string shader;                   // "shaders/water"
        std::vector<std::string> variants;    // "mesh:Ult,Uv1", in the request's order
        std::string comparedTo;               // the request's compareTo
        std::string origin;                   // with "engine": what it was copied from, "library:water"
        ShaderVersion before, after;
        std::string beforeSnapshot, afterSnapshot;   // ids; "" when one could not be written

        std::string mainGpu;
        std::vector<std::string> gpus;
        std::optional<CostTier> tier;         // the request's
        std::string toolVersion;
        std::vector<CompareCost> costs;       // by variant, GPU, then fragment before vertex

        CompareView view = CompareView::Preview;
        ImageTolerance tolerance = ImageTolerance::Identical;
        uint32_t seed = 0;
        std::vector<CompareImage> images;     // every view drawn
        std::optional<size_t> worst;          // of `images`: the one that decides
        FloatImage beforeImage, afterImage;   // of the worst view; differenceRgba8 is the picture of both
        std::string otherVariant;             // how the variant the preview drew differs from the one measured; "" when it does not

        ShaderPrecision precision = ShaderPrecision::Unchanged;
        std::string precisionProblem;         // why it is Unverified

        std::optional<DeviceCompareReport> device;   // both versions on a phone (R48), when it was asked for

        std::string compileError;             // the after version does not compile
        CompareVerdict verdict = CompareVerdict::Revert;
        std::vector<CompareReason> reasons;   // the deciding ones first

        // Of every variant, on the main GPU; nullopt when one is unknown
        std::optional<double> mainCycles(CostStage stage, bool after) const;
        bool ok() const { return error.empty(); }
    };

    // R34: sets the verdict and the reasons from everything else in the report
    void decide(ShaderCompareReport& report);
    // What a phone said of both versions, and the verdict with it. A Mali that drew both the same checked the precision.
    void addDevice(ShaderCompareReport& report, DeviceCompareReport device);
    // "keep: 1.50 to 0.75 cycles on Mali-G57 (-50%)..."
    std::string verdictText(const ShaderCompareReport& report);

    // SPIR-V whose fragment stage draws nothing: what tells whether a view shows a shader at all. False: damaged.
    bool drawNothing(std::vector<uint32_t>& spirv);

    class ShaderComparison : public std::enable_shared_from_this<ShaderComparison> {
    public:
        // Returns at once; the work goes on in the editor's frames, even when the handle is dropped. Main thread.
        // `service`: whose tool measures (tests).
        static std::shared_ptr<ShaderComparison> start(Project* project, const ShaderCompareRequest& request, ShaderCostService& service = ShaderCostService::get());
        ~ShaderComparison();
        ShaderComparison(const ShaderComparison&) = delete;
        ShaderComparison& operator=(const ShaderComparison&) = delete;

        // Main thread, all of it
        bool done() const;
        void cancel();
        float progress() const;              // 0 to 1
        std::string step() const;            // "Measuring the cost"
        const ShaderCompareReport& report() const;   // once done()
        void setOnFinished(std::function<void()> done);   // called once, from the editor's frame or cancel()
        void setOnProgress(std::function<void()> moved);  // each frame it runs

        // The editor's frame calls it, outside a render pass; true while a comparison runs
        static bool processFrame();
        static void setFrameRequester(std::function<void()> requester);   // keeps an idle editor drawing
        // View Scene gives a shader another version's sources under its own name, and the Project window keeps its thumbnails
        // on disk: held, it starts none; true once none is being drawn
        static void setThumbnailHold(std::function<bool(bool hold)> hold);
        static void releaseGpu();             // the graphics view goes away: every comparison ends
        static void projectSwitching();

    private:
        ShaderComparison();
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    // Everything an agent or a tool reads, without the images
    nlohmann::json toJson(const ShaderCompareReport& report);

}
