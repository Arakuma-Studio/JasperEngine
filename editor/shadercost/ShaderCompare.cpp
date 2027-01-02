// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCompare.h"

#include "Engine.h"
#include "Project.h"
#include "Scene.h"
#include "jobs/JobSystem.h"
#include "pool/ShaderPool.h"
#include "project/ProjectSettings.h"
#include "project/ProjectShaders.h"
#include "render/OffscreenDraw.h"
#include "render/RenderUtil.h"
#include "render/SystemRender.h"
#include "shader/ShaderBuilder.h"
#include "shader/ShaderManifest.h"
#include "shader/ShaderSourceOverrides.h"
#include "shadercost/HalfPrecision.h"
#include "shadercost/HalfPrecisionProbe.h"
#include "shadercost/ShaderCostFork.h"
#include "shadercost/ShaderCostTargets.h"
#include "shadercost/ShaderPreviewScene.h"
#include "subsystem/RenderSystem.h"
#include "texture/Framebuffer.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
#include <utility>

using json = nlohmann::json;

namespace jasperengine::editor::shadercost {

namespace {

    // a gain or a loss under this is a rounding of the tool's own numbers
    constexpr double kCostEpsilon = 1e-4;
    constexpr double kWorseShare = 1.01;
    constexpr double kCompareFrameMs = 12.0;
    // with nothing coming ready for this long, something never will
    constexpr double kStuckSeconds = 90.0;
    constexpr int kMostRestarts = 5;
    constexpr double kSceneTime = 1.7;
    constexpr unsigned int kMostSceneSize = 4096;
    // the frames an open scene takes to notice its shader is gone and ask for the new one
    constexpr int kSceneReloadFrames = 3;
    // of the reduced-precision results the phone's build has: a desktop build with fewer lost them to an #ifdef
    constexpr double kSameHalfShare = 0.9;

    double compareNow() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    std::string compareNumber(double value) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.2f", value);
        return text;
    }

    std::string compareNumber(const std::optional<double>& value) {
        return value ? compareNumber(*value) : "unknown";
    }

    // "-50%", "same", "" without both
    std::string cyclesChange(const std::optional<double>& before, const std::optional<double>& after) {
        if (!before || !after) return "";
        if (*before <= 0.0) return *after > 0.0 ? "new" : "same";
        const double percent = (*after / *before - 1.0) * 100.0;
        if (std::fabs(percent) < 0.5) return "same";
        char text[32];
        std::snprintf(text, sizeof(text), "%+.0f%%", percent);
        return text;
    }

    std::string percentChange(double before, double after) {
        if (before <= 0.0) return "";
        char text[32];
        std::snprintf(text, sizeof(text), " (%+.0f%%)", (after - before) / before * 100.0);
        return text;
    }

