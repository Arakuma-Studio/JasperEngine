// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What the Shader Cost window lists (docs/specs/S108-shader-cost.md R40), without the drawing: the shaders of a scope,
// what each covers of the frame and what it costs. Nothing runs unless update() is called, so a closed window costs
// nothing; an analysis runs once for a scope and again when a fork's file, the target GPUs, malioc or the scope change,
// or on refresh(). Main thread.

#include "ecs/Entity.h"
#include "shadercost/ShaderCoverage.h"
#include "shadercost/ShaderCostService.h"
#include "shadercost/ShaderCostTargets.h"
#include "shadercost/ShaderCostTier.h"
#include "shadercost/ShaderFrameCost.h"
#include "shadercost/ShaderVersions.h"
#include "shadercost/TargetGpu.h"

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

    // Scene: the frame of its Game camera. Project: the open scenes and the project's own shaders. Shader: one by name
    enum class CostScope { Scene, Project, Shader };

    struct ShaderCostQuery {
        CostScope scope = CostScope::Scene;
        uint32_t sceneId = 0;       // Scene
        std::string shader;         // Shader: as namedShaders takes it
        std::string gpu;            // to list by; "": the project's main one. One the project lacks is measured too

        bool operator==(const ShaderCostQuery&) const = default;
    };

    // One line of the list. An unknown number is nullopt, with why
    struct ShaderCostItem {
        size_t shader = 0;               // in targets() and report()
        std::string name;                // ShaderCostTargets.h, shaderName
        std::string users;               // "World/Rock and 3 more", the pass of a full-screen one
        std::string file;                // the project's file, "" for the engine's
        std::optional<double> screen;    // pixels shaded over the frame's, every overlap counted: 1 is the whole screen once
        std::optional<double> cycles;
        std::string limitedBy;
        std::optional<double> fp16;      // percent
        std::optional<double> spill;     // bytes
        std::optional<double> share;     // of the frame's shading, 0 to 1
        std::string shareSaid;           // the share as a sentence says it (ShaderFrameCost.h, shareText)
        bool atMost = false;             // the cycles are a maximum
        bool shareAtMost = false;        // the share too
        std::string hint;                // what an older copy of Lit lacks (ShaderCostFork.h, directionalVariantMissing)
        std::string bound;               // what the cycles do not say of its loops (ShaderCostFindings.h, boundText)
        std::string problem;             // why the cycles or the pixels are unknown
    };

    class ShaderCostList {
    public:
        enum class State { ToolMissing, Running, Ready, Failed };

        explicit ShaderCostList(ShaderCostService& service): service(service) {}

        // Every frame the list shows. `sourceRevision`: ShaderBuilder::getCustomSourceRevision()
        void update(Project* project, const ShaderCostQuery& query, uint32_t sourceRevision);
        void refresh() { stale = true; }
        // Cancels what runs and forgets the lines: the window closed
        void clear();

        State state() const { return current; }
        // a list is there and a newer one is on its way
        bool running() const { return coverage || job; }
        // "Counting pixels", "Measuring 12 shaders", or why it failed
        const std::string& message() const { return text; }
        float progress() const { return job ? job->progress() : 0.0f; }

        const std::vector<ShaderCostItem>& items() const { return lines; }
        const ShaderTargets& targets() const { return shown; }
        const ShaderCostReport& report() const { return measured; }
        const FrameCost& cost() const { return frame; }

    private:
        void start(Project* project);
        void measure(Project* project);
        void fill(Project* project);

        ShaderCostService& service;
        ShaderCostQuery query;
        std::vector<TargetGpu> gpus;
        std::string tool;
        CostTier tier;
        uint32_t revision = 0;
        bool stale = true;
        State current = State::Running;
        std::string text;

        std::unique_ptr<ShaderCoverageRun> coverage;
        std::shared_ptr<ShaderCostJob> job;
        ShaderTargets next;                      // of the job
        std::vector<std::optional<ShaderVersion>> versions;   // the sources the job measures, in its order
        ShaderTargets shown;
        ShaderCostReport measured;
        FrameCost frame;
        std::vector<ShaderCostItem> lines;
    };

    // Copy Agent Prompt: the loop of docs/mcp/guide/shaders.md on this shader, with what was measured
    std::string agentPrompt(const ShaderCostItem& item, const FrameCost& frame, const std::string& scene);

}
