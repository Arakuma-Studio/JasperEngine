// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#pragma once

// What a shader costs on a Mali GPU, as malioc reports it (docs/specs/S108-shader-cost.md R9, R10). Every number is an
// estimate from the shader's code: cycles per hardware unit, never milliseconds. A number malioc did not give is nullopt,
// shown as "unknown", and never counts as zero.

#include "json.hpp"
#include "shadercost/LoopLimits.h"

#include <optional>
#include <string>
#include <vector>

namespace jasperengine::editor::shadercost {

    enum class CostStage { Vertex, Fragment };
    const char* stageName(CostStage stage);   // "vertex" "fragment"

    // The path a cost is read from: the longest one through the shader, or, when the tool cannot bound it (a loop
    // with a uniform count), all of its code. Two costs compare only on the same basis.
    enum class CostBasis { Longest, Total };
    const char* basisName(CostBasis basis);   // "longest" "total"

    // One number about a compiled shader
    struct CostStatistic {
        std::string id;
        std::string label;
        std::string unit;
        bool lowerIsBetter = true;
        std::optional<double> value;

        bool operator==(const CostStatistic&) const = default;
    };

    // CostStatistic ids
    inline constexpr const char* kWorkRegisters = "work_registers";
    inline constexpr const char* kThreadOccupancy = "thread_occupancy";    // percent, higher is better
    inline constexpr const char* kUniformRegisters = "uniform_registers";
    inline constexpr const char* kSpillBytes = "spill_bytes";              // registers that went to memory
    inline constexpr const char* kFp16Share = "fp16_share";                // percent of 16-bit arithmetic, higher is better

    // What a shader does that costs outside its cycles
    struct CostFlag {
        std::string id;
        std::string label;
        std::optional<bool> value;

        bool operator==(const CostFlag&) const = default;
    };

    // CostFlag ids
    inline constexpr const char* kChangesCoverage = "changes_coverage";    // discard, alpha to coverage
    inline constexpr const char* kLateDepthTest = "late_depth_test";
    inline constexpr const char* kLateDepthUpdate = "late_depth_update";
    inline constexpr const char* kUniformComputation = "uniform_computation";
    inline constexpr const char* kReadsColorBuffer = "reads_color_buffer";
    inline constexpr const char* kSideEffects = "side_effects";

    // How busy one part of the GPU is, in cycles
    struct HardwareUnit {
        std::string id;             // "arith_sfu"
        std::string label;          // "special functions (pow, sqrt, sin...)"
        bool aggregate = false;     // sums other units of the list (arith_total)
        std::optional<double> shortest;
        std::optional<double> longest;
        std::optional<double> total;

        const std::optional<double>& amount(CostBasis basis) const { return basis == CostBasis::Longest ? longest : total; }
        bool operator==(const HardwareUnit&) const = default;
    };

    // One program the GPU runs for a stage: "Main", or a vertex shader's "Position" and "Varying"
    struct CostProgram {
        std::string name;
        std::vector<HardwareUnit> units;
        std::vector<CostStatistic> statistics;

        // The busiest unit, a specific one before the aggregate it is part of; nullptr when a unit is unknown on this
        // basis
        const HardwareUnit* limitingUnit(CostBasis basis) const;
        bool operator==(const CostProgram&) const = default;
    };

    // One stage of one shader on one GPU
    struct ShaderStageCost {
        CostStage stage = CostStage::Fragment;
        std::string gpu;            // the tool's name of the core: "Mali-G57"
        std::string architecture;   // "Valhall"
        std::string revision;
        std::string driver;
        std::string tool;           // "Mali Offline Compiler"
        std::string toolVersion;    // "2026.7.0"
        std::string toolBuild;
        std::vector<CostProgram> programs;
        std::vector<CostFlag> flags;
        std::vector<std::string> notes;   // the tool's notes and warnings
        // Not the tool's: the loops of the build that was measured (ShaderCostService), which toJson and so the cache leave
        // out. nullopt: nobody read them
        std::optional<std::vector<ShaderLoop>> loops;

        // Longest when every program's longest path is known, else Total
        CostBasis basis() const;
        // The number to sort and compare by: the limiting unit's amount, added over the programs (a vertex runs
        // Position, then Varying). nullopt when it is unknown on this basis.
        std::optional<double> cost(CostBasis basis) const;
        std::optional<double> cost() const { return cost(basis()); }
        // The limiting unit's amount on the shortest path, added over the programs; nullopt when it is unknown
        std::optional<double> cheapest() const;
        // The limiting unit of the costliest program; nullptr when the cost is unknown
        const HardwareUnit* limitingUnit(CostBasis basis) const;
        const HardwareUnit* limitingUnit() const { return limitingUnit(basis()); }
        // The worst value over the programs; nullopt when no program has it
        std::optional<double> statistic(const std::string& id) const;
        std::optional<bool> flag(const std::string& id) const;
        bool operator==(const ShaderStageCost&) const = default;
    };

    // Whether the cycles are what a pixel or vertex costs at most, because a loop is counted at its maximum
    enum class CostBound {
        None,     // no such loop
        AtMost,   // a value of the scene ends a loop sooner (LoopCount::Uniform, PixelCount)
        Unknown   // a loop's turns are unknown, or the cycles are all the code (CostBasis::Total)
    };
    CostBound costBound(const ShaderStageCost& cost);

    // R10: about how many operations a unit's cycles are, where the core's width is known. Derived, not reported by
    // the tool: show it beside the cycles and say so.
    struct DerivedOperations {
        double count = 0.0;
        std::string what;   // "multiply-adds" "special functions"
    };
    std::optional<DerivedOperations> derivedOperations(const std::string& gpu, const std::string& unitId, std::optional<double> cycles);

    // "1.50 cycles", or "unknown"
    std::string cyclesText(const std::optional<double>& cycles);
    // "1.50 cycles, limited by special functions (pow, sqrt, sin...)", "at most 64.00 cycles, ..." with CostBound::AtMost
    std::string costText(const ShaderStageCost& cost);

    enum class CostErrorKind {
        None,
        ToolMissing,       // not installed: the setup data says how (MaliocSetup.h)
        ToolDisabled,      // turned off by JASPER_MALIOC=""
        UnsupportedGpu,    // the tool does not know the core
        InvalidShader,     // the shader does not name a variant, or the engine's compiler refused it
        CompileFailed,     // malioc refused the GLSL ES
        ToolFailed,        // it crashed, or answered something that is not a report
        Timeout,
        Cancelled
    };
    // "" "tool_missing" "tool_disabled" "unsupported_gpu" "invalid_shader" "compile_failed" "tool_failed" "timeout" "cancelled"
    const char* costErrorCode(CostErrorKind kind);

    struct CostError {
        CostErrorKind kind = CostErrorKind::None;
        std::string message;

        explicit operator bool() const { return kind != CostErrorKind::None; }
    };

    nlohmann::json toJson(const CostError& error);          // {code, message}
    // Every field above plus cycles, basis and limiting_unit; unknown numbers are null
    nlohmann::json toJson(const ShaderStageCost& cost);
    // Reads toJson's object back; false for anything else (a damaged cache file)
    bool fromJson(const nlohmann::json& value, ShaderStageCost& cost);

}