    std::string replaceAll(std::string text, const std::string& from, const std::string& to) {
        for (size_t at = text.find(from); !from.empty() && at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
        return text;
    }

    // What of a compiler's log fits a sentence
    std::string firstLines(const std::string& text, size_t lines) {
        size_t end = 0;
        while (lines > 0 && end < text.size()) {
            end = text.find('\n', end);
            if (end == std::string::npos) return text;
            end++;
            lines--;
        }
        return text.substr(0, end);
    }

    // The reduced-precision results of the builds that share it
    struct HalfCounts {
        std::atomic<size_t> reduced{0};
        std::atomic<size_t> unsupported{0};

        void add(const HalfPrecisionCount& count) {
            reduced += count.reduced;
            unsupported += count.unsupported;
        }
    };

    ShaderVariantCompiler::SpirvFilterFn countingFilter(std::shared_ptr<HalfCounts> counts) {
        return [counts](ShaderStageType, std::vector<uint32_t>& spirv, std::string&) {
            HalfPrecisionCount count;
            if (countHalfPrecision(spirv, count)) counts->add(count);
            return true;
        };
    }

    ShaderVariantCompiler::SpirvFilterFn roundingFilter(std::shared_ptr<HalfCounts> counts) {
        return [counts](ShaderStageType, std::vector<uint32_t>& spirv, std::string& error) {
            HalfPrecisionCount count;
            if (!roundHalfPrecision(spirv, count)) {
                error = "its 16-bit maths could not be rewritten";
                return false;
            }
            counts->add(count);
            return true;
        };
    }

    // One picture of one colour shows nothing of a shader (a NaN is something)
    bool isFlat(const FloatImage& image) {
        for (size_t i = 4; i < image.rgba.size(); i++)
            if ((i & 3) != 3 && !(std::fabs(image.rgba[i] - image.rgba[i & 3]) <= 1.0f / 512.0f)) return false;
        return true;
    }

    std::vector<ShaderComparison*>& liveComparisons() {
        static std::vector<ShaderComparison*> comparisons;
        return comparisons;
    }

    std::function<void()>& comparisonFrameRequester() {
        static std::function<void()> requester;
        return requester;
    }

    std::function<bool(bool)>& comparisonThumbnailHold() {
        static std::function<bool(bool)> hold;
        return hold;
    }

    void addReason(std::vector<CompareReason>& reasons, const char* code, std::string message) {
        reasons.push_back({code, std::move(message)});
    }

    std::string costPlace(const ShaderCompareReport& report, const CompareCost& cost) {
        std::string place = cost.gpu + (cost.stage == CostStage::Vertex ? " vertex" : "");
        if (report.variants.size() > 1 && cost.variant < report.variants.size()) place += " (" + report.variants[cost.variant] + ")";
        return place;
    }

    std::string worseText(const ShaderCompareReport& report, const CompareCost& cost) {
        std::string text;
        const auto add = [&text](const std::string& part) { text += (text.empty() ? "" : ", ") + part; };
        if (cost.costWorse) add(compareNumber(cost.before) + " to " + compareNumber(cost.after) + " cycles");
        if (cost.cheapestWorse) add("its cheapest path takes " + compareNumber(cost.cheapestAfter) + " cycles, " + compareNumber(cost.cheapestBefore) + " before");
        if (cost.spillWorse) add("spills " + compareNumber(cost.spillAfter) + " bytes to memory, " + compareNumber(cost.spillBefore) + " before");
        if (cost.occupancyWorse) add("runs " + compareNumber(cost.occupancyAfter) + "% of its threads at once, " + compareNumber(cost.occupancyBefore) + "% before");
        return costPlace(report, cost) + ": " + text;
    }

    bool lowerBy1Percent(const std::optional<double>& before, const std::optional<double>& after) {
        return before && after && *before > *after * kWorseShare + kCostEpsilon;
    }

    // What of a cost got better, "" for nothing. The cycles count only when both versions' loops take the same turns.
    std::string betterText(const CompareCost& cost) {
        std::string text;
        const auto add = [&text](const std::string& part) { text += (text.empty() ? "" : ", ") + part; };
        if (cost.turns == LoopTurns::Same && lowerBy1Percent(cost.before, cost.after)) add(compareNumber(cost.before) + " to " + compareNumber(cost.after) + " cycles");
        if (cost.turns != LoopTurns::Same && cheapestBetter(cost))
            add("its cheapest path takes " + compareNumber(cost.cheapestAfter) + " cycles, " + compareNumber(cost.cheapestBefore) + " before");
        if (cost.spillBefore && cost.spillAfter && *cost.spillAfter < *cost.spillBefore)
            add("spills " + compareNumber(cost.spillAfter) + " bytes to memory, " + compareNumber(cost.spillBefore) + " before");
        if (cost.occupancyBefore && cost.occupancyAfter && *cost.occupancyAfter > *cost.occupancyBefore)
            add("runs " + compareNumber(cost.occupancyAfter) + "% of its threads at once, " + compareNumber(cost.occupancyBefore) + "% before");
        return text;
    }

    // Loops counted at another maximum on the main GPU: a lower one makes the count smaller and no pixel cheaper, so the
    // cycles alone are never a gain, and only a review can end what they leave open. `other`: of the main GPU, the
    // fragment stage first.
    void decideOtherTurns(const ShaderCompareReport& report, const CompareCost& other, std::vector<CompareReason>& revert, std::vector<CompareReason>& review,
                          std::vector<CompareReason>& good) {
        std::string better;
        bool worse = false, dearer = false, cheaperWithMore = false;
        for (const CompareCost& cost : report.costs) {
            if (cost.gpu != report.mainGpu) continue;
            if (const std::string text = betterText(cost); !text.empty()) better += (better.empty() ? "" : "; ") + costPlace(report, cost) + ": " + text;
            worse |= cost.worse();
            dearer |= cost.costWorse && cost.turns == LoopTurns::Fewer;
            cheaperWithMore |= cost.turns == LoopTurns::More && lowerBy1Percent(cost.before, cost.after);
        }
        const std::string cycles = compareNumber(other.before) + " cycles before, " + compareNumber(other.after) + " after";
        if (dearer) {
            addReason(revert, "not_cheaper", "Dearer on " + report.mainGpu + ", although its loops are counted at fewer turns: " + cycles + ".");
            return;
        }
        if (worse && better.empty() && !cheaperWithMore) {
            addReason(revert, "not_cheaper", "Not cheaper on " + report.mainGpu + ": something got worse, and nothing better.");
            return;
        }
        const std::string before = loopTurnsText(other.loopsBefore), after = loopTurnsText(other.loopsAfter);
        addReason(review, "loop_maximum_changed",
                  "The cycles of " + costPlace(report, other) + " cannot be compared (" + cycles + "): " +
                      (before == after ? "what ends its loops changed." : "loops that the scene ends are counted at " + before + " before, " + after + " after."));
        if (!better.empty()) addReason(good, "better_in_the_rest", "What can be compared got better. " + better + ".");
    }

    // No fewer cycles on the basis that counts, and fewer on the shortest path, which every pixel takes at least: a gain,
    // and false when it is none. It then rests on that path, so a longer one anywhere is something worse.
    bool decideCheapestPath(ShaderCompareReport& report, double before, double after, std::vector<CompareReason>& good) {
        std::string better;
        for (const CompareCost& cost : report.costs) {
            if (cost.gpu != report.mainGpu || cost.stage != CostStage::Fragment || !cheapestBetter(cost)) continue;
            better += (better.empty() ? "" : "; ") + costPlace(report, cost) + ": " + compareNumber(cost.cheapestBefore) + " to " + compareNumber(cost.cheapestAfter) +
                      " cycles" + percentChange(*cost.cheapestBefore, *cost.cheapestAfter);
        }
        if (better.empty()) return false;
        for (CompareCost& cost : report.costs) cost.cheapestWorse = lowerBy1Percent(cost.cheapestAfter, cost.cheapestBefore);
        const bool longest = std::all_of(report.costs.begin(), report.costs.end(), [&report](const CompareCost& cost) {
            return cost.gpu != report.mainGpu || cost.stage != CostStage::Fragment || cost.basis == CostBasis::Longest;
        });
        addReason(good, "cheapest_path_cheaper", "The cheapest path, which every pixel pays at least, got cheaper. " + better + ". " +
                                                     (longest ? "The longest path" : "All the code together") + ": " + compareNumber(before) + " before, " +
                                                     compareNumber(after) + " after.");
        return true;
    }

    std::string differenceText(const ShaderCompareReport& report, const CompareImage& image) {
        const ImageDifference& d = image.difference;
        std::string text = image.view + ": ";
        if (!d.comparable) return text + d.problem;
        char numbers[200];
        if (report.tolerance == ImageTolerance::Identical)
            std::snprintf(numbers, sizeof(numbers), "%.1f/255 apart at pixel %d, %d (at most %.1f/255 passes)", d.largest * 255.0, d.x, d.y,
                          std::max(kIdenticalLargest, image.noise.largest) * 255.0);
        else
            std::snprintf(numbers, sizeof(numbers), "FLIP mean %.3f, 99th percentile %.3f, peak %.3f", d.flipMean, d.flipP99, d.flipPeak);
        return text + numbers;
    }

    // R48: the pictures and the time are two answers, each with its own words
    void decideDevice(const ShaderCompareReport& report, std::vector<CompareReason>& revert, std::vector<CompareReason>& review, std::vector<CompareReason>& good) {
        const DeviceCompareReport& device = *report.device;
        const std::string phone = device.name + (device.gpu.empty() ? "" : " (" + device.gpu + ")");
        if (!device.left.empty()) addReason(review, "left_on_device", device.left);
        if (!device.error.empty()) {
            addReason(review, "device_not_compared", "Nothing was compared on a phone: " + device.error + ".");
            return;
        }
        if (!device.failure.empty()) {
            addReason(revert, "fails_on_device", "The new version does not work on " + phone + ": " + device.failure + ".");
            return;
        }
        // the phone picks its variants itself: cycles of another phone's say nothing about what it was timed with
        const bool otherTier = report.tier && !device.tier.empty() && device.tier != DeviceNames::tier(report.tier->tier);
        const bool otherPhone = report.tier && report.tier->source == CostTier::Source::Device && !device.gpu.empty() && device.gpu != report.tier->gpu;
        if (otherTier || otherPhone)
            addReason(review, "cycles_of_another_phone", "The cycles are of the shader " + tierText(*report.tier) + ", not of what " + phone + " draws" +
                                                             (device.tier.empty() ? "" : " at tier " + device.tier) + ": compare again, its GPU and tier are known now.");

        if (!device.pictureProblem.empty()) {
            addReason(review, "device_picture_not_comparable", "The pictures of " + phone + " cannot be compared: " + device.pictureProblem + ".");
        } else if (!device.looksTheSame) {
            CompareImage image;
            image.view = "the same frame of the replay";
            image.difference = device.difference;
            image.noise = device.noise;
            addReason(revert, "looks_different_on_device", "It does not look the same on " + phone + ". " + differenceText(report, image) + ".");
        } else {
            addReason(good, "looks_the_same_on_device", "It looks the same on " + phone + (device.mali ? "." : ", which is no Mali and proves nothing about 16-bit maths on one."));
        }

        const DeviceTiming& timing = device.timing;
        if (!timing.measured) {
            addReason(good, "gpu_time_unknown", "No measurable difference in GPU time: it was not measured on " + device.name + ", because " + timing.why + ".");
            return;
        }
        const std::string of = timing.passes.empty() ? "GPU time of the frame" : "GPU time of the passes it draws in";
        const std::string numbers = compareNumber(timing.beforeMs) + " to " + compareNumber(timing.afterMs) + " ms, noise " + compareNumber(timing.noiseMs) + " ms";
        switch (timing.result) {
            case DeviceTiming::Result::Faster:
                addReason(good, "faster_on_device", "Faster on " + phone + ": " + of + " " + numbers + "."); break;
            case DeviceTiming::Result::Slower:
                addReason(review, "slower_on_device", "Slower on " + phone + ": " + of + " " + numbers + "."); break;
            case DeviceTiming::Result::NoDifference:
                addReason(good, "no_measurable_difference", "No measurable difference on " + phone + ", " + of + " " + numbers + ": " + timing.why + "."); break;
        }
    }

}

const char* compareViewName(CompareView view) {
    switch (view) {
        case CompareView::Preview: return "preview";
        case CompareView::Scene: return "scene";
        case CompareView::None: return "none";
    }
    return "none";
}

const char* precisionName(ShaderPrecision precision) {
    switch (precision) {
        case ShaderPrecision::Unchanged: return "unchanged";
        case ShaderPrecision::Emulated: return "emulated";
        case ShaderPrecision::Unverified: return "unverified";
        case ShaderPrecision::Device: return "device";
    }
    return "unverified";
}

const char* verdictName(CompareVerdict verdict) {
    switch (verdict) {
        case CompareVerdict::Keep: return "keep";
        case CompareVerdict::Review: return "review";
        case CompareVerdict::Revert: return "revert";
    }
    return "revert";
}

ShaderKey comparedVariant(ShaderKey key) {
    const std::string name = ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(key));
    const std::vector<std::string> features = ShaderReference::getFeatures(name);
    if (ShaderPool::getShaderTypeFromKey(key) != ShaderType::MESH || sourceOf(key) != ShaderSource::Project ||
        std::any_of(features.begin(), features.end(), ShaderReference::isBlendDefine))
        return key;
    // the manifest's features alone pass it, and a fork of Lit has no manifest: the engine's defines go back in
    const std::string blended = RenderSystem::withEngineDefines(ShaderReference::getColorVariantReference(name, {}, MaterialBlendMode::AUTO), features);
    return ShaderPool::getShaderKey(ShaderType::MESH, ShaderPool::getPropertiesFromKey(key), ShaderPool::registerCustomShader(blended));
}

