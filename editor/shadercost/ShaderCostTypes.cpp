// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostTypes.h"

#include "shadercost/ShaderCostSettings.h"

#include <algorithm>
#include <cstdio>

using nlohmann::json;

namespace jasperengine::editor::shadercost {

namespace {

    json costNumberJson(const std::optional<double>& value) {
        return value ? json(*value) : json(nullptr);
    }

    // null and an absent key are "unknown"; anything that is not a number is a damaged file
    bool readCostNumber(const json& object, const char* key, std::optional<double>& value) {
        value.reset();
        const auto it = object.find(key);
        if (it == object.end() || it->is_null()) return true;
        if (!it->is_number()) return false;
        value = it->get<double>();
        return true;
    }

    bool readCostText(const json& object, const char* key, std::string& value) {
        const auto it = object.find(key);
        if (it == object.end() || !it->is_string()) return false;
        value = it->get<std::string>();
        return true;
    }

    const json* costArray(const json& object, const char* key) {
        const auto it = object.find(key);
        return it != object.end() && it->is_array() ? &*it : nullptr;
    }

}

const char* stageName(CostStage stage) {
    return stage == CostStage::Vertex ? "vertex" : "fragment";
}

const char* basisName(CostBasis basis) {
    return basis == CostBasis::Longest ? "longest" : "total";
}

const HardwareUnit* CostProgram::limitingUnit(CostBasis basis) const {
    const HardwareUnit* worst = nullptr;
    for (const HardwareUnit& unit : units) {
        const std::optional<double>& amount = unit.amount(basis);
        if (!amount) return nullptr;
        if (!worst || *amount > *worst->amount(basis) || (*amount == *worst->amount(basis) && worst->aggregate && !unit.aggregate)) worst = &unit;
    }
    return worst;
}

std::optional<double> ShaderStageCost::cost(CostBasis basis) const {
    if (programs.empty()) return std::nullopt;
    double sum = 0.0;
    for (const CostProgram& program : programs) {
        const HardwareUnit* unit = program.limitingUnit(basis);
        if (!unit) return std::nullopt;
        sum += *unit->amount(basis);
    }
    return sum;
}

std::optional<double> ShaderStageCost::cheapest() const {
    if (programs.empty()) return std::nullopt;
    double sum = 0.0;
    for (const CostProgram& program : programs) {
        std::optional<double> most;
        for (const HardwareUnit& unit : program.units)
            if (unit.shortest) most = std::max(most.value_or(0.0), *unit.shortest);
        if (!most) return std::nullopt;
        sum += *most;
    }
    return sum;
}

CostBasis ShaderStageCost::basis() const {
    return cost(CostBasis::Longest) ? CostBasis::Longest : CostBasis::Total;
}

const HardwareUnit* ShaderStageCost::limitingUnit(CostBasis basis) const {
    const HardwareUnit* worst = nullptr;
    for (const CostProgram& program : programs) {
        const HardwareUnit* unit = program.limitingUnit(basis);
        if (!unit) return nullptr;
        if (!worst || *unit->amount(basis) > *worst->amount(basis)) worst = unit;
    }
    return worst;
}

std::optional<double> ShaderStageCost::statistic(const std::string& id) const {
    std::optional<double> worst;
    for (const CostProgram& program : programs) {
        for (const CostStatistic& statistic : program.statistics) {
            if (statistic.id != id || !statistic.value) continue;
            if (!worst) worst = statistic.value;
            else worst = statistic.lowerIsBetter ? std::max(*worst, *statistic.value) : std::min(*worst, *statistic.value);
        }
    }
    return worst;
}

std::optional<bool> ShaderStageCost::flag(const std::string& id) const {
    for (const CostFlag& flag : flags)
        if (flag.id == id) return flag.value;
    return std::nullopt;
}

CostBound costBound(const ShaderStageCost& cost) {
    if (cost.basis() == CostBasis::Total) return CostBound::Unknown;
    switch (shaderLoopCount(cost.loops)) {
        case LoopCount::Constant:
        case LoopCount::Pixel: return CostBound::None;
        case LoopCount::PixelCount:
        case LoopCount::Uniform: return CostBound::AtMost;
        case LoopCount::Unknown: break;
    }
    return CostBound::Unknown;
}

std::optional<DerivedOperations> derivedOperations(const std::string& gpu, const std::string& unitId, std::optional<double> cycles) {
    const GpuCore* core = findBuiltinCore(gpu);
    if (!core || !cycles) return std::nullopt;
    if (unitId == "arith_fma" && core->multiplyAddsPerCycle > 0) return DerivedOperations{*cycles * core->multiplyAddsPerCycle, "multiply-adds"};
    if (unitId == "arith_sfu" && core->specialFunctionsPerCycle > 0) return DerivedOperations{*cycles * core->specialFunctionsPerCycle, "special functions"};
    return std::nullopt;
}

std::string cyclesText(const std::optional<double>& cycles) {
    if (!cycles) return "unknown";
    char text[48];
    std::snprintf(text, sizeof(text), "%.2f cycles", *cycles);
    return text;
}

std::string costText(const ShaderStageCost& cost) {
    std::string text = (costBound(cost) == CostBound::AtMost && cost.cost() ? "at most " : "") + cyclesText(cost.cost());
    if (const HardwareUnit* unit = cost.limitingUnit()) text += ", limited by " + unit->label;
    return text;
}

const char* costErrorCode(CostErrorKind kind) {
    switch (kind) {
        case CostErrorKind::None: return "";
        case CostErrorKind::ToolMissing: return "tool_missing";
        case CostErrorKind::ToolDisabled: return "tool_disabled";
        case CostErrorKind::UnsupportedGpu: return "unsupported_gpu";
        case CostErrorKind::InvalidShader: return "invalid_shader";
        case CostErrorKind::CompileFailed: return "compile_failed";
        case CostErrorKind::ToolFailed: return "tool_failed";
        case CostErrorKind::Timeout: return "timeout";
        case CostErrorKind::Cancelled: return "cancelled";
    }
    return "";
}

json toJson(const CostError& error) {
    return {{"code", costErrorCode(error.kind)}, {"message", error.message}};
}

json toJson(const ShaderStageCost& cost) {
    json programs = json::array();
    for (const CostProgram& program : cost.programs) {
        json units = json::array();
        for (const HardwareUnit& unit : program.units) {
            json item = {{"id", unit.id}, {"label", unit.label}, {"shortest", costNumberJson(unit.shortest)},
                         {"longest", costNumberJson(unit.longest)}, {"total", costNumberJson(unit.total)}};
            if (unit.aggregate) item["aggregate"] = true;
            units.push_back(std::move(item));
        }
        json statistics = json::array();
        for (const CostStatistic& statistic : program.statistics) {
            statistics.push_back({{"id", statistic.id}, {"label", statistic.label}, {"unit", statistic.unit},
                                  {"lower_is_better", statistic.lowerIsBetter}, {"value", costNumberJson(statistic.value)}});
        }
        programs.push_back({{"name", program.name}, {"units", std::move(units)}, {"statistics", std::move(statistics)}});
    }
    json flags = json::array();
    for (const CostFlag& flag : cost.flags)
        flags.push_back({{"id", flag.id}, {"label", flag.label}, {"value", flag.value ? json(*flag.value) : json(nullptr)}});
    const HardwareUnit* limiting = cost.limitingUnit();
    return {{"stage", stageName(cost.stage)}, {"gpu", cost.gpu}, {"cycles", costNumberJson(cost.cost())}, {"basis", basisName(cost.basis())},
            {"limiting_unit", limiting ? json(limiting->id) : json(nullptr)}, {"architecture", cost.architecture},
            {"revision", cost.revision}, {"driver", cost.driver}, {"tool", cost.tool}, {"tool_version", cost.toolVersion},
            {"tool_build", cost.toolBuild}, {"programs", std::move(programs)}, {"flags", std::move(flags)}, {"notes", cost.notes}};
}

bool fromJson(const json& value, ShaderStageCost& cost) {
    cost = ShaderStageCost();
    if (!value.is_object()) return false;
    std::string stage;
    if (!readCostText(value, "stage", stage) || (stage != "vertex" && stage != "fragment")) return false;
    cost.stage = stage == "vertex" ? CostStage::Vertex : CostStage::Fragment;
    if (!readCostText(value, "gpu", cost.gpu) || !readCostText(value, "architecture", cost.architecture) ||
        !readCostText(value, "revision", cost.revision) || !readCostText(value, "driver", cost.driver) ||
        !readCostText(value, "tool", cost.tool) || !readCostText(value, "tool_version", cost.toolVersion) ||
        !readCostText(value, "tool_build", cost.toolBuild))
        return false;
    const json* programs = costArray(value, "programs");
    const json* flags = costArray(value, "flags");
    const json* notes = costArray(value, "notes");
    if (!programs || programs->empty() || !flags || !notes) return false;
    for (const json& item : *programs) {
        CostProgram program;
        const json* units = item.is_object() ? costArray(item, "units") : nullptr;
        const json* statistics = item.is_object() ? costArray(item, "statistics") : nullptr;
        if (!units || !statistics || !readCostText(item, "name", program.name)) return false;
        for (const json& entry : *units) {
            HardwareUnit unit;
            if (!entry.is_object() || !readCostText(entry, "id", unit.id) || !readCostText(entry, "label", unit.label) ||
                !readCostNumber(entry, "shortest", unit.shortest) || !readCostNumber(entry, "longest", unit.longest) ||
                !readCostNumber(entry, "total", unit.total))
                return false;
            unit.aggregate = entry.contains("aggregate");
            program.units.push_back(std::move(unit));
        }
        for (const json& entry : *statistics) {
            CostStatistic statistic;
            if (!entry.is_object() || !readCostText(entry, "id", statistic.id) || !readCostText(entry, "label", statistic.label) ||
                !readCostText(entry, "unit", statistic.unit) || !readCostNumber(entry, "value", statistic.value) ||
                !entry.contains("lower_is_better") || !entry["lower_is_better"].is_boolean())
                return false;
            statistic.lowerIsBetter = entry["lower_is_better"].get<bool>();
            program.statistics.push_back(std::move(statistic));
        }
        cost.programs.push_back(std::move(program));
    }
    for (const json& entry : *flags) {
        CostFlag flag;
        if (!entry.is_object() || !readCostText(entry, "id", flag.id) || !readCostText(entry, "label", flag.label)) return false;
        if (entry.contains("value") && entry["value"].is_boolean()) flag.value = entry["value"].get<bool>();
        cost.flags.push_back(std::move(flag));
    }
    for (const json& entry : *notes) {
        if (!entry.is_string()) return false;
        cost.notes.push_back(entry.get<std::string>());
    }
    return true;
}

}
