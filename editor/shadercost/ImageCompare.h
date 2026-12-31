// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// Whether two renders of a shader look the same (docs/specs/S108-shader-cost.md R31). Pure functions, any thread.
//
// The images are floats as the shader wrote them (display encoded), so a NaN or an infinity is seen and not hidden by
// an 8-bit target. Alpha is not compared: what it does shows where it blends.

#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    struct FloatImage {
        int width = 0, height = 0;
        std::vector<float> rgba;   // rows top first

        bool empty() const { return rgba.empty(); }
    };

    struct ImageDifference {
        bool comparable = false;      // same size, both finite
        std::string problem;          // why not
        double largest = 0.0;         // the largest channel difference, 1 being the display's range; of brighter values, their share
        int x = 0, y = 0;             // where
        // FLIP: the difference a person sees flipping between the two, 0 to 1. Only when asked for
        double flipMean = 0.0, flipP99 = 0.0, flipPeak = 0.0;
    };

    enum class ImageTolerance { Identical, Similar };
    const char* toleranceName(ImageTolerance tolerance);   // "identical" "similar"

    // The limits of R31, calibrated on the engine's scenes (the spec has the values and how)
    inline constexpr double kIdenticalLargest = 1.0 / 255.0;
    inline constexpr double kSimilarMean = 0.05;
    inline constexpr double kSimilarP99 = 0.10;
    inline constexpr double kSimilarPeak = 0.20;

    ImageDifference compareImages(const FloatImage& before, const FloatImage& after, bool flip);
    // `noise`: the baseline against itself, drawn again
    bool withinTolerance(const ImageDifference& difference, const ImageDifference& noise, ImageTolerance tolerance);
    // How far a difference is through its tolerance: over 1 fails. What picks the worst view.
    double toleranceShare(const ImageDifference& difference, const ImageDifference& noise, ImageTolerance tolerance);

    // FLIP per pixel, for images of one size with values clamped to 0..1: Andersson et al., "FLIP: A Difference Evaluator
    // for Alternating Images" (2020), at its default viewing distance (67 pixels per degree). Written from the paper.
    std::vector<float> flipMap(const FloatImage& before, const FloatImage& after);

    // For people: 8-bit, clamped; and |before - after| x8
    std::vector<unsigned char> toRgba8(const FloatImage& image);
    std::vector<unsigned char> differenceRgba8(const FloatImage& before, const FloatImage& after);

}
