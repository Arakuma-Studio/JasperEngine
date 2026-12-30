// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/MaliocProvider.h"

#include "json.hpp"
#include "shadercost/MaliocLocator.h"
#include "vcs/ProcessExec.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>
#include <utility>

using nlohmann::json;

namespace jasperengine::editor::shadercost {

namespace {

    constexpr int kRunTimeoutMs = 120000;
    constexpr size_t kReportBytes = size_t(4) << 20;   // a report is a few KiB
    constexpr int kPerformanceSchema = 2;
    constexpr int kErrorSchema = 0;
    constexpr int kListSchema = 0;

    struct MaliName {
        const char* name;    // malioc's
        const char* id;
        const char* label;
    };

    constexpr MaliName kMaliUnits[] = {
        {"arithmetic", "arithmetic", "arithmetic"},
        {"arith_total", "arith_total", "arithmetic"},
        {"arith_fma", "arith_fma", "multiply-adds"},
        {"arith_cvt", "arith_cvt", "conversions and simple arithmetic"},
        {"arith_sfu", "arith_sfu", "special functions (pow, sqrt, sin...)"},
        {"load_store", "load_store", "memory loads and stores"},
        {"varying", "varying", "varyings"},
        {"texture", "texture", "texture samples"},
    };

    struct MaliStatistic {
        const char* name;
        const char* id;
        const char* label;
        const char* unit;
        bool lowerIsBetter;
    };

    constexpr MaliStatistic kMaliStatistics[] = {
        {"work_registers_used", kWorkRegisters, "Work registers", "registers", true},
        {"thread_occupancy", kThreadOccupancy, "Thread occupancy", "%", false},
        {"uniform_registers_used", kUniformRegisters, "Uniform registers", "registers", true},
        {"stack_spill_bytes", kSpillBytes, "Spilled to memory", "bytes", true},
        {"fp16_arithmetic", kFp16Share, "16-bit arithmetic", "%", false},
    };

    constexpr MaliName kMaliFlags[] = {
        {"modifies_coverage", kChangesCoverage, "Changes coverage (discard)"},
        {"uses_late_zs_test", kLateDepthTest, "Late depth test"},
        {"uses_late_zs_update", kLateDepthUpdate, "Late depth write"},
        {"has_uniform_computation", kUniformComputation, "Work that depends only on uniforms"},
        {"reads_color_buffer", kReadsColorBuffer, "Reads the colour buffer"},
        {"has_side_effects", kSideEffects, "Writes memory"},
    };

    std::string clippedLine(const std::string& text) {
        const size_t begin = text.find_first_not_of(" \t\r\n");
        if (begin == std::string::npos) return "";
        std::string line = text.substr(begin, std::min(text.find_first_of("\r\n", begin) - begin, size_t(400)));
        // it goes into JSON answers: a crash may print anything
        for (char& c : line)
            if (static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126) c = '?';
        return line;
    }

    // "Mali-G59 is an invalid target core." out of the banner and usage text around it
    std::string usageMessage(const vcs::ProcessResult& result) {
        for (const std::string* text : {&result.err, &result.out}) {
            const size_t at = text->find("ERROR:");
            if (at != std::string::npos) return clippedLine(text->substr(at + 6));
        }
        return clippedLine(result.message());
    }

    bool toolFailed(CostError& error, const std::string& message) {
        error = {CostErrorKind::ToolFailed, "Mali Offline Compiler " + message};
        return false;
    }

    // The errors every run shares; true when there is an answer to read
    bool runEnded(const vcs::ProcessResult& result, CostError& error) {
        if (result.cancelled) {
            error = {CostErrorKind::Cancelled, "cancelled"};
            return false;
        }
        if (result.spawnFailed) return toolFailed(error, "did not start: " + clippedLine(result.spawnError));
        if (result.timedOut) {
            error = {CostErrorKind::Timeout, "Mali Offline Compiler did not finish in " + std::to_string(kRunTimeoutMs / 1000) + " s"};
            return false;
        }
        if (result.truncated) return toolFailed(error, "answered more than a report holds");
        return true;
    }

    const json& schemaOf(const json& report, const char* name, int version) {
        const json& schema = report.at("schema");
        const std::string found = schema.at("name").get<std::string>();
        if (found != name) throw std::runtime_error("its answer is a \"" + found.substr(0, 60) + "\", not a " + name + " report");
        const int number = schema.at("version").get<int>();
        if (number != version)
            throw std::runtime_error("its " + std::string(name) + " report has version " + std::to_string(number) + "; this editor reads version " +
                                     std::to_string(version));
        return schema;
    }

