// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostFindings.h"

#include <algorithm>
#include <cstdio>

namespace jasperengine::editor::shadercost {

namespace {

    std::string wholeNumber(double value) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.0f", value);
        return text;
    }

    // The unit's finding: its code and what to change
    CostFinding limitingFinding(const HardwareUnit& unit, const ShaderStageCost& cost) {
        CostFinding finding;
        finding.message = "Limited by " + unit.label + ": " + cyclesText(unit.amount(cost.basis())) + ".";
        if (unit.id == "arith_sfu") {
            finding.code = "limited_by_special_functions";
            finding.change = "Remove or approximate pow, exp, log, sin, cos, divide and sqrt.";
        } else if (unit.id == "texture") {
            finding.code = "limited_by_texture";
            finding.change = "Take fewer texture samples; avoid explicit LOD, bias and gradients.";
        } else if (unit.id == "varying") {
            finding.code = "limited_by_varyings";
            finding.change = "Pass fewer or narrower varyings from the vertex stage; mediump where their range allows.";
        } else if (unit.id == "load_store") {
            finding.code = "limited_by_load_store";
            finding.change = "Shorten how long values stay in use and index fewer arrays.";
        } else {
            finding.code = "limited_by_arithmetic";
            finding.change = unit.id == "arith_cvt" ? "Convert less between types (int, float, 16-bit and 32-bit) and use fewer comparisons and bit operations."
                                                    : "Do fewer operations; use built-in functions such as dot, mix and clamp.";
        }
        return finding;
    }

    // The loops of one kind, which its cost counts at the maximum: what really decides it, and what no comparison may claim
    void addCountedAtMaximum(std::vector<CostFinding>& findings, const ShaderStageCost& cost, LoopCount kind, const std::string& end, const std::string& decides) {
        std::vector<ShaderLoop> loops = boundedLoops(cost.loops);
        loops.erase(std::remove_if(loops.begin(), loops.end(), [kind](const ShaderLoop& loop) { return loop.count != kind; }), loops.end());
        if (loops.empty()) return;
        const bool one = loops.size() == 1;
        const std::string what = (one ? "a loop ends" : std::to_string(loops.size()) + " loops end") + " at " + end;
        const bool known = std::any_of(loops.begin(), loops.end(), [](const ShaderLoop& loop) { return loop.maximum.has_value(); });
        findings.push_back({"counted_at_maximum",
                            cost.basis() == CostBasis::Longest
                                ? "The cycles are a maximum: " + what + (one ? " and is" : " and are") + " counted at " + loopTurnsText(loops) + "."
                                : "The cycles do not say how many turns it takes: " + what + (known ? ", at most " + loopTurnsText(loops) : "") + ".",
                            decides + " A lower maximum makes the count smaller, not the pixel cheaper; it can free registers."});
    }

    bool arithmeticUnit(const HardwareUnit* unit) {
        return unit && unit->id.rfind("arith", 0) == 0;
    }

}

