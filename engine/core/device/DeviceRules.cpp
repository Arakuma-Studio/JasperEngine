// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT

#include "device/DeviceRules.h"

#include "device/Device.h"
#include "device/GpuTierDatabase.h"

#include <algorithm>
#include <cstring>

using namespace jasperengine;

namespace {

    const char* const kRulePlatformNames[] = {"any", "android", "apple", "pc", "web"};
    const char* const kRulePlatformLabels[] = {"Any", "Android", "Apple", "PC", "Web"};

    bool rulePatternChar(char c){
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
    }

    // one pattern in the normalized form GpuTierDatabase::familyMatches reads
    bool ruleNormalizePattern(const std::string& text, std::string& out, std::string& error){
        std::string lower;
        for (char c : text)
            lower += (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
        for (const char* token : {"(tm)", "(r)"})
            for (size_t at = lower.find(token); at != std::string::npos; at = lower.find(token, at))
                lower.erase(at, std::strlen(token));
        bool space = false;
        const auto word = [&](const std::string& piece){
            if (space && !out.empty())
                out += ' ';
            space = false;
            out += piece;
        };
        for (size_t i = 0; i < lower.size(); i++){
            const char c = lower[i];
            if (c == '\\'){
                if (i + 1 >= lower.size() || lower[i + 1] != 'd'){
                    error = "\"" + text + "\": \\ only starts \\d, a digit";
                    return false;
                }
                word("\\d");
                i++;
            }else if (c == '['){
                const size_t end = lower.find(']', i);
                if (end == std::string::npos || end == i + 1){
                    error = "\"" + text + "\": [ needs characters and a closing ], as in [0-3]";
                    return false;
                }
                for (size_t k = i + 1; k < end; k++){
                    const bool range = k + 2 < end && lower[k + 1] == '-';
                    if (!rulePatternChar(lower[k]) || (range && (!rulePatternChar(lower[k + 2]) || lower[k + 2] < lower[k]))){
                        error = "\"" + text + "\": [ ] takes letters, digits and ranges that go up, as in [0-3]";
                        return false;
                    }
                    if (range)
                        k += 2;
                }
                word(lower.substr(i, end - i + 1));
                i = end;
            }else if (rulePatternChar(c) || c == '.'){
                word(std::string(1, c));
            }else{
                space = true;
            }
        }
        if (out.empty()){
            error = "a GPU name or pattern is empty";
            return false;
        }
        return true;
    }

    bool ruleRangeHolds(int value, int from, int to){
        if (from <= 0 && to <= 0)
            return true;
        return value > 0 && value >= from && (to <= 0 || value <= to);
    }

    std::string ruleRangeText(int from, int to, const char* unit){
        if (from > 0 && to > 0)
            return std::to_string(from) + " to " + std::to_string(to) + unit;
        return (from > 0 ? "from " + std::to_string(from) : "up to " + std::to_string(to)) + unit;
    }

}

const char* DeviceRules::platform(DeviceRulePlatform platform){
    return kRulePlatformNames[std::clamp((int)platform, 0, 4)];
}

const char* DeviceRules::platformLabel(DeviceRulePlatform platform){
    return kRulePlatformLabels[std::clamp((int)platform, 0, 4)];
}

bool DeviceRules::platformFromName(const std::string& name, DeviceRulePlatform& platform){
    for (int i = 0; i < 5; i++){
        if (name == kRulePlatformNames[i]){
            platform = (DeviceRulePlatform)i;
            return true;
        }
    }
    return false;
}

bool DeviceRules::parsePatterns(const std::string& text, std::vector<std::string>& patterns, std::string& error){
    patterns.clear();
    for (size_t start = 0; start <= text.size();){
        const size_t comma = std::min(text.find(',', start), text.size());
        std::string pattern;
        if (!ruleNormalizePattern(text.substr(start, comma - start), pattern, error))
            return false;
        patterns.push_back(std::move(pattern));
        start = comma + 1;
    }
    return true;
}

bool DeviceTierRule::hasConditions() const{
    return !gpu.empty() || !vendor.empty() || memoryFromMB > 0 || memoryToMB > 0 || coresFrom > 0 || coresTo > 0;
}

bool DeviceTierRule::validate(std::string& error) const{
    if (!unreadable.empty()){
        error = "this version cannot read it: " + unreadable;
        return false;
    }
    if (platform == DeviceRulePlatform::Any && !hasConditions()){
        error = "it names every device: choose a platform or a condition, or use Forced Tier for one tier everywhere";
        return false;
    }
    std::vector<std::string> patterns;
    if (!gpu.empty() && !DeviceRules::parsePatterns(gpu, patterns, error))
        return false;
    if (!vendor.empty()){
        const std::vector<std::string> names = GpuTierDatabase::builtIn().getVendorNames();
        if (std::find(names.begin(), names.end(), vendor) == names.end()){
            error = "vendor \"" + vendor + "\" is not one of";
            for (size_t i = 0; i < names.size(); i++)
                error += (i ? ", " : " ") + names[i];
            return false;
        }
    }
    const auto range = [&error](const char* what, int from, int to, int most){
        if (from < 0 || to < 0 || from > most || to > most)
            error = std::string(what) + " goes from 0 (no limit) to " + std::to_string(most);
        else if (to > 0 && from > to)
            error = std::string(what) + " goes from " + std::to_string(from) + " to " + std::to_string(to) + ": no device is in between";
        else
            return true;
        return false;
    };
    return range("memory", memoryFromMB, memoryToMB, DeviceRules::MAX_MEMORY_MB) && range("cores", coresFrom, coresTo, DeviceRules::MAX_CORES);
}

bool DeviceTierRule::matches(const DeviceSpecs& specs, const std::string& devicePlatform, const std::string& deviceVendor) const{
    std::string error;
    if (!validate(error))
        return false;
    if (platform != DeviceRulePlatform::Any && devicePlatform != DeviceRules::platform(platform))
        return false;
    if (!vendor.empty() && vendor != deviceVendor)
        return false;
    if (!ruleRangeHolds(specs.memoryMB, memoryFromMB, memoryToMB) || !ruleRangeHolds(specs.cores, coresFrom, coresTo))
        return false;
    if (gpu.empty())
        return true;
    std::vector<std::string> patterns;
    DeviceRules::parsePatterns(gpu, patterns, error);
    const std::string name = GpuTierDatabase::normalize(specs.gpuName);
    return std::any_of(patterns.begin(), patterns.end(), [&name](const std::string& pattern){
        return GpuTierDatabase::familyMatches(pattern, name);
    });
}

std::string DeviceTierRule::describe() const{
    if (!unreadable.empty())
        return "not readable";
    std::string text = platform == DeviceRulePlatform::Any ? "" : DeviceRules::platformLabel(platform);
    const auto add = [&text](const std::string& piece){ text += (text.empty() ? "" : ", ") + piece; };
    if (!gpu.empty())
        add(gpu);
    if (!vendor.empty())
        add(vendor);
    if (memoryFromMB > 0 || memoryToMB > 0)
        add(ruleRangeText(memoryFromMB, memoryToMB, " MB"));
    if (coresFrom > 0 || coresTo > 0)
        add(ruleRangeText(coresFrom, coresTo, " cores"));
    return text.empty() ? "any device" : text;
}

bool DeviceTierRule::sameConditions(const DeviceTierRule& other) const{
    return platform == other.platform && gpu == other.gpu && vendor == other.vendor && memoryFromMB == other.memoryFromMB &&
           memoryToMB == other.memoryToMB && coresFrom == other.coresFrom && coresTo == other.coresTo;
}

bool DeviceTierRule::operator==(const DeviceTierRule& other) const{
    return sameConditions(other) && tier == other.tier && unreadable == other.unreadable;
}

bool DeviceTierThresholds::operator==(const DeviceTierThresholds& other) const{
    return mobileLowMB == other.mobileLowMB && mobileMediumMB == other.mobileMediumMB && mobileUnknown == other.mobileUnknown &&
           webLowMB == other.webLowMB && desktopMediumCores == other.desktopMediumCores;
}

int DeviceDetectionSettings::find(const DeviceSpecs& specs, const std::string& platform, const std::string& vendor) const{
    for (size_t i = 0; i < rules.size(); i++)
        if (rules[i].matches(specs, platform, vendor))
            return (int)i;
    return -1;
}

int DeviceDetectionSettings::shadowedBy(size_t rule) const{
    std::string error;
    if (rule >= rules.size() || !rules[rule].validate(error))
        return -1;
    for (size_t i = 0; i < rule; i++){
        if (!rules[i].validate(error))
            continue;
        const bool wholePlatform = !rules[i].hasConditions() && rules[i].platform == rules[rule].platform;
        if (wholePlatform || rules[i].sameConditions(rules[rule]))
            return (int)i;
    }
    return -1;
}

bool DeviceDetectionSettings::operator==(const DeviceDetectionSettings& other) const{
    return rules == other.rules && thresholds == other.thresholds;
}
