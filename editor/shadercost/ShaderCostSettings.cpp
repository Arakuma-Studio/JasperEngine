// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "shadercost/ShaderCostSettings.h"

#include "device/GpuTierDatabase.h"

#include "yaml-cpp/yaml.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <numeric>
#include <sstream>

using nlohmann::json;

namespace jasperengine::editor::shadercost {

namespace {

    constexpr const char* kBifrost = "Bifrost";
    constexpr const char* kValhall = "Valhall";
    constexpr const char* kFifthGeneration = "Arm 5th Generation";

    // What tells one core from another: "g715" and whether the name says Immortalis. `valid` is false when the name
    // holds anything that is not part of a core's name.
    struct CoreKey {
        std::string number;
        bool immortalis = false;
        bool valid = false;
    };

    bool digitsOnly(const std::string& text) {
        return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    }

    CoreKey coreKey(const std::string& name) {
        CoreKey key;
        std::vector<std::string> words;
        std::string word;
        for (char c : name + " ") {
            const unsigned char u = static_cast<unsigned char>(c);
            if (std::isalnum(u)) {
                word += static_cast<char>(std::tolower(u));
            } else if (c == ' ' || c == '-' || c == '_') {
                if (!word.empty()) words.push_back(word);
                word.clear();
            } else {
                return key;
            }
        }
        for (const std::string& w : words) {
            if (w == "arm" || w == "mali") continue;
            if (w == "immortalis") {
                key.immortalis = true;
                continue;
            }
            // the shader core count of a phone's name, and the tiers of the names since G1
            if (w.size() > 2 && (w.rfind("mc", 0) == 0 || w.rfind("mp", 0) == 0) && digitsOnly(w.substr(2))) continue;
            if (!key.number.empty() && (w == "ultra" || w == "premium" || w == "pro")) continue;
            if (!key.number.empty() || w.size() < 2 || w[0] != 'g' || !std::isdigit(static_cast<unsigned char>(w[1]))) return key;
            key.number = w;
        }
        key.valid = !key.number.empty();
        return key;
    }

    std::string lowerCore(const std::string& text) {
        std::string out;
        for (char c : text) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }

    bool validLimit(double cycles) {
        return std::isfinite(cycles) && cycles >= 0.0 && cycles <= kMostLimitCycles;
    }