    std::vector<std::optional<double>> cyclesOf(const json& performance, const char* path, size_t count) {
        const json& cycles = performance.at(path).at("cycle_count");
        if (!cycles.is_array() || cycles.size() != count) throw std::runtime_error("its report has another number of cycles than units");
        std::vector<std::optional<double>> out;
        for (const json& value : cycles) {
            if (value.is_null()) {
                out.push_back(std::nullopt);
                continue;
            }
            const double number = value.get<double>();
            if (!std::isfinite(number) || number < 0.0) throw std::runtime_error("its report has a negative number of cycles");
            out.push_back(number);
        }
        return out;
    }

    CostProgram programOf(const json& variant) {
        CostProgram program;
        program.name = variant.at("name").get<std::string>();
        const json& performance = variant.at("performance");
        // the cycles follow this list, not the one of the hardware
        const json& units = performance.at("pipelines");
        if (!units.is_array() || units.empty()) throw std::runtime_error("its report names no unit");
        const std::vector<std::optional<double>> shortest = cyclesOf(performance, "shortest_path_cycles", units.size());
        const std::vector<std::optional<double>> longest = cyclesOf(performance, "longest_path_cycles", units.size());
        const std::vector<std::optional<double>> total = cyclesOf(performance, "total_cycles", units.size());
        for (size_t i = 0; i < units.size(); i++) {
            HardwareUnit unit;
            unit.id = units[i].get<std::string>();
            unit.label = unit.id;
            for (const MaliName& known : kMaliUnits)
                if (unit.id == known.name) unit.label = known.label;
            unit.aggregate = unit.id == "arith_total";
            unit.shortest = shortest[i];
            unit.longest = longest[i];
            unit.total = total[i];
            program.units.push_back(std::move(unit));
        }
        const json& properties = variant.at("properties");
        for (const MaliStatistic& known : kMaliStatistics) {
            CostStatistic statistic{known.id, known.label, known.unit, known.lowerIsBetter, std::nullopt};
            for (const json& property : properties) {
                if (property.at("name").get<std::string>() != known.name || !property.contains("value")) continue;
                // null and -1 are malioc's "not known"
                if (property["value"].is_number() && property["value"].get<double>() >= 0.0) statistic.value = property["value"].get<double>();
            }
            program.statistics.push_back(std::move(statistic));
        }
        return program;
    }

    std::string compileErrors(const json& shader) {
        std::string text;
        int shown = 0;
        for (const json& line : shader.at("errors")) {
            if (shown++ == 3) break;
            text += (text.empty() ? "" : "; ") + clippedLine(line.get<std::string>());
        }
        return text.empty() ? "no message" : text;
    }

