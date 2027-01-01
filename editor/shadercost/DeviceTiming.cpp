// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/DeviceTiming.h"

#include "json.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <unordered_map>

using json = nlohmann::json;

namespace jasperengine::editor::shadercost {

namespace {

    // the clock of an idle GPU needs some frames to rise
    constexpr size_t kSettleFrames = 10;
    constexpr size_t kFewestTimedFrames = 60;
    // a phone's timers are coarse: two medians this near are the same whatever the runs say
    constexpr double kSmallestNoiseShare = 0.01;
    constexpr double kSameScale = 0.005;

    double quantile(const std::vector<double>& sorted, double q) {
        const double at = q * static_cast<double>(sorted.size() - 1);
        const size_t low = static_cast<size_t>(at);
        const size_t high = std::min(low + 1, sorted.size() - 1);
        return sorted[low] + (sorted[high] - sorted[low]) * (at - static_cast<double>(low));
    }

    // the affected passes' time in each frame; below 0 where a part of it is not known
    std::vector<double> passTimes(const GpuCapture& capture, const std::vector<std::string>& passes) {
        if (passes.empty()) return capture.frames;
        std::vector<double> sums(capture.frames.size(), -1.0);
        for (const std::string& pass : passes) {
            const auto found = capture.passes.find(pass);
            if (found == capture.passes.end()) continue;
            for (size_t i = 0; i < sums.size(); i++)
                if (found->second[i] >= 0.0 || std::isnan(found->second[i])) sums[i] = std::max(sums[i], 0.0) + found->second[i];
        }
        return sums;
    }

    TimedRun timeRun(const std::vector<double>& times) {
        std::vector<double> known;
        for (size_t i = kSettleFrames; i < times.size(); i++)
            if (times[i] >= 0.0) known.push_back(times[i]);
        TimedRun run;
        run.frames = known.size();
        if (known.empty()) return run;
        std::sort(known.begin(), known.end());
        run.medianMs = quantile(known, 0.5);
        // the 95% interval of a median (McGill, Tukey and Larsen's notches)
        run.scatterMs = 1.57 * (quantile(known, 0.75) - quantile(known, 0.25)) / std::sqrt(static_cast<double>(known.size()));
        return run;
    }

    std::string scaleText(double scale) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f", scale);
        return text;
    }

}

bool GpuCapture::timed() const {
    return std::any_of(frames.begin(), frames.end(), [](double ms) { return ms > 0.0; }) ||
           std::any_of(passes.begin(), passes.end(), [](const auto& pass) {
               return std::any_of(pass.second.begin(), pass.second.end(), [](double ms) { return ms > 0.0; });
           });
}

bool readGpuCapture(const std::string& text, GpuCapture& out, std::string& error) {
    out = GpuCapture();
    const json root = json::parse(text, nullptr, false);
    const auto own = root.is_object() ? root.find("jasper") : root.end();
    if (!root.is_object() || own == root.end() || !own->is_object() || !own->contains("frames") || !(*own)["frames"].is_array()) {
        error = "the phone's capture is not one of the Profiler's";
        return false;
    }
    std::unordered_map<long long, size_t> places;
    for (const json& frame : (*own)["frames"]) {
        if (!frame.is_object() || !frame.contains("index") || !frame["index"].is_number_integer()) continue;
        places[frame["index"].get<long long>()] = out.frames.size();
        out.frames.push_back(frame.contains("gpuMs") && frame["gpuMs"].is_number() ? frame["gpuMs"].get<double>() : -1.0);
    }
    const auto passes = own->find("passes");
    if (passes != own->end() && passes->is_array()) {
        for (const json& pass : *passes) {
            if (!pass.is_object() || !pass.contains("frame") || !pass["frame"].is_number_integer() || !pass.contains("label") || !pass["label"].is_string()) continue;
            const auto place = places.find(pass["frame"].get<long long>());
            if (place == places.end()) continue;
            const std::string label = pass["label"].get<std::string>();
            std::vector<double>& times = out.passes.try_emplace(label, out.frames.size(), -1.0).first->second;
            const bool valid = pass.contains("valid") && pass["valid"].is_boolean() && pass["valid"].get<bool>() && pass.contains("gpuMs") && pass["gpuMs"].is_number();
            // one the driver could not time leaves its frame unknown, whatever the other passes took
            times[place->second] = valid ? std::max(times[place->second], 0.0) + pass["gpuMs"].get<double>() : std::numeric_limits<double>::quiet_NaN();
        }
    }
    if (const auto events = root.find("traceEvents"); events != root.end() && events->is_array()) {
        for (const json& event : *events) {
            if (!event.is_object() || event.value("ph", json()) != "C" || event.value("name", json()) != "Render scale") continue;
            const json values = event.value("args", json::object());
            if (!values.is_object() || !values.contains("value") || !values["value"].is_number()) continue;
            const double scale = values["value"].get<double>();
            out.lowestScale = out.highestScale > 0.0 ? std::min(out.lowestScale, scale) : scale;
            out.highestScale = std::max(out.highestScale, scale);
        }
    }
    return true;
}