bool cheapestBetter(const CompareCost& cost) {
    return lowerBy1Percent(cost.cheapestBefore, cost.cheapestAfter);
}

CompareCost compareCost(const std::string& gpu, CostStage stage, size_t variant, const ShaderStageCost* before, const ShaderStageCost* after) {
    CompareCost cost;
    cost.gpu = gpu;
    cost.stage = stage;
    cost.variant = variant;
    const bool longest = (!before || before->basis() == CostBasis::Longest) && (!after || after->basis() == CostBasis::Longest);
    cost.basis = longest ? CostBasis::Longest : CostBasis::Total;
    const auto read = [&cost](const ShaderStageCost* from, std::optional<double>& cycles, std::string& unit, std::optional<double>& spill, std::optional<double>& occupancy) {
        if (!from) return;
        cycles = from->cost(cost.basis);
        if (const HardwareUnit* limiting = from->limitingUnit(cost.basis)) unit = limiting->label;
        spill = from->statistic(kSpillBytes);
        occupancy = from->statistic(kThreadOccupancy);
    };
    read(before, cost.before, cost.unitBefore, cost.spillBefore, cost.occupancyBefore);
    read(after, cost.after, cost.unitAfter, cost.spillAfter, cost.occupancyAfter);
    if (before && after) cost.turns = compareLoopTurns(before->loops, after->loops);
    if (before) cost.cheapestBefore = before->cheapest();
    if (after) cost.cheapestAfter = after->cheapest();
    if (cost.turns != LoopTurns::Same) {
        cost.loopsBefore = boundedLoops(before->loops);
        cost.loopsAfter = boundedLoops(after->loops);
        cost.cheapestWorse = lowerBy1Percent(cost.cheapestAfter, cost.cheapestBefore);
    }
    // more cycles for fewer turns are more in any case
    cost.costWorse = (cost.turns == LoopTurns::Same || cost.turns == LoopTurns::Fewer) && lowerBy1Percent(cost.after, cost.before);
    cost.spillWorse = cost.spillBefore && cost.spillAfter && *cost.spillAfter > *cost.spillBefore;
    cost.occupancyWorse = cost.occupancyBefore && cost.occupancyAfter && *cost.occupancyAfter < *cost.occupancyBefore;
    return cost;
}

std::optional<double> ShaderCompareReport::mainCycles(CostStage stage, bool ofAfter) const {
    double sum = 0.0;
    bool any = false;
    for (const CompareCost& cost : costs) {
        if (cost.gpu != mainGpu || cost.stage != stage) continue;
        const std::optional<double>& value = ofAfter ? cost.after : cost.before;
        if (!value) return std::nullopt;
        sum += *value;
        any = true;
    }
    return any ? std::optional<double>(sum) : std::nullopt;
}

void decide(ShaderCompareReport& report) {
    std::vector<CompareReason> revert, review, good;

    if (!report.compileError.empty()) {
        addReason(revert, "does_not_compile", "The new version does not compile: " + report.compileError);
    } else {
        const std::optional<double> before = report.mainCycles(CostStage::Fragment, false), after = report.mainCycles(CostStage::Fragment, true);
        const std::optional<double> vertexBefore = report.mainCycles(CostStage::Vertex, false), vertexAfter = report.mainCycles(CostStage::Vertex, true);
        const bool same = before && after && std::fabs(*after - *before) <= kCostEpsilon;
        const auto otherTurns = std::find_if(report.costs.begin(), report.costs.end(), [&report](const CompareCost& cost) {
            return cost.gpu == report.mainGpu && cost.turns != LoopTurns::Same;
        });
        if (!before || !after) {
            addReason(revert, "not_cheaper", "The cost on " + report.mainGpu + " is unknown, so nothing says that it is cheaper.");
        } else if (otherTurns != report.costs.end()) {
            decideOtherTurns(report, *otherTurns, revert, review, good);
        } else if (*after < *before - kCostEpsilon) {
            addReason(good, "cheaper", report.mainGpu + ": " + compareNumber(before) + " to " + compareNumber(after) + " cycles per pixel" + percentChange(*before, *after) + ".");
        } else if (same && vertexBefore && vertexAfter && *vertexAfter < *vertexBefore - kCostEpsilon) {
            addReason(good, "cheaper", report.mainGpu + ": the same " + compareNumber(after) + " cycles per pixel, " + compareNumber(vertexBefore) + " to " +
                                           compareNumber(vertexAfter) + " per vertex" + percentChange(*vertexBefore, *vertexAfter) + ".");
        } else if (!decideCheapestPath(report, *before, *after, good)) {
            addReason(revert, "not_cheaper", "Not cheaper on " + report.mainGpu + ": " + compareNumber(before) + " cycles per pixel before, " + compareNumber(after) + " after.");
        }

        std::string worseMain, worseElsewhere, unknown;
        for (const CompareCost& cost : report.costs) {
            const auto add = [](std::string& list, const std::string& text) { list += (list.empty() ? "" : "; ") + text; };
            if (cost.worse()) add(cost.gpu == report.mainGpu ? worseMain : worseElsewhere, worseText(report, cost));
            if (!cost.before != !cost.after || (!cost.before && !cost.after && cost.stage == CostStage::Fragment)) add(unknown, costPlace(report, cost));
        }
        if (!worseMain.empty()) addReason(review, "worse_on_main", "Worse in another way on the main GPU. " + worseMain + ".");
        if (!worseElsewhere.empty()) addReason(review, "worse_elsewhere", "Worse on another GPU. " + worseElsewhere + ".");
        if (!unknown.empty()) addReason(review, "not_measured", "Not measured, so not known to be as good: " + unknown + ".");
    }

    // the worst picture of each kind; at 16 bits only when the ordinary ones pass, since both show the same mistake
    const auto worstOf = [&report](bool sixteenBits) {
        const CompareImage* worst = nullptr;
        double share = 0.0;
        for (const CompareImage& image : report.images) {
            if (image.passed || image.sixteenBits != sixteenBits) continue;
            const double here = toleranceShare(image.difference, image.noise, report.tolerance);
            if (!worst || here > share) {
                worst = &image;
                share = here;
            }
        }
        return worst;
    };
    if (const CompareImage* image = worstOf(false)) {
        addReason(revert, image->difference.comparable ? "looks_different" : "not_finite", "It does not look the same. " + differenceText(report, *image) + ".");
    } else if (const CompareImage* half = worstOf(true)) {
        addReason(revert, "breaks_at_16_bits", "It breaks at 16 bits, as a phone runs mediump: keep highp for coordinates, positions, depth and time. " +
                                                   differenceText(report, *half) + ".");
    }
    if (report.compileError.empty()) {
        if (report.images.empty()) addReason(review, "not_looked_at", "Its picture was not compared (view none): compare with view preview or scene.");
        if (!report.otherVariant.empty())
            addReason(review, "other_variant", "The preview drew another variant than the one measured (" + report.otherVariant + "): compare with view scene.");
        if (report.precision == ShaderPrecision::Unverified)
            addReason(review, "precision_unverified", "It uses reduced precision that was not checked at 16 bits" +
                                                          (report.precisionProblem.empty() ? std::string() : " (" + report.precisionProblem + ")") + ": look at it on a phone.");
    }

    if (report.device) decideDevice(report, revert, review, good);

    report.verdict = !revert.empty() ? CompareVerdict::Revert : !review.empty() ? CompareVerdict::Review : CompareVerdict::Keep;
    if (report.verdict == CompareVerdict::Keep) addReason(good, "looks_the_same", "It looks the same in every view" +
                                                          std::string(report.precision == ShaderPrecision::Emulated ? ", at 16 bits too." : "."));
    report.reasons = std::move(revert);
    for (std::vector<CompareReason>* more : {&review, &good}) report.reasons.insert(report.reasons.end(), more->begin(), more->end());
}