    void readReport(const json& report, CostStage stage, const std::string& gpu, ShaderStageCost& cost) {
        schemaOf(report, "performance", kPerformanceSchema);
        const json& producer = report.at("producer");
        cost.stage = stage;
        cost.tool = producer.at("name").get<std::string>();
        for (const json& part : producer.at("version")) cost.toolVersion += (cost.toolVersion.empty() ? "" : ".") + std::to_string(part.get<int>());
        cost.toolBuild = producer.at("build").get<std::string>();
        const json& shaders = report.at("shaders");
        if (!shaders.is_array() || shaders.size() != 1) throw std::runtime_error("its report is not about one shader");
        const json& shader = shaders[0];
        const json& hardware = shader.at("hardware");
        cost.gpu = hardware.at("core").get<std::string>();
        if (cost.gpu != gpu) throw std::runtime_error("it answered for " + cost.gpu.substr(0, 60) + " instead of " + gpu);
        const std::string type = shader.at("shader").at("type").get<std::string>();
        if (type != (stage == CostStage::Vertex ? "Vertex" : "Fragment")) throw std::runtime_error("it answered for a " + type.substr(0, 60) + " shader");
        cost.architecture = hardware.at("architecture").get<std::string>();
        cost.revision = hardware.at("revision").get<std::string>();
        cost.driver = shader.at("driver").get<std::string>();
        for (const MaliName& known : kMaliFlags) {
            CostFlag flag{known.id, known.label, std::nullopt};
            for (const json& property : shader.at("properties"))
                if (property.at("name").get<std::string>() == known.name && property.contains("value") && property["value"].is_boolean()) flag.value = property["value"].get<bool>();
            // a vertex shader has no depth flags to speak of
            if (flag.value || stage == CostStage::Fragment) cost.flags.push_back(std::move(flag));
        }
        for (const char* list : {"notes", "warnings"}) {
            if (!shader.contains(list)) continue;
            for (const json& line : shader[list])
                if (line.is_string()) cost.notes.push_back(clippedLine(line.get<std::string>()));
        }
        const json& variants = shader.at("variants");
        if (!variants.is_array() || variants.empty()) throw std::runtime_error("its report has no result");
        for (const json& variant : variants) cost.programs.push_back(programOf(variant));
        if (!cost.cost()) throw std::runtime_error("its report has no cycles, not even in total");
    }

}

std::vector<std::string> maliocArguments(CostStage stage, const std::string& gpu) {
    return {"--format", "json", stage == CostStage::Vertex ? "--vertex" : "--fragment", "-c", gpu, "-"};
}

bool readMaliocResult(const vcs::ProcessResult& result, CostStage stage, const std::string& gpu, ShaderStageCost& cost, CostError& error) {
    cost = ShaderStageCost();
    error = CostError();
    if (!runEnded(result, error)) return false;
    // 0 and 1 answer JSON; 2 is a usage error, as text; the rest is a crash
    if (result.exitCode == 2) return toolFailed(error, "refused the request: " + usageMessage(result));
    if (result.exitCode != 0 && result.exitCode != 1) {
        const std::string said = clippedLine(result.message());
        return toolFailed(error, "stopped with code " + std::to_string(result.exitCode) + (said.empty() ? "" : ": " + said));
    }
    const json report = json::parse(result.out, nullptr, false);
    if (report.is_discarded() || !report.is_object()) return toolFailed(error, "answered something that is not a report: " + clippedLine(result.message()));
    try {
        if (result.exitCode == 1) {
            schemaOf(report, "error", kErrorSchema);
            error = {CostErrorKind::CompileFailed, gpu + " cannot compile the shader: " + compileErrors(report.at("shaders").at(0))};
            return false;
        }
        readReport(report, stage, gpu, cost);
        return true;
    } catch (const std::exception& e) {
        cost = ShaderStageCost();
        // nlohmann's texts start with "[json.exception..."
        const std::string what = e.what();
        return toolFailed(error, "gave a report this editor cannot read: " + (what.rfind("[json", 0) == 0 ? "a field is missing or of another type" : what));
    }
}

bool readMaliocList(const std::string& text, std::vector<std::string>& gpus, std::string& error) {
    gpus.clear();
    const json list = json::parse(text, nullptr, false);
    if (list.is_discarded() || !list.is_object()) {
        error = "its list of GPUs is not JSON";
        return false;
    }
    try {
        schemaOf(list, "list", kListSchema);
        for (const json& item : list.at("cores")) {
            const std::string core = item.at("core").get<std::string>();
            // it becomes an argument: a name, never an option
            const bool name = !core.empty() && core.size() < 64 && std::isalnum(static_cast<unsigned char>(core[0])) &&
                              std::all_of(core.begin(), core.end(), [](unsigned char c) { return std::isalnum(c) || c == '-' || c == ' ' || c == '_'; });
            const std::string apis = item.contains("apis") ? item["apis"].dump() : std::string();
            if (name && (apis.empty() || apis.find("OpenGL ES") != std::string::npos)) gpus.push_back(core);
        }
    } catch (const std::exception&) {
        gpus.clear();
        error = "its list of GPUs has another format than this editor reads";
        return false;
    }
    if (!gpus.empty()) return true;
    error = "it lists no GPU";
    return false;
}

ToolDetection MaliocProvider::find(const ToolSearch& search) {
    return findMalioc(MaliocEnvironment::fromSystem(search));
}

bool MaliocProvider::listGpus(const ToolInstall& install, std::vector<std::string>& gpus, CostError& error) {
    vcs::ProcessSpec spec;
    spec.exe = install.executable;
    spec.args = {"--list", "--format", "json"};
    spec.timeoutMs = kRunTimeoutMs;
    spec.maxOutputBytes = kReportBytes;
    const vcs::ProcessResult result = vcs::runProcess(spec);
    if (!runEnded(result, error)) return false;
    if (result.exitCode != 0) return toolFailed(error, "did not list its GPUs: " + usageMessage(result));
    std::string why;
    if (readMaliocList(result.out, gpus, why)) return true;
    return toolFailed(error, "cannot be used: " + why);
}

bool MaliocProvider::analyze(const ToolInstall& install, CostStage stage, const std::string& source, const std::string& gpu,
                             const jobs::CancelToken* cancel, ShaderStageCost& cost, CostError& error) {
    vcs::ProcessSpec spec;
    spec.exe = install.executable;
    spec.args = maliocArguments(stage, gpu);
    spec.stdinData = source;
    spec.timeoutMs = kRunTimeoutMs;
    spec.maxOutputBytes = kReportBytes;
    spec.cancel = cancel;
    return readMaliocResult(vcs::runProcess(spec), stage, gpu, cost, error);
}

}
