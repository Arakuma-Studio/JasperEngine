// (c) JasperDev and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderFrameCost.h"

#include "device/DeviceTypes.h"

#include <algorithm>
#include <cstdio>

namespace jasperengine::editor::shadercost {

namespace {

    // work, then unknown, then nothing
    int rankOf(const FrameCostRow& row) {
        if (!row.work) return row.fragments && *row.fragments == 0.0 ? 2 : 1;
        return *row.work > 0.0 ? 0 : 2;
    }

    // "0.4%", "34%"
    std::string percentText(double fraction) {
        char text[32];
        const double percent = fraction * 100.0;
        std::snprintf(text, sizeof(text), percent > 0.0 && percent < 9.95 ? "%.1f%%" : "%.0f%%", percent);
        return text;
    }

}

const FrameCostRow* FrameCost::row(size_t shader) const {
    const auto found = std::find_if(rows.begin(), rows.end(), [shader](const FrameCostRow& row) { return row.shader == shader; });
    return found != rows.end() ? &*found : nullptr;
}

FrameCost frameCost(const ShaderTargets& targets, const ShaderCostReport& report, const std::string& gpu) {
    FrameCost cost;
    cost.gpu = gpu.empty() ? report.mainGpu : gpu;
    cost.counted = targets.framePixels > 0.0;
    cost.pixels = targets.framePixels;
    for (size_t i = 0; i < std::min(targets.shaders.size(), report.shaders.size()); i++) {
        FrameCostRow row;
        row.shader = i;
        if (const ShaderStageCost* stage = report.shaders[i].cost(cost.gpu, CostStage::Fragment)) {
            row.cycles = stage->cost();
            row.bound = costBound(*stage);
        }
        if (cost.counted) row.fragments = targets.shaders[i].fragments;
        // nothing shaded costs nothing, whatever it would cost
        if (row.fragments && (row.cycles || *row.fragments == 0.0)) row.work = *row.fragments * row.cycles.value_or(0.0);
        cost.work += row.work.value_or(0.0);
        if (cost.counted && !row.work) cost.unknown++;
        cost.rows.push_back(row);
    }
    if (cost.counted) cost.cyclesPerPixel = cost.work / cost.pixels;
    const auto bounded = [](const FrameCostRow& row) { return row.work.value_or(0.0) > 0.0 && row.bound != CostBound::None; };
    const auto maximums = std::count_if(cost.rows.begin(), cost.rows.end(), bounded);
    for (FrameCostRow& row : cost.rows) {
        if (!row.work || cost.work <= 0.0) continue;
        row.share = *row.work / cost.work;
        if (bounded(row)) row.shareBound = row.bound == CostBound::AtMost && maximums == 1 ? CostBound::AtMost : CostBound::Unknown;
    }
    std::stable_sort(cost.rows.begin(), cost.rows.end(), [&cost](const FrameCostRow& a, const FrameCostRow& b) {
        if (cost.counted) {
            if (rankOf(a) != rankOf(b)) return rankOf(a) < rankOf(b);
            if (rankOf(a) == 0 && *a.work != *b.work) return *a.work > *b.work;
        }
        return a.cycles.value_or(-1.0) > b.cycles.value_or(-1.0);
    });
    return cost;
}

std::string shareText(const FrameCostRow& row) {
    if (!row.share) return "";
    const std::string text = percentText(*row.share) + " of the frame's shading";
    if (row.shareBound == CostBound::AtMost) return "at most " + text;
    if (row.shareBound == CostBound::Unknown) return text + (row.bound == CostBound::AtMost ? " if every loop takes its maximum" : " if its loops take the turns counted");
    return text;
}

std::string frameShareText(const FrameCost& cost, const FrameCostRow& row, const DrawnShader& drawn) {
    if (!cost.counted) return "";
    if (!row.fragments) return "its pixels are unknown: " + drawn.uncounted;
    if (*row.fragments == 0.0) return "not on screen";
    const std::string screen = percentText(*row.fragments / cost.pixels) + " of the screen";
    return row.share ? shareText(row) + ", " + screen : screen + ", its cost is unknown";
}

std::string tierFrameText(const ShaderTargets& targets) {
    if (!targets.tier) return "";
    const std::string device = std::string("a ") + DeviceNames::tierLabel(targets.tier->tier) + " device";
    std::string text;
    if (targets.framePixels > 0.0 && targets.renderScale < 1.0f) {
        char scale[16];
        std::snprintf(scale, sizeof(scale), "%.3g", targets.renderScale);
        text = "The pixels are this editor's whole view: " + device + " draws 3D at " + scale +
               " of its width and height, so the UI and full-resolution passes weigh more than their share says.";
    }
    if (!targets.skippedPasses.empty()) {
        std::string names;
        for (const std::string& pass : targets.skippedPasses) names += (names.empty() ? "" : ", ") + pass;
        text += (text.empty() ? "" : " ") + std::string("Not in the list, because ") + device + " does not draw them: " + names + ".";
    }
    return text;
}

}