std::vector<std::string> affectedPasses(ShaderType type) {
    if (type == ShaderType::POSTPROCESS) return {"user post-process", "uber"};
    if (type == ShaderType::UI_EFFECT) return {"html ui", "html ui layer", "html ui post"};
    return {"camera", "camera layer", "camera rtt", "oit accumulation", "canvas group layer"};
}

const char* timingName(DeviceTiming::Result result) {
    switch (result) {
        case DeviceTiming::Result::Faster: return "faster";
        case DeviceTiming::Result::Slower: return "slower";
        case DeviceTiming::Result::NoDifference: break;
    }
    return "no_measurable_difference";
}

DeviceTiming compareTimes(const std::array<GpuCapture, 4>& captures, const std::vector<std::string>& passes) {
    constexpr bool kAfter[4] = {false, true, true, false};
    DeviceTiming timing;
    if (!std::all_of(captures.begin(), captures.end(), [](const GpuCapture& capture) { return capture.timed(); })) {
        timing.why = "the phone's graphics driver gives no GPU times";
        return timing;
    }
    // the ones every run has: a pass only one of the versions draws would compare two different things
    for (const std::string& pass : passes)
        if (std::all_of(captures.begin(), captures.end(), [&pass](const GpuCapture& capture) { return capture.passes.count(pass) > 0; })) timing.passes.push_back(pass);

    for (size_t i = 0; i < captures.size(); i++) {
        TimedRun run = timeRun(passTimes(captures[i], timing.passes));
        run.after = kAfter[i];
        timing.runs.push_back(run);
    }
    const size_t fewest = std::min_element(timing.runs.begin(), timing.runs.end(), [](const TimedRun& a, const TimedRun& b) { return a.frames < b.frames; })->frames;
    if (fewest < kFewestTimedFrames) {
        timing.why = "only " + std::to_string(fewest) + " frames of a run were timed, and it takes " + std::to_string(kFewestTimedFrames) + ": give a longer recording";
        return timing;
    }

    timing.measured = true;
    timing.beforeMs = (timing.runs[0].medianMs + timing.runs[3].medianMs) / 2.0;
    timing.afterMs = (timing.runs[1].medianMs + timing.runs[2].medianMs) / 2.0;
    timing.noiseMs = std::max({std::fabs(timing.runs[0].medianMs - timing.runs[3].medianMs), std::fabs(timing.runs[1].medianMs - timing.runs[2].medianMs),
                               timing.beforeMs * kSmallestNoiseShare});
    for (const TimedRun& run : timing.runs) timing.noiseMs = std::max(timing.noiseMs, run.scatterMs);

    double lowest = captures[0].lowestScale, highest = captures[0].highestScale;
    for (const GpuCapture& capture : captures) {
        lowest = std::min(lowest, capture.lowestScale);
        highest = std::max(highest, capture.highestScale);
    }
    if (highest - lowest > kSameScale) {
        timing.why = "Dynamic Resolution drew the runs at different sizes (render scale " + scaleText(lowest) + " to " + scaleText(highest) + "): turn it off to time a shader";
        return timing;
    }
    if (std::fabs(timing.afterMs - timing.beforeMs) <= timing.noiseMs) {
        timing.why = "the difference is inside the noise of the runs";
        return timing;
    }
    timing.result = timing.afterMs < timing.beforeMs ? DeviceTiming::Result::Faster : DeviceTiming::Result::Slower;
    return timing;
}

}