    size_t editDistance(const std::string& a, const std::string& b) {
        std::vector<size_t> row(b.size() + 1);
        std::iota(row.begin(), row.end(), size_t(0));
        for (size_t i = 1; i <= a.size(); i++) {
            size_t diagonal = row[0];
            row[0] = i;
            for (size_t j = 1; j <= b.size(); j++) {
                const size_t above = row[j];
                row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
                diagonal = above;
            }
        }
        return row[b.size()];
    }

}

const std::vector<TargetGpu>& defaultTargetGpus() {
    static const std::vector<TargetGpu> gpus = {{"Mali-G52", false}, {"Mali-G57", true}, {"Mali-G615", false}, {"Immortalis-G925", false}};
    return gpus;
}

const std::vector<TargetGpu>& effectiveTargetGpus(const std::vector<TargetGpu>& stored) {
    return stored.empty() ? defaultTargetGpus() : stored;
}

std::string mainGpu(const std::vector<TargetGpu>& gpus) {
    for (const TargetGpu& gpu : gpus)
        if (gpu.main) return gpu.core;
    return gpus.empty() ? std::string() : gpus.front().core;
}

const std::vector<GpuCore>& builtinCores() {
    static const std::vector<GpuCore> cores = {
        {"Mali G2", kFifthGeneration, 128, 16}, {"Mali G1", kFifthGeneration, 128, 16},
        {"Immortalis-G925", kFifthGeneration, 128, 16}, {"Mali-G725", kFifthGeneration, 128, 16},
        {"Mali-G625", kFifthGeneration, 128, 16}, {"Immortalis-G720", kFifthGeneration, 128, 16},
        {"Mali-G720", kFifthGeneration, 128, 16}, {"Mali-G620", kFifthGeneration, 128, 16},
        {"Immortalis-G715", kValhall, 128, 16}, {"Mali-G715", kValhall, 128, 16}, {"Mali-G615", kValhall, 128, 16},
        {"Mali-G710", kValhall, 64, 16}, {"Mali-G610", kValhall, 64, 16}, {"Mali-G510", kValhall, 48, 12},
        {"Mali-G310", kValhall, 32, 8}, {"Mali-G78AE", kValhall, 32, 8}, {"Mali-G78", kValhall, 32, 8},
        {"Mali-G77", kValhall, 32, 8}, {"Mali-G68", kValhall, 32, 8}, {"Mali-G57", kValhall, 32, 8},
        {"Mali-G76", kBifrost, 0, 0}, {"Mali-G72", kBifrost, 0, 0}, {"Mali-G71", kBifrost, 0, 0},
        {"Mali-G52", kBifrost, 0, 0}, {"Mali-G51", kBifrost, 0, 0}, {"Mali-G31", kBifrost, 0, 0}};
    return cores;
}

const GpuCore* findBuiltinCore(const std::string& name) {
    for (const GpuCore& core : builtinCores())
        if (name == core.name) return &core;
    return nullptr;
}

std::string coreGeneration(const std::string& core) {
    const GpuCore* known = findBuiltinCore(core);
    return known ? known->generation : "Newer";
}

std::vector<std::string> knownCores(const std::vector<std::string>& installed) {
    std::vector<std::string> out;
    for (const GpuCore& core : builtinCores()) out.push_back(core.name);
    for (const std::string& core : installed)
        if (std::find(out.begin(), out.end(), core) == out.end()) out.push_back(core);
    return out;
}

std::string coreFromName(const std::string& name, const std::vector<std::string>& cores) {
    if (std::find(cores.begin(), cores.end(), name) != cores.end()) return name;
    const CoreKey wanted = coreKey(name);
    if (!wanted.valid) return "";
    std::string sameNumber;
    for (const std::string& core : cores) {
        const CoreKey key = coreKey(core);
        if (!key.valid || key.number != wanted.number) continue;
        if (key.immortalis == wanted.immortalis) return core;
        // a phone calls its Immortalis-G925 "Mali-G925-Immortalis MC12", and some drop the word
        sameNumber = core;
    }
    return sameNumber;
}

PhoneGpu phoneGpu(const std::string& name, const std::vector<std::string>& cores) {
    // coreFromName refuses text it does not know: what a person typed is wrong. A driver adds its own (a revision, an
    // API, a wrapper): only the words that name the core are given to it
    PhoneGpu gpu;
    std::istringstream words(GpuTierDatabase::normalize(name));
    std::string number, immortalis;
    bool old = false;
    for (std::string word; words >> word;) {
        if (word == "mali" || word == "immortalis") gpu.mali = true;
        if (word == "immortalis") immortalis = " immortalis";
        if (!gpu.mali || !number.empty() || word.size() < 2) continue;
        const bool digit = std::isdigit(static_cast<unsigned char>(word[1])) != 0;
        // Midgard is T604 to T880, Utgard 200 to 470
        old = (word[0] == 't' && digit) || (digitsOnly(word) && word.size() == 3);
        if (old || (word[0] == 'g' && digit)) number = word;
    }
    if (!gpu.mali) return gpu;
    if (old) {
        gpu.why = "malioc measures no Mali older than Bifrost (Mali-G31)";
        return gpu;
    }
    if (!number.empty()) gpu.core = coreFromName("mali " + number + immortalis, cores);
    if (gpu.core.empty()) gpu.why = "malioc does not list this GPU: a newer malioc may";
    return gpu;
}

std::optional<std::vector<TargetGpu>> addPhoneGpu(const std::string& name, const std::vector<std::string>& cores,
                                                  const std::vector<TargetGpu>& gpus, std::string& error) {
    const PhoneGpu phone = phoneGpu(name, cores);
    error.clear();
    if (!phone.mali) error = "not a Mali, and shader costs are of Mali GPUs";
    else if (phone.core.empty()) error = phone.why;
    else if (std::any_of(gpus.begin(), gpus.end(), [&](const TargetGpu& g) { return g.core == phone.core; })) error = phone.core + " is listed already";
    else if (gpus.size() >= kMaxTargetGpus) error = "at most " + std::to_string(kMaxTargetGpus) + " GPUs";
    if (!error.empty()) return std::nullopt;
    std::vector<TargetGpu> added = gpus;
    added.push_back({phone.core, false});
    return added;
}

std::vector<std::string> closestCores(const std::string& name, const std::vector<std::string>& cores, size_t count) {
    // the number decides: "Mali-G59" is near Mali-G57, not near every name that starts with Mali
    const CoreKey wanted = coreKey(name);
    const std::string text = wanted.valid ? wanted.number : lowerCore(name);
    std::vector<std::pair<size_t, std::string>> ranked;
    for (const std::string& core : cores) ranked.push_back({editDistance(text, wanted.valid ? coreKey(core).number : lowerCore(core)), core});
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::string> out;
    for (size_t i = 0; i < ranked.size() && i < count; i++) out.push_back(ranked[i].second);
    return out;
}

std::string unknownCoreError(const std::string& name, const std::vector<std::string>& cores) {
    std::string text = "\"" + name + "\" is not a GPU malioc knows; the closest: ";
    const std::vector<std::string> closest = closestCores(name, cores);
    for (size_t i = 0; i < closest.size(); i++) text += (i ? ", " : "") + closest[i];
    return text;
}

const char* budgetActionName(BudgetAction action) {
    switch (action) {
        case BudgetAction::Off: return "off";
        case BudgetAction::Warn: return "warn";
        case BudgetAction::Fail: return "fail";
    }
    return "off";
}

BudgetAction budgetActionFromName(const std::string& name) {
    return name == "warn" ? BudgetAction::Warn : name == "fail" ? BudgetAction::Fail : BudgetAction::Off;
}

json toJson(const std::vector<TargetGpu>& gpus) {
    json list = json::array();
    for (const TargetGpu& gpu : gpus) {
        json item = {{"core", gpu.core}};
        if (gpu.main) item["main"] = true;
        if (gpu.maxShaderCycles > 0.0) item["max_shader_cycles"] = gpu.maxShaderCycles;
        if (gpu.maxFrameCycles > 0.0) item["max_frame_cycles"] = gpu.maxFrameCycles;
        list.push_back(std::move(item));
    }
    return list;
}

bool fromJson(const json& value, const std::vector<std::string>& cores, const std::vector<TargetGpu>& current, std::vector<TargetGpu>& gpus,
              std::string& error) {
    gpus.clear();
    if (!value.is_array() || value.empty() || value.size() > kMaxTargetGpus) {
        error = "must be a list of 1 to 8 {core, main, max_shader_cycles, max_frame_cycles}, for example [{\"core\": \"Mali-G57\", \"main\": true}]; null for the defaults";
        return false;
    }
    int mains = 0;
    for (const json& item : value) {
        TargetGpu gpu;
        std::string name;
        if (item.is_string()) {
            name = item.get<std::string>();
        } else if (item.is_object()) {
            for (const auto& [key, field] : item.items()) {
                if (key == "core" && field.is_string()) name = field.get<std::string>();
                else if (key == "main" && field.is_boolean()) gpu.main = field.get<bool>();
                else if (key == "max_shader_cycles" && field.is_number() && validLimit(field.get<double>())) gpu.maxShaderCycles = field.get<double>();
                else if (key == "max_frame_cycles" && field.is_number() && validLimit(field.get<double>())) gpu.maxFrameCycles = field.get<double>();
                else {
                    error = "\"" + key + "\": an entry is {core: a GPU name, main: true or false, max_shader_cycles and max_frame_cycles: "
                            "0 (no limit) to 1000000}";
                    return false;
                }
            }
        }
        if (name.empty()) {
            error = "each entry needs a core, for example \"Mali-G57\"";
            return false;
        }
        gpu.core = coreFromName(name, cores);
        if (gpu.core.empty()) {
            const bool stored = std::any_of(current.begin(), current.end(), [&](const TargetGpu& c) { return c.core == name; });
            if (!stored) {
                error = unknownCoreError(name, cores);
                return false;
            }
            gpu.core = name;
        }
        if (std::any_of(gpus.begin(), gpus.end(), [&](const TargetGpu& g) { return g.core == gpu.core; })) {
            error = gpu.core + " is listed twice" + (name != gpu.core ? " (\"" + name + "\" is the same GPU)" : std::string());
            return false;
        }
        if (gpu.main) mains++;
        gpus.push_back(std::move(gpu));
    }
    if (mains > 1) {
        error = "only one GPU can be the main one";
        return false;
    }
    if (mains == 0) gpus.front().main = true;
    return true;
}

YAML::Node encodeShaderCostSettings(const std::vector<TargetGpu>& gpus, BudgetAction action) {
    YAML::Node node;
    if (action != BudgetAction::Off) node["buildAction"] = budgetActionName(action);
    if (gpus.empty()) return node;
    YAML::Node list(YAML::NodeType::Sequence);
    for (const TargetGpu& gpu : gpus) {
        YAML::Node row(YAML::NodeType::Map);
        row.SetStyle(YAML::EmitterStyle::Flow);
        row["core"] = gpu.core;
        if (gpu.main) row["main"] = true;
        if (gpu.maxShaderCycles > 0.0) row["maxShaderCycles"] = gpu.maxShaderCycles;
        if (gpu.maxFrameCycles > 0.0) row["maxFrameCycles"] = gpu.maxFrameCycles;
        list.push_back(row);
    }
    node["gpus"] = list;
    return node;
}

std::vector<TargetGpu> decodeShaderCostSettings(const YAML::Node& node) {
    std::vector<TargetGpu> gpus;
    if (!node || !node.IsMap()) return gpus;
    const YAML::Node list = node["gpus"];
    if (!list || !list.IsSequence()) return gpus;
    bool hasMain = false;
    for (const YAML::Node& row : list) {
        if (!row.IsMap() || !row["core"] || !row["core"].IsScalar() || gpus.size() == kMaxTargetGpus) continue;
        TargetGpu gpu;
        gpu.core = row["core"].as<std::string>();
        if (gpu.core.empty() || std::any_of(gpus.begin(), gpus.end(), [&](const TargetGpu& g) { return g.core == gpu.core; })) continue;
        gpu.main = !hasMain && row["main"] && row["main"].IsScalar() && row["main"].as<bool>(false);
        hasMain = hasMain || gpu.main;
        for (const auto& [key, limit] : {std::pair<const char*, double*>{"maxShaderCycles", &gpu.maxShaderCycles}, {"maxFrameCycles", &gpu.maxFrameCycles}}) {
            const double cycles = row[key] && row[key].IsScalar() ? row[key].as<double>(0.0) : 0.0;
            *limit = validLimit(cycles) ? cycles : 0.0;
        }
        gpus.push_back(std::move(gpu));
    }
    if (!gpus.empty() && !hasMain) gpus.front().main = true;
    return gpus;
}

BudgetAction decodeShaderCostBuildAction(const YAML::Node& node) {
    if (!node || !node.IsMap() || !node["buildAction"] || !node["buildAction"].IsScalar()) return BudgetAction::Off;
    return budgetActionFromName(node["buildAction"].as<std::string>());
}

}