void addDevice(ShaderCompareReport& report, DeviceCompareReport device) {
    // one frame of a replay does not outweigh a view that breaks at 16 bits
    const bool breaks = std::any_of(report.images.begin(), report.images.end(), [](const CompareImage& image) { return image.sixteenBits && !image.passed; });
    if (device.passed() && device.mali && !breaks) {
        report.precision = ShaderPrecision::Device;
        report.precisionProblem.clear();
    }
    report.device = std::move(device);
    decide(report);
}

std::string changeText(const CompareCost& cost) {
    // with other loop maximums a percentage would read as a gain
    const std::string cycles = cost.turns == LoopTurns::Same || cost.costWorse ? cyclesChange(cost.before, cost.after) : "not comparable";
    return cycles + (cost.spillWorse ? ", spills more" : "") + (cost.occupancyWorse ? ", fewer threads" : "");
}

std::string verdictText(const ShaderCompareReport& report) {
    std::string text = std::string(verdictName(report.verdict)) + ":";
    for (const CompareReason& reason : report.reasons) text += " " + reason.message;
    return text;
}

bool drawNothing(std::vector<uint32_t>& spirv) {
    constexpr uint32_t kMagic = 0x07230203u, kEntryPoint = 15, kFragment = 4, kFunction = 54, kFunctionEnd = 56, kReturn = (1u << 16) | 253u, kKill = (1u << 16) | 252u;
    if (spirv.size() < 5 || spirv[0] != kMagic) return false;
    uint32_t entry = 0;
    bool inside = false, found = false;
    for (size_t i = 5; i < spirv.size();) {
        const uint32_t op = spirv[i] & 0xffffu, words = spirv[i] >> 16;
        if (words == 0 || i + words > spirv.size()) return false;
        if (op == kEntryPoint && words >= 3 && spirv[i + 1] == kFragment) entry = spirv[i + 2];
        else if (op == kFunction && words >= 5) inside = entry != 0 && spirv[i + 2] == entry;
        else if (op == kFunctionEnd) inside = false;
        // the returns alone: all its code, and so all its uniforms and textures, stay in use
        else if (inside && spirv[i] == kReturn) {
            spirv[i] = kKill;
            found = true;
        }
        i += words;
    }
    return entry == 0 || found;   // another stage stays as it is
}

struct ShaderComparison::Impl {
    enum class Stage { Sources, Costs, Probe, Preview, Scene, Done };
    enum class Slot { Before, After, Again, Before16, After16, Nothing };

    ShaderComparison* owner = nullptr;
    Project* project = nullptr;
    ShaderCostService* service = nullptr;
    ShaderCompareRequest request;
    ShaderCompareReport result;
    std::function<void()> onFinished, onProgress;
    std::shared_ptr<ShaderComparison> self;   // while it runs
    bool finished = false;

    Stage stage = Stage::Sources;
    ShaderType type = ShaderType::MESH;
    bool versionsAsked = false, versionsRead = false;
    std::string versionsError;

    std::shared_ptr<ShaderCostJob> costs;
    std::shared_ptr<HalfCounts> phoneHalf = std::make_shared<HalfCounts>();   // of the after version's GLSL ES
    std::shared_ptr<HalfCounts> editorHalf = std::make_shared<HalfCounts>();  // rounded in what the editor drew of it
    bool guard = false;             // the 16-bit pictures are drawn too
    std::unique_ptr<HalfPrecisionProbe> probe;

    PreviewMaterial material;
    std::map<Slot, std::unique_ptr<ShaderPreviewScene>> scenes;
    size_t variant = 0;
    size_t view = 0;
    size_t slot = 0;
    std::map<Slot, FloatImage> images;
    bool shown = false;             // a view of this variant showed something
    bool floatTargets = false;

    std::unique_ptr<Framebuffer> target;
    bool warmed = false;
    int framesSinceSwap = 0;
    bool sceneOverridden = false;
    bool thumbnailsHeld = false;
    std::optional<double> pinnedBefore;   // while the open scenes stand still for their pictures

    struct Compared {
        std::vector<CompareImage> images;
        std::map<Slot, FloatImage> pixels;
        bool flat = false;
        bool visible = true;
    };
    jobs::Task<Compared> comparing;
    bool isComparing = false;
    double worstShare = -1.0;

    std::vector<std::string> overridden;   // names in ShaderSourceOverrides
    uint32_t revision = 0;
    int restarts = 0;
    std::string waitingFor;
    double lastMove = 0.0;

    // ---- names

