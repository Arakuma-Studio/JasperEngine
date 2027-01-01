// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Compare With... of the Shader Cost window (docs/specs/S108-shader-cost.md R35): the shader as it is now against an
// earlier version: before, after and their difference x8, what each costs, the verdict, and Restore, which puts the
// earlier version back as one undo step. Before is the version chosen, after the project's files.

#include "render/Render.h"
#include "shadercost/ShaderCompare.h"
#include "shadercost/ShaderCompareChoices.h"
#include "texture/Texture.h"

#include "imgui.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace jasperengine::editor {

    class Project;

    class ShaderCompareDialog {
    public:
        // `variants`: of one project shader, as the scene of `sceneId` draws it; the first ones are compared.
        // `directionalLights`: every light of that scene is directional
        void open(Project* project, const std::string& shader, std::vector<ShaderKey> variants, uint32_t sceneId, bool directionalLights = false);
        // Every frame, open or not: a closed dialog's pictures go a frame after they were last drawn
        void show();
        // Cancels what it compares
        void close();
        void releaseGpu();
        bool isComparing() const { return comparison && !comparison->done(); }

    private:
        struct Picture {
            Texture texture;
            std::string label;
            int width = 0;
            int height = 0;
        };

        void start();
        // Lets go of the comparison and its pictures, which this frame has not drawn yet
        void forget();
        void makePictures(const shadercost::ShaderCompareReport& report);
        void drawResult(const shadercost::ShaderCompareReport& report);
        void drawPictures(const shadercost::ShaderCompareReport& report);
        void drawCosts(const shadercost::ShaderCompareReport& report);
        bool restore();   // whether files changed

        Project* project = nullptr;
        bool windowOpen = false;
        std::string shader;
        std::vector<ShaderKey> variants;
        uint32_t sceneId = 0;
        bool directionalLights = false;
        std::vector<shadercost::CompareChoice> choices;
        int choice = 0;
        int tolerance = 0;
        std::shared_ptr<shadercost::ShaderComparison> comparison;
        bool shown = false;                 // the finished comparison has its pictures
        std::array<Picture, 3> pictures;    // before, after, difference
        std::string problem;                // why Restore failed
        std::string note;                   // Restore had nothing to do
    };

}
