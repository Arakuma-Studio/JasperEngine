// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// How much of the Game camera's frame each shader of a scene shades (docs/specs/S108-shader-cost.md R37, R38). One run
// draws the frame a few times, over a few editor frames, into a target of its own at the project canvas size; nothing
// runs while no run is alive.
//
//     ShaderCoverageRun run(project, sceneId);
//     ... once an editor frame, main thread, outside a pass: if (run.update()) use(run.targets());

#include "shader/ShaderBuildTypes.h"
#include "shadercost/ShaderCostTargets.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

namespace jasperengine::editor {
    class Project;
}

namespace jasperengine::editor::shadercost {

    class ShaderCoverageRun {
    public:
        // `gpu`: whose tier the shaders are of, "" for the project's main one (ShaderCostTier.h). The pixels are always
        // this editor's view, at its own quality and the whole canvas. `settings`: a Build Profile's, whose variants and
        // canvas it counts (sceneShaders); none: the project's
        ShaderCoverageRun(Project* project, uint32_t sceneId, std::string gpu = {}, const Project* settings = nullptr);
        ~ShaderCoverageRun();
        ShaderCoverageRun(const ShaderCoverageRun&) = delete;
        ShaderCoverageRun& operator=(const ShaderCoverageRun&) = delete;

        // The next step; true when it is done
        bool update();
        bool done() const { return finished; }
        // Ends it now, with no counted frame: `why` is the targets' frameError
        void stop(std::string why);
        // "Loading the scene", "Counting pixels"
        const std::string& step() const { return stepText; }

        // Once done: every shader of the scene, and of the scenes the game draws over it, with what it shades
        // (DrawnShader::fragments). Without a camera or a graphics device ShaderTargets::framePixels stays 0 and
        // frameError says why. Empty when the scene was closed.
        const ShaderTargets& targets() const { return result; }

    private:
        struct Counting;

        bool advance();
        void end();

        Project* project;
        const Project* settings;
        uint32_t sceneId;
        std::string gpu;
        bool finished = false;
        std::string stepText;
        std::chrono::steady_clock::time_point started;
        std::unique_ptr<Counting> counting;
        ShaderTargets result;
    };

}