    std::string alias(Slot of) const {
        const char* suffix = of == Slot::After ? "after" : of == Slot::Before16 ? "before16" : of == Slot::After16 ? "after16" : "before";
        return ShaderVersions::aliasOf(result.shader, suffix);
    }
    std::string aliasOfVariant(Slot of, size_t index) const {
        const std::string name = ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(request.shaders[index]));
        return ShaderReference::withFeatures(alias(of), ShaderReference::getFeatures(name));
    }
    // Every light of the scene is directional: as each version takes Lit's variant for it or not, by its own text
    bool directionalLights() const {
        const auto shorter = [](ShaderKey key) { return ShaderPool::getShaderTypeFromKey(key) == ShaderType::MESH && (key.properties & ShaderPool::getDirectionalOnlyProperty()) != 0; };
        return request.directionalLights || std::any_of(request.shaders.begin(), request.shaders.end(), shorter);
    }
    ShaderKey keyOf(Slot of, size_t index) const {
        return directionalLights() ? directionalVariant(request.shaders[index], versionOf(of)) : request.shaders[index];
    }
    ShaderKey aliasKey(Slot of, size_t index) const {
        const ShaderKey key = keyOf(of, index);
        return ShaderPool::getShaderKey(type, ShaderPool::getPropertiesFromKey(key), ShaderPool::registerCustomShader(aliasOfVariant(of, index)));
    }
    // a compiler names the file it was given
    std::string realNames(std::string text) const {
        for (Slot of : {Slot::Before16, Slot::After16, Slot::Before, Slot::After}) {
            const std::string name = alias(of), real = result.shader;
            const auto stem = [](const std::string& path) { return path.size() > 5 && path.compare(path.size() - 5, 5, ".frag") == 0 ? path.substr(0, path.size() - 5) : path; };
            text = replaceAll(std::move(text), stem(name), stem(real));
        }
        return text;
    }
    const ShaderVersion& versionOf(Slot of) const { return of == Slot::After || of == Slot::After16 ? result.after : result.before; }

    // ---- sources

    std::shared_ptr<ShaderSourceOverride> sourcesOf(Slot of, const std::string& name) {
        std::shared_ptr<ShaderSourceOverride> sources = ShaderVersions::as(versionOf(of), name);
        if (of == Slot::Before16) sources->filter = roundingFilter(std::make_shared<HalfCounts>());
        if (of == Slot::After16) sources->filter = roundingFilter(editorHalf);
        if (of == Slot::Nothing) {
            sources->filter = [](ShaderStageType, std::vector<uint32_t>& spirv, std::string& error) {
                if (drawNothing(spirv)) return true;
                error = "it could not be hidden";
                return false;
            };
        }
        return sources;
    }

    void give(const std::string& name, std::shared_ptr<const ShaderSourceOverride> sources) {
        const bool known = std::find(overridden.begin(), overridden.end(), name) != overridden.end();
        if (sources && !known) overridden.push_back(name);
        if (!sources) overridden.erase(std::remove(overridden.begin(), overridden.end(), name), overridden.end());
        ShaderSourceOverrides::set(name, std::move(sources));
        project->shaders().invalidateCustomShaders([&name](const std::string& fork) { return ShaderReference::getBase(fork) == name; });
        revision = ShaderBuilder::getCustomSourceRevision();
    }

    bool buildFailed(const std::string& name) const {
        return ShaderPool::hasFailedCustomShader([&name](const std::string& custom) { return ShaderReference::getBase(custom) == name; });
    }

    // The compiler's words for a version the editor could not draw
    std::string buildError(Slot of, size_t index) {
        try {
            ShaderBuilder builder;
            const std::string name = alias(of);
            builder.buildShaderFrom(aliasKey(of, index), ShaderPool::getShaderBackend(), sourcesOf(of, name));
        } catch (const std::exception& e) {
            return firstLines(realNames(e.what()), 8);
        }
        return "the graphics driver refused it";
    }

    // Somebody touched the project's shaders. The same files: what was being drawn is drawn again; other ones: it ends.
    bool filesStillTheSame() {
        if (ShaderBuilder::getCustomSourceRevision() == revision) return true;
        ShaderVersion now;
        std::string error;
        if (!ShaderVersions::current(project, result.shader, type, now, error) || !now.sameSources(result.after) || ++restarts > kMostRestarts) {
            fail(result.shader + " changed while it was compared: call again.");
            return false;
        }
        revision = ShaderBuilder::getCustomSourceRevision();
        slot = 0;
        images.clear();
        scenes.clear();
        if (sceneOverridden) swapScene();
        return true;
    }

    // ---- the run

    void to(Stage next) {
        stage = next;
        waitingFor.clear();
        lastMove = compareNow();
    }

    void fail(const std::string& why) {
        result.error = why;
        finish();
    }

    void cleanUp() {
        if (costs && !costs->done()) costs->cancel();
        scenes.clear();
        probe.reset();
        if (target) target->destroy();
        target.reset();
        if (floatTargets) setOffscreenFloatTargets(false);
        floatTargets = false;
        for (const std::string& name : std::vector<std::string>(overridden)) give(name, nullptr);
        unpinTime();
        if (thumbnailsHeld && comparisonThumbnailHold()) comparisonThumbnailHold()(false);
        thumbnailsHeld = false;
    }

    void finish() {
        if (finished) return;
        finished = true;
        stage = Stage::Done;
        cleanUp();
        auto& live = liveComparisons();
        live.erase(std::remove(live.begin(), live.end(), owner), live.end());
        const std::shared_ptr<ShaderComparison> held = std::move(self);
        onProgress = nullptr;
        if (const std::function<void()> done = std::move(onFinished)) done();
    }

    void judge() {
        if (guard && result.precision == ShaderPrecision::Emulated) {
            const double phone = static_cast<double>(phoneHalf->reduced.load()), editor = static_cast<double>(editorHalf->reduced.load());
            if (editorHalf->unsupported > 0) unverified("some of its reduced-precision values are of a type that cannot be rounded here");
            else if (editor < phone * kSameHalfShare) unverified("this computer's build of it has less reduced precision than the phone's");
        }
        decide(result);
        finish();
    }

    void unverified(const std::string& why) {
        result.precision = ShaderPrecision::Unverified;
        result.precisionProblem = why;
    }

    // One step; false to come back on a later frame
    bool advance() {
        if (stage != Stage::Sources && !filesStillTheSame()) return false;
        switch (stage) {
            case Stage::Sources: return advanceSources();
            case Stage::Costs: return advanceCosts();
            case Stage::Probe: return advanceProbe();
            case Stage::Preview: return advancePreview();
            case Stage::Scene: return advanceScene();
            case Stage::Done: return false;
        }
        return false;
    }

    bool advanceSources() {
        if (!versionsAsked) {
            versionsAsked = true;
            std::string error;
            if (!ShaderVersions::current(project, result.shader, type, result.after, error)) {
                fail(error);
                return false;
            }
            if (request.compareTo == "engine") {
                versionsRead = ShaderVersions::engine(result.after, result.before, result.origin, versionsError);
            } else if (request.compareTo == "committed") {
                ShaderVersions::committed(project, result.shader, type, [held = std::weak_ptr<ShaderComparison>(owner->weak_from_this())](bool ok, const ShaderVersion& version, const std::string& why) {
                    const std::shared_ptr<ShaderComparison> comparison = held.lock();
                    if (!comparison || comparison->impl->finished) return;
                    comparison->impl->result.before = version;
                    comparison->impl->versionsRead = ok;
                    comparison->impl->versionsError = ok ? "" : why;
                });
            } else {
                versionsRead = ShaderVersions::load(ShaderVersions::folderOf(project), request.compareTo, result.before, versionsError);
                if (versionsRead && result.before.shader != result.shader) {
                    versionsError = "snapshot " + request.compareTo + " is of " + result.before.shader + ", not of " + result.shader;
                    versionsRead = false;
                }
            }
        }
        if (!versionsError.empty()) {
            fail(versionsError);
            return false;
        }
        waitingFor = "version control";
        if (!versionsRead) return false;

        std::string error;
        const std::filesystem::path folder = ShaderVersions::folderOf(project);
        result.beforeSnapshot = ShaderVersions::save(folder, result.before, error);
        result.afterSnapshot = ShaderVersions::save(folder, result.after, error);
        measure();
        return true;
    }

    // Both versions of every variant in one job, from their sources: the project's files stay as they are
    void measure() {
        ShaderCostRequest wanted;
        wanted.gpus = request.gpus;
        auto sources = std::make_shared<std::map<ShaderKey, std::shared_ptr<const ShaderSourceOverride>>>();
        std::shared_ptr<ShaderSourceOverride> before = sourcesOf(Slot::Before, alias(Slot::Before)), after = sourcesOf(Slot::After, alias(Slot::After));
        after->filter = countingFilter(phoneHalf);
        for (size_t i = 0; i < request.shaders.size(); i++) {
            for (Slot of : {Slot::Before, Slot::After}) {
                const ShaderKey key = aliasKey(of, i);
                (*sources)[key] = of == Slot::Before ? before : after;
                wanted.shaders.push_back(key);
            }
        }
        wanted.build = [sources](ShaderKey key, const SpirvLoopReader& reader) {
            ShaderBuilder builder;
            return builder.buildShaderFrom(key, ShaderBackend::GLES3, sources->at(key), reader);
        };
        revision = ShaderBuilder::getCustomSourceRevision();
        costs = service->analyze(project, wanted);
        to(Stage::Costs);
    }

    bool advanceCosts() {
        waitingFor = "the cost";
        if (!costs->done()) return false;
        const ShaderCostReport& report = costs->report();
        if (report.error) {
            result.costError = report.error;
            result.setup = report.setup;
            fail(realNames(report.error.message));
            return false;
        }
        result.mainGpu = report.mainGpu;
        result.gpus = report.gpus;
        if (report.tool) result.toolVersion = report.tool->version;
        for (size_t i = 0; i < request.shaders.size(); i++) {
            const ShaderCostEntry &before = report.shaders[i * 2], &after = report.shaders[i * 2 + 1];
            const auto broken = [](const ShaderCostEntry& entry) {
                if (entry.error) return entry.error;
                for (const ShaderCostEntry::Failure& failure : entry.failures)
                    if (failure.error.kind == CostErrorKind::CompileFailed) return failure.error;
                return CostError{};
            };
            if (const CostError error = broken(before)) {
                fail("The version to compare to does not compile: " + firstLines(realNames(error.message), 8));
                return false;
            }
            if (const CostError error = broken(after); error && result.compileError.empty()) result.compileError = firstLines(realNames(error.message), 8);
            for (const std::string& gpu : report.gpus) {
                for (CostStage of : {CostStage::Fragment, CostStage::Vertex}) {
                    const ShaderStageCost *costBefore = before.cost(gpu, of), *costAfter = after.cost(gpu, of);
                    if (costBefore || costAfter || of == CostStage::Fragment) result.costs.push_back(compareCost(gpu, of, i, costBefore, costAfter));
                }
            }
        }
        if (!result.compileError.empty()) {
            judge();
            return false;
        }

        if (!result.after.sameSources(result.before) && phoneHalf->reduced > 0) {
            if (!request.precisionGuard) unverified("the check is off");
            else if (result.view == CompareView::None) unverified("nothing was drawn");
            else guard = true;
        }
        if (result.view == CompareView::None) {
            judge();
            return false;
        }
        to(guard ? Stage::Probe : drawStage());
        return true;
    }

    Stage drawStage() const { return result.view == CompareView::Preview ? Stage::Preview : Stage::Scene; }

    bool advanceProbe() {
        if (!probe) probe = std::make_unique<HalfPrecisionProbe>();
        const HalfPrecisionProbe::State state = probe->advance();
        waitingFor = "the 16-bit check of this GPU";
        if (state == HalfPrecisionProbe::State::Waiting) return false;
        if (state == HalfPrecisionProbe::State::Works) {
            result.precision = ShaderPrecision::Emulated;
        } else {
            unverified(probe->problem());
            guard = false;
        }
        probe.reset();
        to(drawStage());
        return true;
    }

    std::vector<Slot> slots() const {
        // the before version again at the end: the noise is what the setup drifts over a whole comparison
        std::vector<Slot> order = {Slot::Before, Slot::After, Slot::Again};
        if (guard) order.insert(order.end(), {Slot::Before16, Slot::After16});
        if (stage == Stage::Scene) order.push_back(Slot::Nothing);
        return order;
    }

    std::vector<PreviewView> previewViews() const {
        std::vector<PreviewView> views;
        for (PreviewView::Shape shape : {PreviewView::Shape::Sphere, PreviewView::Shape::Quad})
            for (int lights : {0, 1})
                for (double time : kPreviewTimes)
                    for (bool random : {false, true}) views.push_back({shape, lights, time, random});
        return views;
    }

    // Judges the pictures of one view on a worker
    void compare(const std::string& name) {
        auto pixels = std::make_shared<std::map<Slot, FloatImage>>(std::move(images));
        images.clear();
        jobs::SubmitOptions options;
        options.lane = jobs::Lane::Background;
        options.name = "shader-compare";
        const ImageTolerance tolerance = result.tolerance;
        const size_t index = variant;
        comparing = jobs::submit([pixels, tolerance, name, index]() {
            Compared compared;
            const bool flip = tolerance == ImageTolerance::Similar;
            const auto add = [&](Slot before, Slot after, bool sixteenBits, const ImageDifference& noise) {
                CompareImage image;
                image.view = name;
                image.variant = index;
                image.sixteenBits = sixteenBits;
                image.noise = noise;
                image.difference = compareImages((*pixels)[before], (*pixels)[after], flip);
                image.passed = withinTolerance(image.difference, noise, tolerance);
                compared.images.push_back(std::move(image));
            };
            const ImageDifference noise = compareImages((*pixels)[Slot::Before], (*pixels)[Slot::Again], flip);
            add(Slot::Before, Slot::After, false, noise);
            if (pixels->count(Slot::After16)) add(Slot::Before16, Slot::After16, true, noise);
            compared.flat = isFlat((*pixels)[Slot::Before]) && isFlat((*pixels)[Slot::After]);
            if (pixels->count(Slot::Nothing)) {
                const ImageDifference hidden = compareImages((*pixels)[Slot::Before], (*pixels)[Slot::Nothing], false);
                compared.visible = hidden.comparable && hidden.largest > std::max(kIdenticalLargest, noise.comparable ? noise.largest : 0.0);
            }
            compared.pixels = std::move(*pixels);
            return compared;
        }, options);
        isComparing = true;
    }

    // Nothing while the worker compares
    std::optional<Compared> compared() {
        waitingFor = "the comparison of the pictures";
        if (!comparing.isReady()) return std::nullopt;
        isComparing = false;
        Compared done = comparing.get();
        lastMove = compareNow();
        for (CompareImage& image : done.images) {
            const double share = toleranceShare(image.difference, image.noise, result.tolerance);
            result.images.push_back(image);
            if (share <= worstShare) continue;
            worstShare = share;
            result.worst = result.images.size() - 1;
            result.beforeImage = done.pixels[image.sixteenBits ? Slot::Before16 : Slot::Before];
            result.afterImage = done.pixels[image.sixteenBits ? Slot::After16 : Slot::After];
        }
        return done;
    }

    // A version that cannot be drawn here; false when the comparison goes on without it
    bool cannotDraw(Slot of) {
        if (of == Slot::After) {
            result.compileError = buildError(of, variant);
            result.images.clear();
            result.worst.reset();
            result.otherVariant.clear();
            judge();
            return true;
        }
        if (of == Slot::Before16 || of == Slot::After16) {
            unverified("its 16-bit version could not be drawn: " + buildError(of, variant));
            guard = false;
            for (Slot half : {Slot::Before16, Slot::After16}) {
                images.erase(half);
                scenes.erase(half);
            }
            result.images.erase(std::remove_if(result.images.begin(), result.images.end(), [](const CompareImage& image) { return image.sixteenBits; }), result.images.end());
            // the worst picture may have been one of them: found again from the start
            result.worst.reset();
            worstShare = -1.0;
            result.images.clear();
            variant = view = slot = 0;
            images.clear();
            scenes.clear();
            shown = false;
            if (stage == Stage::Scene) swapScene();
            return false;
        }
        fail(of == Slot::Nothing ? "The scene could not be drawn without the shader: compare with view preview."
                                 : "The version to compare to cannot be drawn here: " + buildError(of, variant));
        return true;
    }

    bool advancePreview() {
        if (isComparing) {
            const std::optional<Compared> done = compared();
            if (!done) return false;
            shown = shown || !done->flat;
            slot = 0;
            if (++view < previewViews().size()) return true;
            view = 0;
            if (!shown) {
                fail("The preview shows nothing drawn with " + result.variants[variant] + ": compare with view scene.");
                return false;
            }
            scenes.clear();
            shown = false;
            if (++variant < request.shaders.size()) return true;
            judge();
            return false;
        }
        if (!floatTargets) {
            if (!SystemRender::getDeviceFeatures().renderRGBA16F) {
                fail("This computer's graphics cannot draw the preview: compare with view scene.");
                return false;
            }
            setOffscreenFloatTargets(true);
            floatTargets = true;
            for (Slot of : {Slot::Before, Slot::After, Slot::Before16, Slot::After16})
                if (guard || of == Slot::Before || of == Slot::After) give(alias(of), sourcesOf(of, alias(of)));
        }
        if (view == 0 && slot == 0 && scenes.empty()) material = previewMaterial(project, request.shaders[variant], tierDevice());

        const std::vector<Slot> order = slots();
        const PreviewView what = previewViews()[view];
        const Slot now = order[slot];
        const Slot drawnBy = now == Slot::Again ? Slot::Before : now;
        std::unique_ptr<ShaderPreviewScene>& scene = scenes[drawnBy];
        if (!scene) scene = std::make_unique<ShaderPreviewScene>(project, keyOf(drawnBy, variant), aliasOfVariant(drawnBy, variant), material, directionalLights());
        const OffscreenDraw drawn = scene->draw(what, result.seed + static_cast<uint32_t>(view), images[now], waitingFor);
        if (buildFailed(alias(drawnBy))) return !cannotDraw(drawnBy);
        if (drawn == OffscreenDraw::Wait) return false;
        lastMove = compareNow();
        if (now == Slot::Before && result.otherVariant.empty()) result.otherVariant = scene->mismatch(tierDevice());
        if (++slot >= order.size()) compare((request.shaders.size() > 1 ? result.variants[variant] + ", " : "") + what.name());
        return true;
    }

    // whose device tier the variants are of: the phone's they were asked for, else the first GPU's
    CostDevice tierDevice() const {
        if (request.tier && request.tier->source == CostTier::Source::Device) return {request.tier->gpu, request.tier->tier};
        return request.gpus.empty() ? CostDevice() : CostDevice(request.gpus.front());
    }

    // Gives the open scenes the version of the current slot
    void swapScene() {
        const std::vector<Slot> order = slots();
        give(result.shader, sourcesOf(order[std::min(slot, order.size() - 1)], result.shader));
        sceneOverridden = true;
        framesSinceSwap = 0;
        // over the scene's own frames: they latch the time the view then draws with
        if (!pinnedBefore) pinnedBefore = Engine::hasPinnedShaderTime() ? Engine::getPinnedShaderTime() : -1.0;
        Engine::setPinnedShaderTime(kSceneTime);
    }

    void unpinTime() {
        if (pinnedBefore) Engine::setPinnedShaderTime(*pinnedBefore);
        pinnedBefore.reset();
    }

    bool advanceScene() {
        if (isComparing) {
            const std::optional<Compared> done = compared();
            if (!done) return false;
            if (!done->visible) {
                fail("The Game camera of the scene shows nothing drawn with " + result.shader + ": point it at something that uses it, or compare with view preview.");
                return false;
            }
            judge();
            return false;
        }
        SceneProject* open = project->getScene(request.sceneId);
        if (!open || !open->scene) {
            fail("The scene was closed.");
            return false;
        }
        if (open->playState != ScenePlayState::STOPPED && open->playState != ScenePlayState::PAUSED) {
            fail("The game is playing: pause or stop it, so both versions are drawn in the same state.");
            return false;
        }
        if (!sceneOverridden) {
            thumbnailsHeld = true;
            if (comparisonThumbnailHold() && !comparisonThumbnailHold()(true)) {
                open->needUpdateRender = true;   // they draw in the scene's frames
                waitingFor = "the Project window's thumbnails";
                return false;
            }
            swapScene();
        }
        // the scene's own draw loads what the swap dropped
        open->needUpdateRender = true;
        waitingFor = "the scene's shaders";
        if (framesSinceSwap++ < kSceneReloadFrames) return false;
        const Slot now = slots()[slot];
        if (buildFailed(result.shader)) return !cannotDraw(now == Slot::Again ? Slot::Before : now);
        if (!ShaderPool::isCreationIdle()) return false;

        const unsigned int width = std::clamp(project->settings().getCanvasWidth(), 1u, kMostSceneSize), height = std::clamp(project->settings().getCanvasHeight(), 1u, kMostSceneSize);
        std::vector<Engine::ViewLayer> layers;
        if (open->playState == ScenePlayState::PAUSED) {
            for (Scene* scene : Engine::getSceneLayers()) {
                if (!scene || scene->getCamera() == NULL_ENTITY) continue;
                Engine::ViewLayer layer;
                layer.scene = scene;
                layer.camera = scene->getCamera();
                layer.viewRect = Rect(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
                layer.canvasWidth = static_cast<float>(Engine::getCanvasWidth());
                layer.canvasHeight = static_cast<float>(Engine::getCanvasHeight());
                layers.push_back(layer);
            }
        } else {
            layers = gameViewLayers(*project, *open, static_cast<int>(width), static_cast<int>(height));
        }
        if (layers.empty()) {
            fail(open->name + " has no camera of the game to compare through: add one, or compare with view preview.");
            return false;
        }
        if (!target) {
            target = std::make_unique<Framebuffer>();
            target->setWidth(width);
            target->setHeight(height);
            target->create();
        }
        std::vector<uint8_t> bytes;
        const OffscreenDraw drawn = drawOffscreen(SHADER_COMPARE_VIEW_ID, *target, layers, warmed, bytes, waitingFor);
        if (drawn == OffscreenDraw::Wait) return false;
        lastMove = compareNow();
        FloatImage& image = images[now];
        image.width = static_cast<int>(width);
        image.height = static_cast<int>(height);
        image.rgba.resize(bytes.size());
        for (size_t i = 0; i < bytes.size(); i++) image.rgba[i] = static_cast<float>(bytes[i]) / 255.0f;
        slot++;
        if (slot < slots().size()) {
            swapScene();
        } else {
            give(result.shader, nullptr);
            unpinTime();
            compare("Game camera of " + open->name);
        }
        return true;
    }
};

