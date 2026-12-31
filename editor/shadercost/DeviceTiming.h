// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What two versions of a shader cost on a phone's GPU, from the captures its four runs wrote (docs/specs/
// S108-shader-cost.md R48): before, after, after, before, each over the same frames of one replay. Pure functions.
//
// A phone changes its GPU's clock with the load and its heat, so a small gain can hide in the noise: a difference counts
// only when it is larger than what the runs of one version already differ by.

#include "render/Render.h"

#include <array>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    // One run's --profile-capture file
    struct GpuCapture {
        std::vector<double> frames;                         // each frame's GPU time in ms; below 0: not measured
        std::map<std::string, std::vector<double>> passes;  // by label, the same frames; below 0: no such pass in it, NaN: not measured
        double lowestScale = 0.0, highestScale = 0.0;       // Dynamic Resolution's render scale; 0: it did not run

        bool timed() const;                                 // the driver measured something
    };
    // False with `error` for text that is no capture
    bool readGpuCapture(const std::string& text, GpuCapture& out, std::string& error);

    // The labels of the passes a shader of this type draws in; a capture with none of them is judged by its whole frame
    std::vector<std::string> affectedPasses(ShaderType type);

    struct TimedRun {
        bool after = false;
        size_t frames = 0;        // measured
        double medianMs = 0.0;
        double scatterMs = 0.0;   // how far its median may be from the true one
    };

    struct DeviceTiming {
        enum class Result { NoDifference, Faster, Slower };

        Result result = Result::NoDifference;
        std::string why;                    // with NoDifference: what stands in the way
        bool measured = false;              // the medians are there
        std::vector<std::string> passes;    // whose time it is; empty: the whole frame's
        std::vector<TimedRun> runs;         // in the order they ran
        double beforeMs = 0.0, afterMs = 0.0;
        double noiseMs = 0.0;               // a difference up to it is none
    };
    const char* timingName(DeviceTiming::Result result);   // "no_measurable_difference" "faster" "slower"

    // `captures` in the order they ran: before, after, after, before
    DeviceTiming compareTimes(const std::array<GpuCapture, 4>& captures, const std::vector<std::string>& passes);

}