std::vector<CostFinding> costFindings(const ShaderStageCost& cost) {
    std::vector<CostFinding> findings;
    const HardwareUnit* limiting = cost.limitingUnit();
    if (limiting) findings.push_back(limitingFinding(*limiting, cost));
    if (const std::optional<double> spill = cost.statistic(kSpillBytes); spill && *spill > 0.0) {
        findings.push_back({"spill", "It needs more registers than there are: " + wholeNumber(*spill) + " bytes go through memory.",
                            "Shorten how long values stay in use and index fewer arrays, until nothing spills."});
        // the memory traffic is the spill's: fixing it comes first
        if (findings.front().code == "limited_by_load_store") std::swap(findings.front(), findings.back());
    }
    if (const std::optional<double> occupancy = cost.statistic(kThreadOccupancy); occupancy && *occupancy < 100.0) {
        const std::optional<double> registers = cost.statistic(kWorkRegisters);
        findings.push_back({"low_thread_occupancy", "The GPU runs " + wholeNumber(*occupancy) + "% of its threads" +
                                                        (registers ? ": the shader uses " + wholeNumber(*registers) + " work registers." : "."),
                            "Get to 32 work registers or fewer: fewer values in use at once."});
    }
    if (cost.basis() == CostBasis::Total) {
        findings.push_back({"longest_path_unknown", "The longest path is unknown (a loop whose count is not constant), so the cycles add up all the code.",
                            "Give every loop a constant upper bound."});
    }
    if (cost.stage == CostStage::Fragment) {
        if (cost.flag(kChangesCoverage).value_or(false)) {
            findings.push_back({"changes_coverage", "It discards pixels or writes coverage, so hidden pixels are not rejected early.",
                                "Avoid discard; draw Alpha Clip materials after the opaque ones."});
        }
        const std::optional<double> share = cost.statistic(kFp16Share);
        if (share && *share < 50.0 && arithmeticUnit(limiting)) {
            findings.push_back({"low_16bit_share", (*share > 0.0 ? "Only " + wholeNumber(*share) + "%" : std::string("None")) + " of its arithmetic is 16-bit.",
                                "Declare colours and other small values mediump, and measure: it is a gain only if the cycles drop. A desktop GPU "
                                "runs mediump at 32 bits, so a loss of precision shows only on a phone."});
        }
    }
    if (cost.flag(kUniformComputation).value_or(false)) {
        findings.push_back({"uniform_computation", "It computes something from uniforms alone, the same for every pixel or vertex.",
                            "Compute it once on the CPU and pass the result."});
    }
    addCountedAtMaximum(findings, cost, LoopCount::Uniform, "a uniform", "What the scene sets decides the real cost.");
    addCountedAtMaximum(findings, cost, LoopCount::PixelCount, "a count that each pixel reads (such as the lights of its tile)",
                        "The lights that reach each tile decide the real cost.");
    // all the code: longest_path_unknown says it
    const std::vector<ShaderLoop> loops = boundedLoops(cost.loops);
    if (cost.basis() == CostBasis::Longest && (!cost.loops || std::any_of(loops.begin(), loops.end(), [](const ShaderLoop& loop) { return loop.count == LoopCount::Unknown; }))) {
        findings.push_back({"loop_count_unknown", std::string(cost.loops ? "What ends one of its loops is" : "Its loops are") + " unknown, so the real cost may be lower than the cycles.",
                            "Compare it with another version of itself, not with another shader."});
    }
    return findings;
}

std::string boundText(const std::vector<CostFinding>& findings) {
    std::string text;
    for (const CostFinding& finding : findings)
        if (finding.code == "counted_at_maximum" || finding.code == "loop_count_unknown") text += (text.empty() ? "" : " ") + finding.message;
    return text;
}

nlohmann::json toJson(const CostFinding& finding) {
    return {{"code", finding.code}, {"message", finding.message}, {"change", finding.change}};
}

std::string costNext(const CostedShader& shader) {
    if (!shader.fragment || !shader.fragment->cost()) return "";
    const double cycles = *shader.fragment->cost();
    if (cycles <= kCheapFragmentCycles) {
        return "Stop: " + shader.name + " is cheap (" + cyclesText(cycles) + " per pixel on " + shader.fragment->gpu +
               "). If the scene is slow, look at how much of the screen is drawn over and over, and at get_gpu_passes.";
    }
    const std::vector<CostFinding> findings = costFindings(*shader.fragment);
    const std::string change = shader.first ? shader.first->change : findings.empty() ? "Do less work per pixel." : findings.front().change;
    if (!shader.file.empty()) return "In " + shader.file + ", one change at a time: " + change + " Then call analyze_shader with shader \"" + shader.name + "\"" +
                                      (shader.snapshot.empty() ? "." : " and compare_to \"" + shader.snapshot + "\": it says keep or undo.");
    if (!shader.fork.empty()) return "Turn off the features it does not need, else copy it with fork_shader " + shader.fork + " and change the copy: " + change;
    return shader.name + " is an engine pass with no fork: lower the quality of the effect that draws it, or turn the effect off.";
}

std::string optimizePrompt(const std::string& target) {
    return
        "Make " + target + " cheaper on phone GPUs without changing how it looks. Read \"Optimise a shader\" in "
        "jasper://docs/shaders first.\n"
        "1. tool_groups {\"enable\": [\"profiling\"]}, then analyze_shader. If the Mali Offline Compiler is missing, ask me about "
        "Arm's licence and wait for my answer before you install anything.\n"
        "2. Take the first shader of its list and the next step it gives. Stop if it says the shader is not the problem.\n"
        "3. Fork it if it is the engine's, analyze it, change one thing, and analyze_shader with compare_to its snapshot. Do what its "
        "next says: keep the change, or put it back.\n"
        "4. Stop after three changes without a gain.\n"
        "5. Report the cycles before and after per GPU, what you changed, and that cycles are an estimate, not a frame time.";
}

}