ShaderComparison::ShaderComparison() : impl(std::make_unique<Impl>()) {
    impl->owner = this;
}

ShaderComparison::~ShaderComparison() {
    auto& live = liveComparisons();
    live.erase(std::remove(live.begin(), live.end(), this), live.end());
}

std::shared_ptr<ShaderComparison> ShaderComparison::start(Project* project, const ShaderCompareRequest& request, ShaderCostService& service) {
    std::shared_ptr<ShaderComparison> comparison(new ShaderComparison());
    Impl& d = *comparison->impl;
    d.project = project;
    d.service = &service;
    d.request = request;
    ShaderCompareReport& report = d.result;
    report.comparedTo = request.compareTo;
    report.tolerance = request.tolerance;
    report.tier = request.tier;
    report.seed = request.seed ? request.seed : std::random_device{}();
    d.lastMove = compareNow();

    const auto refuse = [&](const std::string& why) {
        report.error = why;
        d.finished = true;
        d.stage = Impl::Stage::Done;
        return comparison;
    };
    if (request.shaders.empty()) return refuse("There is no shader to compare.");
    for (ShaderKey& key : d.request.shaders) key = comparedVariant(key);
    const std::string base = shaderBase(request.shaders.front());
    for (ShaderKey key : request.shaders) {
        if (sourceOf(key) != ShaderSource::Project)
            return refuse("Only a shader of the project has versions to compare: fork it first (fork_shader), then change the copy.");
        if (shaderBase(key) != base) return refuse("These are different shaders (" + base + ", " + shaderBase(key) + "): compare one at a time.");
    }
    if (request.shaders.size() > kCompareVariants)
        return refuse(base + " is drawn as " + std::to_string(request.shaders.size()) + " variants: compare " + std::to_string(kCompareVariants) +
                      " at most, by the entity that draws with it.");
    d.type = ShaderPool::getShaderTypeFromKey(request.shaders.front());
    report.shader = base;
    const auto featuresOf = [](ShaderKey key) { return ShaderReference::getFeatures(ShaderPool::getCustomShaderName(ShaderPool::getCustomIdFromKey(key))); };
    const std::vector<std::string> firstFeatures = featuresOf(d.request.shaders.front());
    const bool sameFeatures = std::all_of(d.request.shaders.begin(), d.request.shaders.end(), [&](ShaderKey key) { return featuresOf(key) == firstFeatures; });
    for (ShaderKey key : d.request.shaders) {
        // the variant without what is the same for all: the shader's name, and its features when none differ
        std::string spec;
        const std::string text = ShaderPool::getShaderStr(d.type, ShaderPool::getPropertiesFromKey(key));
        if (!ShaderPool::getShaderCliSpec(text, spec)) spec = text;
        report.variants.push_back(sameFeatures ? spec : ShaderReference::withFeatures(spec, featuresOf(key)));
    }
    const bool mesh = d.type == ShaderType::MESH, effect = d.type == ShaderType::UI_EFFECT;
    report.view = request.view.value_or(mesh ? CompareView::Preview : effect ? CompareView::None : CompareView::Scene);
    if (report.view == CompareView::Preview && !mesh) return refuse("The preview draws mesh shaders only: compare " + base + " with view " + (effect ? "none." : "scene."));
    if (report.view == CompareView::Scene && effect) return refuse("A UI effect is not drawn for a comparison: use view none, and look at it with screenshot.");
    if (report.view == CompareView::Scene) {
        if (d.request.sceneId == 0) d.request.sceneId = project->getSelectedSceneId();
        const SceneProject* open = project->getScene(d.request.sceneId);
        if (!open || !open->scene) return refuse("There is no open scene to compare in: open one that draws " + base + (mesh ? ", or use view preview." : "."));
    }
    liveComparisons().push_back(comparison.get());
    d.self = comparison;
    if (comparisonFrameRequester()) comparisonFrameRequester()();
    return comparison;
}

bool ShaderComparison::done() const {
    return impl->finished;
}

void ShaderComparison::cancel() {
    if (impl->finished) return;
    impl->result.costError = {CostErrorKind::Cancelled, "cancelled"};
    impl->fail("cancelled");
}

const ShaderCompareReport& ShaderComparison::report() const {
    return impl->result;
}

void ShaderComparison::setOnFinished(std::function<void()> done) {
    if (impl->finished) done();
    else impl->onFinished = std::move(done);
}

void ShaderComparison::setOnProgress(std::function<void()> moved) {
    if (!impl->finished) impl->onProgress = std::move(moved);
}

float ShaderComparison::progress() const {
    const Impl& d = *impl;
    switch (d.stage) {
        case Impl::Stage::Sources: return 0.0f;
        case Impl::Stage::Costs: return 0.05f + 0.35f * d.costs->progress();
        case Impl::Stage::Probe: return 0.4f;
        case Impl::Stage::Preview: {
            const float views = static_cast<float>(d.previewViews().size());
            return 0.4f + 0.6f * (static_cast<float>(d.variant) * views + static_cast<float>(d.view)) / (views * static_cast<float>(d.request.shaders.size()));
        }
        case Impl::Stage::Scene: return 0.4f + 0.6f * static_cast<float>(d.slot) / static_cast<float>(d.slots().size());
        case Impl::Stage::Done: return 1.0f;
    }
    return 1.0f;
}

std::string ShaderComparison::step() const {
    switch (impl->stage) {
        case Impl::Stage::Sources: return "reading both versions";
        case Impl::Stage::Costs: return "measuring both versions";
        case Impl::Stage::Probe: return "checking 16-bit maths";
        case Impl::Stage::Preview:
        case Impl::Stage::Scene: return "comparing the pictures";
        case Impl::Stage::Done: return "";
    }
    return "";
}

bool ShaderComparison::processFrame() {
    if (liveComparisons().empty()) return false;
    const std::shared_ptr<ShaderComparison> held = liveComparisons().front()->impl->self;   // one at a time: they share names
    Impl& d = *held->impl;
    const double start = compareNow();
    while (!d.finished && d.advance()) {
        if ((compareNow() - start) * 1000.0 > kCompareFrameMs) break;
    }
    // the measuring has its own time limits
    if (!d.finished && d.stage != Impl::Stage::Costs && compareNow() - d.lastMove > kStuckSeconds)
        d.fail("Still waiting for " + (d.waitingFor.empty() ? std::string("the pictures") : d.waitingFor) + " after " + std::to_string(static_cast<int>(kStuckSeconds)) + " s: nothing was decided.");
    if (!d.finished && d.onProgress) d.onProgress();
    const bool running = !liveComparisons().empty();
    // a read-back waits for the commit of the frame that drew, and idle scenes commit nothing
    if (Engine::isViewLoaded()) SystemRender::commit();
    if (running && comparisonFrameRequester()) comparisonFrameRequester()();
    return running;
}

void ShaderComparison::setFrameRequester(std::function<void()> requester) {
    comparisonFrameRequester() = std::move(requester);
}

void ShaderComparison::setThumbnailHold(std::function<bool(bool hold)> hold) {
    comparisonThumbnailHold() = std::move(hold);
}

namespace {
    void endComparisons(const std::vector<std::shared_ptr<ShaderComparison>>& comparisons) {
        for (const std::shared_ptr<ShaderComparison>& comparison : comparisons) comparison->cancel();
    }
}

void ShaderComparison::releaseGpu() {
    std::vector<std::shared_ptr<ShaderComparison>> running;
    for (ShaderComparison* comparison : liveComparisons()) running.push_back(comparison->impl->self);
    endComparisons(running);
}

void ShaderComparison::projectSwitching() {
    releaseGpu();
}

json toJson(const ShaderCompareReport& report) {
    const auto number = [](const std::optional<double>& value) { return value ? json(std::round(*value * 1000.0) / 1000.0) : json(nullptr); };
    json data = {{"shader", report.shader}, {"compared_to", report.comparedTo}};
    if (!report.origin.empty()) data["origin"] = report.origin;
    if (!report.beforeSnapshot.empty()) data["before_snapshot"] = report.beforeSnapshot;
    if (!report.afterSnapshot.empty()) data["snapshot"] = report.afterSnapshot;
    data["verdict"] = verdictName(report.verdict);
    data["reasons"] = json::array();
    for (const CompareReason& reason : report.reasons) data["reasons"].push_back({{"code", reason.code}, {"message", reason.message}});
    data["main_gpu"] = report.mainGpu;
    if (report.tier) {
        data["device_tier"] = DeviceNames::tier(report.tier->tier);
        data["device_tier_source"] = tierSourceName(report.tier->source);
    }
    data["costs"] = json::array();
    for (const CompareCost& cost : report.costs) {
        json item = {{"gpu", cost.gpu}, {"stage", stageName(cost.stage)}, {"before", number(cost.before)}, {"after", number(cost.after)}, {"basis", basisName(cost.basis)},
                     {"limiting_before", cost.unitBefore}, {"limiting_after", cost.unitAfter}};
        if (report.variants.size() > 1) item["variant"] = report.variants[cost.variant];
        if (cost.turns != LoopTurns::Same) item["cycles_comparable"] = false;
        if (cost.turns != LoopTurns::Same || cheapestBetter(cost) || lowerBy1Percent(cost.cheapestAfter, cost.cheapestBefore)) {
            item["cheapest_path_before"] = number(cost.cheapestBefore);
            item["cheapest_path_after"] = number(cost.cheapestAfter);
        }
        if (cost.worse()) {
            item["worse"] = json::array();
            if (cost.cheapestWorse) item["worse"].push_back("cheapest_path");
            if (cost.costWorse) item["worse"].push_back("cycles");
            if (cost.spillWorse) item["worse"].push_back("spill_bytes");
            if (cost.occupancyWorse) item["worse"].push_back("thread_occupancy");
        }
        data["costs"].push_back(std::move(item));
    }
    data["view"] = compareViewName(report.view);
    data["tolerance"] = toleranceName(report.tolerance);
    data["precision"] = precisionName(report.precision);
    if (!report.precisionProblem.empty()) data["precision_problem"] = report.precisionProblem;
    if (!report.images.empty()) {
        const auto picture = [&report](const CompareImage& image) {
            const ImageDifference& d = image.difference;
            json item = {{"view", image.view}, {"passed", image.passed}, {"at_16_bits", image.sixteenBits}};
            if (!d.comparable) {
                item["problem"] = d.problem;
                return item;
            }
            item["largest_difference_255"] = std::round(d.largest * 2550.0) / 10.0;
            item["noise_255"] = std::round(image.noise.largest * 2550.0) / 10.0;
            item["pixel"] = {d.x, d.y};
            if (report.tolerance == ImageTolerance::Similar)
                item["flip"] = {{"mean", std::round(d.flipMean * 1e4) / 1e4}, {"p99", std::round(d.flipP99 * 1e4) / 1e4}, {"peak", std::round(d.flipPeak * 1e4) / 1e4}};
            return item;
        };
        const size_t failed = static_cast<size_t>(std::count_if(report.images.begin(), report.images.end(), [](const CompareImage& image) { return !image.passed; }));
        data["images"] = {{"compared", report.images.size()}, {"failed", failed}, {"seed", report.seed}};
        if (report.worst) data["images"]["worst"] = picture(report.images[*report.worst]);
    }
    if (report.device) data["device"] = toJson(*report.device);
    return data;
}

}
